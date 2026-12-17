#pragma once

// The graphics engine's stroker: a flattened path's stroke as closed
// polygons, every one wound the same way, whose nonzero union is the
// stroke (a quad per segment, a join piece per corner, a cap piece per open
// end). Pieces overlap rather than being merged into one outline: the
// coverage rasterizer's nonzero fold unions them with no boolean geometry.
// Built in the node's local space when the path or stroke changes, then
// transformed with the node (so a non-uniform scale shapes the width as it
// does in Direct2D). Private to the engine.

#include "gui_forms/graphics/graphics_types/graphics_types.hpp"
#include "gui_forms/types/paint_path/paint_path.hpp"

#include <stxlib/vector.hpp>

#include <cstdint>
#include <span>

namespace gui_forms::graphics::detail {

// Polygons as one point list and each polygon's end (one past its last
// point), as FlattenedContour::end counts.
struct Polygons final {
    stxlib::Vector<Point> points{};
    stxlib::Vector<std::uint32_t> ends{};
    void clear() noexcept {
        points.clear();
        ends.clear();
    }
};

// Appends the stroke of `contours` (over `points`) to `outline`, round
// pieces within `tolerance` of a circle. False when storage cannot grow
// (`outline` may then hold part of the stroke).
[[nodiscard]] bool append_stroke_outline(std::span<const Point> points, std::span<const FlattenedContour> contours,
                                         const GraphicsStroke& stroke, double tolerance, Polygons& outline) noexcept;

// Appends `contours` (over `points`) as polygons, each closed. False when
// storage cannot grow.
[[nodiscard]] bool append_fill_outline(std::span<const Point> points, std::span<const FlattenedContour> contours,
                                       Polygons& outline) noexcept;

} // namespace gui_forms::graphics::detail
