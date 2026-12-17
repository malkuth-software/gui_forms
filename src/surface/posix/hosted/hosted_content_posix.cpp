// Hosted content on macOS and Linux (hosted_content.hpp): the program is
// started with posix_spawn, given a socket pair's end as its channel and a
// shared memory region for its frames, and watched from the content
// worker's thread. The UI thread never waits on any of it: frames are
// copied into the surface's LiveSurface by the worker, and input sends are
// non-blocking.
//
// The frame region: on Linux a sealed memfd (it can neither shrink nor grow
// once sized, so the program cannot turn the parent's reads into SIGBUS);
// on macOS an unlinked POSIX shared memory object, which the system lets be
// sized only once. The parent maps it read-only.
//
// The channel is a stream of the process's hosted io loop
// (hosted_channel.hpp; the I/O migration, 2026-11-29): the worker waits on
// it, never in a poll or recv of its own, and input sends queue behind a
// backlog without waiting. The worker is woken, never ticked: by bytes, the
// channel's end, freed lanes, the stop, or a new request
// (HostedRequestWake); the program's exit closes its channel. The exit
// itself is an event of the loop (HostedChannel::watch_process: a pidfd,
// kqueue's EVFILT_PROC or a SIGCHLD self-pipe), after which the child is
// reaped with one waitpid, never by a waitpid poll. The parent
// never receives SIGPIPE from a closed channel: the loop's sends use
// MSG_NOSIGNAL (Linux), and the socket has SO_NOSIGPIPE (macOS).

#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "../../../core/collections/array.hpp"
#include "gui_forms/content/hosted/hosted_content.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include "../../../core/content/hosted/hosted_channel.hpp"
#include "../../../core/content/hosted/hosted_program_link.hpp"

#include <fcntl.h>
#include <memory>
#include <signal.h>
#include <spawn.h>
#include <stxlib/stop_token.hpp>
#include <stxlib/threads.hpp>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

extern char** environ;

namespace gui_forms {


namespace {

// The longest start timeout and stop grace: a day. Longer ones are taken
// as this, so now() + timeout cannot overflow (A-gf-host-02-F13).
constexpr std::chrono::milliseconds hosted_maximum_timeout = std::chrono::hours(24);
// How long a killed process may take to be reaped before a detached thread
// takes over the wait (a process in uninterruptible sleep).
constexpr std::chrono::milliseconds hosted_reap_bound{200};

// An owned descriptor, closed on destruction.
class Descriptor final {
public:
    Descriptor() noexcept = default;
    explicit Descriptor(int descriptor) noexcept : descriptor_(descriptor) {}
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    ~Descriptor() { reset(); }
    void reset(int descriptor = -1) noexcept {
        if (descriptor_ >= 0) {
            static_cast<void>(close(descriptor_));
        }
        descriptor_ = descriptor;
    }
    [[nodiscard]] int get() const noexcept { return descriptor_; }
    // Gives the descriptor up (to the io loop).
    [[nodiscard]] int release() noexcept {
        const int descriptor = descriptor_;
        descriptor_ = -1;
        return descriptor;
    }

private:
    int descriptor_{-1};
};

// The read-only mapping of the frame region, unmapped on destruction.
class Mapping final {
public:
    Mapping() noexcept = default;
    Mapping(const Mapping&) = delete;
    Mapping& operator=(const Mapping&) = delete;
    ~Mapping() {
        if (address_ != nullptr) {
            static_cast<void>(munmap(address_, size_));
        }
    }
    [[nodiscard]] bool map(int descriptor, std::size_t size) noexcept {
        void* const mapped = mmap(nullptr, size, PROT_READ, MAP_SHARED, descriptor, 0);
        if (mapped == MAP_FAILED) {
            return false;
        }
        address_ = mapped;
        size_ = size;
        return true;
    }
    [[nodiscard]] std::span<const std::byte> bytes() const& noexcept {
        const std::span<const std::byte> view(static_cast<const std::byte*>(address_), size_);
        return view;
    }
    std::span<const std::byte> bytes() const&& = delete;

private:
    void* address_{};
    std::size_t size_{};
};

[[nodiscard]] bool set_close_on_exec(int descriptor) noexcept {
    const int flags = fcntl(descriptor, F_GETFD);
    if (flags < 0) {
        return false;
    }
    const bool result = fcntl(descriptor, F_SETFD, flags | FD_CLOEXEC) == 0;
    return result;
}

// The failed step and errno's number: the number is the same on every
// host and in every locale, where strerror's text is neither (and it
// returns a static buffer; std-rules strerror).
[[noreturn]] void fail_system(const char* step) {
    const int error = errno;
    std::string message = "hosted content: ";
    message += step;
    message += " failed: errno ";
    message += std::to_string(error);
    throw std::runtime_error(message);
}

// The frame region, sized and sealed; the descriptor is close-on-exec.
int create_frame_region(std::uint64_t size) {
#if defined(__linux__)
    const int descriptor = memfd_create("gui_forms_hosted_frames", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (descriptor < 0) {
        fail_system("memfd_create");
    }
    if (ftruncate(descriptor, static_cast<off_t>(size)) != 0) {
        static_cast<void>(close(descriptor));
        fail_system("ftruncate");
    }
    if (fcntl(descriptor, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL) != 0) {
        static_cast<void>(close(descriptor));
        fail_system("sealing the frame region");
    }
    return descriptor;
#else
    static std::atomic<std::uint32_t> region_counter{0U};
    const std::uint32_t serial = region_counter.fetch_add(1U, std::memory_order_relaxed);
    // macOS limits the name to 31 bytes; it is unlinked at once.
    const std::string name = "/gfh." + std::to_string(static_cast<long>(getpid())) + "." + std::to_string(serial);
    const int descriptor = shm_open(name.c_str(), O_RDWR | O_CREAT | O_EXCL, S_IRUSR | S_IWUSR);
    if (descriptor < 0) {
        fail_system("shm_open");
    }
    static_cast<void>(shm_unlink(name.c_str()));
    if (!set_close_on_exec(descriptor) || ftruncate(descriptor, static_cast<off_t>(size)) != 0) {
        static_cast<void>(close(descriptor));
        fail_system("sizing the frame region");
    }
    return descriptor;
#endif
}

// A duplicate at 10 or above, close-on-exec, so the dup2 to the child's
// fixed numbers (3 and 4) never maps a descriptor onto itself.
int high_duplicate(int descriptor) {
    const int duplicate = fcntl(descriptor, F_DUPFD_CLOEXEC, 10);
    if (duplicate < 0) {
        fail_system("duplicating a descriptor");
    }
    return duplicate;
}

const char* signal_name(int signal_number) noexcept {
    switch (signal_number) {
    case SIGSEGV: return "SIGSEGV";
    case SIGABRT: return "SIGABRT";
    case SIGBUS: return "SIGBUS";
    case SIGILL: return "SIGILL";
    case SIGFPE: return "SIGFPE";
    case SIGKILL: return "SIGKILL";
    case SIGTERM: return "SIGTERM";
    default: return "signal";
    }
}

// How a process ended.
struct ProcessEnd final {
    bool reaped{};
    bool exited{};
    int exit_status{};
    int signal_number{};
};

ProcessEnd end_of(int status) noexcept {
    ProcessEnd end{};
    end.reaped = true;
    if (WIFEXITED(status)) {
        end.exited = true;
        end.exit_status = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        end.signal_number = WTERMSIG(status);
    }
    return end;
}

// A detached wait for a killed process that did not end within the reap
// bound, so it never stays a zombie.
class LateReaper final : public LibraryAllocated {
public:
    explicit LateReaper(pid_t process) noexcept : process_(process) {}

    // The abandoned STXlib thread's body: owns its reaper (`context`) and
    // frees it when the child is reaped. STXlib ends the thread's records
    // after it returns.
    static void thread_main(const stxlib::StopSignal& stop, void* const context) noexcept {
        static_cast<void>(stop);
        const std::unique_ptr<LateReaper> owned(static_cast<LateReaper*>(context));
        int status = 0;
        while (waitpid((*owned).process_, &status, 0) < 0 && errno == EINTR) {
        }
    }

private:
    pid_t process_{};
};

// The child process: killed and reaped on destruction if still running, so
// no exception path leaves it behind. Its exit is an event of the channel
// that watches it (watch); a wait is for that event, bounded by its owner,
// then one waitpid.
class ChildProcess final {
public:
    ChildProcess() noexcept = default;
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;
    ~ChildProcess() { static_cast<void>(kill_and_reap()); }

    void adopt(pid_t process) noexcept {
        process_ = process;
        end_ = ProcessEnd{};
    }
    [[nodiscard]] bool running() const noexcept { return process_ > 0; }

    // Makes the child's exit an event of `channel` (adopted with
    // HostedPeerEnd::stays_open), or forgets the channel (null) before it
    // goes. When the loop cannot watch it because it is gone already, it is
    // reaped here; when the host has no watch, waits run to their bound.
    void watch(detail::HostedChannel* channel) noexcept {
        channel_ = nullptr;
        if (channel == nullptr || process_ <= 0) {
            return;
        }
        if ((*channel).watch_process(static_cast<std::int64_t>(process_))) {
            channel_ = channel;
            return;
        }
        // Refused: gone (reaped below), or no watch on this host.
        static_cast<void>(poll());
        if (process_ > 0) {
            channel_ = channel;
        }
    }

    // Reaps without waiting; none while it runs. Once reaped, the end that
    // was read.
    [[nodiscard]] ProcessEnd poll() noexcept {
        if (process_ <= 0) {
            return end_;
        }
        int status = 0;
        const pid_t reaped = waitpid(process_, &status, WNOHANG);
        if (reaped == process_) {
            process_ = 0;
            end_ = end_of(status);
        } else if (reaped < 0 && errno == ECHILD) {
            // Reaped by other code (a wait elsewhere, SIGCHLD ignored): the
            // child has ended, without a status this process can read, and
            // its number may already name another process, which must
            // never be signalled (A-gf-host-02-F7).
            process_ = 0;
            end_ = ProcessEnd{};
            end_.reaped = true;
        }
        return end_;
    }

    // Waits up to `bound` for it to end on its own: for the channel's exit
    // event, then one waitpid. With no channel, or no watch on this host,
    // the bound alone ends the wait.
    [[nodiscard]] ProcessEnd wait_for(std::chrono::milliseconds bound) noexcept {
        const ProcessEnd ended = poll();
        if (ended.reaped || process_ <= 0 || channel_ == nullptr) {
            return ended;
        }
        static_cast<void>((*channel_).wait_exited(bound));
        const ProcessEnd end = poll();
        return end;
    }

    // Kills it and reaps it within the reap bound; past that a detached
    // thread reaps it later.
    ProcessEnd kill_and_reap() noexcept {
        if (process_ <= 0) {
            return end_;
        }
        // A child already ended, or reaped elsewhere, is not signalled: its
        // number may have been reused (A-gf-host-02-F7).
        const ProcessEnd ended = poll();
        if (ended.reaped || process_ <= 0) {
            return ended;
        }
        static_cast<void>(kill(process_, SIGKILL));
        const ProcessEnd end = wait_for(hosted_reap_bound);
        if (end.reaped || process_ <= 0) {
            return end;
        }
        try {
            std::unique_ptr<LateReaper> late_reaper = std::make_unique<LateReaper>(process_);
            stxlib::OperationResult<stxlib::Thread> started =
                stxlib::Thread::start(&LateReaper::thread_main, late_reaper.get());
            if (!started.failed()) {
                // The thread owns the reaper from here, and runs on unowned.
                static_cast<void>(late_reaper.release());
                stxlib::Thread reaper = static_cast<stxlib::OperationResult<stxlib::Thread>&&>(started).take_value();
                static_cast<void>(reaper.abandon());
            }
        } catch (...) {
            static_cast<void>(0);
        }
        process_ = 0;
        return end;
    }

private:
    pid_t process_{};
    // The last end reaped (poll).
    ProcessEnd end_{};
    // The channel whose stream watches the child's exit; null outside run.
    detail::HostedChannel* channel_{};
};

// Wakes the worker's wait on the channel when the surface asks the program
// to stop: a StopCallback's function, whose `context` is the channel.
void wake_on_stop(void* const context) noexcept {
    (*static_cast<detail::HostedChannel*>(context)).wake();
}

// The environment the child starts with: the parent's, with the hosted
// variables set.
class ChildEnvironment final {
public:
    ChildEnvironment(std::uint64_t slot_bytes, HostedRole role) {
        // A content child is told no role: the variable is removed from the
        // parent's environment instead (a frame that is itself hosted must
        // not pass its own role on to its content).
        const std::string role_value(role == HostedRole::program ? hosted_role_program_value : std::string_view{});
        const stx::Array<std::pair<std::string_view, std::string>, 5> ours{{
            {hosted_environment_channel, std::to_string(hosted_channel_descriptor)},
            {hosted_environment_frames, std::to_string(hosted_frames_descriptor)},
            {hosted_environment_slot_bytes, std::to_string(slot_bytes)},
            {hosted_environment_slot_count, std::to_string(hosted_slot_count)},
            {hosted_environment_role, role_value},
        }};
        for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry) {
            const std::string_view variable(*entry);
            bool replaced = false;
            for (const std::pair<std::string_view, std::string>& setting : ours.view()) {
                const bool named = variable.size() > setting.first.size() &&
                                   variable.substr(0U, setting.first.size()) == setting.first &&
                                   variable[setting.first.size()] == '=';
                if (named) {
                    replaced = true;
                }
            }
            if (!replaced) {
                strings_.emplace_back(variable);
            }
        }
        for (const std::pair<std::string_view, std::string>& setting : ours.view()) {
            if (setting.second.empty()) {
                continue;
            }
            std::string assignment(setting.first);
            assignment += '=';
            assignment += setting.second;
            strings_.push_back(std::move(assignment));
        }
        pointers_.reserve(strings_.size() + 1U);
        for (std::string& value : strings_) {
            pointers_.push_back(value.data());
        }
        pointers_.push_back(nullptr);
    }
    [[nodiscard]] char* const* pointers() noexcept { return pointers_.data(); }

private:
    std::vector<std::string> strings_{};
    std::vector<char*> pointers_{};
};

// The program's argument vector: the executable's path, then the options'
// arguments.
class ChildArguments final {
public:
    ChildArguments(const std::filesystem::path& executable, const std::vector<std::string>& arguments) {
        strings_.push_back(executable.string());
        strings_.insert(strings_.end(), arguments.begin(), arguments.end());
        pointers_.reserve(strings_.size() + 1U);
        for (std::string& value : strings_) {
            pointers_.push_back(value.data());
        }
        pointers_.push_back(nullptr);
    }
    [[nodiscard]] char* const* pointers() noexcept { return pointers_.data(); }
    [[nodiscard]] const char* path() const noexcept { return strings_.front().c_str(); }

private:
    std::vector<std::string> strings_{};
    std::vector<char*> pointers_{};
};

// posix_spawn's file actions and attributes, destroyed on scope exit.
class SpawnSetup final {
public:
    SpawnSetup() {
        if (posix_spawn_file_actions_init(&actions_) != 0) {
            throw std::runtime_error("hosted content: spawn setup failed");
        }
        if (posix_spawnattr_init(&attributes_) != 0) {
            posix_spawn_file_actions_destroy(&actions_);
            throw std::runtime_error("hosted content: spawn setup failed");
        }
    }
    SpawnSetup(const SpawnSetup&) = delete;
    SpawnSetup& operator=(const SpawnSetup&) = delete;
    ~SpawnSetup() {
        posix_spawnattr_destroy(&attributes_);
        posix_spawn_file_actions_destroy(&actions_);
    }
    posix_spawn_file_actions_t actions_{};
    posix_spawnattr_t attributes_{};
};

pid_t spawn_child(const HostedContentOptions& options, int channel, int frames) {
    SpawnSetup setup;
    // Kept until posix_spawn has run the file actions.
    const std::string output = options.output_path.string();
    const int channel_high = high_duplicate(channel);
    const Descriptor channel_guard(channel_high);
    const int frames_high = high_duplicate(frames);
    const Descriptor frames_guard(frames_high);
    if (posix_spawn_file_actions_adddup2(&setup.actions_, channel_high, hosted_channel_descriptor) != 0 ||
        posix_spawn_file_actions_adddup2(&setup.actions_, frames_high, hosted_frames_descriptor) != 0) {
        throw std::runtime_error("hosted content: spawn file actions failed");
    }
#if !defined(POSIX_SPAWN_CLOEXEC_DEFAULT) && defined(__GLIBC__) && \
    (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 34))
    // Linux has no close-on-exec default: every descriptor above the
    // channel and the frames is closed in the child, so it inherits none of
    // this process's files, sockets or pipes that lack FD_CLOEXEC
    // (A-gf-host-02-F15). glibc 2.34 provides the action; an older C
    // library still relies on FD_CLOEXEC.
    if (posix_spawn_file_actions_addclosefrom_np(&setup.actions_, hosted_frames_descriptor + 1) != 0) {
        throw std::runtime_error("hosted content: spawn file actions failed");
    }
#endif
    // The child starts with every signal unblocked and SIGPIPE at its
    // default, whatever this thread has.
    sigset_t empty_mask;
    sigemptyset(&empty_mask);
    sigset_t defaults;
    sigemptyset(&defaults);
    sigaddset(&defaults, SIGPIPE);
    int flags = POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF;
#if defined(POSIX_SPAWN_CLOEXEC_DEFAULT)
    // macOS: only the file actions' targets are inherited, so standard
    // input, output and error are named too: inherited where this process
    // has them, /dev/null where it does not. Without them the child started
    // with 0, 1 and 2 closed, lost its diagnostics, and its first files
    // took those numbers (A-gf-host-02-F4).
    flags |= POSIX_SPAWN_CLOEXEC_DEFAULT;
    // The program's output, when it has a log, goes there instead: opened
    // on 1 in the child, 2 a copy of it.
    for (int standard = 0; standard <= 2; ++standard) {
        const bool open_here = fcntl(standard, F_GETFD) != -1;
        int added = 0;
        if (!output.empty() && standard == 1) {
            added = posix_spawn_file_actions_addopen(&setup.actions_, 1, output.c_str(), O_WRONLY | O_CREAT | O_APPEND,
                                                     0644);
        } else if (!output.empty() && standard == 2) {
            added = posix_spawn_file_actions_adddup2(&setup.actions_, 1, 2);
        } else if (open_here) {
            added = posix_spawn_file_actions_addinherit_np(&setup.actions_, standard);
        } else {
            added = posix_spawn_file_actions_addopen(&setup.actions_, standard, "/dev/null", O_RDWR, 0);
        }
        if (added != 0) {
            throw std::runtime_error("hosted content: spawn file actions failed");
        }
    }
#else
    // The program's output to its log: opened on 1 in the child, 2 a copy.
    if (!output.empty()) {
        const int opened =
            posix_spawn_file_actions_addopen(&setup.actions_, 1, output.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (opened != 0 || posix_spawn_file_actions_adddup2(&setup.actions_, 1, 2) != 0) {
            throw std::runtime_error("hosted content: spawn file actions failed");
        }
    }
#endif
    posix_spawnattr_setsigmask(&setup.attributes_, &empty_mask);
    posix_spawnattr_setsigdefault(&setup.attributes_, &defaults);
    posix_spawnattr_setflags(&setup.attributes_, static_cast<short>(flags));
    ChildArguments arguments(options.executable, options.arguments);
    ChildEnvironment environment(options.slot_bytes, options.role);
    pid_t process = 0;
    const int spawned = posix_spawn(&process, arguments.path(), &setup.actions_, &setup.attributes_,
                                    arguments.pointers(), environment.pointers());
    if (spawned != 0) {
        errno = spawned;
        fail_system("posix_spawn");
    }
    return process;
}

// The running program, on the content worker's thread.
class PosixHostedProgram final : public ContentProgram, public LibraryAllocated {
public:
    PosixHostedProgram(HostedContentOptions options, std::shared_ptr<detail::HostedInputState> input,
                       std::shared_ptr<detail::HostedProgramState> program)
        : options_(std::move(options)), input_(std::move(input)), program_(std::move(program)) {}

    void run(ContentContext& context) override;

private:
    // Queues one parent message behind any backlog. Returns true when the
    // backlog is past its hard limit (the program stopped reading); the
    // message is then not queued.
    [[nodiscard]] bool queue_control(HostedMessageKind kind, std::span<const std::byte> payload);
    // queue_control, failing the protocol when the program stopped reading.
    void send_control(HostedMessageKind kind, std::span<const std::byte> payload);
    void send_configure(const ContentRequest& request);
    // Handles one message; throws std::runtime_error for a protocol breach.
    void handle(const HostedMessage& message, ContentFrameSink& sink, std::span<const std::byte> region);
    // Stops the process: a stop message, the grace, then SIGKILL.
    void stop_process(detail::HostedChannel& channel);
    // The channel closed: reaps the process and turns its end into the
    // program's outcome (returns for a clean exit, throws otherwise).
    void end_after_disconnect();
    [[noreturn]] void fail_protocol(const std::string& reason);

    HostedContentOptions options_;
    std::shared_ptr<detail::HostedInputState> input_;
    // A program's link state; null for hosted content.
    std::shared_ptr<detail::HostedProgramState> program_;
    ChildProcess child_{};
    std::vector<std::byte> outgoing_{};
    std::vector<std::byte> payload_{};
    bool started_{};
    // The request generation the program was last configured with: the
    // hello's configure and the run loop's are one configure per
    // generation, never two (send_configure records it).
    std::uint64_t configured_generation_{};
};

bool PosixHostedProgram::queue_control(HostedMessageKind kind, std::span<const std::byte> payload) {
    outgoing_.clear();
    append_hosted_message(outgoing_, kind, payload);
    const bool stalled = detail::hosted_queue_message(*input_, outgoing_, false) == detail::HostedQueued::stalled;
    return stalled;
}

void PosixHostedProgram::send_control(HostedMessageKind kind, std::span<const std::byte> payload) {
    // A program whose reader has stopped while it keeps sending frames
    // would grow the backlog without end (A-gf-host-02-F8).
    if (queue_control(kind, payload)) {
        fail_protocol("its input channel stopped reading");
    }
}

void PosixHostedProgram::send_configure(const ContentRequest& request) {
    HostedConfigureRecord record{};
    record.width = request.size.width;
    record.height = request.size.height;
    record.scale = request.scale;
    configured_generation_ = request.generation;
    record.generation = request.generation;
    encode_hosted_configure(payload_, record);
    send_control(HostedMessageKind::configure, payload_);
}

void PosixHostedProgram::fail_protocol(const std::string& reason) {
    static_cast<void>(child_.kill_and_reap());
    throw std::runtime_error("hosted program broke the protocol: " + reason);
}

void PosixHostedProgram::handle(const HostedMessage& message, ContentFrameSink& sink,
                                std::span<const std::byte> region) {
    if (!started_ && message.kind != HostedMessageKind::hello) {
        fail_protocol(std::string(hosted_message_kind_name(message.kind)) + " before hello");
    }
    switch (message.kind) {
    case HostedMessageKind::hello: {
        std::uint32_t version = 0U;
        if (started_) {
            fail_protocol("a second hello");
        }
        if (!decode_hosted_hello(message.payload, version)) {
            fail_protocol("an unsupported protocol version");
        }
        started_ = true;
        (*input_).connected.store(true, std::memory_order_release);
        // The greeting (a frame's environment) goes before the size, so the
        // program has it before its first window.
        if (!options_.greeting.empty() &&
            detail::hosted_queue_message(*input_, options_.greeting, false) == detail::HostedQueued::stalled) {
            fail_protocol("its input channel stopped reading");
        }
        send_configure(sink.request());
        return;
    }
    case HostedMessageKind::frame: {
        HostedFrameRecord record{};
        if (!decode_hosted_frame(message.payload, record)) {
            fail_protocol("a malformed frame record");
        }
        const HostedFrameView view = view_hosted_frame(record, region, hosted_slot_count, options_.slot_bytes);
        if (view.check == HostedFrameCheck::refused_slot) {
            fail_protocol("a frame in a slot that does not exist");
        }
        // A refused frame is counted by the sink as in-process content's
        // is, and the last good frame stays; an accepted one is copied out
        // here, on the worker's thread.
        static_cast<void>(sink.publish(view.frame));
        encode_hosted_slot(payload_, record.slot);
        send_control(HostedMessageKind::release, payload_);
        return;
    }
    case HostedMessageKind::heartbeat:
    case HostedMessageKind::pong:
        // A pong answers the surface's ping and is a sign of life as a
        // heartbeat is.
        sink.heartbeat();
        return;
    case HostedMessageKind::semantics: {
        ContentSemantics semantics{};
        if (!decode_hosted_semantics(message.payload, semantics)) {
            fail_protocol("semantic text that is not valid");
        }
        static_cast<void>(sink.publish_semantics(std::move(semantics)));
        return;
    }
    case HostedMessageKind::goodbye:
        // The program is about to exit on its own; the end of the channel,
        // which follows, ends the session, so nothing is done here.
        return;
    case HostedMessageKind::configure:
    case HostedMessageKind::release:
    case HostedMessageKind::key:
    case HostedMessageKind::text:
    case HostedMessageKind::pointer:
    case HostedMessageKind::stop:
    case HostedMessageKind::focus:
    case HostedMessageKind::ping:
        // The parent's own kinds: a child never sends them (fails below).
        break;
    default:
        // A program's own kinds (the reader admits them only in a
        // program's session), decided once for every platform.
        if (program_ && detail::hosted_program_kind(message.kind)) {
            const detail::HostedProgramOutcome outcome =
                detail::hosted_program_handle(*program_, message, region, options_.slot_bytes);
            if (const detail::HostedProgramBreach* const failure = std::get_if<detail::HostedProgramBreach>(&outcome)) {
                fail_protocol((*failure).reason);
            }
            if (const detail::HostedProgramRelease* const released =
                    std::get_if<detail::HostedProgramRelease>(&outcome)) {
                encode_hosted_slot(payload_, (*released).slot);
                send_control(HostedMessageKind::release, payload_);
            }
            return;
        }
        // A kind outside the protocol (fails below).
        break;
    }
    // The reader admits only the child's kinds; anything else is a breach.
    fail_protocol("a parent's message kind");
}

void PosixHostedProgram::stop_process(detail::HostedChannel& channel) {
    // Stopping anyway: a stalled reader only shortens the grace's use.
    static_cast<void>(queue_control(HostedMessageKind::stop, {}));
    static_cast<void>(detail::hosted_flush_backlog(*input_));
    // The grace: the program may exit on its own, which closes the channel.
    // Its writes are taken and discarded meanwhile, so a program blocked
    // sending can still see the stop and leave.
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + options_.stop_grace;
    std::vector<std::byte> discard{};
    bool closed = false;
    while (!closed) {
        const std::chrono::steady_clock::duration left = deadline - std::chrono::steady_clock::now();
        const std::chrono::milliseconds bound = std::chrono::duration_cast<std::chrono::milliseconds>(left);
        if (bound.count() <= 0) {
            break;
        }
        if (channel.wait(bound) == detail::HostedWait::timed_out) {
            break;
        }
        static_cast<void>(detail::hosted_flush_backlog(*input_));
        discard.clear();
        static_cast<void>(channel.take(discard));
        closed = channel.finished();
    }
    const ProcessEnd exited = closed ? child_.wait_for(std::chrono::milliseconds(20)) : ProcessEnd{};
    if (!exited.reaped) {
        static_cast<void>(child_.kill_and_reap());
    }
}

void PosixHostedProgram::end_after_disconnect() {
    ProcessEnd end = child_.wait_for(options_.stop_grace + std::chrono::milliseconds(100));
    if (!end.reaped) {
        static_cast<void>(child_.kill_and_reap());
        throw std::runtime_error("hosted program closed its channel and did not exit; it was killed");
    }
    if (end.exited && end.exit_status == 0) {
        return;
    }
    if (end.exited) {
        throw std::runtime_error("hosted program exited with status " + std::to_string(end.exit_status));
    }
    throw std::runtime_error(std::string("hosted program crashed: ") + signal_name(end.signal_number) + " (signal " +
                             std::to_string(end.signal_number) + ")");
}

void PosixHostedProgram::run(ContentContext& context) {
    ContentFrameSink sink = context.sink();
    // The process's hosted loop, declared first so it is released last,
    // after the channel's stream closed.
    std::string loop_error{};
    const std::shared_ptr<stxlib::io::LoopThread> loop = detail::acquire_hosted_loop(loop_error);
    if (!loop) {
        throw std::runtime_error("hosted content: " + loop_error);
    }
    const std::uint64_t region_bytes = options_.slot_bytes * hosted_slot_count;
    const Descriptor frames(create_frame_region(region_bytes));
    Mapping mapping;
    if (!mapping.map(frames.get(), static_cast<std::size_t>(region_bytes))) {
        fail_system("mmap");
    }

    // Close-on-exec from creation where the host can (Linux: SOCK_CLOEXEC),
    // so a process another thread starts meanwhile never inherits either
    // end: a copy of the parent's end in an unrelated child would keep the
    // channel open after this program ends. macOS has no SOCK_CLOEXEC; the
    // flag follows at once, and every spawner of this library and STXlib
    // there uses POSIX_SPAWN_CLOEXEC_DEFAULT, which passes only what it names.
    int pair[2] = {-1, -1};
#if defined(SOCK_CLOEXEC)
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) != 0) {
        fail_system("socketpair");
    }
#else
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair) != 0) {
        fail_system("socketpair");
    }
#endif
    Descriptor parent_end(pair[0]);
    Descriptor child_end(pair[1]);
    if (!set_close_on_exec(parent_end.get()) || !set_close_on_exec(child_end.get())) {
        fail_system("configuring the channel");
    }
#if defined(SO_NOSIGPIPE)
    const int one = 1;
    static_cast<void>(setsockopt(parent_end.get(), SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one)));
#endif

    child_.adopt(spawn_child(options_, child_end.get(), frames.get()));
    child_end.reset();
    // The loop owns the parent's end from here (and closed it on failure).
    std::string channel_error{};
    const std::shared_ptr<detail::HostedChannel> channel = detail::HostedChannel::adopt(
        (*loop).loop(), static_cast<std::int64_t>(parent_end.release()), stxlib::io::HandleKind::socket,
        channel_error, detail::HostedPeerEnd::stays_open);
    if (!channel) {
        static_cast<void>(child_.kill_and_reap());
        throw std::runtime_error("hosted content: " + channel_error);
    }
    // The child's exit becomes the channel's event; the watch is forgotten
    // before the channel goes (a later kill, from the destructor, hands the
    // reap to the late reaper).
    child_.watch(channel.get());
    struct WatchGuard final {
        ChildProcess& child;
        ~WatchGuard() { child.watch(nullptr); }
    };
    const WatchGuard watch_guard{child_};
    detail::hosted_connect_input(*input_, channel);
    // Disconnects the input and closes the stream, on every exit.
    struct InputGuard final {
        detail::HostedInputState& input;
        detail::HostedChannel& channel;
        ~InputGuard() {
            detail::hosted_connect_input(input, nullptr);
            channel.close(stxlib::io::CloseMode::discard);
        }
    };
    const InputGuard input_guard{*input_, *channel};
    const stxlib::StopCallback wake(context.stop_token(), &wake_on_stop, channel.get());
    const detail::HostedRequestWake request_wake(sink, *channel);

    // A program's layers end with it, however it ends.
    struct ProgramGuard final {
        detail::HostedProgramState* program;
        explicit ProgramGuard(detail::HostedProgramState* const ending) noexcept : program(ending) {}
        ProgramGuard(const ProgramGuard&) = delete;
        ProgramGuard& operator=(const ProgramGuard&) = delete;
        ProgramGuard(ProgramGuard&&) = delete;
        ProgramGuard& operator=(ProgramGuard&&) = delete;
        ~ProgramGuard() {
            if (program != nullptr) {
                detail::hosted_program_ended(*program);
            }
        }
    };
    const ProgramGuard program_guard{program_.get()};
    HostedMessageReader reader(true, options_.role);
    HostedMessage message{};
    std::vector<std::byte> chunk{};
    const std::chrono::steady_clock::time_point start_deadline =
        std::chrono::steady_clock::now() + options_.start_timeout;
    for (;;) {
        if (context.stop_requested()) {
            stop_process(*channel);
            return;
        }
        if (started_) {
            const ContentRequest request = sink.request();
            if (request.generation != configured_generation_) {
                send_configure(request);
            }
            // The surface's watchdog heard nothing for half its interval:
            // the program is asked, once per silence (ask_content_ping).
            if (request_wake.take_ping()) {
                send_control(HostedMessageKind::ping, {});
            }
        }
        // Until bytes arrive, the channel ends, lanes free for the backlog,
        // or a wake (the stop, a new request). Only the start timeout bounds
        // it, until the hello.
        const std::chrono::milliseconds bound =
            started_ ? detail::hosted_no_bound : detail::hosted_wait_bound(start_deadline);
        static_cast<void>((*channel).wait(bound));
        static_cast<void>(detail::hosted_flush_backlog(*input_));
        if (program_ && detail::hosted_program_stalled(*program_)) {
            fail_protocol("its input channel stopped reading");
        }
        chunk.clear();
        static_cast<void>((*channel).take(chunk));
        if (!chunk.empty()) {
            reader.feed(chunk);
            for (;;) {
                const HostedReadResult result = reader.next(message);
                if (result == HostedReadResult::need_more) {
                    break;
                }
                if (result != HostedReadResult::message) {
                    fail_protocol(std::string(hosted_read_result_name(result)));
                }
                handle(message, sink, mapping.bytes());
            }
        }
        if ((*channel).finished()) {
            end_after_disconnect();
            return;
        }
        // The start timeout is judged after the take, never before it: a
        // hello that arrived as the wait gave up is read, not refused.
        if (!started_ && std::chrono::steady_clock::now() >= start_deadline) {
            static_cast<void>(child_.kill_and_reap());
            throw std::runtime_error("hosted program sent no hello within " +
                                     std::to_string(options_.start_timeout.count()) + " ms");
        }
    }
}

} // namespace

HostedContentSupport hosted_content_support() noexcept {
    return HostedContentSupport::available;
}

HostedInput::HostedInput(std::shared_ptr<detail::HostedInputState> state) noexcept : state_(std::move(state)) {}

bool HostedInput::forward(HostedMessageKind kind, std::span<const std::byte> payload, bool droppable) {
    if (!state_) {
        return false;
    }
    std::vector<std::byte> message{};
    append_hosted_message(message, kind, payload);
    const bool queued = (*state_).connected.load(std::memory_order_acquire) &&
                        detail::hosted_queue_message(*state_, message, droppable) == detail::HostedQueued::queued;
    if (!queued) {
        (*state_).dropped.fetch_add(1U, std::memory_order_relaxed);
    }
    return queued;
}

bool HostedInput::send_key(const KeyEvent& event) {
    HostedKeyRecord record{};
    record.action = static_cast<std::uint32_t>(event.action);
    record.physical_key = event.physical_key;
    record.modifiers = static_cast<std::uint32_t>(event.modifiers);
    record.repeat = event.repeat;
    std::vector<std::byte> payload{};
    encode_hosted_key(payload, record);
    const bool droppable = event.action != KeyAction::up;
    const bool sent = forward(HostedMessageKind::key, payload, droppable);
    return sent;
}

bool HostedInput::send_text(std::string_view text, bool composing) {
    // Text over the payload limit is dropped and counted, as the header
    // promises, rather than thrown (A-gf-host-02-F17).
    if (text.size() > hosted_maximum_payload_bytes - 4U) {
        if (state_) {
            (*state_).dropped.fetch_add(1U, std::memory_order_relaxed);
        }
        return false;
    }
    std::vector<std::byte> payload{};
    encode_hosted_text(payload, text, composing);
    const bool sent = forward(HostedMessageKind::text, payload, true);
    return sent;
}

bool HostedInput::send_pointer(const PointerEvent& event, Point device_position) {
    HostedPointerRecord record{};
    record.action = static_cast<std::uint32_t>(event.action);
    record.button = static_cast<std::uint32_t>(event.button);
    record.modifiers = static_cast<std::uint32_t>(event.modifiers);
    record.click_count = event.click_count;
    record.x = device_position.x;
    record.y = device_position.y;
    record.wheel_x = event.wheel_delta.x;
    record.wheel_y = event.wheel_delta.y;
    std::vector<std::byte> payload{};
    encode_hosted_pointer(payload, record);
    const bool droppable = event.action != PointerAction::up;
    const bool sent = forward(HostedMessageKind::pointer, payload, droppable);
    return sent;
}

bool HostedInput::send_focus(bool focused) {
    std::vector<std::byte> payload{};
    encode_hosted_focus(payload, focused);
    const bool sent = forward(HostedMessageKind::focus, payload, false);
    return sent;
}

std::uint64_t HostedInput::dropped() const noexcept {
    if (!state_) {
        return 0U;
    }
    const std::uint64_t count = (*state_).dropped.load(std::memory_order_relaxed);
    return count;
}

bool HostedInput::connected() const noexcept {
    if (!state_) {
        return false;
    }
    const bool result = (*state_).connected.load(std::memory_order_acquire);
    return result;
}

HostedContent make_hosted_content(HostedContentOptions options) {
    if (options.executable.empty() || !options.executable.is_absolute()) {
        throw std::invalid_argument("hosted content needs the program's absolute path");
    }
    if (options.slot_bytes == 0U || options.slot_bytes > maximum_hosted_slot_bytes) {
        throw std::invalid_argument("hosted content slot size out of range");
    }
    if (options.start_timeout < std::chrono::milliseconds(0) || options.stop_grace < std::chrono::milliseconds(0)) {
        throw std::invalid_argument("hosted content timeouts may not be negative");
    }
    // A caller's largest duration (meaning no limit) would overflow the
    // deadline arithmetic; both are taken as at most a day
    // (A-gf-host-02-F13).
    options.start_timeout = std::min(options.start_timeout, hosted_maximum_timeout);
    options.stop_grace = std::min(options.stop_grace, hosted_maximum_timeout);
    std::shared_ptr<detail::HostedInputState> state = gui_forms::detail::make_library_shared<detail::HostedInputState>();
    std::shared_ptr<detail::HostedProgramState> program{};
    if (options.role == HostedRole::program) {
        program = detail::make_hosted_program_state(state);
    }
    HostedContent made{};
    made.link = HostedProgramLink(program);
    made.program = std::make_unique<PosixHostedProgram>(std::move(options), state, std::move(program));
    made.input = HostedInput(std::move(state));
    return made;
}

} // namespace gui_forms
