#pragma once

#include "gui_forms/layout/flex_solver/flex_solver.hpp"
#include "gui_forms/layout/geometry/geometry_store.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace gui_forms::flex_gutters {

// What the panel's geometry reads from a flex layout (layout study 9.5):
// its lines and the gaps between lines and between items, in the solver's
// content coordinates. The panel translates them at paint, so scrolling
// never requires another flex solve. A gap is clipped to its gutter;
// overlapping margin boxes leave none.
struct Axes final {
    bool row{};
    bool main_reversed{};
    bool cross_reversed{};
    double main_extent{};
    double cross_extent{};

    [[nodiscard]] Rect physical(double main, double cross, double width, double height) const noexcept {
        const Rect result = row ? Rect{main, cross, width, height} : Rect{cross, main, height, width};
        return result;
    }
};

inline Axes axes(const FlexContainerInput& container) noexcept {
    const bool row = container.direction == FlexDirection::row || container.direction == FlexDirection::row_reverse;
    const bool reverse = container.direction == FlexDirection::row_reverse ||
                         container.direction == FlexDirection::column_reverse;
    const bool rtl = container.layout_direction == LayoutDirection::right_to_left;
    const bool wrap_reverse = reverses_lines(container.wrap);
    const Axes result{row, reverse != (row && rtl), wrap_reverse != (!row && rtl),
                      row ? container.width.extent : container.height.extent,
                      row ? container.height.extent : container.width.extent};
    return result;
}

// The solver distributes positive free space among auto margins before
// justification. The auto share belongs to the margin, outside the gap.
inline double auto_share(const Axes& axis, const FlexLine& line, std::span<const FlexItemInput> inputs,
                         BorrowedSpan<std::uint32_t> order) noexcept {
    const double remaining = axis.main_extent - line.main_extent;
    if (remaining <= 0.0) {
        return 0.0;
    }
    std::uint32_t count = 0U;
    const std::size_t end = line.first + line.count;
    for (std::size_t i = line.first; i < end; ++i) {
        const BoxSides<FlexMargin>& margin = inputs[order[i]].margin;
        const bool before = axis.row ? margin.left.automatic : margin.top.automatic;
        const bool after = axis.row ? margin.right.automatic : margin.bottom.automatic;
        count += (before ? 1U : 0U) + (after ? 1U : 0U);
    }
    const double share = count != 0U ? remaining / static_cast<double>(count) : 0.0;
    return share;
}

struct Edges final {
    double low{};
    double high{};
};

inline Edges outer_edges(const Axes& axis, Rect box, const BoxSides<FlexMargin>& margin, double share) noexcept {
    const FlexMargin low = axis.row ? margin.left : margin.top;
    const FlexMargin high = axis.row ? margin.right : margin.bottom;
    const double start = axis.row ? box.x : box.y;
    const double end = axis.row ? box.right() : box.bottom();
    const Edges result{start - (low.automatic ? share : low.length), end + (high.automatic ? share : high.length)};
    return result;
}

// The lines, as physical rectangles across the main extent.
inline void lines(const FlexContainerInput& container, const FlexLayoutWorkspace& layout, std::vector<Rect>& out) {
    out.clear();
    const Axes axis = axes(container);
    for (const FlexLine& line : layout.lines()) {
        const double cross = axis.cross_reversed ? axis.cross_extent - line.cross_position - line.cross_size
                                                 : line.cross_position;
        out.push_back(axis.physical(0.0, cross, axis.main_extent, line.cross_size));
    }
}

// Called only after a successful final arrange, with its exact inputs.
// n items in k nonempty lines give (n-k)+(k-1) gutters at most. A gutter
// between lines spans the main extent; one between two items spans their
// line's cross size. `row` is true for a horizontal band.
inline void gutters(const FlexContainerInput& container, const FlexLayoutWorkspace& layout,
                    std::span<const FlexItemInput> inputs, std::vector<detail::GeometryGutter>& out) {
    out.clear();
    const BorrowedSpan<FlexItemResult> items = layout.items();
    const BorrowedSpan<FlexLine> lines = layout.lines();
    const BorrowedSpan<std::uint32_t> order = layout.order();
    if (items.size() < 2U || items.size() != inputs.size() || lines.empty()) {
        return;
    }
    const Axes axis = axes(container);
    // Each gap runs from one line's far edge to the next line's start.
    bool first_line = true;
    double start = 0.0;
    for (const FlexLine& line : lines) {
        const double gap = line.cross_position - start;
        if (!first_line && gap > 0.0) {
            const double physical = axis.cross_reversed ? axis.cross_extent - start - gap : start;
            out.push_back(detail::GeometryGutter{axis.physical(0.0, physical, axis.main_extent, gap), axis.row});
        }
        first_line = false;
        start = line.cross_position + line.cross_size;
    }
    for (const FlexLine& line : lines) {
        if (line.count < 2U || line.cross_size <= 0.0) {
            continue;
        }
        const double share = auto_share(axis, line, inputs, order);
        const double cross = axis.cross_reversed ? axis.cross_extent - line.cross_position - line.cross_size :
                                                  line.cross_position;
        const std::size_t end = line.first + line.count;
        const std::size_t first = order[line.first];
        Edges previous = outer_edges(axis, items[first].bounds, inputs[first].margin, share);
        for (std::size_t i = line.first + 1U; i < end; ++i) {
            const std::size_t index = order[i];
            const Edges next = outer_edges(axis, items[index].bounds, inputs[index].margin, share);
            const double low = axis.main_reversed ? next.high : previous.high;
            const double high = axis.main_reversed ? previous.low : next.low;
            if (high - low > 0.0) {
                out.push_back(
                    detail::GeometryGutter{axis.physical(low, cross, high - low, line.cross_size), !axis.row});
            }
            previous = next;
        }
    }
}

} // namespace gui_forms::flex_gutters
