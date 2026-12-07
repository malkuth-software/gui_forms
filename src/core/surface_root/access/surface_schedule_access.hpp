#pragma once

// The authority to schedule frame work on a root for parties other than its
// own controls (B10): one-shot presenter wakes, the motion clock's frame
// request and deadline, and the count of frame-request cancellations that a
// timer waiting for paint compares.
//
// Holders: ToolTipPresenter and ToastPresenter (one-shot wakes), MotionClock
// (its single frame request), AnimationTimer (its display-paced timer and
// the cancellation count), LiveSurfaceTicker (its resting display-paced
// timer and the cancellation count),
// CaretBlinkSchedule (the text controls' resting caret timer), ContentSurface
// (its watchdog's resting check timer), the automation's StockPresenter (the
// end of its band's glint, an ambient wake).
//
// Stale use: every token returned is revoked by the root's teardown
// (release_tree cancels the frame requests) as well as by its holder, so no
// callback runs after the root is gone. The presenters and the motion clock
// are owned by the root and destroyed with it; AnimationTimer reads the
// count only from the window its live owner control is attached to. The
// functions are static and keep nothing.

#include "gui_forms/surface_root/surface_root.hpp"
#include "../../scheduler/request/scheduled_frame_request.hpp"

#include <cstdint>
#include <functional>
#include <utility>

namespace gui_forms::detail {

class SurfaceScheduleAccess final {
public:
    SurfaceScheduleAccess() = delete;

    // A one-shot wake at `deadline` on the root's thread, for a tooltip's or
    // a toast's timing (SurfaceRoot::request_tool_tip_wake).
    [[nodiscard]] static FrameRequestToken request_tool_tip_wake(SurfaceRoot& root, FrameTime deadline,
                                                                 std::function<void(FrameTime)> callback) {
        FrameRequestToken result = root.request_tool_tip_wake(deadline, std::move(callback));
        return result;
    }
    // A one-shot ambient wake at `deadline`: it never holds the window from
    // settling (SurfaceRoot::request_ambient_wake), for decoration such as
    // the automation's sign.
    [[nodiscard]] static FrameRequestToken request_ambient_wake(SurfaceRoot& root, FrameTime deadline,
                                                                std::function<void(FrameTime)> callback) {
        FrameRequestToken result = root.request_ambient_wake(deadline, std::move(callback));
        return result;
    }
    // A UI timer that rests while the window is occluded, for the caret
    // blink (SurfaceRoot::schedule_resting_ui_timer).
    [[nodiscard]] static FrameRequestToken schedule_resting_ui_timer(SurfaceRoot& root, Component& owner,
                                                                     FrameInterval interval,
                                                                     FrameTime first_deadline,
                                                                     std::function<void(FrameTime)> callback) {
        FrameRequestToken result =
            root.schedule_resting_ui_timer(owner, interval, first_deadline, std::move(callback));
        return result;
    }
    // The motion clock's frame request (SurfaceRoot::request_motion_frames).
    [[nodiscard]] static FrameRequestToken request_motion_frames(SurfaceRoot& root, FrameTime first_deadline) {
        FrameRequestToken result = root.request_motion_frames(first_deadline);
        return result;
    }
    // The motion clock's next frame while only ambient effects run
    // (SurfaceRoot::set_motion_frame_deadline).
    static void set_motion_frame_deadline(SurfaceRoot& root, FrameTime deadline) noexcept {
        root.set_motion_frame_deadline(deadline);
    }
    // An animation timer's display-paced UI timer
    // (SurfaceRoot::schedule_animation_frames).
    [[nodiscard]] static FrameRequestToken schedule_animation_frames(SurfaceRoot& root, Component& owner,
                                                                     FrameInterval requested,
                                                                     std::function<void(FrameTime)> callback) {
        FrameRequestToken result = root.schedule_animation_frames(owner, requested, std::move(callback));
        return result;
    }
    // A live-surface ticker's timer (LiveSurfaceTicker): an animation
    // timer's display-paced UI timer that also rests while the window is
    // occluded, as the caret blink does, and resumes on the grid when it is
    // shown. Its first tick is the first point of its period's grid after
    // now, or the first refresh at or after `not_before` when that is later
    // (its period, a whole number of refreshes, then keeps it on the
    // display's grid). While the timing is assumed, an
    // interval shorter than the assumed refresh ticks every assumed
    // refresh, never faster; once the timing is known the interval asked
    // for is re-derived (SurfaceRoot::set_display_timing).
    [[nodiscard]] static FrameRequestToken schedule_live_surface_ticks(SurfaceRoot& root, Component& owner,
                                                                       FrameInterval requested,
                                                                       FrameTime not_before,
                                                                       std::function<void(FrameTime)> callback) {
        const DisplayTiming timing = root.display_timing();
        const FrameInterval asked =
            !timing.paced() && requested < timing.refresh_period ? FrameInterval::zero() : requested;
        FrameRequestToken result = root.schedule_animation_frames(owner, asked, std::move(callback));
        // schedule_animation_frames appends its request last; it returned,
        // so the request is there.
        ScheduledFrameRequest& request = *root.frame_requests_.back();
        request.rests_while_occluded = true;
        request.requested_interval = requested;
        if (not_before > request.deadline) {
            request.deadline =
                next_on_grid(timing.presentation_phase, timing.refresh_period, not_before - FrameInterval(1));
        }
        return result;
    }
    // How many times `root` cancelled its frame requests.
    [[nodiscard]] static std::uint64_t frame_request_cancellations(const SurfaceRoot& root) noexcept {
        const std::uint64_t result = root.frame_request_cancellations_;
        return result;
    }
};

} // namespace gui_forms::detail
