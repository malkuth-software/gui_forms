#pragma once

#include "gui_forms/scheduler/types/scheduler_types.hpp"

#include <stxlib/optional.hpp>

namespace gui_forms::detail {

// Why a host collects damage. The rule, the same on every host: what is
// already due runs before damage is taken, so a frame never shows a change
// without the work that was due with it; and nothing else moves the clock.
// - The schedule wake, the display tick and a lifecycle change poll and arm
//   again (a resting caret, for example, becomes eligible when its window is
//   revealed).
// - Input and a repaint poll, and then arm again, only when a request's
//   deadline has passed. Otherwise they neither poll nor replace the clock
//   already waiting for it.
// A deadline moves on by its own interval when it fires, so a stream of
// input never runs a timer faster than its interval.
//
// Linux has no clock beside its loop: every turn is a schedule turn, whose
// poll fires only what is due and whose wait is read again from next_wake.
enum class FrameTurn { input, repaint, schedule, lifecycle };

// Whether a request is due at `now`, given the model's next_wake.
[[nodiscard]] constexpr bool frame_request_due(const stxlib::Optional<FrameTime>& next_wake,
                                               const FrameTime now) noexcept {
    return next_wake.present() && *next_wake.value() <= now;
}

// A host unable to deliver an independent wake must still make progress
// while handling events: it polls and arms at every one. Polling and arming
// stay paired in every case.
[[nodiscard]] constexpr bool advances_frame_schedule(const FrameTurn turn, const bool independent_wake,
                                                     const bool request_due) noexcept {
    return !independent_wake || request_due || turn == FrameTurn::schedule || turn == FrameTurn::lifecycle;
}

} // namespace gui_forms::detail
