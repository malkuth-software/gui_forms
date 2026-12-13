#pragma once

#include "gui_forms/layout/flex_solver/flex_solver.hpp"
#include <stxlib/vector.hpp>
#include <algorithm>
#include <cstdint>
#include <new>

namespace gui_forms::flex_rules {

// Rules live in the solver's content coordinates. The panel translates
// them at paint, so scrolling never requires another flex solve. A rule
// is clipped to its gutter; overlapping margin boxes leave no gutter.
struct Axes final {
    bool row{};
    bool main_reversed{};
    bool cross_reversed{};
    double main_extent{};
    double cross_extent{};
    double between_items{};
    double between_lines{};

    [[nodiscard]] Rect physical(double main, double cross, double width, double height) const noexcept {
        const Rect result = row ? Rect{main, cross, width, height} : Rect{cross, main, height, width};
        return result;
    }
};

inline Axes axes(const FlexContainerInput& container, double row_rule, double column_rule) noexcept {
    const bool row = container.direction == FlexDirection::row || container.direction == FlexDirection::row_reverse;
    const bool reverse = container.direction == FlexDirection::row_reverse ||
                         container.direction == FlexDirection::column_reverse;
    const bool rtl = container.layout_direction == LayoutDirection::right_to_left;
    const bool wrap_reverse = reverses_lines(container.wrap);
    const Axes result{row, reverse != (row && rtl), wrap_reverse != (!row && rtl),
                      row ? container.width.extent : container.height.extent,
                      row ? container.height.extent : container.width.extent,
                      row ? column_rule : row_rule, row ? row_rule : column_rule};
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

// Called only after a successful final arrange, with its exact inputs.
// n items in k nonempty lines give (n-k)+(k-1) possible separators.
// One resize bounds all writes; an undecorated panel needs no storage.
inline void arrange(const FlexContainerInput& container, const FlexLayoutWorkspace& layout,
                    std::span<const FlexItemInput> inputs, double row_rule, double column_rule,
                    stxlib::Vector<Rect>& rules) {
    const BorrowedSpan<FlexItemResult> items = layout.items();
    const BorrowedSpan<FlexLine> lines = layout.lines();
    const BorrowedSpan<std::uint32_t> order = layout.order();
    if (items.size() < 2U || items.size() != inputs.size() || lines.empty()) {
        rules.clear();
        return;
    }
    if (rules.resize(items.size() - 1U).failed()) {
        throw std::bad_alloc();
    }
    const Axes axis = axes(container, row_rule, column_rule);
    std::size_t written = 0U;
    if (axis.between_lines > 0.0) {
        for (std::size_t i = 1U; i < lines.size(); ++i) {
            const FlexLine& previous = lines[i - 1U];
            const double start = previous.cross_position + previous.cross_size;
            const double gap = lines[i].cross_position - start;
            const double width = std::min(axis.between_lines, gap);
            if (width > 0.0) {
                const double position = start + (gap - width) * 0.5;
                const double physical = axis.cross_reversed ? axis.cross_extent - position - width : position;
                rules[written++] = axis.physical(0.0, physical, axis.main_extent, width);
            }
        }
    }
    if (axis.between_items > 0.0) {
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
                const double width = std::min(axis.between_items, high - low);
                if (width > 0.0) {
                    rules[written++] = axis.physical(low + (high - low - width) * 0.5, cross, width, line.cross_size);
                }
                previous = next;
            }
        }
    }
    rules.truncate(written);
}

} // namespace gui_forms::flex_rules
