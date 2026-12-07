#include "gui_forms/animation/live_surface_ticker/live_surface_ticker.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/event/subscription_token/subscription_token.hpp"
#include "gui_forms/live_surface/surface/live_surface.hpp"
#include "gui_forms/live_surface/types/live_surface_types.hpp"
#include "gui_forms/window/window.hpp"
#include "../../surface_root/access/surface_lifetime_access.hpp"
#include "../../surface_root/access/surface_schedule_access.hpp"

#include <algorithm>
#include <vector>
#include <stdexcept>
#include <utility>

namespace gui_forms {

// The ticker's state, shared with nothing: the window's callback observes
// it, and a tick holds it while the event's handlers run, so a handler that
// destroys the ticker does not free the event it is raised from.
struct LiveSurfaceTicker::State final {
    std::weak_ptr<Control> owner;
    FrameInterval interval{};
    std::shared_ptr<LiveSurface> surface;
    Event<const LiveTick&> tick_event;
    FrameRequestToken request;
    // Where a waiting ticker resumes: its start_at deadline, or the epoch.
    FrameTime not_before{};
    FrameTime last_tick{};
    bool has_last_tick{};
    bool started{};
    bool waiting_for_paint{};
    // Refreshes held back in a row for an untaken frame.
    std::uint32_t holds{};
    LiveTickerCounts counts{};
    // The window the ticker last scheduled in, observed through its
    // lifetime token, and that window's count of frame-request
    // cancellations then; empty while the owner had no window.
    std::weak_ptr<detail::WindowLifetime> window;
    std::uint64_t window_cancellations{};
    // While resting for a hidden owner: the visible_changed of the owner
    // and of each ancestor. Any of them shown again resumes the ticker
    // without waiting for a paint, which a directly presented surface's
    // control may never get (the window copies its frames without one).
    std::vector<SubscriptionToken> shown;
};

namespace {

void require_tick_interval(FrameInterval interval) {
    if (interval < minimum_ui_timer_interval) {
        throw std::invalid_argument("a live-surface ticker interval must be at least 1 ms");
    }
}

} // namespace

LiveSurfaceTicker::LiveSurfaceTicker(Control& owner, FrameInterval interval) {
    require_tick_interval(interval);
    state_ = gui_forms::detail::make_library_shared<State>();
    State& state = *state_;
    state.owner = owner.shared_from_this();
    state.interval = interval;
}

LiveSurfaceTicker::~LiveSurfaceTicker() {
    if (state_) {
        (*state_).request.disconnect();
        unwatch_visibility(*state_);
    }
}

Event<const LiveTick&>& LiveSurfaceTicker::tick() noexcept { return (*state_).tick_event; }

void LiveSurfaceTicker::set_surface(std::shared_ptr<LiveSurface> surface) noexcept {
    State& state = *state_;
    if (state.surface == surface) return;
    state.surface = std::move(surface);
    state.holds = 0U;
}

FrameInterval LiveSurfaceTicker::interval() const noexcept { return (*state_).interval; }

void LiveSurfaceTicker::set_interval(FrameInterval interval) {
    require_tick_interval(interval);
    State& state = *state_;
    if (state.interval == interval) return;
    state.interval = interval;
    // A ticking ticker restarts its cadence one interval from now, on the
    // display's grid, as Timer::set_interval does (so an interval set as a
    // timeout wakes once, when it ends); a waiting one takes the interval
    // when its owner's paint starts it.
    if (state.started && state.request.connected()) {
        schedule(state_, std::max(state.not_before, FrameClock::now() + interval));
    }
}

void LiveSurfaceTicker::start() {
    State& state = *state_;
    // Started but resting for a hidden owner: an explicit start (the
    // producer's content changed, its owner was shown) resumes it now if
    // the owner is visible, instead of waiting for a paint that a retained
    // window may never make.
    if (state.started && state.waiting_for_paint) {
        resume(state_);
        return;
    }
    if (enabled()) return;
    state.started = true;
    state.has_last_tick = false;
    schedule(state_, FrameTime{});
}

void LiveSurfaceTicker::start_at(FrameTime first_deadline) {
    State& state = *state_;
    state.started = true;
    state.has_last_tick = false;
    schedule(state_, first_deadline);
}

void LiveSurfaceTicker::stop() noexcept {
    State& state = *state_;
    state.request.disconnect();
    state.started = false;
    state.waiting_for_paint = false;
    state.holds = 0U;
    unwatch_visibility(state);
}

void LiveSurfaceTicker::note_painted() { resume(state_); }

void LiveSurfaceTicker::resume(const std::shared_ptr<State>& shared) {
    State& state = *shared;
    if (!state.started || !state.waiting_for_paint) return;
    if (cancelled_by_window(state)) {
        state.request.disconnect();
        state.started = false;
        state.waiting_for_paint = false;
        state.holds = 0U;
        return;
    }
    // Still hidden, schedule waits again; shown, it ticks at the next
    // grid point.
    schedule(shared, state.not_before);
}

void LiveSurfaceTicker::watch_visibility(const std::shared_ptr<State>& shared, Control& owner) {
    State& state = *shared;
    unwatch_visibility(state);
    // The owner and its ancestors as they stand: a control hidden by any of
    // them is shown again by that one's visible becoming true.
    state.shown.push_back(owner.visible_changed().subscribe(Event<bool>::Callback(Shown{shared})));
    for (Control::Ptr ancestor = owner.parent(); ancestor; ancestor = (*ancestor).parent()) {
        state.shown.push_back((*ancestor).visible_changed().subscribe(Event<bool>::Callback(Shown{shared})));
    }
}

void LiveSurfaceTicker::unwatch_visibility(State& state) noexcept {
    for (SubscriptionToken& token : state.shown) token.disconnect();
    state.shown.clear();
}

void LiveSurfaceTicker::Shown::operator()(bool visible) const {
    if (!visible) return;
    const std::shared_ptr<State> live = state.lock();
    if (live) resume(live);
}

bool LiveSurfaceTicker::enabled() const noexcept {
    const State& state = *state_;
    const bool live = state.waiting_for_paint ? !cancelled_by_window(state) : state.request.connected();
    const bool result = state.started && live;
    return result;
}

bool LiveSurfaceTicker::ticking() const noexcept {
    const bool result = (*state_).request.connected();
    return result;
}

LiveTickerCounts LiveSurfaceTicker::counts() const noexcept { return (*state_).counts; }

bool LiveSurfaceTicker::cancelled_by_window(const State& state) noexcept {
    const std::shared_ptr<Control> owner = state.owner.lock();
    if (!owner) return false;
    const Window* const window = (*owner).attached_window();
    const std::shared_ptr<detail::WindowLifetime> recorded = state.window.lock();
    // Waiting outside any window, or since in another one: no cancellation
    // of the owner's present window can have passed the ticker by.
    if (window == nullptr || !recorded || !detail::SurfaceLifetimeAccess::is_lifetime_of(*window, recorded)) {
        return false;
    }
    const bool cancelled =
        detail::SurfaceScheduleAccess::frame_request_cancellations(*window) != state.window_cancellations;
    return cancelled;
}

void LiveSurfaceTicker::schedule(const std::shared_ptr<State>& shared, FrameTime not_before) {
    State& state = *shared;
    state.request.disconnect();
    state.waiting_for_paint = false;
    state.holds = 0U;
    state.not_before = not_before;
    unwatch_visibility(state);
    const std::shared_ptr<Control> owner = state.owner.lock();
    if (!owner || !(*owner).is_alive()) {
        state.started = false;
        return;
    }
    Window* const window = (*owner).attached_window();
    if (window == nullptr) {
        state.window.reset();
    } else {
        state.window = detail::SurfaceLifetimeAccess::observe(*window);
        state.window_cancellations = detail::SurfaceScheduleAccess::frame_request_cancellations(*window);
    }
    // An owner that is not shown waits for its next paint instead of
    // holding a wake.
    if (window == nullptr || !(*owner).effectively_visible()) {
        state.waiting_for_paint = true;
        state.has_last_tick = false;
        if (window != nullptr) watch_visibility(shared, *owner);
        return;
    }
    const FrameInterval asked = std::max(state.interval, shortest_live_tick_interval);
    state.request = detail::SurfaceScheduleAccess::schedule_live_surface_ticks(*window, *owner, asked, not_before,
                                                                             Callback{shared});
}

void LiveSurfaceTicker::Callback::operator()(FrameTime now) const {
    const std::shared_ptr<State> live = state.lock();
    if (live) on_tick(live, now);
}

void LiveSurfaceTicker::on_tick(const std::shared_ptr<State>& shared, FrameTime now) {
    State& state = *shared;
    const std::shared_ptr<Control> owner = state.owner.lock();
    if (!owner || !(*owner).is_alive()) {
        state.request.disconnect();
        state.started = false;
        state.waiting_for_paint = false;
        return;
    }
    if (!(*owner).effectively_visible()) {
        // Hidden: no wake until the owner is painted again.
        state.request.disconnect();
        state.waiting_for_paint = true;
        state.has_last_tick = false;
        state.not_before = FrameTime{};
        ++state.counts.rests;
        watch_visibility(shared, *owner);
        return;
    }
    // Drawn only when it will be shown: a frame published now, while the
    // last one still waits for the window, would retire it unseen at the
    // window's next present. A surface no window has presented yet holds
    // nothing back (nothing would ever take its frame).
    if (state.surface) {
        const LiveSurfaceSnapshot snapshot = (*state.surface).snapshot();
        const LivePresentationRecord record = (*state.surface).presentation_record();
        const bool untaken = record.presents > 0U && snapshot.granted_frames > 0U;
        if (untaken && state.holds < live_ticker_hold_limit) {
            ++state.holds;
            ++state.counts.held;
            return;
        }
        if (untaken) ++state.counts.forced;
    }
    // One tick per display frame, whatever the interval became after a
    // timing change.
    if (state.has_last_tick && now - state.last_tick < shortest_live_tick_interval) {
        ++state.counts.held;
        return;
    }
    state.holds = 0U;
    LiveTick tick{};
    tick.display_time = now;
    tick.elapsed = state.has_last_tick ? now - state.last_tick : FrameInterval::zero();
    state.last_tick = now;
    state.has_last_tick = true;
    ++state.counts.ticks;
    // The producer's handlers are application code; `shared` holds the
    // state, and with it the event, across them, and nothing of the ticker
    // is read after.
    detail::call_out_held(state.tick_event, tick);
}

} // namespace gui_forms
