#pragma once

// The hosted channel on the io layer (stxlib::io; the I/O migration,
// 2026-11-29, docs/dev/io_layer.md): both ends of the hosted protocol
// (hosted_protocol.hpp) carry their bytes through a stream of an io loop,
// never by a blocking read or write of their own.
// - The parent (hosted_content_*.cpp) adopts its end of the channel into
//   the process's hosted loop (acquire_hosted_loop: one loop per process,
//   started by the first running hosted program and stopped and joined
//   when the last ends). Its worker thread waits on the channel
//   (HostedChannel::wait), and input sends from the UI thread queue behind
//   a backlog that never blocks (HostedInputState).
// - The program (hosted_client_*.cpp) adopts its inherited end into a loop
//   of its own (HostedClientChannelState). pump waits on the channel;
//   send waits for lanes when the parent is slow to read, which the parent
//   ends by reading, closing or killing the program.
// Received bytes are copied from the loop's window into the channel's
// inbox; past hosted_channel_inbox_bytes the stream is held (pushback) and
// goes on when the owner takes what is there. Every wait here ends with the
// stream's end, with wake(), or with its owner's bound; no timer of its own.
// The parent's worker is woken, never ticked: a new request, the stop or
// the revocation by HostedRequestWake, and the program's exit: on Windows
// by its job's message on the loop's completion port (watch_job), on POSIX
// by the loop's process watch (watch_process: a pidfd, kqueue's
// EVFILT_PROC or a SIGCHLD self-pipe), after which the parent reaps it with
// one waitpid (wait_exited), never by a waitpid poll.

#include "gui_forms/content/frame_sink/content_frame_sink.hpp"
#include "../../collections/stream_window.hpp"

#include <stxlib/io.hpp>
#include <stxlib/threads.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace gui_forms::detail {

// A channel's loop resources: each stream reserves its receive window and
// its lanes up front (io.hpp, LoopLimits).
inline constexpr std::uint32_t hosted_channel_lanes = 8U;
inline constexpr std::size_t hosted_channel_lane_bytes = 16U * 1024U;
inline constexpr std::size_t hosted_channel_window_bytes = 64U * 1024U;
// One send of a longer message goes in pieces of at most this (within the
// stream's lanes, so a claim is never refused as oversized).
inline constexpr std::size_t hosted_channel_send_piece = 32U * 1024U;
// The received bytes a channel holds before it pushes back.
inline constexpr std::size_t hosted_channel_inbox_bytes = 1024U * 1024U;
// The hosted programs one process runs at once (the shared loop's streams).
inline constexpr std::uint32_t hosted_loop_streams = 16U;

// The loop limits for `streams` hosted channels, and their stream options
// (bytes framing, in-place delivery, both directions).
[[nodiscard]] stxlib::io::LoopLimits hosted_loop_limits(std::uint32_t streams) noexcept;
[[nodiscard]] stxlib::io::StreamOptions hosted_stream_options() noexcept;

// The process's hosted loop: the running one, or a new one. Empty, with
// `error` set, when it cannot start. The last reference stops and joins it
// (LoopThread's destructor); release it on a thread that is not the loop's
// own, after closing the streams it served.
[[nodiscard]] std::shared_ptr<stxlib::io::LoopThread> acquire_hosted_loop(std::string& error);

// HostedChannel::wait's bounds: none (until an event), or the time left
// until `deadline` rounded up to a millisecond (0 once it passed). A wait
// is bounded only by an owner's option (the start timeout, the stop grace),
// never by a look of its own.
inline constexpr std::chrono::milliseconds hosted_no_bound{-1};
[[nodiscard]] std::chrono::milliseconds hosted_wait_bound(std::chrono::steady_clock::time_point deadline) noexcept;

// What the channel's stream does when the peer ends its sending: close (the
// program's end), or stay open until close() (the POSIX parent's end, whose
// watch of the program's exit ends with the stream: io::Loop::watch_process).
enum class HostedPeerEnd : std::uint8_t {
    closes = 0,
    stays_open = 1,
};

enum class HostedWait : std::uint8_t {
    ready = 0,     // bytes wait, the stream or the peer's sending ended, wake(), a watched exit, or lanes freed
    timed_out = 1, // the owner's bound passed first
};

// One end of a hosted channel as a stream of an io loop. Any thread may
// call it; one consumer takes what arrives.
class HostedChannel final {
public:
    // Use adopt.
    HostedChannel() noexcept = default;
    HostedChannel(const HostedChannel&) = delete;
    HostedChannel& operator=(const HostedChannel&) = delete;

    // Adopts `handle` (a POSIX stream socket's descriptor, or a Windows
    // byte-mode named pipe end opened overlapped) into `loop`, which owns
    // it from here, even when this fails. Null, with `error` set, on
    // failure. The channel lives until its stream's ended event, so the
    // loop never calls into a freed one. With HostedPeerEnd::stays_open the
    // peer's end is noted (finished) and the stream stays open until close().
    [[nodiscard]] static std::shared_ptr<HostedChannel> adopt(stxlib::io::Loop& loop, std::int64_t handle,
                                                              stxlib::io::HandleKind kind, std::string& error,
                                                              HostedPeerEnd peer_end = HostedPeerEnd::closes);

    // Waits up to `timeout` (negative: until one comes) until received
    // bytes wait, the stream ended, wake() was called, a process of the
    // watched job exited, or lanes freed after a refused send, since the
    // last wait. The freed lanes always end it: the loop tells of them only
    // after a send was refused (StreamEvents::writable), so some thread
    // holds bytes to send, and the owner cannot know that before it waits
    // (a refusal on another thread may follow its last look). The owner
    // sends what waits after every wait.
    [[nodiscard]] HostedWait wait(std::chrono::milliseconds timeout);
    // Appends the bytes received to `out`; a held stream goes on. Returns
    // the bytes taken.
    std::size_t take(std::vector<std::byte>& out);
    // The stream ended, or the peer ended its sending, and every byte it
    // received was taken.
    [[nodiscard]] bool finished() const noexcept;

    // Sends what the lanes take now, in whole pieces: the bytes taken
    // (possibly fewer than given, 0 when no lane is free; writable follows),
    // or -1 when the stream is closed or ended, or the peer ended its
    // sending (HostedPeerEnd::stays_open). Never waits.
    [[nodiscard]] std::ptrdiff_t send_some(std::span<const std::byte> bytes) noexcept;
    // Sends all of `bytes`, waiting for lanes while the peer is slow to
    // read; false when the stream closed or ended first.
    [[nodiscard]] bool send_all(std::span<const std::byte> bytes) noexcept;

    // Ends the owner's current or next wait (a stop request). Any thread.
    void wake() noexcept;
    // Windows: a process of `job` (a job object handle the caller keeps)
    // exiting ends the owner's current or next wait, through the loop's
    // completion port (io::Loop::watch_job). Call it while the job's
    // process is still suspended. False when the loop refuses (another
    // host, or the job is associated with a port already).
    [[nodiscard]] bool watch_job(std::int64_t job) noexcept;
    // POSIX: the exit of child `process` (a pid this process has not reaped)
    // ends the owner's current or next wait and wait_exited, through the
    // loop (io::Loop::watch_process). Adopt with HostedPeerEnd::stays_open,
    // so the watch outlives the program's end of the channel. Unsupported
    // (another host, the poll backend without a pidfd) or refused (the
    // process is gone already: reap it at once) answer false.
    [[nodiscard]] bool watch_process(std::int64_t process) noexcept;
    // Waits up to `timeout` (negative: until it comes) for the watched
    // process's exit: ready once it exited, timed_out when the bound passed
    // first. Without a watch, or after the stream ended (the watch ends with
    // it), only the bound ends it. Neither the stop nor bytes end it.
    [[nodiscard]] HostedWait wait_exited(std::chrono::milliseconds timeout) noexcept;
    // Closes the stream: flush writes what was sent while the peer reads,
    // discard drops it. Sends fail from here on.
    void close(stxlib::io::CloseMode mode) noexcept;
    // Waits for the stream's ended event: after close(flush), until the
    // peer took everything or went away.
    void wait_ended() noexcept;
    // The stream's states and counts in the loop (io::Loop::stream_progress),
    // for tests and diagnostics; all closed once the stream is gone.
    [[nodiscard]] stxlib::io::StreamProgress progress() const noexcept;

private:
    static stxlib::io::Take on_message(void* context, const stxlib::io::Message& message) noexcept;
    static void on_writable(void* context, stxlib::io::StreamId stream) noexcept;
    static void on_ended(void* context, stxlib::io::StreamId stream, const stxlib::io::StreamEnd& end) noexcept;
    static void on_receive_ended(void* context, stxlib::io::StreamId stream) noexcept;
    static void on_process_exited(void* context, stxlib::io::StreamId stream) noexcept;
    static bool process_gone(const void* context) noexcept;
    static bool ready(const void* context) noexcept;
    static bool ended_now(const void* context) noexcept;
    static bool lanes_freed(const void* context) noexcept;

    stxlib::io::Loop* loop_{};
    stxlib::io::StreamId stream_{};
    // Guards everything below; the wait predicates read it with the lock
    // held by the condition variable.
    mutable stxlib::Mutex mutex_{};
    stxlib::ConditionVariable changed_{};
    std::vector<std::byte> inbox_{};
    bool held_{};
    bool ended_{};
    // The peer ended its sending (HostedPeerEnd::stays_open only).
    bool receive_ended_{};
    // The watched process exited (process_exited).
    bool exited_{};
    bool closed_{};
    bool woken_{};
    std::uint64_t writable_{};
    std::uint64_t seen_writable_{};
    // send_all's wait (one sender): the writable count it started from.
    std::uint64_t send_before_{};
    // The loop's reference, dropped by the ended event.
    std::shared_ptr<HostedChannel> self_{};
};

// Wakes `channel`'s owner, for as long as this lives, whenever the surface
// behind `sink` gets a new size or scale, a stop or a revocation (the
// content channel's request waker), so the worker reads the request after
// a wake instead of looking at it on a tick. The surface's watchdog asking
// for a ping wakes it the same way (take_ping). Destroy it before the
// channel.
class HostedRequestWake final {
public:
    HostedRequestWake(const ContentFrameSink& sink, HostedChannel& channel) noexcept;
    ~HostedRequestWake();
    HostedRequestWake(const HostedRequestWake&) = delete;
    HostedRequestWake& operator=(const HostedRequestWake&) = delete;

    // Whether the surface asked for a ping since the last call (clears it):
    // the worker then sends the program one.
    [[nodiscard]] bool take_ping() const noexcept;

private:
    static void wake_channel(void* context) noexcept;

    std::shared_ptr<ContentChannel> content_{};
};

// The parent's input channel, shared by the HostedInput copies and the
// running program. While the program is connected, `channel` is its stream
// and `backlog` holds the bytes of whole messages the lanes did not take
// yet, in order; both under `mutex`. Sends never wait.
struct HostedInputState final {
    stxlib::Mutex mutex{};
    std::shared_ptr<HostedChannel> channel{};
    stx::StreamWindow<std::byte> backlog{};
    std::atomic<std::uint64_t> dropped{0U};
    std::atomic<bool> connected{false};
};

// Input waiting behind more than this is dropped rather than queued.
inline constexpr std::size_t hosted_input_backlog_limit = 1024U * 1024U;
// The whole backlog's bound, for the messages that may not be dropped
// (releases, configure, focus, the release of each frame): past it the
// program has stopped reading, which is a protocol failure
// (A-gf-host-02-F8).
inline constexpr std::size_t hosted_input_backlog_hard_limit = 8U * hosted_input_backlog_limit;

// What queueing one parent message did.
enum class HostedQueued : std::uint8_t {
    queued = 0,       // sent or queued behind the backlog
    dropped = 1,      // droppable input over the backlog limit, or no channel
    stalled = 2,      // over the hard limit: the program stopped reading
};

// Sends `message` (whole) behind the backlog, or queues what the lanes did
// not take. `droppable` input is dropped instead over the backlog limit.
[[nodiscard]] HostedQueued hosted_queue_message(HostedInputState& state, std::span<const std::byte> message,
                                                bool droppable);
// Sends as much of the backlog as the lanes take. False when the channel
// is broken. The channel's owner calls it after every wait: a backlog
// started on another thread ends the wait by the lanes freeing.
bool hosted_flush_backlog(HostedInputState& state);
// Connects `channel` as the input (an empty backlog), or disconnects it
// (null): the input then drops everything.
void hosted_connect_input(HostedInputState& state, std::shared_ptr<HostedChannel> channel);

// The program's end (hosted_client.hpp): its own loop and its channel.
struct HostedClientChannelState final {
    HostedClientChannelState() noexcept = default;
    HostedClientChannelState(const HostedClientChannelState&) = delete;
    HostedClientChannelState& operator=(const HostedClientChannelState&) = delete;
    // Declared first, destroyed last: the loop is stopped and joined after
    // the channel's stream closed.
    std::unique_ptr<stxlib::io::LoopThread> loop{};
    std::shared_ptr<HostedChannel> channel{};
};

// Starts the program's loop and adopts its inherited channel `handle`.
// False when either fails: when the loop did not start (`state.loop`
// empty) the handle is still the caller's to close; otherwise the loop
// closed it.
[[nodiscard]] bool open_hosted_client_channel(HostedClientChannelState& state, std::int64_t handle,
                                              stxlib::io::HandleKind kind);

} // namespace gui_forms::detail
