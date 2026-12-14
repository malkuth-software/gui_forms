#pragma once
// The press-and-hold ring (SurfaceRoot::show_touch_hold_ring; owner,
// 2026-12-13: "a blue indicator around that grows as it is held and remains
// still- and then registers a right click"). The touch rules decide when it
// shows, completes and closes (TouchReport::ring_phase); the window shows
// it as one of its overlays.

#include "gui_forms/animation/animation_timer/animation_timer.hpp"
#include "gui_forms/control.hpp"

namespace gui_forms::detail {

// The ring: an overlay root square around the contact, drawn on the
// overlay plane, never hit by the pointer, never focused. Its paint is two
// arc parts of the progress family, as a ProgressRing's arc ring draws:
// the track, a whole circle, under the value arc with the selected state
// (the theme's accent), the value arc running clockwise from twelve o'clock over
// progress() of the turn. While it grows, an AnimationTimer on the
// window's display-paced frames moves the progress and invalidates the
// ring's own square, nothing else; it stops at the whole turn. Its growth
// is the hold's feedback, not ambient motion, so reduced motion keeps it.
// Every entry point runs on the window's UI thread.
class TouchHoldRing final : public Control {
public:
    // The ring's square (logical units): around a fingertip, clear of it.
    static constexpr double side = 72.0;
    // The share of the hold before anything is drawn, so a tap (lifted
    // sooner) never flashes a ring.
    static constexpr double lead_in = 0.15;

    explicit TouchHoldRing(StableId stable_id);

    // Starts the growth: nothing at `start`, the whole turn `duration`
    // later. A duration that is not positive stands the ring whole at once.
    void begin(FrameTime start, FrameInterval duration);
    // The hold completed: the ring stands whole from now.
    void complete();
    [[nodiscard]] double progress() const noexcept { return progress_; }
    [[nodiscard]] bool completed() const noexcept { return completed_; }

    [[nodiscard]] bool hit_test_local(Point local_point) const override;
    void on_paint(Painter& painter, Rect local_damage) override;

private:
    // The timer's named target: one growth step for the ring it observes
    // (the timer is the ring's member, so the ring outlives it).
    struct Grow final {
        TouchHoldRing* ring{};
        AnimationTickResult operator()(FrameTime now) const;
    };
    AnimationTickResult grow(FrameTime now);

    AnimationTimer timer_{};
    FrameTime start_{};
    FrameInterval duration_{};
    // Of the turn, in [0, 1].
    double progress_{};
    bool completed_{};
};

} // namespace gui_forms::detail
