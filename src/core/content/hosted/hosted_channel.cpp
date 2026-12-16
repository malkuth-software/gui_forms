// The hosted channel on the io layer (hosted_channel.hpp).

#include "hosted_channel.hpp"

#include "../channel/content_channel.hpp"
#include "../../failure/fail_fast.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <stxlib/casts.hpp>
#include <stxlib/clocks.hpp>
#include <stxlib/thread_safety.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <span>
#include <utility>

namespace gui_forms::detail {

namespace {

// The process's hosted loop while any hosted program runs.
stxlib::Mutex hosted_loop_mutex{};
std::weak_ptr<stxlib::io::LoopThread> hosted_loop STXLIB_GUARDED_BY(hosted_loop_mutex){};

} // namespace

stxlib::io::LoopLimits hosted_loop_limits(std::uint32_t streams) noexcept {
    stxlib::io::LoopLimits limits{};
    limits.streams = streams;
    limits.listeners = 0U;
    limits.lanes = hosted_channel_lanes;
    limits.lane_bytes = hosted_channel_lane_bytes;
    limits.receive_window_bytes = hosted_channel_window_bytes;
    return limits;
}

stxlib::io::StreamOptions hosted_stream_options() noexcept {
    stxlib::io::StreamOptions options{};
    options.framing = stxlib::io::Framing::bytes;
    options.delivery = stxlib::io::Delivery::in_place;
    options.directions = stxlib::io::Directions::both;
    return options;
}

std::chrono::milliseconds hosted_wait_bound(std::chrono::steady_clock::time_point deadline) noexcept {
    const std::chrono::steady_clock::duration left = deadline - std::chrono::steady_clock::now();
    if (left <= std::chrono::steady_clock::duration::zero()) {
        return std::chrono::milliseconds(0);
    }
    const std::chrono::milliseconds result = std::chrono::ceil<std::chrono::milliseconds>(left);
    return result;
}

std::shared_ptr<stxlib::io::LoopThread> acquire_hosted_loop(std::string& error) {
    const stxlib::ScopedLock lock(hosted_loop_mutex);
    std::shared_ptr<stxlib::io::LoopThread> running = hosted_loop.lock();
    if (running) {
        return running;
    }
    stxlib::OperationResult<stxlib::io::LoopThread> started =
        stxlib::io::LoopThread::start(hosted_loop_limits(hosted_loop_streams), stxlib::io::UiWake{});
    if (started.failed()) {
        error = "the hosted programs' io loop did not start";
        return nullptr;
    }
    std::shared_ptr<stxlib::io::LoopThread> made =
        make_library_shared<stxlib::io::LoopThread>(std::move(started).take_value());
    hosted_loop = made;
    return made;
}

std::shared_ptr<HostedChannel> HostedChannel::adopt(stxlib::io::Loop& loop, std::int64_t handle,
                                                    stxlib::io::HandleKind kind, std::string& error,
                                                    HostedPeerEnd peer_end) {
    std::shared_ptr<HostedChannel> channel = make_library_shared<HostedChannel>();
    (*channel).loop_ = &loop;
    {
        // The loop's reference first: an event may come before adopt returns.
        const stxlib::ScopedLock lock((*channel).mutex_);
        (*channel).self_ = channel;
    }
    stxlib::io::StreamEvents events{};
    events.context = channel.get();
    events.message = &HostedChannel::on_message;
    events.writable = &HostedChannel::on_writable;
    events.ended = &HostedChannel::on_ended;
    events.process_exited = &HostedChannel::on_process_exited;
    stxlib::io::StreamOptions options = hosted_stream_options();
    if (peer_end == HostedPeerEnd::stays_open) {
        options.close_on_peer_end = false;
        events.receive_ended = &HostedChannel::on_receive_ended;
    }
    stxlib::OperationResult<stxlib::io::StreamId> adopted = loop.adopt(handle, kind, options, events);
    if (adopted.failed()) {
        // No stream, so no event will drop the loop's reference.
        const stxlib::ScopedLock lock((*channel).mutex_);
        (*channel).self_.reset();
        error = "the hosted channel could not join the io loop";
        return nullptr;
    }
    // Before any other thread sees the channel; the loop's events do not
    // read it.
    (*channel).stream_ = *adopted.value();
    return channel;
}

stxlib::io::Take HostedChannel::on_message(void* context, const stxlib::io::Message& message) noexcept {
    HostedChannel& channel = *static_cast<HostedChannel*>(context);
    {
        const stxlib::ScopedLock lock(channel.mutex_);
        if (channel.inbox_.size() >= hosted_channel_inbox_bytes) {
            // Pushback: the bytes stay in the window until take() makes room.
            channel.held_ = true;
            return stxlib::io::Take::would_block;
        }
        try {
            const std::span<const std::byte> taken =
                std::as_bytes(std::span<const stxlib::Byte>(message.bytes.data(), message.bytes.count()));
            channel.inbox_.insert(channel.inbox_.end(), taken.begin(), taken.end());
        } catch (const std::exception&) {
            // Out of memory: held until the owner takes what is there.
            channel.held_ = true;
            return stxlib::io::Take::would_block;
        }
    }
    channel.changed_.notify_all();
    return stxlib::io::Take::taken;
}

void HostedChannel::on_writable(void* context, stxlib::io::StreamId) noexcept {
    HostedChannel& channel = *static_cast<HostedChannel*>(context);
    {
        const stxlib::ScopedLock lock(channel.mutex_);
        ++channel.writable_;
    }
    channel.changed_.notify_all();
}

void HostedChannel::on_ended(void* context, stxlib::io::StreamId, const stxlib::io::StreamEnd&) noexcept {
    HostedChannel& channel = *static_cast<HostedChannel*>(context);
    std::shared_ptr<HostedChannel> self{};
    {
        const stxlib::ScopedLock lock(channel.mutex_);
        channel.ended_ = true;
        channel.held_ = false;
        self = std::move(channel.self_);
    }
    channel.changed_.notify_all();
    // `self` may be the last reference: the channel goes here, after the
    // lock is released.
}

void HostedChannel::on_receive_ended(void* context, stxlib::io::StreamId) noexcept {
    HostedChannel& channel = *static_cast<HostedChannel*>(context);
    {
        const stxlib::ScopedLock lock(channel.mutex_);
        channel.receive_ended_ = true;
    }
    channel.changed_.notify_all();
}

void HostedChannel::on_process_exited(void* context, stxlib::io::StreamId) noexcept {
    // The owner looks at its process after the wait (on Windows the host
    // does not promise every job message, so the event is a prompt, not the
    // end; on POSIX it is the exit, and one waitpid reaps it).
    HostedChannel& channel = *static_cast<HostedChannel*>(context);
    {
        const stxlib::ScopedLock lock(channel.mutex_);
        channel.exited_ = true;
        channel.woken_ = true;
    }
    channel.changed_.notify_all();
}

bool HostedChannel::watch_job(std::int64_t job) noexcept {
    const stxlib::OperationStatus watched = (*loop_).watch_job(stream_, job);
    const bool result = watched.succeeded();
    return result;
}

bool HostedChannel::watch_process(std::int64_t process) noexcept {
    const stxlib::OperationStatus watched = (*loop_).watch_process(stream_, process);
    const bool result = watched.succeeded();
    return result;
}

bool HostedChannel::process_gone(const void* context) noexcept {
    return (*static_cast<const HostedChannel*>(context)).exited_;
}

HostedWait HostedChannel::wait_exited(std::chrono::milliseconds timeout) noexcept {
    stxlib::ScopedLock lock(mutex_);
    if (exited_) {
        return HostedWait::ready;
    }
    if (timeout.count() < 0) {
        // stxc-wait: peer the watched process's exit (the loop's process watch) ends it; the caller kills it first
        changed_.wait(lock, &HostedChannel::process_gone, this);
        return HostedWait::ready;
    }
    if (timeout.count() == 0) {
        return HostedWait::timed_out;
    }
    // stxc-wait: peer bounded by the owner (the stop grace, the reap bound); the exit's event ends it early
    const stxlib::WaitResult waited = changed_.wait_for(lock, &HostedChannel::process_gone, this,
                                                        stxlib::Duration::milliseconds(timeout.count()));
    const HostedWait result = waited == stxlib::WaitResult::timed_out ? HostedWait::timed_out : HostedWait::ready;
    return result;
}

HostedRequestWake::HostedRequestWake(const ContentFrameSink& sink, HostedChannel& channel) noexcept
    : content_(ContentSinkAccess::channel(sink)) {
    if (content_) {
        set_content_request_waker(*content_, &HostedRequestWake::wake_channel, &channel);
    }
}

HostedRequestWake::~HostedRequestWake() {
    if (content_) {
        set_content_request_waker(*content_, nullptr, nullptr);
    }
}

bool HostedRequestWake::take_ping() const noexcept {
    const bool asked = content_ && take_content_ping(*content_);
    return asked;
}

void HostedRequestWake::wake_channel(void* context) noexcept {
    (*static_cast<HostedChannel*>(context)).wake();
}

bool HostedChannel::ready(const void* context) noexcept {
    const HostedChannel& channel = *static_cast<const HostedChannel*>(context);
    // Freed lanes end every wait, whatever the owner expected to send when
    // it began: a send refused on another thread (HostedInput's forward on
    // the UI thread) may start a backlog after the owner's last look, and
    // nothing else would tell it (b42: the frame's worker slept with input
    // in the backlog, and its documents waited for that input).
    return !channel.inbox_.empty() || channel.ended_ || channel.receive_ended_ || channel.woken_ ||
           channel.writable_ != channel.seen_writable_;
}

bool HostedChannel::lanes_freed(const void* context) noexcept {
    const HostedChannel& channel = *static_cast<const HostedChannel*>(context);
    return channel.writable_ != channel.send_before_ || channel.ended_ || channel.receive_ended_ || channel.closed_;
}

bool HostedChannel::ended_now(const void* context) noexcept {
    return (*static_cast<const HostedChannel*>(context)).ended_;
}

HostedWait HostedChannel::wait(std::chrono::milliseconds timeout) {
    stxlib::ScopedLock lock(mutex_);
    HostedWait result = HostedWait::ready;
    if (!ready(this)) {
        if (timeout.count() < 0) {
            // stxc-wait: peer the stream's end, wake() (the owner's stop) or arriving bytes end it
            changed_.wait(lock, &HostedChannel::ready, this);
        } else if (timeout.count() == 0 ||
                   // stxc-wait: worker-idle bounded by the owner; wake() and the stream's end end it early
                   changed_.wait_for(lock, &HostedChannel::ready, this,
                                     stxlib::Duration::milliseconds(timeout.count())) ==
                       stxlib::WaitResult::timed_out) {
            result = HostedWait::timed_out;
        }
    }
    woken_ = false;
    seen_writable_ = writable_;
    return result;
}

std::size_t HostedChannel::take(std::vector<std::byte>& out) {
    std::size_t taken = 0U;
    bool resume = false;
    {
        const stxlib::ScopedLock lock(mutex_);
        taken = inbox_.size();
        if (out.empty()) {
            out.swap(inbox_);
        } else {
            out.insert(out.end(), inbox_.begin(), inbox_.end());
        }
        inbox_.clear();
        resume = held_ && !ended_;
        held_ = false;
    }
    if (resume) {
        (*loop_).resume(stream_);
    }
    return taken;
}

bool HostedChannel::finished() const noexcept {
    const stxlib::ScopedLock lock(mutex_);
    const bool result = (ended_ || receive_ended_) && inbox_.empty();
    return result;
}

std::ptrdiff_t HostedChannel::send_some(std::span<const std::byte> bytes) noexcept {
    {
        const stxlib::ScopedLock lock(mutex_);
        // After the peer's end nothing sent is read; a send that met the
        // closed socket would end the stream, and the process watch with it.
        if (closed_ || ended_ || receive_ended_) {
            return -1;
        }
    }
    std::size_t sent = 0U;
    while (sent < bytes.size()) {
        const std::size_t piece = std::min(hosted_channel_send_piece, bytes.size() - sent);
        const stxlib::io::SendResult result = (*loop_).send(
            stream_, stxlib::View<stxlib::Byte>(stxlib::byte_view<const stxlib::Byte>(bytes.data() + sent), piece));
        if (result == stxlib::io::SendResult::would_block) {
            break;
        }
        if (result != stxlib::io::SendResult::accepted) {
            return -1;
        }
        sent += piece;
    }
    return static_cast<std::ptrdiff_t>(sent);
}

bool HostedChannel::send_all(std::span<const std::byte> bytes) noexcept {
    std::size_t sent = 0U;
    while (sent < bytes.size()) {
        std::uint64_t before = 0U;
        {
            const stxlib::ScopedLock lock(mutex_);
            before = writable_;
        }
        const std::ptrdiff_t taken = send_some(bytes.subspan(sent));
        if (taken < 0) {
            return false;
        }
        sent += static_cast<std::size_t>(taken);
        if (sent == bytes.size() || taken > 0) {
            continue;
        }
        stxlib::ScopedLock lock(mutex_);
        send_before_ = before;
        // stxc-wait: peer the parent reads, closes the channel or kills this process (its stop grace)
        changed_.wait(lock, &HostedChannel::lanes_freed, this);
    }
    return true;
}

void HostedChannel::wake() noexcept {
    {
        const stxlib::ScopedLock lock(mutex_);
        woken_ = true;
    }
    changed_.notify_all();
}

void HostedChannel::close(stxlib::io::CloseMode mode) noexcept {
    {
        const stxlib::ScopedLock lock(mutex_);
        if (closed_) {
            return;
        }
        closed_ = true;
    }
    static_cast<void>((*loop_).close(stream_, mode));
    // A held message is let go, so the close completes.
    (*loop_).resume(stream_);
    changed_.notify_all();
}

void HostedChannel::wait_ended() noexcept {
    stxlib::ScopedLock lock(mutex_);
    // stxc-wait: drain after close(flush): the peer takes the last bytes or goes away; the parent's stop grace ends it
    changed_.wait(lock, &HostedChannel::ended_now, this);
}

stxlib::io::StreamProgress HostedChannel::progress() const noexcept {
    stxlib::io::StreamProgress result{};
    static_cast<void>((*loop_).stream_progress(stream_, result));
    return result;
}

HostedQueued hosted_queue_message(HostedInputState& state, std::span<const std::byte> message, bool droppable) {
    const stxlib::ScopedLock lock(state.mutex);
    if (!state.channel) {
        return HostedQueued::dropped;
    }
    if (!state.backlog.empty()) {
        if (state.backlog.size() > hosted_input_backlog_hard_limit) {
            return HostedQueued::stalled;
        }
        if (droppable && state.backlog.size() > hosted_input_backlog_limit) {
            return HostedQueued::dropped;
        }
        if (!state.backlog.append(message)) {
            throw std::bad_alloc();
        }
        return HostedQueued::queued;
    }
    const std::ptrdiff_t sent = (*state.channel).send_some(message);
    if (sent < 0) {
        return HostedQueued::dropped;
    }
    const std::size_t taken = static_cast<std::size_t>(sent);
    if (taken < message.size() && !state.backlog.append(message.subspan(taken))) {
        throw std::bad_alloc();
    }
    return HostedQueued::queued;
}

bool hosted_flush_backlog(HostedInputState& state) {
    const stxlib::ScopedLock lock(state.mutex);
    if (!state.channel || state.backlog.empty()) {
        return true;
    }
    // send_some copies into STXlib's ticketed lanes synchronously.
    // Only the acknowledged prefix retires, including a zero-byte stall.
    return state.backlog.drain(*state.channel);
}

void hosted_connect_input(HostedInputState& state, std::shared_ptr<HostedChannel> channel) {
    const stxlib::ScopedLock lock(state.mutex);
    if (!channel) {
        state.connected.store(false, std::memory_order_release);
    }
    state.channel = std::move(channel);
    if (!state.backlog.clear()) {
        fail_fast("hosted.connect", "backlog still granted under the input lock");
    }
}

bool open_hosted_client_channel(HostedClientChannelState& state, std::int64_t handle, stxlib::io::HandleKind kind) {
    stxlib::OperationResult<stxlib::io::LoopThread> started =
        stxlib::io::LoopThread::start(hosted_loop_limits(1U), stxlib::io::UiWake{});
    if (started.failed()) {
        return false;
    }
    state.loop = std::make_unique<stxlib::io::LoopThread>(std::move(started).take_value());
    std::string error{};
    state.channel = HostedChannel::adopt((*state.loop).loop(), handle, kind, error);
    const bool opened = state.channel != nullptr;
    return opened;
}

} // namespace gui_forms::detail
