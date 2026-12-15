#pragma once
// Wheel input and scroll snap for the lists that keep a top row (ListBox,
// TreeView, ListView, TreeListView, DataGridView).
//
// A detented wheel's notch moves a fixed count of rows, as it always has,
// and leaves the list on a row boundary. A precise device's pixels (a
// trackpad, a smooth-scrolling mouse, a touch pan and its fling:
// WheelDeltaUnit::pixels) move the list by exactly that many logical units:
// the list stands at a top row and an offset into it (RowScroll), and paints
// and hit-tests its rows that far up, so a finger moves a list as far as it
// moves.
//
// Where a precise scroll comes to rest is the list's scroll_snap (CSS
// scroll-snap-type): none leaves it where it stopped; mandatory settles it
// on the nearer row boundary; proximity does so only within
// scroll_snap_proximity_fraction of a row. The list reports the travel to
// that boundary (row_snap_travel, TouchDeclaration::snap_travel); the
// window decides at the scroll's rest and glides it there on its clock
// (window_touch_pan.cpp). Nothing snaps per event.

#include "gui_forms/controls/scroll_snap_values.hpp"
#include "gui_forms/events/input_events/input_events.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace gui_forms::detail {

// proximity settles a list on a row boundary only when the rest is within
// this fraction of the row's extent of one (CSS leaves the distance to the
// user agent).
inline constexpr double scroll_snap_proximity_fraction = 0.25;

// An offset within this many logical units of a row boundary is on it (a
// glide's last step lands exactly, up to rounding).
inline constexpr double row_scroll_boundary_tolerance = 1e-6;

// Where a list stands: its top row, and the logical units of that row
// scrolled up out of view, 0 <= offset < the row's extent. A list scrolled
// by a notch, a key, its scroll bar or a property stands at offset 0.
struct RowScroll final {
    std::size_t top{};
    double offset{};
};

// Equal when both members are (the offset exactly: a scroll position that
// moved by any amount moved).
[[nodiscard]] inline bool operator==(const RowScroll& left, const RowScroll& right) noexcept {
    return left.top == right.top && left.offset == right.offset;
}

// The rows a notched wheel event's `delta` moves a list (positive deltas
// scroll toward the start): `rows_per_notch` a notch, negative toward the
// start.
[[nodiscard]] inline std::ptrdiff_t wheel_notch_rows(double delta, std::ptrdiff_t rows_per_notch) noexcept {
    if (delta == 0.0) {
        return 0;
    }
    const std::ptrdiff_t rows = delta > 0.0 ? -rows_per_notch : rows_per_notch;
    return rows;
}

// Whether a wheel event moves a list by pixels (precise) rather than by
// notched rows.
[[nodiscard]] inline bool precise_wheel(WheelDeltaUnit unit) noexcept { return unit == WheelDeltaUnit::pixels; }

// Every row `extent` logical units tall (a list whose rows are one height).
struct UniformRowExtent final {
    double extent{};
    [[nodiscard]] double operator()(std::size_t) const noexcept { return extent; }
};

// `from` moved by a precise wheel's `delta` logical units (positive toward
// the start), over rows whose extents `extent_of` gives, held to
// [`minimum_top` at offset 0, `maximum_top` at offset 0] (the minimum is
// above zero under a grid's frozen rows). A row extent that is not positive
// and finite stops the walk on a boundary. The walk is one step per row
// crossed, which the delta bounds.
template <typename Extent>
[[nodiscard]] RowScroll precise_row_scroll(RowScroll from, double delta, const Extent& extent_of,
                                           std::size_t minimum_top, std::size_t maximum_top) noexcept {
    const std::size_t lowest = std::min(minimum_top, maximum_top);
    RowScroll result{std::clamp(from.top, lowest, maximum_top), from.offset};
    if (!std::isfinite(delta)) {
        return result;
    }
    double offset = result.offset - delta;
    while (offset < 0.0 && result.top > lowest) {
        --result.top;
        const double extent = extent_of(result.top);
        if (!std::isfinite(extent) || !(extent > 0.0)) {
            offset = 0.0;
            break;
        }
        offset += extent;
    }
    if (offset < 0.0) {
        offset = 0.0;
    }
    while (result.top < maximum_top) {
        const double extent = extent_of(result.top);
        if (!std::isfinite(extent) || !(extent > 0.0)) {
            offset = 0.0;
            break;
        }
        if (offset < extent - row_scroll_boundary_tolerance) {
            break;
        }
        offset = std::max(0.0, offset - extent);
        ++result.top;
    }
    if (result.top >= maximum_top) {
        result.top = maximum_top;
        offset = 0.0;
    }
    if (offset < row_scroll_boundary_tolerance) {
        offset = 0.0;
    }
    result.offset = offset;
    return result;
}

// The wheel-signed travel (positive toward the start) that brings a list
// standing at `at` to rest on a row boundary under `snap`, the top row being
// `top_extent` tall: zero under none, on a boundary, or under proximity
// farther than scroll_snap_proximity_fraction of the row from both
// boundaries. The nearer boundary wins; at `maximum_top` the list cannot go
// on, so it goes back.
[[nodiscard]] inline double row_snap_travel(RowScroll at, double top_extent, std::size_t maximum_top,
                                            ScrollSnap snap) noexcept {
    if (snap == ScrollSnap::none || !(at.offset > 0.0)) {
        return 0.0;
    }
    if (!std::isfinite(top_extent) || !(top_extent > 0.0)) {
        return 0.0;
    }
    const double back = at.offset;
    const double forward = std::max(0.0, top_extent - at.offset);
    const bool can_go_on = at.top < maximum_top;
    const bool go_back = !can_go_on || back <= forward;
    const double distance = go_back ? back : forward;
    if (snap == ScrollSnap::proximity && distance > scroll_snap_proximity_fraction * top_extent) {
        return 0.0;
    }
    const double travel = go_back ? distance : -distance;
    return travel;
}

} // namespace gui_forms::detail
