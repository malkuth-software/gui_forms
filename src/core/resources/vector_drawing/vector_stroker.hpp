#pragma once

// The stroker of VectorDrawing's emitters (private to GUI.Forms Core): a
// flattened polyline's stroke as an outline of convex polygons, every one
// oriented with a positive signed area, so that filling them all under the
// nonzero rule covers exactly their union, the stroke. The pieces are SVG's
// stroke shape (SVG 1.1 section 11.4; SVG 2 section 13.5): one quadrilateral
// per segment, at each joint the outer side's join (a miter within its
// limit, else a bevel; a round join's arc wedge; a bevel), at each open end
// its cap (none for butt, a half square for square, a half disc for round),
// and a zero-length subpath's dot (a disc or a square, none for butt).
// Dashes cut the polyline into open pieces, each joined within and capped at
// both ends; on a closed contour a dash running through the start point is
// one piece, joined there.
//
// The rasteriser fills the outline with its own coverage engine; the painter
// emitter clips to it to stroke with a gradient or where its painter's own
// stroke cannot follow the space (a non-uniform map, a non-scaling stroke).
// Both stroke in the stroke's own space and map the outline after, so a
// skewed or stretched stroke is the stretched outline, as SVG draws it.

#include "gui_forms/types/geometry/geometry.hpp"
#include "gui_forms/types/paint_path/paint_path.hpp"

#include "stx_svg/drawing.hpp"

#include <cstddef>
#include <span>
#include <vector>

namespace gui_forms::detail {

// The shape of one stroke, in the space it is stroked in: half the width,
// the join and its miter limit (a ratio of the miter's length to the width,
// at least 1), the cap, the dash lengths (empty, or a list whose sum is
// positive) and the offset into them, the chord tolerance for arcs, and
// the length of one device pixel in the stroke's space (1 over the most the
// stroke-to-device map stretches; 0 when the stroke is not for a device).
// A dash pattern shorter than a device pixel cannot be shown: it collapses
// to one pixel, its lengths and offset scaled together so each dash keeps
// its share, and a contour makes at most as many dashes as the pixels it
// crosses rather than one per authored dash.
struct VectorStrokeShape final {
    double half_width{0.5};
    stx_svg::LineJoin join{stx_svg::LineJoin::miter};
    double miter_limit{4.0};
    stx_svg::LineCap cap{stx_svg::LineCap::butt};
    std::span<const double> dashes{};
    double dash_offset{0.0};
    double tolerance{0.25};
    double device_pixel{0.0};
};

// Strokes polylines into an outline it owns, reused from stroke to stroke:
// storage grows to the largest outline and is never released between
// strokes. One thread at a time.
class VectorStroker final {
public:
    // The outline of the flattened path `points` and `contours` (as
    // flatten_paint_path writes them) under `shape`, replacing the last
    // outline. Each outline contour is one polygon, closed (its last point
    // joins its first; the start is not repeated).
    void stroke(std::span<const Point> points, std::span<const FlattenedContour> contours,
                const VectorStrokeShape& shape);

    [[nodiscard]] std::span<const Point> points() const& noexcept {
        const std::span<const Point> view(points_.data(), points_.size());
        return view;
    }
    std::span<const Point> points() const&& = delete;
    [[nodiscard]] std::span<const FlattenedContour> contours() const& noexcept {
        const std::span<const FlattenedContour> view(contours_.data(), contours_.size());
        return view;
    }
    std::span<const FlattenedContour> contours() const&& = delete;
    // The outline as path verbs and points into `verbs` and `path_points`
    // (cleared first): a move, lines and a close a polygon.
    void outline_path(std::vector<PaintPathVerb>& verbs, std::vector<Point>& path_points) const;

private:
    void stroke_polyline(std::span<const Point> line, bool closed, Point dot_direction);
    void stroke_dashed(std::span<const Point> line, bool closed);
    void segment(Point from, Point to);
    void join(Point vertex, Point before, Point after);
    void cap(Point end, Point outward);
    void dot(Point centre, Point direction);
    void arc(Point centre, Point from, double sweep);
    void close_polygon();

    VectorStrokeShape shape_{};
    std::vector<Point> points_{};
    std::vector<FlattenedContour> contours_{};
    // The polygon being written, then copied into points_ oriented.
    std::vector<Point> polygon_{};
    // One contour without repeated points.
    std::vector<Point> line_{};
    // The dash pieces of one contour: the first, kept back on a closed
    // contour to join it to the last, and the current one.
    std::vector<Point> first_piece_{};
    std::vector<Point> piece_{};
    // The dash lengths a stroke uses: the shape's, or them scaled up to a
    // device pixel.
    std::vector<double> dashes_{};
};

} // namespace gui_forms::detail
