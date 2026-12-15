#pragma once

// The live A661 displays, for the model tools (display_tools.cpp): a
// display enters the list when it is made and leaves it when it is
// destroyed. The first display to enter registers the tools a661_address,
// a661_set_parameter and a661_events and the inspect section `a661`; they
// stay registered and answer from the list as it is when they are called.
// UI thread only: the list is read only by UI-thread tools.

#include <span>

namespace gui_forms::a661 {
class Display;
} // namespace gui_forms::a661

namespace gui_forms::a661::detail {

// Lists `display`, which must leave before it is destroyed.
void enter_display(Display& display);
void leave_display(const Display& display) noexcept;

// The live displays, oldest first. Borrows the list until the next enter
// or leave.
[[nodiscard]] std::span<Display* const> live_displays() noexcept;

} // namespace gui_forms::a661::detail
