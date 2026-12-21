// Touch pans and flings, the window's side (TouchAction in
// gui_forms/events/input_events gives the contract; the touch rules in
// src/host/touch decide what a contact becomes).
//
// The settle: when a host's first contact goes down, settle_touch_action
// walks once from the control under it to the root. It intersects the
// controls' declarations and records the nearest control that pans each
// allowed axis. Nothing about the contact is decided later or per event:
// the touch rules carry the returned set, and the pan's began wheel goes to
// the recorded control (touch_pan_target), which scroll latching then keeps
// for the pan and its fling.
//
// The fling: the pan's wheel samples (touch-sourced precise wheels,
// note_touch_wheel) are kept in a short ring. At the pan's ended, the
// travel of the last touch_release_window gives the release velocity; a
// release faster than touch_fling_minimum_speed starts momentum that decays
// exponentially (time constant touch_fling_time_constant). Each step is a
// WheelPhase::momentum wheel to the latched control, on the window's
// display-paced frames (schedule_animation_frames, the clock every
// AnimationTimer ticks on), so every control that takes a touchpad's
// momentum takes this one unchanged. It ends with momentum_ended when it
// slows below touch_fling_stop_speed, when the target stops moving (the
// content's edge, read from its TouchDeclaration::pan_position) or refuses
// the wheel. A new contact's settle, a press, or a wheel that is not the
// fling's own (a touchpad's fingers resting report a began wheel) ends it
// at once, raising nothing, before that input goes on.
//
// The snap (ScrollSnap): when a precise scroll comes to rest (a
// momentum_ended, the fling's included, or an ended no fling follows), the
// window asks the controls from the scroll's target to the root for their
// TouchDeclaration::snap_travel and glides the first that has one there:
// momentum wheels closing an exponential approach (time constant
// scroll_snap_time_constant) on the same display-paced frames, the last
// step landing exactly, then momentum_ended. A touchpad's ended may be
// followed by its own momentum, so its snap waits scroll_snap_momentum_wait
// before it starts, and the momentum's first wheel ends it unstarted. The
// decision is the control's scroll_snap read at the rest; nothing snaps per
// event. Input that is not the glide's own ends it at once.
//
// Reentrancy: a handler of a fling or snap wheel may close the window or
// dispose the target. Each dispatch reads the window's lifetime record after it returns
// and touches nothing of the root when the window is gone; the target is
// observed and read again after every dispatch.

#include "gui_forms/animation/animation_timer/animation_timer.hpp"
#include "gui_forms/window.hpp"
#include "stxlib/math.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace gui_forms {
namespace {

// The span of samples the release velocity is measured over.
constexpr std::uint64_t touch_release_window_nanoseconds = 100'000'000U;
// A release measured over less than this is not a velocity (one sample).
constexpr std::uint64_t touch_release_minimum_nanoseconds = 4'000'000U;
// Logical units per second: a slower release is a stop, not a fling; a
// faster one is held to the maximum; momentum slower than the stop speed
// has come to rest.
constexpr double touch_fling_minimum_speed = 120.0;
constexpr double touch_fling_maximum_speed = 8000.0;
constexpr double touch_fling_stop_speed = 12.0;
// The decay's time constant: the velocity falls to 1/e of itself in this
// many seconds (a fling at 2000 units/s travels about 650).
constexpr double touch_fling_time_constant = 0.325;
// A late frame steps at most this long, so a stalled window does not jump.
constexpr double touch_fling_maximum_frame_seconds = 0.064;

// A touchpad's ended waits this long for the momentum that may follow it
// before its snap starts.
constexpr FrameInterval scroll_snap_momentum_wait = std::chrono::milliseconds(50);
// The glide's time constant: what is left to go falls to 1/e of itself in
// this many seconds (about 150 ms to land on a row).
constexpr double scroll_snap_time_constant = 0.05;
// Within this many logical units of its snap point, a glide's step lands.
constexpr double scroll_snap_landing = 0.5;

double speed_of(Point velocity) noexcept {
    const double speed = stxlib::math::hypot(velocity.x, velocity.y);
    return speed;
}

std::uint64_t nanoseconds_of(FrameTime time) noexcept {
    const std::int64_t count = std::chrono::duration_cast<std::chrono::nanoseconds>(time.time_since_epoch()).count();
    const std::uint64_t nanoseconds = count > 0 ? static_cast<std::uint64_t>(count) : 0U;
    return nanoseconds;
}

// Whether the window that `lifetime` named when `presenting` was read has
// since been destroyed by a handler.
bool touch_window_gone(const detail::WindowLifetime& lifetime, const Window* presenting) noexcept {
    const bool gone = lifetime.window != presenting;
    return gone;
}

// Marks the fling's own dispatch (TouchPanRecord::dispatching) for its
// length and clears the mark on every exit, an exception included, unless a
// handler destroyed the window, whose record it then no longer touches.
class TouchFlingDispatch final {
public:
    TouchFlingDispatch(bool& dispatching, const std::shared_ptr<detail::WindowLifetime>& lifetime) noexcept
        : dispatching_(dispatching), lifetime_(lifetime), presenting_((*lifetime).window) {
        dispatching_ = true;
    }
    ~TouchFlingDispatch() {
        if (!gone()) {
            dispatching_ = false;
        }
    }
    TouchFlingDispatch(const TouchFlingDispatch&) = delete;
    TouchFlingDispatch& operator=(const TouchFlingDispatch&) = delete;
    TouchFlingDispatch(TouchFlingDispatch&&) = delete;
    TouchFlingDispatch& operator=(TouchFlingDispatch&&) = delete;

    [[nodiscard]] bool gone() const noexcept { return touch_window_gone(*lifetime_, presenting_); }

private:
    bool& dispatching_;
    std::shared_ptr<detail::WindowLifetime> lifetime_;
    const Window* presenting_;
};

} // namespace

TouchAction SurfaceRoot::settle_touch_action(Point position) {
    require_root_thread("touch-action settle");
    // A new contact stops the fling the last one left, at once and
    // raising nothing: the settle runs no handler (the next gesture's began
    // replaces the latch, as after any interrupted momentum).
    if (touch_pan_.fling) {
        stop_touch_fling(false);
    }
    if (scroll_snap_.snap) {
        stop_scroll_snap(false);
    }
    touch_pan_.pans_x.reset();
    touch_pan_.pans_y.reset();
    touch_pan_.sample_count = 0U;
    touch_pan_.next_sample = 0U;
    TouchAction allowed = touch_action_all;
    bool declared = false;
    Control::Ptr pans_x;
    Control::Ptr pans_y;
    // The manipulation's owner: the nearest control on the path that takes
    // gestures (Control::gesture_input: it subscribed to gesture() or
    // handles on_gesture) and declares pinch_zoom itself (owner,
    // 2026-12-13: "pinch zoom/twist is contextual"). A pinch_zoom a control
    // allows without taking gestures (a track bar's, a dial's) only lets
    // the pinch through to an owner around it. Only under an owner do two
    // fingers pinch and turn, and a finger works its content: no control
    // above it pans for the contact (one finger grabs and moves the
    // content, and pans only what scrolls at or below the owner, never the
    // page around it).
    Control::Ptr manipulated;
    // One step per ancestor: the walk is as long as the hit control's
    // depth, which the tree bounds, and uses no stack per level.
    Control::Ptr control = hit_test(position);
    while (control) {
        const TouchDeclaration declaration = (*control).touch_declaration(position);
        if (declaration.allows != TouchAction::automatic) {
            declared = true;
            allowed = allowed & declaration.allows;
        }
        if (!manipulated && !pans_x && has_touch_action(declaration.pans, TouchAction::pan_x)) {
            pans_x = control;
        }
        if (!manipulated && !pans_y && has_touch_action(declaration.pans, TouchAction::pan_y)) {
            pans_y = control;
        }
        if (!manipulated && (*control).gesture_input() &&
            has_touch_action(declaration.allows, TouchAction::pinch_zoom)) {
            manipulated = control;
        }
        control = (*control).parent();
    }
    if (!declared && !pans_x && !pans_y) {
        return TouchAction::automatic;
    }
    TouchAction settled = TouchAction::automatic;
    if (pans_x && has_touch_action(allowed, TouchAction::pan_x)) {
        settled = settled | TouchAction::pan_x;
        touch_pan_.pans_x = pans_x;
    }
    if (pans_y && has_touch_action(allowed, TouchAction::pan_y)) {
        settled = settled | TouchAction::pan_y;
        touch_pan_.pans_y = pans_y;
    }
    // The pinch only where an owner asked for it: a scroller's pans, a
    // permission without an owner, or nothing declared, leave two fingers
    // a pan.
    if (manipulated && has_touch_action(allowed, TouchAction::pinch_zoom)) {
        settled = settled | TouchAction::pinch_zoom;
    }
    if (settled == TouchAction::automatic) {
        settled = TouchAction::none;
    }
    return settled;
}

bool SurfaceRoot::touch_fling_running() const noexcept { return touch_pan_.fling.has_value(); }

bool SurfaceRoot::scroll_snap_running() const noexcept { return scroll_snap_.snap.has_value(); }

Control::Ptr SurfaceRoot::touch_pan_target(const PointerEvent& event) const {
    Control::Ptr none;
    if (pointer_source(event.pointer_id) != PointerSource::touch) {
        return none;
    }
    const Control::Ptr pans_x = touch_pan_.pans_x.lock();
    const Control::Ptr pans_y = touch_pan_.pans_y.lock();
    const bool sideways = std::fabs(event.wheel_delta.x) > std::fabs(event.wheel_delta.y);
    const Control::Ptr& first = sideways ? pans_x : pans_y;
    const Control::Ptr& second = sideways ? pans_y : pans_x;
    if (first && eligible(first)) {
        return first;
    }
    if (second && eligible(second)) {
        return second;
    }
    return none;
}

void SurfaceRoot::note_touch_wheel(const PointerEvent& event) {
    if (event.wheel_unit != WheelDeltaUnit::pixels) {
        return;
    }
    TouchPanRecord& record = touch_pan_;
    switch (event.wheel_phase) {
    case WheelPhase::began:
        record.sample_count = 0U;
        record.next_sample = 0U;
        break;
    case WheelPhase::changed:
        break;
    case WheelPhase::cancelled:
        record.sample_count = 0U;
        record.next_sample = 0U;
        return;
    case WheelPhase::ended:
        break;
    case WheelPhase::none:
    case WheelPhase::momentum:
    case WheelPhase::momentum_ended:
    default:
        // Not a pan's own (a pinch's Ctrl+wheel lines, the fling's steps).
        return;
    }
    if (event.wheel_phase != WheelPhase::ended) {
        TouchPanSample& sample = record.samples[record.next_sample];
        sample.timestamp_nanoseconds = event.timestamp_nanoseconds;
        sample.delta = event.wheel_delta;
        record.next_sample = (record.next_sample + 1U) % touch_pan_sample_capacity;
        record.sample_count = std::min(record.sample_count + 1U, touch_pan_sample_capacity);
        return;
    }
    // The release velocity: the travel of the samples within the release
    // window before the ended, over the time from the sample before them.
    // Each sample's delta covers the time since the one before it; the
    // oldest kept sample (a pan's began carries all the travel since the
    // finger landed, over an unknown time) only marks where the span starts.
    const std::uint64_t released = event.timestamp_nanoseconds;
    Point travel{};
    std::uint64_t start = released;
    for (std::size_t age = 0U; age < record.sample_count; ++age) {
        const std::size_t index =
            (record.next_sample + touch_pan_sample_capacity - 1U - age) % touch_pan_sample_capacity;
        const TouchPanSample& sample = record.samples[index];
        if (sample.timestamp_nanoseconds > released) {
            continue;
        }
        start = sample.timestamp_nanoseconds;
        const bool inside = released - sample.timestamp_nanoseconds <= touch_release_window_nanoseconds;
        const bool has_earlier = age + 1U < record.sample_count;
        if (!inside || !has_earlier) {
            break;
        }
        travel.x += sample.delta.x;
        travel.y += sample.delta.y;
    }
    record.sample_count = 0U;
    record.next_sample = 0U;
    const std::uint64_t span = released - start;
    if (span < touch_release_minimum_nanoseconds) {
        return;
    }
    const double seconds = static_cast<double>(span) / 1e9;
    Point velocity{travel.x / seconds, travel.y / seconds};
    const double speed = speed_of(velocity);
    if (!std::isfinite(speed) || speed < touch_fling_minimum_speed) {
        return;
    }
    if (speed > touch_fling_maximum_speed) {
        const double scale = touch_fling_maximum_speed / speed;
        velocity = Point{velocity.x * scale, velocity.y * scale};
    }
    // The fling goes where the pan went: the latch the pan's began set.
    const Control::Ptr target = wheel_latch_.lock();
    if (!target || !eligible(target)) {
        return;
    }
    TouchPanRecord::Fling& fling = record.fling.emplace();
    fling.target = target;
    fling.pointer_id = event.pointer_id;
    fling.position = event.position;
    fling.velocity = velocity;
    ++record.flings;
    // Every refresh of the window's display, each frame at the time it is
    // shown; the step is the time since the last, so the decay holds at any
    // rate.
    fling.frames = schedule_animation_frames(*target, FrameInterval::zero(), TouchFlingFrame{this});
}

void SurfaceRoot::interrupt_touch_fling(const PointerEvent& event) noexcept {
    const bool interrupts = event.action == PointerAction::down || event.action == PointerAction::wheel;
    if (!interrupts) {
        return;
    }
    TouchPanRecord& record = touch_pan_;
    if (record.fling) {
        (*record.fling).frames.disconnect();
        record.fling.reset();
    }
}

void SurfaceRoot::stop_touch_fling(bool announce) {
    TouchPanRecord& record = touch_pan_;
    if (!record.fling) {
        return;
    }
    (*record.fling).frames.disconnect();
    const Point position = (*record.fling).position;
    const std::uint32_t pointer_id = (*record.fling).pointer_id;
    record.fling.reset();
    if (!announce) {
        return;
    }
    PointerEvent end{};
    end.action = PointerAction::wheel;
    end.position = position;
    end.wheel_unit = WheelDeltaUnit::pixels;
    end.wheel_phase = WheelPhase::momentum_ended;
    end.pointer_id = pointer_id;
    end.timestamp_nanoseconds = nanoseconds_of(input_now());
    const TouchFlingDispatch dispatch(record.dispatching, lifetime_);
    static_cast<void>(dispatch_pointer(end));
}

void SurfaceRoot::TouchFlingFrame::operator()(FrameTime now) const { (*root).touch_fling_frame(now); }

void SurfaceRoot::touch_fling_frame(FrameTime now) {
    TouchPanRecord& record = touch_pan_;
    if (!record.fling) {
        return;
    }
    TouchPanRecord::Fling& fling = *record.fling;
    const Control::Ptr target = fling.target.lock();
    if (!target || !eligible(target)) {
        stop_touch_fling(false);
        return;
    }
    double seconds = std::chrono::duration<double>(display_frame_interval).count();
    if (fling.last_frame) {
        const double elapsed = std::chrono::duration<double>(now - *fling.last_frame).count();
        seconds = std::clamp(elapsed, 0.0, touch_fling_maximum_frame_seconds);
    }
    fling.last_frame = now;
    // A frame on the clock's phase may fall at the last one's time: no
    // time, no step.
    if (!(seconds > 0.0)) {
        return;
    }
    // The exact travel of an exponentially decaying velocity over the
    // frame: v * tau * (1 - e^(-t / tau)); the velocity then decays by
    // e^(-t / tau).
    const double decay = std::exp(-seconds / touch_fling_time_constant);
    const double reach = touch_fling_time_constant * (1.0 - decay);
    const Point step{fling.velocity.x * reach, fling.velocity.y * reach};
    fling.velocity = Point{fling.velocity.x * decay, fling.velocity.y * decay};
    if (speed_of(fling.velocity) < touch_fling_stop_speed) {
        stop_touch_fling(true);
        return;
    }
    const Point position = fling.position;
    const TouchDeclaration before = (*target).touch_declaration(position);
    PointerEvent wheel{};
    wheel.action = PointerAction::wheel;
    wheel.position = position;
    wheel.wheel_delta = step;
    wheel.wheel_unit = WheelDeltaUnit::pixels;
    wheel.wheel_phase = WheelPhase::momentum;
    wheel.pointer_id = fling.pointer_id;
    wheel.timestamp_nanoseconds = nanoseconds_of(now);
    ++record.fling_frames;
    bool handled = false;
    {
        const TouchFlingDispatch dispatch(record.dispatching, lifetime_);
        handled = dispatch_pointer(wheel);
        if (dispatch.gone()) {
            return;
        }
    }
    // A handler may have stopped the fling (a new contact settled) or
    // disposed the target; `fling` is not read past the dispatch.
    if (!touch_pan_.fling) {
        return;
    }
    TouchPanRecord::Fling& going = *touch_pan_.fling;
    const Control::Ptr still = going.target.lock();
    if (!still || !eligible(still)) {
        stop_touch_fling(false);
        return;
    }
    // Nobody took the step: the fling ends there.
    if (!handled) {
        stop_touch_fling(true);
        return;
    }
    // The content's edge: an axis on which the target pans and whose
    // position did not move under a step stops; when both have, the fling
    // is over. A target that reports no pan of its own stops only when it
    // refuses the wheel (above).
    const TouchDeclaration after = (*still).touch_declaration(going.position);
    if (before.pans == TouchAction::automatic) {
        return;
    }
    // Change detection: the position either moved or it did not.
    if (step.x != 0.0 && after.pan_position.x == before.pan_position.x) {
        going.velocity.x = 0.0;
    }
    if (step.y != 0.0 && after.pan_position.y == before.pan_position.y) {
        going.velocity.y = 0.0;
    }
    if (speed_of(going.velocity) < touch_fling_stop_speed) {
        stop_touch_fling(true);
    }
}

void SurfaceRoot::note_scroll_rest(const PointerEvent& event, const Control::Ptr& target) {
    if (event.wheel_unit != WheelDeltaUnit::pixels) {
        return;
    }
    const bool touch = pointer_source(event.pointer_id) == PointerSource::touch;
    FrameTime not_before = FrameClock::now();
    switch (event.wheel_phase) {
    case WheelPhase::ended:
        // A touch pan's fling, when one started, ends with its own
        // momentum_ended; a touchpad's momentum may yet follow.
        if (touch && touch_pan_.fling) {
            return;
        }
        if (!touch) {
            not_before += scroll_snap_momentum_wait;
        }
        break;
    case WheelPhase::momentum_ended:
        break;
    case WheelPhase::none:
    case WheelPhase::began:
    case WheelPhase::changed:
    case WheelPhase::momentum:
    case WheelPhase::cancelled:
    default:
        return;
    }
    // One step per ancestor, as the settle's walk: the first control on the
    // path that would move to a snap point is the one that scrolled.
    Control::Ptr snapping;
    Control::Ptr control = target;
    while (control) {
        const TouchDeclaration declaration = (*control).touch_declaration(event.position);
        if (declaration.snap_travel.x != 0.0 || declaration.snap_travel.y != 0.0) {
            snapping = control;
            break;
        }
        control = (*control).parent();
    }
    if (!snapping || !eligible(snapping)) {
        return;
    }
    ScrollSnapRecord& record = scroll_snap_;
    if (record.snap) {
        (*record.snap).frames.disconnect();
    }
    ScrollSnap& snap = record.snap.emplace();
    snap.target = snapping;
    snap.pointer_id = event.pointer_id;
    snap.position = event.position;
    snap.not_before = not_before;
    ++record.snaps;
    snap.frames = schedule_animation_frames(*snapping, FrameInterval::zero(), ScrollSnapFrame{this});
}

void SurfaceRoot::interrupt_scroll_snap(const PointerEvent& event) noexcept {
    const bool interrupts = event.action == PointerAction::down || event.action == PointerAction::wheel;
    if (!interrupts) {
        return;
    }
    ScrollSnapRecord& record = scroll_snap_;
    if (record.snap) {
        (*record.snap).frames.disconnect();
        record.snap.reset();
    }
}

void SurfaceRoot::stop_scroll_snap(bool announce) {
    ScrollSnapRecord& record = scroll_snap_;
    if (!record.snap) {
        return;
    }
    (*record.snap).frames.disconnect();
    const bool moved = (*record.snap).phase == SnapPhase::gliding;
    const Point position = (*record.snap).position;
    const std::uint32_t pointer_id = (*record.snap).pointer_id;
    record.snap.reset();
    if (!announce || !moved) {
        return;
    }
    PointerEvent end{};
    end.action = PointerAction::wheel;
    end.position = position;
    end.wheel_unit = WheelDeltaUnit::pixels;
    end.wheel_phase = WheelPhase::momentum_ended;
    end.pointer_id = pointer_id;
    end.timestamp_nanoseconds = nanoseconds_of(input_now());
    const TouchFlingDispatch dispatch(record.dispatching, lifetime_);
    static_cast<void>(dispatch_pointer(end));
}

void SurfaceRoot::ScrollSnapFrame::operator()(FrameTime now) const { (*root).scroll_snap_frame(now); }

void SurfaceRoot::scroll_snap_frame(FrameTime now) {
    ScrollSnapRecord& record = scroll_snap_;
    if (!record.snap) {
        return;
    }
    ScrollSnap& snap = *record.snap;
    const Control::Ptr target = snap.target.lock();
    if (!target || !eligible(target)) {
        stop_scroll_snap(false);
        return;
    }
    if (snap.phase == SnapPhase::waiting) {
        if (now < snap.not_before) {
            return;
        }
        // The rest is read again where the glide starts: what moved the
        // control meanwhile (nothing, or the wait would have ended) is in it.
        const TouchDeclaration declaration = (*target).touch_declaration(snap.position);
        if (declaration.snap_travel.x == 0.0 && declaration.snap_travel.y == 0.0) {
            stop_scroll_snap(false);
            return;
        }
        snap.phase = SnapPhase::gliding;
        snap.remaining = declaration.snap_travel;
        // The glide's wheels go to the control that snaps, which the latch
        // keeps until the glide's momentum_ended.
        wheel_latch_ = target;
    }
    double seconds = std::chrono::duration<double>(display_frame_interval).count();
    if (snap.last_frame) {
        const double elapsed = std::chrono::duration<double>(now - *snap.last_frame).count();
        seconds = std::clamp(elapsed, 0.0, touch_fling_maximum_frame_seconds);
    }
    snap.last_frame = now;
    if (!(seconds > 0.0)) {
        return;
    }
    // An exponential approach: each frame closes 1 - e^(-t / tau) of what
    // is left; within scroll_snap_landing of the point the step lands.
    const double closing = 1.0 - std::exp(-seconds / scroll_snap_time_constant);
    Point step{snap.remaining.x * closing, snap.remaining.y * closing};
    if (std::fabs(snap.remaining.x - step.x) < scroll_snap_landing) {
        step.x = snap.remaining.x;
    }
    if (std::fabs(snap.remaining.y - step.y) < scroll_snap_landing) {
        step.y = snap.remaining.y;
    }
    snap.remaining = Point{snap.remaining.x - step.x, snap.remaining.y - step.y};
    PointerEvent wheel{};
    wheel.action = PointerAction::wheel;
    wheel.position = snap.position;
    wheel.wheel_delta = step;
    wheel.wheel_unit = WheelDeltaUnit::pixels;
    wheel.wheel_phase = WheelPhase::momentum;
    wheel.pointer_id = snap.pointer_id;
    wheel.timestamp_nanoseconds = nanoseconds_of(now);
    bool handled = false;
    {
        const TouchFlingDispatch dispatch(record.dispatching, lifetime_);
        handled = dispatch_pointer(wheel);
        if (dispatch.gone()) {
            return;
        }
    }
    // A handler may have ended the snap (a new contact settled) or disposed
    // the target; `snap` is not read past the dispatch.
    if (!scroll_snap_.snap || (*scroll_snap_.snap).phase != SnapPhase::gliding) {
        return;
    }
    const ScrollSnap& gliding = *scroll_snap_.snap;
    const Control::Ptr still = gliding.target.lock();
    if (!still || !eligible(still)) {
        stop_scroll_snap(false);
        return;
    }
    // Landed (the last step was exact), or nobody took the step.
    const bool landed = gliding.remaining.x == 0.0 && gliding.remaining.y == 0.0;
    if (landed || !handled) {
        stop_scroll_snap(true);
    }
}

} // namespace gui_forms
