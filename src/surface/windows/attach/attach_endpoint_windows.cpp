// The attach endpoint on Windows (src/runtime/automation/attach_endpoint.hpp):
// a named pipe of STXlib's io layer (the I/O migration, 2026-11-29; it was
// an AF_UNIX socket, whose synchronous handles serialised their I/O, so
// stopping needed cancel-and-shutdown helpers and fail-fast timers).
//
// - The run directory: %LOCALAPPDATA%\gui-forms\run (STXlib's
//   known_directory, user_cache), given a protected DACL that grants only
//   the user's SID ("D:P(A;OICI;GA;;;<SID>)"), whether this process made
//   it or found it: setting the DACL fails on a directory the user does
//   not own, and that refuses the endpoint. The discovery entry <pid>.info,
//   written whole to <pid>.info.new and moved into place, inherits it.
// - The endpoint: the pipe \\.\pipe\gui-forms-<SID>-<pid>, the io loop's
//   listen_local: overlapped instances on the loop's completion port, the
//   first made with FILE_FLAG_FIRST_PIPE_INSTANCE (never someone else's
//   pipe of that name), every one with a protected DACL granting only the
//   user's SID, remote clients rejected. The discovery entry's `socket:`
//   line names the pipe; gui-forms-attach opens it.
// - Each client is checked before it becomes a stream: its process
//   (GetNamedPipeClientProcessId) must have the server's token user
//   (EqualSid over the two token users) and integrity level; another
//   user's connection, this user's at another integrity level (elevated
//   against unelevated), or one whose user cannot be read, is closed unread
//   and the listener's refused event says so (io_layer.md section 4).
// - Nothing here blocks on a client: reads and writes are the loop's, a
//   client that stops reading meets backpressure, and a connection ends
//   when its stream is closed (CancelIoEx on the loop's own records, with
//   the close debt the loop pays). There is no helper thread, no re-cancel
//   loop and no timer.
// - The command folder (CommandDoor, attach_endpoint.hpp): the pipes
//   \\.\pipe\<id>\in and \out, each a listener of the same loop (same DACL,
//   same peer check); `help` and `info` in %TEMP%\<id>, made private as the
//   run directory is. Each writer of `in` is a stream whose lines go to the
//   folder's inbox (LineInbox: backpressure when the reader lags); each
//   reader of `out` waits in line for replies, is sent the waiting ones in
//   one go and is closed flushing, so a `type` of it ends after them.
//   Stopping closes the listeners and every stream (discarding) and waits
//   for their ended events, which the loop delivers for those closes.

#if !defined(WIN32_LEAN_AND_MEAN)
#define WIN32_LEAN_AND_MEAN
#endif
#if !defined(NOMINMAX)
#define NOMINMAX
#endif
#if !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0A00
#endif

#include "../../../runtime/automation/attach_endpoint.hpp"

#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"

#include <windows.h>
#include <aclapi.h>
#include <sddl.h>

#include <stxlib/entropy.hpp>
#include <stxlib/error.hpp>
#include <stxlib/files.hpp>
#include <stxlib/io.hpp>
#include <stxlib/path.hpp>
#include <stxlib/text.hpp>
#include <stxlib/text_view.hpp>
#include <stxlib/threads.hpp>
#include <stxlib/types.hpp>
#include <stxlib/view.hpp>

#include <algorithm>
#include <charconv>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace gui_forms::automation {

namespace io = stxlib::io;

namespace {

constexpr std::string_view info_suffix = ".info";
// The sockets of builds before the move to pipes: a listing removes an
// ended program's with its entry.
constexpr std::string_view socket_suffix = ".sock";
constexpr std::string_view pipe_prefix = "\\\\.\\pipe\\";
constexpr std::string_view endpoint_pipe = "gui-forms-";

std::string host_message(DWORD code) {
    const std::string message = std::system_category().message(static_cast<int>(code));
    return message;
}

std::wstring wide(std::string_view text) {
    if (text.empty() || text.size() > static_cast<std::size_t>(INT_MAX)) {
        return std::wstring{};
    }
    const int count = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (count <= 0) {
        return std::wstring{};
    }
    std::wstring made(static_cast<std::size_t>(count), L'\0');
    static_cast<void>(
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), made.data(), count));
    return made;
}

std::string narrow(std::wstring_view text) {
    if (text.empty() || text.size() > static_cast<std::size_t>(INT_MAX)) {
        return std::string{};
    }
    const int count =
        WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (count <= 0) {
        return std::string{};
    }
    std::string made(static_cast<std::size_t>(count), '\0');
    static_cast<void>(WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), made.data(), count,
                                          nullptr, nullptr));
    return made;
}

// Closes a handle when it leaves scope.
class OwnedHandle final {
public:
    explicit OwnedHandle(HANDLE handle) noexcept : handle_(handle) {}
    ~OwnedHandle() {
        if (valid()) {
            static_cast<void>(CloseHandle(handle_));
        }
    }
    OwnedHandle(const OwnedHandle&) = delete;
    OwnedHandle& operator=(const OwnedHandle&) = delete;
    [[nodiscard]] bool valid() const noexcept { return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE; }
    [[nodiscard]] HANDLE get() const noexcept { return handle_; }

private:
    HANDLE handle_{};
};

// The token user of `process`'s token, as its SID's bytes; empty when it
// cannot be read.
std::vector<unsigned char> token_user(HANDLE process) {
    std::vector<unsigned char> sid{};
    HANDLE token_handle = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token_handle)) {
        return sid;
    }
    const OwnedHandle token(token_handle);
    DWORD size = 0U;
    static_cast<void>(GetTokenInformation(token.get(), TokenUser, nullptr, 0U, &size));
    if (size == 0U) {
        return sid;
    }
    std::vector<unsigned char> buffer(size);
    if (!GetTokenInformation(token.get(), TokenUser, buffer.data(), size, &size)) {
        return sid;
    }
    const TOKEN_USER& user = *reinterpret_cast<const TOKEN_USER*>(buffer.data());
    const DWORD length = GetLengthSid(user.User.Sid);
    sid.resize(length);
    if (!CopySid(length, sid.data(), user.User.Sid)) {
        sid.clear();
    }
    return sid;
}

// The SID's string form ("S-1-5-21-..."); empty when it cannot be made.
std::wstring sid_text(const std::vector<unsigned char>& sid) {
    if (sid.empty()) {
        return std::wstring{};
    }
    LPWSTR text = nullptr;
    if (!ConvertSidToStringSidW(const_cast<unsigned char*>(sid.data()), &text)) {
        return std::wstring{};
    }
    std::wstring made(text);
    static_cast<void>(LocalFree(text));
    return made;
}

bool process_alive(std::int64_t process_id) noexcept {
    if (process_id <= 0) {
        return false;
    }
    const OwnedHandle process(OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(process_id)));
    if (!process.valid()) {
        return GetLastError() == ERROR_ACCESS_DENIED;
    }
    return WaitForSingleObject(process.get(), 0U) == WAIT_TIMEOUT;
}

// The run directory's path (backslashes), or empty.
std::string run_directory_path() {
    const stxlib::OperationResult<stxlib::Path> found = stxlib::known_directory(stxlib::KnownDirectory::user_cache);
    if (found.failed()) {
        return std::string{};
    }
    const stxlib::PathText text = (*found.value()).text();
    if (!text.is_unicode()) {
        return std::string{};
    }
    const stxlib::TextView view = text.unicode();
    std::string directory(view.data(), static_cast<std::size_t>(view.count()));
    std::replace(directory.begin(), directory.end(), '/', '\\');
    while (directory.size() > 3U && directory.back() == '\\') {
        directory.pop_back();
    }
    if (directory.empty()) {
        return directory;
    }
    return directory + "\\gui-forms\\run";
}

// Gives `directory` a protected DACL granting only `sid`, inherited by
// what is made in it. False when it cannot be set (a directory of someone
// else's).
bool make_private(const std::string& directory, const std::vector<unsigned char>& sid) {
    const std::wstring text = L"D:P(A;OICI;GA;;;" + sid_text(sid) + L")";
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(text.c_str(), SDDL_REVISION_1, &descriptor, nullptr)) {
        return false;
    }
    BOOL present = FALSE;
    BOOL defaulted = FALSE;
    PACL acl = nullptr;
    bool set = false;
    if (GetSecurityDescriptorDacl(descriptor, &present, &acl, &defaulted) && present) {
        std::wstring path = wide(directory);
        const DWORD result =
            SetNamedSecurityInfoW(path.data(), SE_FILE_OBJECT,
                                  DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr, nullptr,
                                  acl, nullptr);
        set = result == ERROR_SUCCESS;
    }
    static_cast<void>(LocalFree(descriptor));
    return set;
}

std::int64_t name_process(std::string_view name, std::string_view suffix) noexcept {
    if (name.size() <= suffix.size() || name.substr(name.size() - suffix.size()) != suffix) {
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

bool read_small_file(const std::string& path, std::size_t limit, std::string& text) {
    const OwnedHandle file(CreateFileW(wide(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                       OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file.valid()) {
        return false;
    }
    text.clear();
    char buffer[4096] = {};
    for (;;) {
        DWORD read_count = 0U;
        // stxc-wait: disk a small file in the private run directory
        if (!ReadFile(file.get(), buffer, sizeof(buffer), &read_count, nullptr) || read_count == 0U) {
            break;
        }
        text.append(buffer, read_count);
        if (text.size() > limit) {
            return false;
        }
    }
    return true;
}

bool write_file_whole(const std::string& path, std::string_view text) {
    const std::wstring staged = wide(path + ".new");
    {
        const OwnedHandle file(
            CreateFileW(staged.c_str(), GENERIC_WRITE, 0U, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!file.valid()) {
            return false;
        }
        DWORD wrote = 0U;
        // stxc-wait: disk a small file in the private run directory
        if (!WriteFile(file.get(), text.data(), static_cast<DWORD>(text.size()), &wrote, nullptr) ||
            wrote != text.size()) {
            static_cast<void>(DeleteFileW(staged.c_str()));
            return false;
        }
    }
    if (!MoveFileExW(staged.c_str(), wide(path).c_str(), MOVEFILE_REPLACE_EXISTING)) {
        static_cast<void>(DeleteFileW(staged.c_str()));
        return false;
    }
    return true;
}

struct OlderProcess final {
    bool operator()(const AttachListing& left, const AttachListing& right) const noexcept {
        return left.process < right.process;
    }
};


bool same_stream(io::StreamId left, io::StreamId right) noexcept {
    return left.slot == right.slot && left.generation == right.generation;
}

// The text as a TextView; empty when it is not UTF-8.
stxlib::TextView text_view(const std::string& text GUI_FORMS_LIFETIMEBOUND) noexcept {
    const stxlib::OperationResult<stxlib::TextView> checked = stxlib::validate_utf8(text.data(), text.size());
    if (checked.failed()) {
        return stxlib::TextView{};
    }
    return *checked.value();
}

} // namespace

std::string attach_run_directory(bool create, std::string& error) {
    const std::string directory = run_directory_path();
    if (directory.empty()) {
        error = "no run directory can be named for this user (no local application data folder)";
        return std::string{};
    }
    const std::vector<unsigned char> own = token_user(GetCurrentProcess());
    if (own.empty()) {
        error = "the user's SID could not be read";
        return std::string{};
    }
    const std::string parent = directory.substr(0U, directory.size() - std::string_view("\\run").size());
    if (create) {
        if (!CreateDirectoryW(wide(parent).c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
            error = "the directory " + parent + " could not be made: " + host_message(GetLastError());
            return std::string{};
        }
        if (!CreateDirectoryW(wide(directory).c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
            error = "the run directory " + directory + " could not be made: " + host_message(GetLastError());
            return std::string{};
        }
        if (!make_private(directory, own)) {
            error = "the run directory " + directory + " could not be made private to this user: " +
                    host_message(GetLastError());
            return std::string{};
        }
        return directory;
    }
    const DWORD attributes = GetFileAttributesW(wide(directory).c_str());
    const bool plain_directory = attributes != INVALID_FILE_ATTRIBUTES &&
                                 (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0U &&
                                 (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0U;
    if (!plain_directory) {
        error = "the run directory " + directory + " is missing";
        return std::string{};
    }
    return directory;
}

std::string attach_socket_path(std::int64_t process, std::string& error) {
    const std::wstring sid = sid_text(token_user(GetCurrentProcess()));
    if (sid.empty()) {
        error = "the user's SID could not be read";
        return std::string{};
    }
    return std::string(pipe_prefix) + std::string(endpoint_pipe) + narrow(sid) + "-" +
           std::to_string(static_cast<long long>(process));
}

struct AttachEndpoint::State final {
    io::Loop* loop{};
    io::ListenerId listener{};
    std::string path{};
    std::string info_path{};
    AttachListing entry{};
};

AttachEndpoint::AttachEndpoint(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {}

std::unique_ptr<AttachEndpoint> AttachEndpoint::listen(io::Loop& loop, const AttachProgram& program,
                                                       const io::ListenerOptions& options, std::string& error) {
    const std::string directory = attach_run_directory(true, error);
    if (directory.empty()) {
        return nullptr;
    }
    const std::int64_t process = static_cast<std::int64_t>(GetCurrentProcessId());
    std::unique_ptr<State> state = std::make_unique<State>();
    (*state).loop = &loop;
    (*state).path = attach_socket_path(process, error);
    if ((*state).path.empty()) {
        return nullptr;
    }
    (*state).info_path = directory + "\\" + std::to_string(static_cast<long long>(process)) + std::string(info_suffix);
    // An entry left under this name by an ended process with the same pid.
    static_cast<void>(DeleteFileW(wide((*state).info_path).c_str()));
    stxlib::OperationResult<io::ListenerId> listening = loop.listen_local(text_view((*state).path), options);
    if (listening.failed()) {
        error = "the attach pipe could not listen at " + (*state).path;
        return nullptr;
    }
    (*state).listener = *listening.value();
    std::unique_ptr<AttachEndpoint> endpoint(new AttachEndpoint(std::move(state)));
    State& made = *(*endpoint).state_;
    made.entry.identity = program.identity;
    made.entry.name = program.name.empty() ? program.identity : program.name;
    made.entry.process = process;
    made.entry.executable = program.executable;
    made.entry.access = program.access;
    made.entry.door = program.door;
    made.entry.address = made.path;
    if (!write_file_whole(made.info_path, attach_info_text(made.entry))) {
        error = "the discovery entry " + made.info_path + " could not be written: " + host_message(GetLastError());
        return nullptr;
    }
    return endpoint;
}

AttachEndpoint::~AttachEndpoint() {
    if (!state_) {
        return;
    }
    State& state = *state_;
    if (state.listener.present()) {
        static_cast<void>((*state.loop).close_listener(state.listener));
    }
    static_cast<void>(DeleteFileW(wide(state.info_path).c_str()));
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
    WIN32_FIND_DATAW found{};
    const std::wstring pattern = wide(directory + "\\*");
    HANDLE search = FindFirstFileW(pattern.c_str(), &found);
    if (search == INVALID_HANDLE_VALUE) {
        return listings;
    }
    std::vector<std::string> stale{};
    do {
        const std::string name = narrow(found.cFileName);
        const std::int64_t socket_process = name_process(name, socket_suffix);
        const std::int64_t info_process = name_process(name, info_suffix);
        const std::int64_t process = socket_process != 0 ? socket_process : info_process;
        if (process == 0) {
            continue;
        }
        const std::string path = directory + "\\" + name;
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
    } while (FindNextFileW(search, &found));
    static_cast<void>(FindClose(search));
    for (const std::string& path : stale) {
        static_cast<void>(DeleteFileW(wide(path).c_str()));
    }
    std::sort(listings.begin(), listings.end(), OlderProcess{});
    return listings;
}

// ---- the command folder ---------------------------------------------------------------

namespace {

constexpr std::string_view door_files[] = {"help", "info", "help.new", "info.new"};
// The lines the folder holds before its writers meet backpressure.
constexpr std::size_t door_inbox_lines = 16U;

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

// %TEMP% (the user's own temporary folder), without its last backslash;
// empty when it cannot be read.
std::string temporary_folder() {
    wchar_t buffer[MAX_PATH + 2] = {};
    // The call's capacity from the buffer's own extent, one below it so a
    // full answer still ends inside.
    const DWORD capacity = static_cast<DWORD>(std::size(buffer) - 1U);
    const DWORD length = GetTempPathW(capacity, buffer);
    if (length == 0U || length > capacity) {
        return std::string{};
    }
    std::string folder = narrow(std::wstring_view(buffer, length));
    while (folder.size() > 3U && folder.back() == '\\') {
        folder.pop_back();
    }
    return folder;
}

bool plain_directory(const std::string& path) {
    const DWORD attributes = GetFileAttributesW(wide(path).c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0U &&
           (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0U;
}

struct WaitingReply final {
    std::string text{};
};

} // namespace

struct CommandDoor::State final {
    std::string id{};
    std::string folder{};
    std::string in_name{};
    std::string out_name{};
    io::Loop* loop{};
    io::ListenerId in_listener{};
    io::ListenerId out_listener{};
    LineInbox inbox{door_inbox_lines};
    stxlib::Mutex mutex{};
    stxlib::ConditionVariable changed{};
    // Under mutex.
    std::deque<WaitingReply> replies{};
    // Every open stream of the folder's pipes, and the listeners still open:
    // the destructor closes them and waits for their ended events.
    std::vector<io::StreamId> streams{};
    std::uint32_t listeners{};
    // Readers of `out` waiting for replies, oldest first, and the one being
    // sent them.
    std::deque<io::StreamId> readers{};
    io::StreamId sending{};
    std::string pending{};
    std::size_t sent{};
    bool stopping{};
};

namespace {

using DoorState = CommandDoor::State;

// Gives the oldest waiting reader every waiting reply, then closes it
// flushing; a reader meets backpressure and the rest follows on writable.
// Under the mutex.
void deliver(DoorState& state) {
    io::Loop& loop = *state.loop;
    for (;;) {
        if (!state.sending.present()) {
            if (state.readers.empty() || state.replies.empty() || state.stopping) {
                return;
            }
            state.sending = state.readers.front();
            state.readers.pop_front();
            state.pending.clear();
            for (const WaitingReply& waiting : state.replies) {
                state.pending += waiting.text;
            }
            state.replies.clear();
            state.sent = 0U;
        }
        while (state.sent < state.pending.size()) {
            const std::size_t piece = std::min(attach_send_piece, state.pending.size() - state.sent);
            const io::SendResult result = loop.send(
                state.sending,
                stxlib::View<stxlib::Byte>(reinterpret_cast<const stxlib::Byte*>(state.pending.data() + state.sent),
                                           piece));
            if (result == io::SendResult::would_block) {
                return;
            }
            state.sent = result == io::SendResult::accepted ? state.sent + piece : state.pending.size();
        }
        static_cast<void>(loop.close(state.sending, io::CloseMode::flush));
        state.sending = io::StreamId{};
        state.pending.clear();
        state.sent = 0U;
    }
}

void forget_stream(DoorState& state, io::StreamId stream) {
    for (std::size_t index = 0U; index < state.streams.size(); ++index) {
        if (!same_stream(state.streams[index], stream)) {
            continue;
        }
        state.streams.erase(state.streams.begin() + static_cast<std::ptrdiff_t>(index));
        break;
    }
    for (std::size_t index = 0U; index < state.readers.size(); ++index) {
        if (!same_stream(state.readers[index], stream)) {
            continue;
        }
        state.readers.erase(state.readers.begin() + static_cast<std::ptrdiff_t>(index));
        break;
    }
    if (same_stream(state.sending, stream)) {
        state.sending = io::StreamId{};
        state.pending.clear();
        state.sent = 0U;
    }
}

io::Take in_message(void* context, const io::Message& message) noexcept {
    DoorState& state = *static_cast<DoorState*>(context);
    if (message.oversized) {
        return io::Take::taken;
    }
    try {
        const std::string_view line(reinterpret_cast<const char*>(message.bytes.data()), message.bytes.count());
        return state.inbox.push(*state.loop, message.grant.stream, line) ? io::Take::taken : io::Take::would_block;
    } catch (...) {
        return io::Take::taken;
    }
}

io::Take out_message(void*, const io::Message&) noexcept {
    // A reader of `out` has nothing to say.
    return io::Take::taken;
}

void door_writable(void* context, io::StreamId) noexcept {
    DoorState& state = *static_cast<DoorState*>(context);
    try {
        const stxlib::ScopedLock lock(state.mutex);
        deliver(state);
    } catch (...) {
        // Out of memory: the replies wait for the next writable or reply.
    }
}

void door_stream_ended(void* context, io::StreamId stream, const io::StreamEnd&) noexcept {
    DoorState& state = *static_cast<DoorState*>(context);
    {
        const stxlib::ScopedLock lock(state.mutex);
        forget_stream(state, stream);
        try {
            deliver(state);
        } catch (...) {
            // Out of memory: as above.
        }
        // Notified under the mutex: the destructor that waits for the
        // streams and listeners cannot free the condition variable first
        // (audit R-044).
        state.changed.notify_all();
    }
}

void door_accepted(void* context, io::ListenerId listener, io::StreamId stream, stxlib::i64) noexcept {
    DoorState& state = *static_cast<DoorState*>(context);
    bool close = false;
    {
        const stxlib::ScopedLock lock(state.mutex);
        try {
            state.streams.push_back(stream);
            if (listener.slot == state.out_listener.slot && listener.generation == state.out_listener.generation) {
                state.readers.push_back(stream);
                deliver(state);
            }
        } catch (...) {
            close = true;
        }
        close = close || state.stopping;
    }
    if (close) {
        static_cast<void>((*state.loop).close(stream, io::CloseMode::discard));
    }
}

void door_listener_ended(void* context, io::ListenerId, const io::StreamEnd&) noexcept {
    DoorState& state = *static_cast<DoorState*>(context);
    {
        const stxlib::ScopedLock lock(state.mutex);
        if (state.listeners > 0U) {
            state.listeners -= 1U;
        }
        state.changed.notify_all();
    }
}

io::ListenerOptions door_options(DoorState& state, bool input) noexcept {
    io::ListenerOptions options{};
    options.stream = attach_stream_options();
    // Each writer's close is the end of its lines.
    options.stream.close_on_peer_end = true;
    options.stream_events.context = &state;
    options.stream_events.message = input ? &in_message : &out_message;
    options.stream_events.writable = &door_writable;
    options.stream_events.ended = &door_stream_ended;
    options.events.context = &state;
    options.events.accepted = &door_accepted;
    options.events.ended = &door_listener_ended;
    return options;
}

bool door_quiet(const void* context) noexcept {
    const DoorState& state = *static_cast<const DoorState*>(context);
    return state.streams.empty() && state.listeners == 0U;
}

} // namespace

CommandDoor::CommandDoor(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {}

std::unique_ptr<CommandDoor> CommandDoor::open(io::Loop& loop, std::string& error) {
    const std::string base = temporary_folder();
    if (base.empty()) {
        error = "no temporary folder can be named for this user";
        return nullptr;
    }
    const std::vector<unsigned char> own = token_user(GetCurrentProcess());
    if (own.empty()) {
        error = "the user's SID could not be read";
        return nullptr;
    }
    std::unique_ptr<State> state = std::make_unique<State>();
    (*state).loop = &loop;
    for (int attempt = 0; attempt < 16 && (*state).folder.empty(); ++attempt) {
        const std::string id = fresh_door_id();
        if (id.empty()) {
            error = "the host gave no entropy for the command folder's ID";
            return nullptr;
        }
        const std::string folder = base + "\\" + id;
        if (CreateDirectoryW(wide(folder).c_str(), nullptr)) {
            (*state).id = id;
            (*state).folder = folder;
        } else if (GetLastError() != ERROR_ALREADY_EXISTS) {
            error = "the command folder " + folder + " could not be made: " + host_message(GetLastError());
            return nullptr;
        }
    }
    if ((*state).folder.empty()) {
        error = "no free name for the command folder";
        return nullptr;
    }
    std::unique_ptr<CommandDoor> door(new CommandDoor(std::move(state)));
    State& made = *(*door).state_;
    if (!plain_directory(made.folder) || !make_private(made.folder, own)) {
        error = "the command folder " + made.folder + " could not be made private to this user";
        static_cast<void>(RemoveDirectoryW(wide(made.folder).c_str()));
        made.folder.clear();
        return nullptr;
    }
    made.in_name = std::string(pipe_prefix) + made.id + "\\in";
    made.out_name = std::string(pipe_prefix) + made.id + "\\out";
    stxlib::OperationResult<io::ListenerId> in = loop.listen_local(text_view(made.in_name), door_options(made, true));
    if (in.failed()) {
        error = "the command folder's pipe " + made.in_name + " could not be made";
        return nullptr;
    }
    {
        const stxlib::ScopedLock lock(made.mutex);
        made.in_listener = *in.value();
        made.listeners += 1U;
    }
    stxlib::OperationResult<io::ListenerId> out =
        loop.listen_local(text_view(made.out_name), door_options(made, false));
    if (out.failed()) {
        error = "the command folder's pipe " + made.out_name + " could not be made";
        return nullptr;
    }
    {
        const stxlib::ScopedLock lock(made.mutex);
        made.out_listener = *out.value();
        made.listeners += 1U;
    }
    (*door).write_info("");
    return door;
}

CommandDoor::~CommandDoor() {
    if (!state_) {
        return;
    }
    State& state = *state_;
    state.inbox.interrupt();
    std::vector<io::StreamId> streams{};
    {
        const stxlib::ScopedLock lock(state.mutex);
        state.stopping = true;
        streams = state.streams;
    }
    // Stop: the listeners and every stream close (discarding, so no reader
    // that stopped reading holds this), then wait for their ended events.
    io::Loop& loop = *state.loop;
    if (state.in_listener.present()) {
        static_cast<void>(loop.close_listener(state.in_listener));
    }
    if (state.out_listener.present()) {
        static_cast<void>(loop.close_listener(state.out_listener));
    }
    for (const io::StreamId stream : streams) {
        static_cast<void>(loop.close(stream, io::CloseMode::discard));
        loop.resume(stream);
    }
    {
        stxlib::ScopedLock lock(state.mutex);
        state.changed.wait(lock, &door_quiet, &state);
    }
    if (state.folder.empty()) {
        return;
    }
    for (const std::string_view file : door_files) {
        static_cast<void>(DeleteFileW(wide(state.folder + "\\" + std::string(file)).c_str()));
    }
    static_cast<void>(RemoveDirectoryW(wide(state.folder).c_str()));
}

const std::string& CommandDoor::id() const noexcept {
    return (*state_).id;
}

const std::string& CommandDoor::folder() const noexcept {
    return (*state_).folder;
}

std::string CommandDoor::send_line(std::string_view command) const {
    const State& state = *state_;
    std::string line = "echo " + std::string(command) + " > " + state.in_name + " & type " + state.out_name;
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
    const stxlib::ScopedLock lock(state.mutex);
    WaitingReply waiting{};
    waiting.text = std::move(framed);
    state.replies.push_back(std::move(waiting));
    while (state.replies.size() > door_reply_limit) {
        state.replies.pop_front();
    }
    deliver(state);
}

void CommandDoor::write_help(std::string_view text) {
    State& state = *state_;
    const stxlib::ScopedLock lock(state.mutex);
    static_cast<void>(write_file_whole(state.folder + "\\help", text));
}

void CommandDoor::write_info(std::string_view text) {
    State& state = *state_;
    std::string whole =
        "id: " + state.id + "\npid: " + std::to_string(static_cast<unsigned long>(GetCurrentProcessId())) + "\n";
    whole.append(text.data(), text.size());
    const stxlib::ScopedLock lock(state.mutex);
    static_cast<void>(write_file_whole(state.folder + "\\info", whole));
}

std::string door_folder_path(std::string_view id) {
    const std::string base = temporary_folder();
    if (base.empty()) {
        return std::string{};
    }
    return base + "\\" + std::string(id);
}

void remove_door_folder(std::string_view id, std::int64_t process) noexcept {
    try {
        if (!door_id_valid(id) || process <= 0) {
            return;
        }
        const std::string folder = door_folder_path(id);
        if (folder.empty() || !plain_directory(folder)) {
            return;
        }
        std::string text{};
        if (!read_small_file(folder + "\\info", 64U * 1024U, text)) {
            return;
        }
        const std::string wanted = "\npid: " + std::to_string(static_cast<long long>(process)) + "\n";
        if (("\n" + text).find(wanted) == std::string::npos) {
            return;
        }
        for (const std::string_view file : door_files) {
            static_cast<void>(DeleteFileW(wide(folder + "\\" + std::string(file)).c_str()));
        }
        static_cast<void>(RemoveDirectoryW(wide(folder).c_str()));
    } catch (...) {
        // Out of memory: the folder stays for a later listing.
    }
}

} // namespace gui_forms::automation
