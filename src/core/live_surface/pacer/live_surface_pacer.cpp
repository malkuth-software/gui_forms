#include "gui_forms/live_surface/pacer/live_surface_pacer.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/live_surface/surface/live_surface.hpp"

#include "../state/live_surface_state.hpp"
#include "../../dispatcher/access/dispatcher_access.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <stxlib/clocks.hpp>
#include <stxlib/stop_token.hpp>
#include <stxlib/threads.hpp>
#include <utility>

namespace gui_forms {

namespace {

// The refresh assumed without display timing: 60 Hz.
constexpr FrameInterval fallback_refresh_period =
    std::chrono::duration_cast<FrameInterval>(std::chrono::nanoseconds(16'666'667));

// The vertical blank after `now` in the presenter's phase, or `now` when no
// presenter has reported.
[[nodiscard]] FrameTime next_vblank(FrameTime now, const LiveDisplayTiming& timing, FrameInterval period) noexcept {
    if (timing.source == LiveTimingSource::none || timing.refresh_period <= FrameInterval::zero()) {
        return now;
    }
    if (timing.last_vblank > now) {
        return timing.last_vblank;
    }
    const FrameInterval elapsed = now - timing.last_vblank;
    const std::int64_t periods = elapsed / period + 1;
    const FrameTime next = timing.last_vblank + period * periods;
    return next;
}

// How far past the next vertical blank a frame produced now is shown, under
// the surface's mutex: one refresh under inventory pacing, none under display
// pacing. An inventory producer renders while the frame before it still waits
// for its tick, so the frame it starts now is published after the next
// vertical blank and shown at the one after (design note, work item 4); a
// display-paced producer starts only once its last frame was shown, and
// publishes inside the refresh. Without a presenter's report there is no
// blank to count from, and no lead.
[[nodiscard]] FrameInterval frame_lead(const detail::LiveSurfaceState& state) noexcept {
    const LiveDisplayTiming& timing = state.presentation_record.timing;
    if (state.description.pacing != LivePacing::inventory) {
        return FrameInterval::zero();
    }
    if (timing.source == LiveTimingSource::none || timing.refresh_period <= FrameInterval::zero()) {
        return FrameInterval::zero();
    }
    return timing.refresh_period;
}

// Wakes a pacer's wait when its stop token fires. Runs on the thread that
// requests the stop (or in the callback's constructor, before the waiter
// takes the lock); it takes the surface's lock so the wake cannot fall
// between the waiter's check and its wait.
// A StopCallback's function (stxlib/stop_token.hpp); `context` is the
// surface's detail::LiveSurfaceState.
void notify_pacer_stop(void* const context) noexcept {
    detail::LiveSurfaceState& state = *static_cast<detail::LiveSurfaceState*>(context);
    {
        const stxlib::ScopedLock lock(state.mutex);
        ++state.wake_sequence;
    }
    state.presented.notify_all();
}

// What a pacer's wait waits for, read under the surface's lock: a signal
// since it planned (a report, arm() or the stop), seen as a new
// wake_sequence.
struct PacerWait final {
    const detail::LiveSurfaceState* state{};
    std::uint64_t planned_at{};
};

bool pacer_woken(const void* const context) noexcept {
    const PacerWait& wait = *static_cast<const PacerWait*>(context);
    return (*wait.state).wake_sequence != wait.planned_at;
}

} // namespace

namespace detail {

// connect_ready's state, owned by the pacer: the dispatcher, the producer's
// callback and whether a call is posted and not yet run.
struct LivePacerReady final {
    WindowDispatcher dispatcher;
    std::function<void()> ready;
    std::atomic<bool> posted{};
};

namespace {

// The producer's callback, called behind the relaying gate.
struct PacerReadyCall final {
    const std::function<void()>* ready{};
    void operator()() const {
        (*ready)();
    }
};

// The posted call: runs the producer's callback unless the pacer has gone.
// A std::exception from the callback passes on to the dispatcher that runs
// the post, which keeps it as the work's fault; anything else fails fast.
struct RunPacerReady final {
    std::weak_ptr<LivePacerReady> state;
    void operator()() const {
        const std::shared_ptr<LivePacerReady> live = state.lock();
        if (!live) {
            return;
        }
        (*live).posted.store(false, std::memory_order_release);
        PacerReadyCall call{&(*live).ready};
        // Held by its caller: `live` keeps the pacer's ready state across the
        // call, so the producer's callback cannot destroy what it reads.
        static_cast<void>(
            call_out_relaying(CallOutCaller::held_by_caller(), "live_surface.pacer_ready", call));
    }
};

// The presented wake: posts the call, once until it runs. It only signals,
// as a presented wake must.
struct PostPacerReady final {
    std::weak_ptr<LivePacerReady> state;
    void operator()() const {
        const std::shared_ptr<LivePacerReady> live = state.lock();
        if (!live || (*live).posted.exchange(true, std::memory_order_acq_rel)) {
            return;
        }
        // A window that is gone, or a queue full for a moment, drops the
        // post: `posted` is cleared, so the next presented wake posts again.
        if (!gui_forms::detail::post_droppable((*live).dispatcher, RunPacerReady{state})) {
            (*live).posted.store(false, std::memory_order_release);
        }
    }
};

} // namespace

} // namespace detail

LiveDisplayTiming live_display_timing(const DisplayTiming& timing, FrameTime now) noexcept {
    LiveDisplayTiming result;
    if (!timing.paced() || timing.refresh_period <= FrameInterval::zero()) {
        return result;
    }
    result.refresh_period = timing.refresh_period;
    result.last_vblank = next_on_grid(timing.presentation_phase, timing.refresh_period, now) - timing.refresh_period;
    result.source = timing.source == DisplayTimingSource::display ? LiveTimingSource::display_phased
                                                                   : LiveTimingSource::phased_timer;
    return result;
}

LiveSurfacePacer::LiveSurfacePacer(std::shared_ptr<LiveSurface> surface) noexcept
    : surface_(std::move(surface)) {
    gate_.need();
}

FrameTime LiveSurfacePacer::display_time(FrameTime now) const {
    if (!surface_ || !(*surface_).state_) {
        return now;
    }
    detail::LiveSurfaceState& state = *(*surface_).state_;
    const stxlib::ScopedLock lock(state.mutex);
    const LiveDisplayTiming timing = state.presentation_record.timing;
    const FrameInterval period =
        timing.refresh_period > FrameInterval::zero() ? timing.refresh_period : fallback_refresh_period;
    const FrameTime shown = next_vblank(now, timing, period) + frame_lead(state);
    return shown;
}

LivePacingResult LiveSurfacePacer::plan(FrameTime now) {
    if (!surface_ || !(*surface_).state_) {
        LivePacingResult result;
        result.outcome = LivePacingOutcome::frame;
        result.frame_time = now;
        return result;
    }
    detail::LiveSurfaceState& state = *(*surface_).state_;
    const stxlib::ScopedLock lock(state.mutex);
    LivePacingResult result = plan_locked(now, state.generation, state.presentation_record);
    result.frame_time += frame_lead(state);
    return result;
}

LivePacingResult LiveSurfacePacer::plan_locked(FrameTime now, std::uint64_t published,
                                               const LivePresentationRecord& record) {
    const FrameInterval period =
        record.timing.refresh_period > FrameInterval::zero() ? record.timing.refresh_period : fallback_refresh_period;
    LivePacingResult result;
    result.frame_time = next_vblank(now, record.timing, period);
    result.presented_generation = record.presented_generation;
    // Idle: the producer's need is closed; no grant and no wake.
    if (!gate_.needed()) {
        result.outcome = LivePacingOutcome::pending;
        result.wake_at = FrameTime::max();
        return result;
    }
    // The last grant ends when it was taken: the presenter showed the last
    // frame published, or, when nothing was published since that grant, a
    // tick passed. Unshown past one and a half refreshes, the presenter is
    // stalled, and the producer may replace the unshown frame (deadline).
    const PublicationTicket held = gate_.outstanding();
    result.outcome = LivePacingOutcome::frame;
    if (held) {
        bool shown = record.presents > presents_at_frame_;
        if (published > published_at_frame_) {
            shown = record.presented_generation >= published;
        }
        if (!shown) {
            if (!waiting_) {
                waiting_ = true;
                waiting_since_ = now;
            }
            const FrameTime deadline = waiting_since_ + period + period / 2;
            if (now < deadline) {
                result.outcome = LivePacingOutcome::pending;
                result.wake_at = deadline;
                return result;
            }
            const std::int64_t waited = (now - waiting_since_) / period;
            result.outcome = LivePacingOutcome::deadline;
            result.missed_frames = waited > 1 ? static_cast<std::uint64_t>(waited - 1) : 0U;
        }
    }
    // The producer's cadence: never sooner than its interval since the last
    // frame, as a timer's deadline: the first refresh shown at or after the
    // due time (less a grain for the refresh grid's rounding). Nothing is
    // committed while waiting.
    if (frame_interval_ > FrameInterval::zero() && gate_.grants() != 0U) {
        const FrameTime due = gate_.last_granted_frame() + frame_interval_;
        const FrameInterval grain =
            std::min<FrameInterval>(period / 8, std::chrono::duration_cast<FrameInterval>(std::chrono::milliseconds(1)));
        if (result.frame_time + grain < due) {
            const bool timed =
                record.timing.source != LiveTimingSource::none && record.timing.refresh_period > FrameInterval::zero();
            // Look again half a refresh before the first refresh that may
            // show it; without display timing frames are for the time they
            // are made, so at the due time.
            FrameTime wake = due - grain;
            if (timed) {
                wake = next_vblank(due - grain - FrameInterval{1}, record.timing, period) - period / 2;
            }
            result.outcome = LivePacingOutcome::pending;
            result.wake_at = wake;
            result.missed_frames = 0U;
            return result;
        }
    }
    // One grant per display frame: a report inside the refresh already
    // granted (a presenter that shows at once) leaves this frame taken.
    // Look again just past it, when the next frame is the one after.
    if (gate_.frame_taken(result.frame_time)) {
        result.outcome = LivePacingOutcome::pending;
        result.wake_at = gate_.last_granted_frame() + FrameInterval{1};
        result.missed_frames = 0U;
        return result;
    }
    // Commit: the held grant ends and this frame is granted.
    if (held) {
        static_cast<void>(gate_.release(held));
    }
    const PublicationTicket granted = gate_.grant(result.frame_time);
    if (!granted) {
        // The gate's identities are spent (2^64 grants): rest.
        result.outcome = LivePacingOutcome::pending;
        result.wake_at = FrameTime::max();
        result.missed_frames = 0U;
        return result;
    }
    published_at_frame_ = published;
    presents_at_frame_ = record.presents;
    waiting_ = false;
    return result;
}

LivePacingResult LiveSurfacePacer::wait_for_frame(const stxlib::StopToken& stop) {
    if (!surface_ || !(*surface_).state_) {
        LivePacingResult result;
        result.outcome = stop.stop_requested() ? LivePacingOutcome::stopped : LivePacingOutcome::frame;
        result.frame_time = FrameClock::now();
        return result;
    }
    detail::LiveSurfaceState& state = *(*surface_).state_;
    // Made before the lock is taken: a token already stopped runs the
    // callback here, and the callback takes the lock.
    const stxlib::StopCallback on_stop(stop, &notify_pacer_stop, &state);
    stxlib::ScopedLock lock(state.mutex);
    for (;;) {
        if (stop.stop_requested()) {
            LivePacingResult stopped;
            stopped.outcome = LivePacingOutcome::stopped;
            stopped.frame_time = FrameClock::now();
            stopped.presented_generation = state.presentation_record.presented_generation;
            return stopped;
        }
        LivePacingResult result = plan_locked(FrameClock::now(), state.generation, state.presentation_record);
        if (result.outcome != LivePacingOutcome::pending) {
            result.frame_time += frame_lead(state);
            return result;
        }
        // One wait per frame: woken by a report, arm() or the stop token,
        // or at the deadline. On Windows the deadline's timeout is bound to
        // the system timer grain; frames normally come from the reports.
        const PacerWait wait{.state = &state, .planned_at = state.wake_sequence};
        if (result.wake_at == FrameTime::max()) {
            state.presented.wait(lock, &pacer_woken, &wait);
        } else {
            // The frame clock and STXlib's interval clock are both the
            // monotonic clock; the wait takes the interval to the deadline.
            const FrameInterval left = result.wake_at - FrameClock::now();
            const std::int64_t nanoseconds = std::chrono::duration_cast<std::chrono::nanoseconds>(left).count();
            static_cast<void>(
                state.presented.wait_for(lock, &pacer_woken, &wait, stxlib::Duration::nanoseconds(nanoseconds)));
        }
    }
}

void LiveSurfacePacer::set_frame_interval(const FrameInterval interval) noexcept {
    frame_interval_ = interval > FrameInterval::zero() ? interval : FrameInterval::zero();
}

void LiveSurfacePacer::idle() noexcept {
    gate_.withdraw();
    // An unchanged frame has no future presentation report. End that
    // grant when the producer goes to sleep, or a later arm may be the
    // only wake it receives and find itself waiting on its own last grant.
    // A real pending publication still belongs to its presenter. Release
    // preserves last_granted_frame, so an immediate re-arm cannot double
    // the display rate. Only the producer reads or releases the ticket.
    const PublicationTicket held = gate_.outstanding();
    if (!held || !surface_ || !(*surface_).state_) {
        return;
    }
    detail::LiveSurfaceState& state = *(*surface_).state_;
    const stxlib::ScopedLock lock(state.mutex);
    if (state.generation == published_at_frame_) {
        static_cast<void>(gate_.release(held));
        waiting_ = false;
    }
}

void LiveSurfacePacer::arm() noexcept {
    gate_.need();
    if (!surface_ || !(*surface_).state_) {
        return;
    }
    detail::LiveSurfaceState& state = *(*surface_).state_;
    {
        const stxlib::ScopedLock lock(state.mutex);
        ++state.wake_sequence;
    }
    state.presented.notify_all();
    // A UI-thread producer waits on its presented wake, not on the
    // condition: armed, it is posted too (connect_ready). The wakes only
    // signal; run outside the lock from the list's snapshot, as a report's.
    const std::shared_ptr<detail::LiveSurfaceState> held = (*surface_).state_;
    (*held).presented_wakes.for_each(detail::CallPresentedWake{});
}

void LiveSurfacePacer::connect_ready(WindowDispatcher dispatcher, std::function<void()> ready) {
    ready_wake_ = LiveSurfaceWakeConnection{};
    ready_.reset();
    if (!surface_ || !ready) {
        return;
    }
    // Called from the presenter's thread: the process heap's (LiveSurface::create).
    const detail::ProcessMemoryScope process_scope{};
    ready_ = gui_forms::detail::make_library_shared<detail::LivePacerReady>();
    (*ready_).dispatcher = std::move(dispatcher);
    (*ready_).ready = std::move(ready);
    ready_wake_ = (*surface_).connect_presented_wake(detail::PostPacerReady{ready_});
}

} // namespace gui_forms
