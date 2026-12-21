// The attach endpoint on POSIX hosts (src/runtime/automation/
// attach_endpoint.hpp): a Unix domain stream socket that only the user can
// reach, beside a discovery entry that says what listens on it.
//
// - The run directory: ~/Library/Caches/gui-forms/run on macOS (the home
//   from STXlib's known_directory), $XDG_RUNTIME_DIR/gui-forms elsewhere
//   when that variable names a private directory (the XDG Base Directory
//   Specification guarantees one), else /tmp/gui-forms-<uid>. Each
//   directory made on the way is made 0700; the run directory is checked
//   with lstat: a directory (not a link), owned by the user, with no group
//   or other permission. Anything else refuses the endpoint, since a
//   directory someone else can enter would let them reach the socket.
// - The socket: <pid>.sock, the io loop's listen_local (stxlib::io; the I/O
//   migration, 2026-11-29): bound, chmod'ed 0600 before it listens,
//   close-on-exec and non-blocking on the loop's epoll or kqueue; an old
//   file of the same name (a reused pid) is removed first, and the loop
//   removes the socket when the listener closes.
// - The discovery entry: <pid>.info, mode 0600, written whole to
//   <pid>.info.new and renamed into place, so a reader never sees half of
//   one.
// - Each accepted peer's user is read from the kernel by the loop before
//   the connection becomes a stream (getpeereid; Linux: SO_PEERCRED) and
//   must be the user's own; another user's connection, or one whose user
//   cannot be read, is closed unread and the listener's refused event says
//   so. Every read and write is the loop's: nothing here waits on a peer,
//   so there is no self-pipe, no peek and no one-byte read.
// - Writes never raise SIGPIPE: the loop's sends say MSG_NOSIGNAL or
//   SO_NOSIGPIPE, and the process ignores SIGPIPE besides
//   (ignore_broken_pipes, called here too).
// - The command folder (CommandDoor, attach_endpoint.hpp): /tmp/<id>, made
//   with mkdir 0700 (an ID whose name exists is drawn again) and checked
//   after with lstat. Its `in` FIFO is a stream of the loop (its lines go
//   to the folder's inbox, which pushes back when the reader lags), held
//   open for writing by the program too, so a writer's close is never an
//   end of input; its `out` FIFO is
//   opened for writing by the writer thread only while a reply waits: the
//   open waits for a reader (a FIFO's writer open returns when one
//   arrives), the replies are written, then it is closed, so a `cat` of it
//   ends after the reply. No timer: a reply waits for a reader, and a
//   reader that stops reading holds the writer, until the program ends.
//   The door's stop ends every wait of the writer (its idle wait, the open
//   by opening a reader of its own, the wait for room by the wake pipe);
//   at exit the replies still waiting are written as far as the pipe takes
//   them without waiting, and the rest discarded.

#include "../../../runtime/automation/attach_endpoint.hpp"
#include "../../../core/collections/array.hpp"

#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

#include <stxlib/clocks.hpp>
#include <stxlib/entropy.hpp>
#include <stxlib/environment.hpp>
#include <stxlib/events.hpp>
#include <stxlib/files.hpp>
#include <stxlib/io.hpp>
#include <stxlib/path.hpp>
#include <stxlib/text.hpp>
#include <stxlib/text_view.hpp>
#include <stxlib/threads.hpp>
#include <stxlib/types.hpp>
#include <stxlib/view.hpp>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace gui_forms::automation {

namespace {

constexpr std::string_view socket_suffix = ".sock";
constexpr std::string_view info_suffix = ".info";

#if !defined(__APPLE__)
// The variable `name`'s value, or empty.
std::string variable(std::string_view name) {
    const stxlib::OperationResult<stxlib::TextView> checked = stxlib::validate_utf8(name.data(), name.size());
    if (checked.failed()) {
        return std::string{};
    }
    const stxlib::OperationResult<stxlib::Utf8String> value =
        stxlib::read_variable(*checked.value(), stxlib::maximum_environment_bytes);
    if (value.failed()) {
        return std::string{};
    }
    const stxlib::TextView read = (*value.value()).view();
    std::string made(read.data(), static_cast<std::size_t>(read.count()));
    return made;
}
#endif

// The system's message for `code`, through std::system_category (the
// house rule: no strerror).
std::string host_message(int code) {
    const std::string message = std::system_category().message(code);
    return message;
}

// Whether `path` is a directory of the user's own that no one else may
// enter or list: lstat, so a link is refused.
bool private_directory(const std::string& path) {
    struct stat status {};
    if (lstat(path.c_str(), &status) != 0) {
        return false;
    }
    const bool directory = S_ISDIR(status.st_mode);
    const bool own = status.st_uid == getuid();
    const bool closed = (status.st_mode & static_cast<mode_t>(077)) == 0U;
    return directory && own && closed;
}

#if defined(__APPLE__)
// The user's home directory, or empty.
std::string home_directory() {
    const stxlib::OperationResult<stxlib::Path> found = stxlib::known_directory(stxlib::KnownDirectory::home);
    if (found.failed()) {
        return std::string{};
    }
    const stxlib::PathText text = (*found.value()).text();
    if (!text.is_unicode()) {
        return std::string{};
    }
    const stxlib::TextView view = text.unicode();
    std::string home(view.data(), static_cast<std::size_t>(view.count()));
    while (home.size() > 1U && home.back() == '/') {
        home.pop_back();
    }
    return home;
}
#endif

// The run directory's path, and the directories above it this file may
// make (outermost first); empty when none can be named.
std::string run_directory_path(std::vector<std::string>& parents) {
#if defined(__APPLE__)
    const std::string home = home_directory();
    if (home.empty() || home.front() != '/') {
        return std::string{};
    }
    parents.push_back(home + "/Library");
    parents.push_back(home + "/Library/Caches");
    parents.push_back(home + "/Library/Caches/gui-forms");
    return home + "/Library/Caches/gui-forms/run";
#else
    static_cast<void>(parents);
    const std::string runtime = variable("XDG_RUNTIME_DIR");
    if (!runtime.empty() && runtime.front() == '/' && private_directory(runtime)) {
        return runtime + "/gui-forms";
    }
    return "/tmp/gui-forms-" + std::to_string(static_cast<unsigned long>(getuid()));
#endif
}

bool set_close_on_exec(int descriptor) noexcept {
    const int flags = fcntl(descriptor, F_GETFD);
    return flags >= 0 && fcntl(descriptor, F_SETFD, flags | FD_CLOEXEC) == 0;
}

bool set_blocking(int descriptor, bool blocking) noexcept {
    const int flags = fcntl(descriptor, F_GETFL);
    if (flags < 0) {
        return false;
    }
    const int wanted = blocking ? (flags & ~O_NONBLOCK) : (flags | O_NONBLOCK);
    return fcntl(descriptor, F_SETFL, wanted) == 0;
}

// The process ID an entry's file name begins with, when the name is
// <pid><suffix>; 0 otherwise.
std::int64_t name_process(std::string_view name, std::string_view suffix) noexcept {
    if (name.size() <= suffix.size() || !name.ends_with(suffix)) {
        return 0;
    }
    const std::size_t digits = name.size() - suffix.size();
    std::int64_t process = 0;
    const std::from_chars_result parsed = std::from_chars(name.data(), name.data() + digits, process);
    if (parsed.ec != std::errc{} || parsed.ptr != name.data() + digits) {
        return 0;
    }
    return process;
}

bool process_alive(std::int64_t process) noexcept {
    if (process <= 0) {
        return false;
    }
    if (kill(static_cast<pid_t>(process), 0) == 0) {
        return true;
    }
    return errno == EPERM;
}

// The whole file at `path`, at most `limit` bytes; false when it cannot be
// read.
bool read_small_file(const std::string& path, std::size_t limit, std::string& text) {
    const int descriptor = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (descriptor < 0) {
        return false;
    }
    text.clear();
    char buffer[4096] = {};
    for (;;) {
        // stxc-wait: disk a small file in the private run directory
        const ssize_t read_count = read(descriptor, buffer, sizeof(buffer));
        if (read_count < 0 && errno == EINTR) {
            continue;
        }
        if (read_count <= 0) {
            break;
        }
        text.append(buffer, static_cast<std::size_t>(read_count));
        if (text.size() > limit) {
            break;
        }
    }
    static_cast<void>(close(descriptor));
    return text.size() <= limit;
}

// Writes `text` to `path` whole: to path.new, mode 0600, then renamed into
// place.
bool write_file_whole(const std::string& path, std::string_view text) {
    const std::string staged = path + ".new";
    const int descriptor = open(staged.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (descriptor < 0) {
        return false;
    }
    std::size_t done = 0U;
    while (done < text.size()) {
        // stxc-wait: disk a small file in the private run directory
        const ssize_t wrote = write(descriptor, text.data() + done, text.size() - done);
        if (wrote < 0 && errno == EINTR) {
            continue;
        }
        if (wrote <= 0) {
            break;
        }
        done += static_cast<std::size_t>(wrote);
    }
    const bool closed = close(descriptor) == 0;
    if (done != text.size() || !closed || rename(staged.c_str(), path.c_str()) != 0) {
        static_cast<void>(unlink(staged.c_str()));
        return false;
    }
    return true;
}

// Orders listings by process ID, the oldest (usually) first.
struct OlderProcess final {
    bool operator()(const AttachListing& left, const AttachListing& right) const noexcept {
        return left.process < right.process;
    }
};

} // namespace

std::string attach_run_directory(bool create, std::string& error) {
    std::vector<std::string> parents{};
    const std::string directory = run_directory_path(parents);
    if (directory.empty()) {
        error = "no run directory can be named for this user (no home directory)";
        return std::string{};
    }
    if (create) {
        // Directories that exist keep their modes; only new ones are 0700.
        for (const std::string& parent : parents) {
            if (mkdir(parent.c_str(), 0700) != 0 && errno != EEXIST) {
                error = "the directory " + parent + " could not be made: " + host_message(errno);
                return std::string{};
            }
        }
        if (mkdir(directory.c_str(), 0700) != 0 && errno != EEXIST) {
            error = "the run directory " + directory + " could not be made: " + host_message(errno);
            return std::string{};
        }
    }
    if (!private_directory(directory)) {
        error = "the run directory " + directory + " is missing or not private to this user (it must be a "
                "directory of the user's own with mode 0700)";
        return std::string{};
    }
    return directory;
}

std::string attach_socket_path(std::int64_t process, std::string& error) {
    std::vector<std::string> parents{};
    const std::string directory = run_directory_path(parents);
    if (directory.empty()) {
        error = "no run directory can be named for this user (no home directory)";
        return std::string{};
    }
    return directory + "/" + std::to_string(static_cast<long long>(process)) + std::string(socket_suffix);
}

namespace {

// The text as a TextView; empty when it is not UTF-8.
stxlib::TextView text_view(const std::string& text GUI_FORMS_LIFETIMEBOUND) noexcept {
    const stxlib::OperationResult<stxlib::TextView> checked = stxlib::validate_utf8(text.data(), text.size());
    if (checked.failed()) {
        return stxlib::TextView{};
    }
    return *checked.value();
}

} // namespace

struct AttachEndpoint::State final {
    stxlib::io::Loop* loop{};
    stxlib::io::ListenerId listener{};
    std::string path{};
    std::string info_path{};
    AttachListing entry{};
};

AttachEndpoint::AttachEndpoint(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {}

std::unique_ptr<AttachEndpoint> AttachEndpoint::listen(stxlib::io::Loop& loop, const AttachProgram& program,
                                                       const stxlib::io::ListenerOptions& options,
                                                       std::string& error) {
    stxlib::ignore_broken_pipes();
    const std::string directory = attach_run_directory(true, error);
    if (directory.empty()) {
        return nullptr;
    }
    const std::string process = std::to_string(static_cast<long long>(getpid()));
    std::unique_ptr<State> state = std::make_unique<State>();
    (*state).loop = &loop;
    (*state).path = directory + "/" + process + std::string(socket_suffix);
    (*state).info_path = directory + "/" + process + std::string(info_suffix);
    // Files left under these names by an ended process with the same pid.
    static_cast<void>(unlink((*state).path.c_str()));
    static_cast<void>(unlink((*state).info_path.c_str()));
    stxlib::OperationResult<stxlib::io::ListenerId> listening = loop.listen_local(text_view((*state).path), options);
    if (listening.failed()) {
        error = "the attach socket could not listen at " + (*state).path + " (a path too long, or the host refused)";
        return nullptr;
    }
    (*state).listener = *listening.value();
    std::unique_ptr<AttachEndpoint> endpoint(new AttachEndpoint(std::move(state)));
    State& made = *(*endpoint).state_;
    made.entry.identity = program.identity;
    made.entry.name = program.name.empty() ? program.identity : program.name;
    made.entry.process = static_cast<std::int64_t>(getpid());
    made.entry.executable = program.executable;
    made.entry.access = program.access;
    made.entry.door = program.door;
    made.entry.address = made.path;
    if (!write_file_whole(made.info_path, attach_info_text(made.entry))) {
        error = "the discovery entry " + made.info_path + " could not be written: " + host_message(errno);
        return nullptr;
    }
    return endpoint;
}

AttachEndpoint::~AttachEndpoint() {
    if (!state_) {
        return;
    }
    State& state = *state_;
    // The loop closes the listener and removes the socket.
    if (state.listener.present()) {
        static_cast<void>((*state.loop).close_listener(state.listener));
    }
    static_cast<void>(unlink(state.info_path.c_str()));
}

const std::string& AttachEndpoint::address() const noexcept {
    return (*state_).path;
}

void AttachEndpoint::publish(std::size_t tools, std::string_view note) {
    State& state = *state_;
    const std::size_t newline = note.find('\n');
    state.entry.tools = tools;
    state.entry.note = std::string(note.substr(0U, newline));
    static_cast<void>(write_file_whole(state.info_path, attach_info_text(state.entry)));
}

std::vector<AttachListing> list_attach_endpoints() {
    std::vector<AttachListing> listings{};
    std::string error{};
    const std::string directory = attach_run_directory(false, error);
    if (directory.empty()) {
        return listings;
    }
    DIR* const opened = opendir(directory.c_str());
    if (opened == nullptr) {
        return listings;
    }
    std::vector<std::string> stale{};
    for (dirent* entry = readdir(opened); entry != nullptr; entry = readdir(opened)) {
        const std::string name((*entry).d_name);
        const std::int64_t socket_process = name_process(name, socket_suffix);
        const std::int64_t info_process = name_process(name, info_suffix);
        const std::int64_t process = socket_process != 0 ? socket_process : info_process;
        if (process == 0) {
            continue;
        }
        const std::string path = directory + "/" + name;
        if (!process_alive(process)) {
            // An ended program's command folder goes with its entry.
            std::string text{};
            AttachListing ended{};
            if (info_process != 0 && read_small_file(path, 64U * 1024U, text) && parse_attach_info(text, ended) &&
                !ended.door.empty()) {
                remove_door_folder(ended.door, process);
            }
            stale.push_back(path);
            continue;
        }
        if (info_process == 0) {
            continue;
        }
        std::string text{};
        AttachListing listing{};
        if (!read_small_file(path, 64U * 1024U, text) || !parse_attach_info(text, listing)) {
            continue;
        }
        listing.process = process;
        listings.push_back(std::move(listing));
    }
    static_cast<void>(closedir(opened));
    // The entries of ended processes (a program that crashed, or was
    // killed, leaves its files behind).
    for (const std::string& path : stale) {
        static_cast<void>(unlink(path.c_str()));
    }
    std::sort(listings.begin(), listings.end(), OlderProcess{});
    return listings;
}


// ---- the command folder ---------------------------------------------------------------

namespace {

constexpr std::string_view door_base = "/tmp/";
// The door's own files, the only ones removed with its folder.
// C strings: the destructor removes them relative to the folder (unlinkat),
// building no paths.
constexpr const char* door_files[] = {"in", "out", "help", "info", "help.new", "info.new"};
// The lines the folder holds before its writers meet backpressure.
constexpr std::size_t door_inbox_lines = 16U;

// A fresh ID: 8 hexadecimal digits from the host's entropy; empty when it
// gives none.
std::string fresh_door_id() {
    stxlib::Byte bytes[4] = {};
    if (stxlib::fill_entropy(stxlib::MutableView<stxlib::Byte>(bytes, 4U)).failed()) {
        return std::string{};
    }
    constexpr std::string_view digits = "0123456789abcdef";
    std::string id{};
    for (const stxlib::Byte byte : bytes) {
        id += digits[static_cast<std::size_t>(byte >> 4U)];
        id += digits[static_cast<std::size_t>(byte & 0x0fU)];
    }
    return id;
}

// Writes all of `text` to the non-blocking `descriptor`. With `wait`, a
// full pipe waits for room or for the wake pipe `wake` (the door's stop);
// without, it writes what the pipe takes now (exit's escalation). False
// when the reader left, the stop came, or (without `wait`) the pipe was
// full.
bool write_all(int wake, int descriptor, std::string_view text, bool wait) noexcept {
    std::size_t done = 0U;
    while (done < text.size()) {
        // stxc-wait: peer the out FIFO is non-blocking; a full one waits in the poll below
        const ssize_t wrote = write(descriptor, text.data() + done, text.size() - done);
        if (wrote > 0) {
            done += static_cast<std::size_t>(wrote);
            continue;
        }
        if (wrote < 0 && errno == EINTR) {
            continue;
        }
        if (wait && wrote < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            stx::Array<pollfd, 2> watched{};
            watched.at<0>().fd = descriptor;
            watched.at<0>().events = POLLOUT;
            watched.at<1>().fd = wake;
            watched.at<1>().events = POLLIN;
            // stxc-wait: peer a reader that stops reading holds this; the door's stop wakes it through the wake pipe
            const int ready = poll(watched.data(), watched.size(), -1);
            if (ready < 0 && errno == EINTR) {
                continue;
            }
            if (ready > 0 && watched.at<1>().revents == 0 && (watched.at<0>().revents & POLLOUT) != 0) {
                continue;
            }
        }
        return false;
    }
    return true;
}

void drain(int descriptor) noexcept {
    char buffer[64] = {};
    // stxc-wait: peer the wake pipe is non-blocking
    while (read(descriptor, buffer, sizeof(buffer)) > 0) {
    }
}

struct WaitingReply final {
    std::string text{};
};

void door_writer_main(const stxlib::StopSignal& signal, void* argument) noexcept;

} // namespace

struct CommandDoor::State final {
    std::string id{};
    std::string folder{};
    std::string in_path{};
    std::string out_path{};
    // `in` as a stream of the loop, and the program's own writer that keeps
    // it from ever reading an end.
    stxlib::io::Loop* loop{};
    stxlib::io::StreamId in{};
    int in_hold{-1};
    LineInbox inbox{door_inbox_lines};
    // The writer thread's wake pipe.
    int writer_wake[2] = {-1, -1};
    // Set under mutex, read by the writer's idle wait under it.
    std::atomic<bool> stopping{false};
    stxlib::Mutex mutex{};
    stxlib::ConditionVariable changed{};
    // Under mutex: `in`'s ended event came.
    bool in_ended{};
    // Under mutex: the replies waiting for a reader, oldest first.
    std::deque<WaitingReply> replies{};
    stxlib::Thread writer{};
    bool writer_joinable{};
};

namespace {

void close_descriptor(int& descriptor) noexcept {
    if (descriptor >= 0) {
        static_cast<void>(close(descriptor));
    }
    descriptor = -1;
}

bool wake_pipe(int (&ends)[2]) noexcept {
#if defined(__linux__) || defined(__FreeBSD__)
    // Close-on-exec from creation: no child started meanwhile inherits it.
    if (pipe2(ends, O_CLOEXEC) != 0) {
        return false;
    }
#else
    if (pipe(ends) != 0) {
        return false;
    }
#endif
    for (const int end : ends) {
        static_cast<void>(set_close_on_exec(end));
        static_cast<void>(set_blocking(end, false));
    }
    return true;
}

stxlib::io::Take in_message(void* context, const stxlib::io::Message& message) noexcept {
    CommandDoor::State& state = *static_cast<CommandDoor::State*>(context);
    if (message.oversized) {
        return stxlib::io::Take::taken;
    }
    try {
        const std::string_view line(reinterpret_cast<const char*>(message.bytes.data()), message.bytes.count());
        return state.inbox.push(*state.loop, message.grant.stream, line) ? stxlib::io::Take::taken
                                                                         : stxlib::io::Take::would_block;
    } catch (...) {
        return stxlib::io::Take::taken;
    }
}

void in_ended(void* context, stxlib::io::StreamId, const stxlib::io::StreamEnd&) noexcept {
    CommandDoor::State& state = *static_cast<CommandDoor::State*>(context);
    state.inbox.end();
    {
        // Notified under the mutex: the destructor that waits for in_ended
        // cannot free the condition variable first (audit R-044).
        const stxlib::ScopedLock lock(state.mutex);
        state.in_ended = true;
        state.changed.notify_all();
    }
}

bool in_done(const void* context) noexcept {
    return (*static_cast<const CommandDoor::State*>(context)).in_ended;
}

bool replies_or_stopping(const void* context) noexcept {
    const CommandDoor::State& state = *static_cast<const CommandDoor::State*>(context);
    return state.stopping.load() || !state.replies.empty();
}

// Delivers the waiting replies whenever a reader opens `out`.
void door_writer_main(const stxlib::StopSignal&, void* argument) noexcept {
    CommandDoor::State& state = *static_cast<CommandDoor::State*>(argument);
    for (;;) {
        {
            stxlib::ScopedLock lock(state.mutex);
            // stxc-wait: worker-idle stopping is set under the mutex by the destructor before it notifies
            state.changed.wait(lock, &replies_or_stopping, &state);
            if (state.stopping.load()) {
                return;
            }
        }
        // Waits for a reader; the destructor opens one of its own to end
        // the wait.
        // stxc-wait: peer a FIFO writer's open waits for a reader; the door's stop opens one
        const int out = open(state.out_path.c_str(), O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
        if (out < 0) {
            if (errno == EINTR) {
                continue;
            }
            return;
        }
        int held = out;
        // The wake pipe is drained before stop is read: a stop after the
        // drain leaves its byte for write_all's poll, and one before it is
        // seen here, so no stop is lost (audit R-249).
        drain(state.writer_wake[0]);
        if (state.stopping.load() || !set_blocking(held, false)) {
            close_descriptor(held);
            return;
        }
        std::deque<WaitingReply> taken{};
        {
            const stxlib::ScopedLock lock(state.mutex);
            taken.swap(state.replies);
        }
        for (const WaitingReply& waiting_reply : taken) {
            if (!write_all(state.writer_wake[0], held, waiting_reply.text, true)) {
                break;
            }
        }
        close_descriptor(held);
    }
}

} // namespace

CommandDoor::CommandDoor(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {}

std::unique_ptr<CommandDoor> CommandDoor::open(stxlib::io::Loop& loop, std::string& error) {
    stxlib::ignore_broken_pipes();
    std::unique_ptr<State> state = std::make_unique<State>();
    (*state).loop = &loop;
    for (int attempt = 0; attempt < 16 && (*state).folder.empty(); ++attempt) {
        const std::string id = fresh_door_id();
        if (id.empty()) {
            error = "the host gave no entropy for the command folder's ID";
            return nullptr;
        }
        const std::string folder = std::string(door_base) + id;
        if (mkdir(folder.c_str(), 0700) == 0) {
            (*state).id = id;
            (*state).folder = folder;
        } else if (errno != EEXIST) {
            error = "the command folder " + folder + " could not be made: " + host_message(errno);
            return nullptr;
        }
    }
    if ((*state).folder.empty()) {
        error = "no free name for the command folder in /tmp";
        return nullptr;
    }
    std::unique_ptr<CommandDoor> door(new CommandDoor(std::move(state)));
    State& made = *(*door).state_;
    // /tmp is shared: the folder must be the one made here.
    if (!private_directory(made.folder)) {
        error = "the command folder " + made.folder + " is not a private directory of this user's";
        made.folder.clear();
        return nullptr;
    }
    made.in_path = made.folder + "/in";
    made.out_path = made.folder + "/out";
    for (const std::string& fifo : {made.in_path, made.out_path}) {
        if (mkfifo(fifo.c_str(), 0600) != 0 || chmod(fifo.c_str(), 0600) != 0) {
            error = "the pipe " + fifo + " could not be made: " + host_message(errno);
            return nullptr;
        }
    }
    const int in_read = ::open(made.in_path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (in_read >= 0) {
        made.in_hold = ::open(made.in_path.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    }
    if (in_read < 0 || made.in_hold < 0) {
        error = "the pipe " + made.in_path + " could not be opened: " + host_message(errno);
        if (in_read >= 0) {
            static_cast<void>(close(in_read));
        }
        return nullptr;
    }
    stxlib::io::StreamOptions options = attach_stream_options();
    options.directions = stxlib::io::Directions::receive_only;
    stxlib::io::StreamEvents events{};
    events.context = &made;
    events.message = &in_message;
    events.ended = &in_ended;
    // The loop takes the descriptor (closing it on failure).
    stxlib::OperationResult<stxlib::io::StreamId> adopted =
        loop.adopt(static_cast<stxlib::i64>(in_read), stxlib::io::HandleKind::pipe, options, events);
    if (adopted.failed()) {
        error = "the pipe " + made.in_path + " could not be served";
        made.in_ended = true;
        return nullptr;
    }
    made.in = *adopted.value();
    if (!wake_pipe(made.writer_wake)) {
        error = "the command folder's wake pipe could not be made: " + host_message(errno);
        return nullptr;
    }
    (*door).write_info("");
    stxlib::OperationResult<stxlib::Thread> started = stxlib::Thread::start(&door_writer_main, &made);
    if (started.failed()) {
        error = "the command folder's writer thread did not start";
        return nullptr;
    }
    made.writer = std::move(*started.value());
    made.writer_joinable = true;
    return door;
}

CommandDoor::~CommandDoor() {
    if (!state_) {
        return;
    }
    State& state = *state_;
    {
        const stxlib::ScopedLock lock(state.mutex);
        state.stopping.store(true);
        state.changed.notify_all();
    }
    // Stop, then join: the reader's wait, the writer's and `in`'s stream.
    interrupt();
    if (state.in.present()) {
        static_cast<void>((*state.loop).close(state.in, stxlib::io::CloseMode::discard));
        (*state.loop).resume(state.in);
        // Ended by that close: the loop delivers `in`'s ended event.
        stxlib::ScopedLock lock(state.mutex);
        // stxc-wait: join the close above ends `in`; the loop delivers its ended event
        state.changed.wait(lock, &in_done, &state);
    }
    // A reader of our own, held until the writer is joined, so the writer's
    // open of `out` returns (now or later) and sees the stop.
    int own_reader = -1;
    if (!state.out_path.empty()) {
        own_reader = ::open(state.out_path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    }
    if (state.writer_wake[1] >= 0) {
        const char wake = 'w';
        // stxc-wait: peer the wake pipe is non-blocking
        static_cast<void>(write(state.writer_wake[1], &wake, 1U));
    }
    if (state.writer_joinable) {
        // stxc-wait: join stop then join: stopping, the own reader and the wake byte end the writer's waits
        static_cast<void>(state.writer.join());
    }
    close_descriptor(own_reader);
    // Exit's escalation: a reader waiting on `out` gets what the pipe takes
    // now of the replies still waiting (the reply to the call that ended
    // the program), the rest is discarded, and it sees the end; nothing
    // here waits on it.
    if (!state.out_path.empty()) {
        int out = ::open(state.out_path.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
        if (out >= 0) {
            const stxlib::ScopedLock lock(state.mutex);
            for (const WaitingReply& waiting : state.replies) {
                if (!write_all(state.writer_wake[0], out, waiting.text, false)) {
                    break;
                }
            }
            state.replies.clear();
            close_descriptor(out);
        }
    }
    close_descriptor(state.in_hold);
    for (int& end : state.writer_wake) {
        close_descriptor(end);
    }
    if (state.folder.empty()) {
        return;
    }
    // Removed relative to the folder, so the destructor allocates nothing
    // (STXC A5).
    int directory = ::open(state.folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (directory >= 0) {
        for (const char* const file : door_files) {
            static_cast<void>(unlinkat(directory, file, 0));
        }
        close_descriptor(directory);
    }
    static_cast<void>(rmdir(state.folder.c_str()));
}

const std::string& CommandDoor::id() const noexcept {
    return (*state_).id;
}

const std::string& CommandDoor::folder() const noexcept {
    return (*state_).folder;
}

std::string CommandDoor::send_line(std::string_view command) const {
    const State& state = *state_;
    std::string line = "echo '" + std::string(command) + "' > " + state.in_path + "; cat " + state.out_path;
    return line;
}

DoorWait CommandDoor::read_command(std::string& line, std::int64_t timeout_milliseconds) {
    return (*state_).inbox.pop(line, timeout_milliseconds);
}

void CommandDoor::interrupt() noexcept {
    (*state_).inbox.interrupt();
}

void CommandDoor::reply(std::string framed) {
    State& state = *state_;
    {
        const stxlib::ScopedLock lock(state.mutex);
        WaitingReply waiting{};
        waiting.text = std::move(framed);
        state.replies.push_back(std::move(waiting));
        while (state.replies.size() > door_reply_limit) {
            state.replies.pop_front();
        }
        state.changed.notify_all();
    }
}

void CommandDoor::write_help(std::string_view text) {
    State& state = *state_;
    const stxlib::ScopedLock lock(state.mutex);
    static_cast<void>(write_file_whole(state.folder + "/help", text));
}

void CommandDoor::write_info(std::string_view text) {
    State& state = *state_;
    // The ID and pid lead, so an ended program's folder is known as its
    // (remove_door_folder) from the moment it is made.
    std::string whole = "id: " + state.id + "\npid: " + std::to_string(static_cast<long long>(getpid())) + "\n";
    whole.append(text.data(), text.size());
    const stxlib::ScopedLock lock(state.mutex);
    static_cast<void>(write_file_whole(state.folder + "/info", whole));
}

std::string door_folder_path(std::string_view id) {
    std::string folder = std::string(door_base) + std::string(id);
    return folder;
}

void remove_door_folder(std::string_view id, std::int64_t process) noexcept {
    try {
        if (!door_id_valid(id) || process <= 0) {
            return;
        }
        const std::string folder = door_folder_path(id);
        if (!private_directory(folder)) {
            return;
        }
        std::string text{};
        if (!read_small_file(folder + "/info", 64U * 1024U, text)) {
            return;
        }
        const std::string wanted = "\npid: " + std::to_string(static_cast<long long>(process)) + "\n";
        if (("\n" + text).find(wanted) == std::string::npos) {
            return;
        }
        for (const std::string_view file : door_files) {
            static_cast<void>(unlink((folder + "/" + std::string(file)).c_str()));
        }
        static_cast<void>(rmdir(folder.c_str()));
    } catch (...) {
        // Out of memory: the folder stays for a later listing.
    }
}

} // namespace gui_forms::automation
