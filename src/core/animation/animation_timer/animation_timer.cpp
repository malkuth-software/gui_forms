#include "gui_forms/animation/animation_timer/animation_timer.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "gui_forms/control/control/control.hpp"
#include "gui_forms/window/window.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../surface_root/access/surface_schedule_access.hpp"
#include "../../surface_root/access/surface_lifetime_access.hpp"
#include "gui_forms/detail/fail_fast_gate.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace gui_forms {

namespace {

// The longest interval animation_interval_for_travel returns, one hour, so
// that a very slow speed cannot overflow the conversion to FrameInterval.
constexpr double longest_travel_interval_seconds = 3600.0;

} // namespace

FrameInterval animation_interval_for_travel(double device_pixels_per_second,
                                            FrameInterval display_interval) noexcept {
    if (!std::isfinite(device_pixels_per_second) || device_pixels_per_second <= 0.0) {
        return display_interval;
    }
    const double seconds = std::min(1.0 / device_pixels_per_second,
                                    longest_travel_interval_seconds);
    const FrameInterval travel = std::chrono::duration_cast<FrameInterval>(
        std::chrono::duration<double>(seconds));
    const FrameInterval interval = std::max(travel, display_interval);
    return interval;
}

// The timer's state, shared with nothing: the window's callback observes it.
struct AnimationTimer::State final {
    std::weak_ptr<Control> owner;
    FrameInterval interval{};
    // Held through a shared pointer so that a tick that restarts the timer
    // (replacing the target) does not destroy the target it is running in.
    std::shared_ptr<const Tick> tick;
    FrameRequestToken request;
    // Counts start and stop calls: a tick applies its result only if its
    // target did neither.
    std::uint64_t generation{};
    bool started{};
    bool painted_since_tick{};
    bool waiting_for_paint{};
    // The window the timer last scheduled in, observed through its lifetime
    // token (a destroyed window's token expires), and that window's count of
    // frame-request cancellations then; empty while the owner had no window.
    std::weak_ptr<detail::WindowLifetime> window;
    std::uint64_t window_cancellations{};
};

AnimationTimer::AnimationTimer() noexcept = default;

AnimationTimer::~AnimationTimer() = default;

void AnimationTimer::start(Control& owner, FrameInterval interval, Tick tick) {
    if (interval < minimum_ui_timer_interval) {
        throw std::invalid_argument("an animation timer interval must be at least 1 ms");
    }
    if (!tick) {
        throw std::invalid_argument("an animation timer needs a tick target");
    }
    begin(owner, interval, std::move(tick));
}

void AnimationTimer::start_every_frame(Control& owner, Tick tick) {
    if (!tick) {
        throw std::invalid_argument("an animation timer needs a tick target");
    }
    begin(owner, FrameInterval::zero(), std::move(tick));
}

void AnimationTimer::begin(Control& owner, FrameInterval interval, Tick tick) {
    if (!state_) {
        state_ = gui_forms::detail::make_library_shared<State>();
    }
    State& state = *state_;
    state.owner = owner.shared_from_this();
    state.interval = interval;
    ++state.generation;
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    // A high-integrity build has no motion (cmake/HighIntegrity.cmake): the
    // timer validates its arguments and never ticks, so no clock is read and
    // no frame is requested; the control keeps the presentation it has at
    // rest. (Timer, the program's own, still ticks.)
    static_cast<void>(tick);
    state.started = false;
#else
    state.tick = gui_forms::detail::make_library_shared<const Tick>(std::move(tick));
    state.started = true;
    schedule(state_);
#endif
}

void AnimationTimer::stop() noexcept {
    if (!state_) {
        return;
    }
    State& state = *state_;
    state.request.disconnect();
    ++state.generation;
    state.started = false;
    state.waiting_for_paint = false;
}

void AnimationTimer::note_painted() {
    if (!state_) {
        return;
    }
    State& state = *state_;
    state.painted_since_tick = true;
    if (!state.started) {
        return;
    }
    if (cancelled_by_window(state)) {
        stop();
        return;
    }
    if (state.waiting_for_paint) {
        schedule(state_);
    }
}

bool AnimationTimer::started() const noexcept {
    const bool result = state_ && (*state_).started && !cancelled_by_window(*state_);
    return result;
}

bool AnimationTimer::cancelled_by_window(const State& state) noexcept {
    // Ticking: only stop() or the window ends the request, and stop() also
    // clears `started`.
    if (!state.waiting_for_paint) {
        const bool ended = !state.request.connected();
        return ended;
    }
    const std::shared_ptr<Control> owner = state.owner.lock();
    if (!owner) {
        return false;
    }
    const Window* const window = (*owner).attached_window();
    const std::shared_ptr<detail::WindowLifetime> recorded = state.window.lock();
    // Waiting outside any window, or since in another one: no cancellation
    // of the owner's present window can have passed the timer by.
    if (window == nullptr || !recorded || !detail::SurfaceLifetimeAccess::is_lifetime_of(*window, recorded)) {
        return false;
    }
    const bool cancelled =
        detail::SurfaceScheduleAccess::frame_request_cancellations(*window) != state.window_cancellations;
    return cancelled;
}

bool AnimationTimer::ticking() const noexcept {
    const bool result = state_ && (*state_).request.connected();
    return result;
}

FrameInterval AnimationTimer::interval() const noexcept {
    const FrameInterval result = state_ ? (*state_).interval : FrameInterval{};
    return result;
}

void AnimationTimer::schedule(const std::shared_ptr<State>& shared) {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    // Never scheduled in a high-integrity build (start): no clock is read.
    static_cast<void>(shared);
#else
    State& state = *shared;
    state.request.disconnect();
    state.waiting_for_paint = false;
    const std::shared_ptr<Control> owner = state.owner.lock();
    if (!owner || !(*owner).is_alive()) {
        state.started = false;
        return;
    }
    // An owner that is not shown waits for its next paint instead of holding
    // a wake.
    Window* const window = (*owner).attached_window();
    if (window == nullptr) {
        state.window.reset();
    } else {
        state.window = detail::SurfaceLifetimeAccess::observe(*window);
        state.window_cancellations = detail::SurfaceScheduleAccess::frame_request_cancellations(*window);
    }
    if (window == nullptr || !(*owner).effectively_visible()) {
        state.waiting_for_paint = true;
        if (window != nullptr) {
            // A hidden owner can already have a retained picture. Its
            // next appearance must call note_painted, even at the same size.
            (*owner).invalidate(Dirty::paint);
        }
        return;
    }
    // The first tick counts the paint that started the timer (or the one
    // its caller requested with the change that started it).
    state.painted_since_tick = true;
    // The window paces the timer to its display: the period in whole
    // refreshes, the first tick on the display's grid, and each tick at the
    // frame's presentation time (SurfaceRoot::schedule_animation_frames).
    state.request = detail::SurfaceScheduleAccess::schedule_animation_frames(*window, *owner, state.interval,
                                                                             Callback{shared});
#endif
}

void AnimationTimer::Callback::operator()(FrameTime now) const {
    const std::shared_ptr<State> live = state.lock();
    if (live) {
        on_tick(live, now);
    }
}

void AnimationTimer::on_tick(const std::shared_ptr<State>& shared, FrameTime now) {
    State& state = *shared;
    const std::shared_ptr<Control> owner = state.owner.lock();
    if (!owner || !(*owner).is_alive()) {
        state.request.disconnect();
        state.started = false;
        state.waiting_for_paint = false;
        return;
    }
    const bool shown = (*owner).effectively_visible();
    if (!state.painted_since_tick || !shown) {
        state.request.disconnect();
        state.waiting_for_paint = true;
        // Leave one description owed on the hidden owner. Replaying
        // the old chunk on return would never enter its paint callback
        // and the timer would remain parked indefinitely.
        if (!shown && (*owner).attached_window() != nullptr) {
            (*owner).invalidate(Dirty::paint);
        }
        return;
    }
    const std::shared_ptr<const Tick> tick = state.tick;
    const std::uint64_t generation = state.generation;
    // The tick is application code, called behind the fail-fast gate.
    // The state is held by `shared` across the tick (held); the timer itself
    // is not read after it.
    const AnimationTickResult result = detail::call_out_held_gated("animation_timer.tick", *tick, now);
    if (state.generation != generation) {
        return;
    }
    if (result == AnimationTickResult::damaged) {
        state.painted_since_tick = false;
    }
}

} // namespace gui_forms
