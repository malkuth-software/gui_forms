// The stroker (stroke_outline.hpp).

#include "stroke_outline.hpp"

#include <stxlib/math.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace gui_forms::graphics::detail {
namespace {

constexpr double pi = 3.14159265358979323846;

[[nodiscard]] Point plus(Point a, Point b) noexcept { return Point{a.x + b.x, a.y + b.y}; }
[[nodiscard]] Point minus(Point a, Point b) noexcept { return Point{a.x - b.x, a.y - b.y}; }
[[nodiscard]] Point times(Point a, double k) noexcept { return Point{a.x * k, a.y * k}; }
[[nodiscard]] double cross(Point a, Point b) noexcept { return a.x * b.y - a.y * b.x; }

// Builds one polygon, then closes it wound positively.
class PieceWriter final {
public:
    explicit PieceWriter(Polygons& outline) noexcept : outline_(outline), start_(outline.points.count()) {}

    void add(Point point) noexcept {
        if (failed_) {
            return;
        }
        failed_ = outline_.points.push_copy(point).failed();
    }

    // Ends the piece; one of fewer than three points is dropped.
    [[nodiscard]] bool finish() noexcept {
        if (failed_) {
            return false;
        }
        const std::size_t end = outline_.points.count();
        if (end - start_ < 3U) {
            outline_.points.truncate(start_);
            return true;
        }
        double area = 0.0;
        for (std::size_t index = start_; index < end; ++index) {
            const Point from = outline_.points[index];
            // index: start_ <= index < end <= points.count(), the piece's own range.
            const Point to = outline_.points[index + 1U == end ? start_ : index + 1U];
            area += cross(from, to);
        }
        if (area < 0.0) {
            // index: start_ <= end <= points.count(), the piece's own range.
            std::reverse(outline_.points.begin() + start_, outline_.points.begin() + end);
        }
        if (area == 0.0) {
            outline_.points.truncate(start_);
            return true;
        }
        return outline_.ends.push_copy(static_cast<std::uint32_t>(end)).succeeded();
    }

private:
    Polygons& outline_;
    std::size_t start_{};
    bool failed_{};
};

// Chords for a full circle of `radius` within `tolerance`.
[[nodiscard]] std::size_t circle_steps(double radius, double tolerance) noexcept {
    if (!(radius > tolerance)) {
        return 8U;
    }
    const double half_angle = stxlib::math::acos(1.0 - tolerance / radius);
    const double steps = std::ceil(pi / half_angle);
    return static_cast<std::size_t>(std::clamp(steps, 8.0, 256.0));
}

[[nodiscard]] bool add_disc(Point centre, double radius, double tolerance, Polygons& outline) noexcept {
    PieceWriter piece(outline);
    const std::size_t steps = circle_steps(radius, tolerance);
    for (std::size_t step = 0U; step < steps; ++step) {
        const double angle = 2.0 * pi * static_cast<double>(step) / static_cast<double>(steps);
        piece.add(Point{centre.x + radius * stxlib::math::cos(angle), centre.y + radius * stxlib::math::sin(angle)});
    }
    return piece.finish();
}

// The unit normal of the segment from `from` to `to` (left of it on a y-down
// surface), or none for a point.
[[nodiscard]] bool unit_normal(Point from, Point to, Point& normal) noexcept {
    const Point along = minus(to, from);
    const double length = stxlib::math::hypot(along.x, along.y);
    if (!(length > 1e-12)) {
        return false;
    }
    normal = Point{-along.y / length, along.x / length};
    return true;
}

// The join at `corner` between the segment arriving with normal `in` and
// the one leaving with normal `out`.
[[nodiscard]] bool add_join(Point corner, Point in, Point out, const GraphicsStroke& stroke, double tolerance,
                            Polygons& outline) noexcept {
    const double half = stroke.width * 0.5;
    const double turn = cross(in, out);
    if (std::fabs(turn) < 1e-12 && in.x * out.x + in.y * out.y > 0.0) {
        return true; // straight on
    }
    if (stroke.join == StrokeJoin::round) {
        return add_disc(corner, half, tolerance, outline);
    }
    // The outer side is the one the path turns away from.
    const double side = turn > 0.0 ? -1.0 : 1.0;
    const Point first = plus(corner, times(in, half * side));
    const Point second = plus(corner, times(out, half * side));
    PieceWriter piece(outline);
    piece.add(corner);
    piece.add(first);
    if (stroke.join == StrokeJoin::miter) {
        // The miter tip lies along the normals' bisector at half / cos(theta/2).
        const Point bisector = plus(in, out);
        const double bisector_length = stxlib::math::hypot(bisector.x, bisector.y);
        if (bisector_length > 1e-12) {
            const double cosine_half = bisector_length * 0.5;
            const double miter_ratio = 1.0 / cosine_half;
            if (miter_ratio <= stroke.miter_limit) {
                const Point tip = plus(corner, times(bisector, side * half / (bisector_length * cosine_half)));
                piece.add(tip);
            }
        }
    }
    piece.add(second);
    return piece.finish();
}

[[nodiscard]] bool add_segment(Point from, Point to, Point normal, double half, double start_extension,
                               double end_extension, Polygons& outline) noexcept {
    const Point along{normal.y, -normal.x};
    const Point start = minus(from, times(along, start_extension));
    const Point end = plus(to, times(along, end_extension));
    PieceWriter piece(outline);
    piece.add(plus(start, times(normal, half)));
    piece.add(plus(end, times(normal, half)));
    piece.add(minus(end, times(normal, half)));
    piece.add(minus(start, times(normal, half)));
    return piece.finish();
}

} // namespace

bool append_fill_outline(std::span<const Point> points, std::span<const FlattenedContour> contours,
                         Polygons& outline) noexcept {
    std::size_t start = 0U;
    for (const FlattenedContour& contour : contours) {
        const std::size_t end = std::min(contour.end, points.size());
        if (end >= start + 3U) {
            for (std::size_t index = start; index < end; ++index) {
                if (outline.points.push_copy(points[index]).failed()) {
                    return false;
                }
            }
            if (outline.ends.push_copy(static_cast<std::uint32_t>(outline.points.count())).failed()) {
                return false;
            }
        }
        start = end;
    }
    return true;
}

bool append_stroke_outline(std::span<const Point> points, std::span<const FlattenedContour> contours,
                           const GraphicsStroke& stroke, double tolerance, Polygons& outline) noexcept {
    const double half = stroke.width * 0.5;
    if (!(half > 0.0)) {
        return true;
    }
    std::size_t start = 0U;
    for (const FlattenedContour& contour : contours) {
        const std::size_t end = std::min(contour.end, points.size());
        const std::span<const Point> run = points.subspan(start, end - start);
        start = end;
        if (run.empty()) {
            continue;
        }
        // The contour's distinct points (repeats would have no direction).
        const std::size_t count = run.size();
        const bool closed = contour.closed && count > 2U;
        std::size_t segments = closed ? count : count - 1U;
        if (segments == 0U) {
            if (stroke.cap == StrokeCap::round && !add_disc(run[0], half, tolerance, outline)) {
                return false;
            }
            continue;
        }
        bool have_previous = false;
        Point previous_normal{};
        Point first_normal{};
        bool have_first = false;
        for (std::size_t segment = 0U; segment < segments; ++segment) {
            const Point from = run[segment];
            const Point to = run[(segment + 1U) % count];
            Point normal{};
            if (!unit_normal(from, to, normal)) {
                continue;
            }
            const bool first_segment = !have_first;
            const bool last_segment = segment + 1U == segments;
            const double square = stroke.cap == StrokeCap::square ? half : 0.0;
            const double start_extension = !closed && first_segment ? square : 0.0;
            const double end_extension = !closed && last_segment ? square : 0.0;
            if (!add_segment(from, to, normal, half, start_extension, end_extension, outline)) {
                return false;
            }
            if (have_previous && !add_join(from, previous_normal, normal, stroke, tolerance, outline)) {
                return false;
            }
            if (!have_first) {
                first_normal = normal;
                have_first = true;
            }
            previous_normal = normal;
            have_previous = true;
        }
        if (!have_first) {
            continue;
        }
        if (closed) {
            if (!add_join(run[0], previous_normal, first_normal, stroke, tolerance, outline)) {
                return false;
            }
            continue;
        }
        if (stroke.cap == StrokeCap::round) {
            // index: count > 0: run[0] began the first segment.
            if (!add_disc(run[0], half, tolerance, outline) || !add_disc(run[count - 1U], half, tolerance, outline)) {
                return false;
            }
        }
    }
    return true;
}

} // namespace gui_forms::graphics::detail
