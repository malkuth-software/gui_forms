#pragma once

// The authority to schedule frame work on a root for parties other than its
// own controls (B10): one-shot presenter wakes, the motion clock's frame
// request and deadline, and the count of frame-request cancellations that a
// timer waiting for paint compares.
//
// Holders: ToolTipPresenter and ToastPresenter (one-shot wakes), MotionClock
// (its single frame request), AnimationTimer (its display-paced timer and
// the cancellation count), PublicationHandle (one display-paced
// opportunity per open need, FramePublication),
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

#include <cstdint>
#include <functional>
#include <utility>

namespace gui_forms::detail {

class SurfaceScheduleAccess final {
public:
    SurfaceScheduleAccess() = delete;

    // The root's input time (SurfaceRoot::input_now: its input time source,
    // else the steady clock), the clock a tooltip's delays are measured on.
    [[nodiscard]] static FrameTime input_now(const SurfaceRoot& root) noexcept {
        const FrameTime result = root.input_now();
        return result;
    }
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
    // How many times `root` cancelled its frame requests.
    [[nodiscard]] static std::uint64_t frame_request_cancellations(const SurfaceRoot& root) noexcept {
        const std::uint64_t result = root.frame_request_cancellations_;
        return result;
    }
};

} // namespace gui_forms::detail
