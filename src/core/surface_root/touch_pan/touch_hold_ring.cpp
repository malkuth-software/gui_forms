#include "touch_hold_ring.hpp"

#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/surface_root/surface_root.hpp"

#include <algorithm>
#include <chrono>
#include <memory>
#include <utility>

namespace gui_forms::detail {

namespace {

constexpr double whole_turn = 6.283185307179586476925;
// The ring's inset from its square, so the theme's stroke stays inside it.
constexpr double ring_inset = 6.0;

} // namespace

TouchHoldRing::TouchHoldRing(StableId stable_id) : Control(std::move(stable_id)) {
    set_paint_plane(PaintPlane::overlay);
    focusable = false;
}

bool TouchHoldRing::hit_test_local(Point) const {
    return false;
}

void TouchHoldRing::begin(const FrameTime start, const FrameInterval duration) {
    start_ = start;
    duration_ = duration;
    completed_ = false;
    progress_ = 0.0;
    if (duration.count() <= 0) {
        complete();
        return;
    }
    timer_.start(*this, display_frame_interval, Grow{this});
    invalidate(Dirty::paint);
}

void TouchHoldRing::complete() {
    timer_.stop();
    completed_ = true;
    progress_ = 1.0;
    invalidate(Dirty::paint);
}

AnimationTickResult TouchHoldRing::Grow::operator()(const FrameTime now) const {
    const AnimationTickResult result = (*ring).grow(now);
    return result;
}

AnimationTickResult TouchHoldRing::grow(const FrameTime now) {
    const double elapsed = std::chrono::duration<double>(now - start_).count();
    const double whole = std::chrono::duration<double>(duration_).count();
    const double next = std::clamp(elapsed / whole, 0.0, 1.0);
    if (next >= 1.0) {
        timer_.stop();
    }
    if (next == progress_) {
        return AnimationTickResult::unchanged;
    }
    progress_ = next;
    invalidate(Dirty::paint);
    return AnimationTickResult::damaged;
}

void TouchHoldRing::on_paint(Painter& painter, Rect) {
    timer_.note_painted();
    if (progress_ < lead_in && !completed_) {
        return;
    }
    const Rect square{ring_inset, ring_inset, side - 2.0 * ring_inset, side - 2.0 * ring_inset};
    PartPaint track{};
    track.role = PartRole::arc;
    track.family = ControlVisualRole::progress;
    track.bounds = square;
    track.arc.set(PartArc{.start = 0.0, .sweep = whole_turn});
    paint_part(painter, *this, track);
    PartPaint lit = track;
    lit.states.insert(AnatomyState::selected);
    lit.arc.set(PartArc{.start = 0.0, .sweep = whole_turn * progress_});
    paint_part(painter, *this, lit);
}

} // namespace gui_forms::detail

namespace gui_forms {

void SurfaceRoot::show_touch_hold_ring(const Point position, const FrameInterval duration) {
    close_touch_hold_ring();
    // The ring is the root's overlay: a window whose root does not show
    // has nowhere to show it.
    if (!root_ || !(*root_).is_alive() || !(*root_).effectively_visible()) {
        return;
    }
    std::shared_ptr<detail::TouchHoldRing> ring = make_control<detail::TouchHoldRing>(StableId("touch.hold-ring"));
    const double half = detail::TouchHoldRing::side / 2.0;
    (*ring).set_requested_bounds(
        {position.x - half, position.y - half, detail::TouchHoldRing::side, detail::TouchHoldRing::side});
    OverlayOptions options{};
    options.require_enabled_owner = false;
    options.transient = true;
    touch_hold_ring_overlay_ = open_overlay(root_, ring, options);
    touch_hold_ring_ = ring;
    (*ring).begin(FrameClock::now(), duration);
}

void SurfaceRoot::complete_touch_hold_ring() {
    if (touch_hold_ring_ && touch_hold_ring_overlay_.connected()) {
        (*touch_hold_ring_).complete();
    }
}

void SurfaceRoot::close_touch_hold_ring() noexcept {
    touch_hold_ring_overlay_.disconnect();
    touch_hold_ring_.reset();
}

bool SurfaceRoot::touch_hold_ring_shown() const noexcept {
    const bool shown = touch_hold_ring_ && touch_hold_ring_overlay_.connected();
    return shown;
}

bool SurfaceRoot::touch_hold_ring_completed() const noexcept {
    const bool completed = touch_hold_ring_shown() && (*touch_hold_ring_).completed();
    return completed;
}

} // namespace gui_forms
