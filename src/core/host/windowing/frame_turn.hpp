#pragma once

namespace gui_forms::detail {

// A host collects damage after input and again when a paint wake arrives.
// Neither is a reason to run application timers or replace a clock already
// waiting for its deadline. The schedule wake, display tick or outer pump
// does both. Lifecycle changes also reconcile deadlines (for example, a
// resting caret becomes eligible again when the window is revealed).
enum class FrameTurn { input, repaint, schedule, lifecycle };

// A host unable to deliver an independent wake must still make progress
// while handling events. Keep polling and rearming paired in either case.
[[nodiscard]] constexpr bool advances_frame_schedule(FrameTurn turn, bool independent_wake) noexcept {
    return !independent_wake || turn == FrameTurn::schedule || turn == FrameTurn::lifecycle;
}

} // namespace gui_forms::detail
