#pragma once
// Wheel input for the lists that scroll by whole rows (ListBox, TreeView,
// ListView, TreeListView, DataGridView): the rows a wheel event moves them.
// A detented wheel's notch moves a fixed count of rows, as it always has.
// A precise device's pixels (a trackpad, a smooth-scrolling mouse, a touch
// pan and its fling: WheelDeltaUnit::pixels) add to the part of a row
// already travelled, and the list moves by the whole rows they make, so a
// finger moves a list as far as it moves and a slow pan is not lost to
// rounding. Each list keeps the part of a row (its remainder) as a member;
// a new gesture starts it again.
//
// The remainder stays at zero toward an end the list cannot move past, so
// a list's pan position (Control::touch_declaration: its top row in units
// plus the remainder) stops changing at its edge, which is how a fling
// knows it arrived.

#include "gui_forms/events/input_events/input_events.hpp"

#include <cmath>
#include <cstddef>

namespace gui_forms::detail {

// The rows a list moves for one wheel event's `delta` on its scrolling
// axis (positive scrolls toward the start, as wheel deltas do) in `unit`,
// in `phase`: negative toward the start. A notch is `rows_per_notch` rows.
// Pixels add to `remainder` (logical units travelled toward the end, short
// of a row of `row_extent`), which keeps what the whole rows did not use;
// `toward_start` and `toward_end` say whether the list can move each way
// now. A row extent that is not positive and finite takes the pixels as
// notches.
[[nodiscard]] inline std::ptrdiff_t wheel_row_steps(double& remainder, double delta, WheelDeltaUnit unit,
                                                    WheelPhase phase, double row_extent, std::ptrdiff_t rows_per_notch,
                                                    bool toward_start, bool toward_end) noexcept {
    const bool precise = unit == WheelDeltaUnit::pixels && std::isfinite(row_extent) && row_extent > 0.0;
    if (!precise) {
        remainder = 0.0;
        if (delta == 0.0) return 0;
        const std::ptrdiff_t notches = delta > 0.0 ? -rows_per_notch : rows_per_notch;
        return notches;
    }
    if (phase == WheelPhase::began || phase == WheelPhase::none) remainder = 0.0;
    remainder -= delta;
    if (remainder < 0.0 && !toward_start) remainder = 0.0;
    if (remainder > 0.0 && !toward_end) remainder = 0.0;
    const double whole = std::trunc(remainder / row_extent);
    remainder -= whole * row_extent;
    const std::ptrdiff_t rows = static_cast<std::ptrdiff_t>(whole);
    return rows;
}

} // namespace gui_forms::detail
