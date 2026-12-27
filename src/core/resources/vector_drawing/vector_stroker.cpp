// VectorStroker (vector_stroker.hpp): a polyline's stroke as positively
// oriented convex polygons whose nonzero union is the stroke.

#include "vector_stroker.hpp"

#include "stxlib/math.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace gui_forms::detail {
namespace {

// Two points closer than this are one: a segment shorter has no direction.
constexpr double coincident = 1e-9;
// The most chords an arc of a half turn is cut into.
constexpr double maximum_half_turn_chords = 128.0;

Point offset_point(const Point origin, const Point direction, const double distance) noexcept {
    const Point moved{origin.x + direction.x * distance, origin.y + direction.y * distance};
    return moved;
}

// The unit direction from `from` to `to`; false when they coincide.
bool unit_direction(const Point from, const Point to, Point& direction) noexcept {
    const double dx = to.x - from.x;
    const double dy = to.y - from.y;
    const double length = stxlib::math::hypot(dx, dy);
    if (!(length > coincident)) {
        return false;
    }
    direction = Point{dx / length, dy / length};
    return true;
}

// The left normal of a unit direction (a quarter turn from x towards y).
Point normal_of(const Point direction) noexcept {
    const Point normal{-direction.y, direction.x};
    return normal;
}

double cross(const Point first, const Point second) noexcept {
    return first.x * second.y - first.y * second.x;
}

double dot_product(const Point first, const Point second) noexcept {
    return first.x * second.x + first.y * second.y;
}

} // namespace

void VectorStroker::close_polygon() {
    const std::size_t count = polygon_.size();
    if (count < 3U) {
        polygon_.clear();
        return;
    }
    // Twice the signed area, by the shoelace formula.
    double area = 0.0;
    for (std::size_t index = 0U; index < count; ++index) {
        const Point from = polygon_[index];
        const Point to = polygon_[index + 1U < count ? index + 1U : 0U];
        area += from.x * to.y - to.x * from.y;
    }
    if (!(std::fabs(area) > coincident * coincident)) {
        polygon_.clear();
        return;
    }
    if (area < 0.0) {
        std::reverse(polygon_.begin(), polygon_.end());
    }
    points_.insert(points_.end(), polygon_.begin(), polygon_.end());
    contours_.push_back(FlattenedContour{points_.size(), true});
    polygon_.clear();
}

void VectorStroker::arc(const Point centre, const Point from, const double sweep) {
    // The chord of an arc of radius r over angle a lies r (1 - cos(a / 2))
    // from it: the widest angle within the tolerance, and never past a
    // quarter of a half turn, so a round join or cap of a thin stroke (whose
    // radius is near the tolerance) keeps its apex and never flattens to
    // its chord, the bevel.
    const double radius = shape_.half_width;
    const double ratio = std::clamp(1.0 - shape_.tolerance / radius, -1.0, 1.0);
    const double within = std::min(2.0 * stxlib::math::acos(ratio), std::numbers::pi / 4.0);
    const double widest = std::max(within, std::numbers::pi / maximum_half_turn_chords);
    const double chords = std::min(std::ceil(std::fabs(sweep) / widest), 2.0 * maximum_half_turn_chords);
    const std::size_t steps = static_cast<std::size_t>(std::max(chords, 1.0));
    const double start = stxlib::math::atan2(from.y, from.x);
    for (std::size_t step = 0U; step <= steps; ++step) {
        const double angle = start + sweep * static_cast<double>(step) / static_cast<double>(steps);
        polygon_.push_back(Point{centre.x + radius * stxlib::math::cos(angle), centre.y + radius * stxlib::math::sin(angle)});
    }
}

void VectorStroker::segment(const Point from, const Point to) {
    Point direction{};
    if (!unit_direction(from, to, direction)) {
        return;
    }
    const Point normal = normal_of(direction);
    const double half = shape_.half_width;
    polygon_.push_back(offset_point(from, normal, half));
    polygon_.push_back(offset_point(to, normal, half));
    polygon_.push_back(offset_point(to, normal, -half));
    polygon_.push_back(offset_point(from, normal, -half));
    close_polygon();
}

void VectorStroker::join(const Point vertex, const Point before, const Point after) {
    Point incoming{};
    Point outgoing{};
    if (!unit_direction(before, vertex, incoming) || !unit_direction(vertex, after, outgoing)) {
        return;
    }
    const double turn = cross(incoming, outgoing);
    const double along = dot_product(incoming, outgoing);
    // Straight on: the segments' quadrilaterals meet edge to edge.
    if (std::fabs(turn) <= coincident && along > 0.0) {
        return;
    }
    // The outer side: away from the turn. A left turn (positive cross) opens
    // the right side.
    const double side = turn > 0.0 ? -1.0 : 1.0;
    const Point normal_in = normal_of(incoming);
    const Point normal_out = normal_of(outgoing);
    const double half = shape_.half_width;
    const Point outer_in = offset_point(vertex, normal_in, side * half);
    const Point outer_out = offset_point(vertex, normal_out, side * half);
    if (shape_.join == stx_svg::LineJoin::round) {
        const Point from{side * normal_in.x * half, side * normal_in.y * half};
        const Point to{side * normal_out.x * half, side * normal_out.y * half};
        // The short way round, which is the outer side; a full reversal
        // goes round the way the path was heading.
        double sweep = stxlib::math::atan2(cross(from, to), dot_product(from, to));
        if (std::fabs(turn) <= coincident) {
            sweep = -side * std::numbers::pi;
        }
        polygon_.push_back(vertex);
        arc(vertex, from, sweep);
        close_polygon();
        return;
    }
    polygon_.push_back(vertex);
    polygon_.push_back(outer_in);
    if (shape_.join == stx_svg::LineJoin::miter) {
        // The miter's length over the width is 1 / sin(theta / 2), theta the
        // angle between the segments: 2 / |n_in + n_out|.
        const Point sum{normal_in.x + normal_out.x, normal_in.y + normal_out.y};
        const double sum_length = stxlib::math::hypot(sum.x, sum.y);
        const double ratio = sum_length > coincident ? 2.0 / sum_length : shape_.miter_limit + 1.0;
        if (ratio <= shape_.miter_limit) {
            const Point bisector{side * sum.x / sum_length, side * sum.y / sum_length};
            polygon_.push_back(offset_point(vertex, bisector, half * ratio));
        }
    }
    polygon_.push_back(outer_out);
    close_polygon();
}

void VectorStroker::cap(const Point end, const Point outward) {
    const double half = shape_.half_width;
    const Point normal = normal_of(outward);
    if (shape_.cap == stx_svg::LineCap::square) {
        polygon_.push_back(offset_point(end, normal, half));
        polygon_.push_back(offset_point(offset_point(end, normal, half), outward, half));
        polygon_.push_back(offset_point(offset_point(end, normal, -half), outward, half));
        polygon_.push_back(offset_point(end, normal, -half));
        close_polygon();
        return;
    }
    if (shape_.cap == stx_svg::LineCap::round) {
        // From the left normal through the outward direction to the right:
        // a quarter turn back from the normal is the outward direction.
        const Point from{normal.x * half, normal.y * half};
        arc(end, from, -std::numbers::pi);
        close_polygon();
    }
}

void VectorStroker::dot(const Point centre, const Point direction) {
    const double half = shape_.half_width;
    if (shape_.cap == stx_svg::LineCap::round) {
        arc(centre, Point{half, 0.0}, 2.0 * std::numbers::pi);
        // The arc's last point repeats its first.
        polygon_.pop_back();
        close_polygon();
        return;
    }
    if (shape_.cap == stx_svg::LineCap::square) {
        const Point normal = normal_of(direction);
        const Point back = offset_point(centre, direction, -half);
        const Point ahead = offset_point(centre, direction, half);
        polygon_.push_back(offset_point(back, normal, half));
        polygon_.push_back(offset_point(ahead, normal, half));
        polygon_.push_back(offset_point(ahead, normal, -half));
        polygon_.push_back(offset_point(back, normal, -half));
        close_polygon();
    }
}

void VectorStroker::stroke_polyline(const std::span<const Point> line, const bool closed, const Point dot_direction) {
    const std::size_t count = line.size();
    if (count == 0U) {
        return;
    }
    if (count == 1U) {
        dot(line[0], dot_direction);
        return;
    }
    const std::size_t segments = closed ? count : count - 1U;
    for (std::size_t index = 0U; index < segments; ++index) {
        segment(line[index], line[(index + 1U) % count]);
    }
    for (std::size_t index = 1U; index + 1U < count; ++index) {
        join(line[index], line[index - 1U], line[index + 1U]);
    }
    if (closed) {
        join(line[count - 1U], line[count - 2U], line[0]);
        join(line[0], line[count - 1U], line[1]);
        return;
    }
    Point start_out{};
    Point end_out{};
    if (unit_direction(line[1], line[0], start_out)) {
        cap(line[0], start_out);
    }
    if (unit_direction(line[count - 2U], line[count - 1U], end_out)) {
        cap(line[count - 1U], end_out);
    }
}

void VectorStroker::stroke_dashed(const std::span<const Point> line, const bool closed) {
    const std::span<const double> dashes = shape_.dashes;
    double pattern = 0.0;
    for (const double dash : dashes) {
        pattern += dash;
    }
    // The dash state at the contour's start.
    double phase = shape_.dash_offset - pattern * std::floor(shape_.dash_offset / pattern);
    std::size_t dash = 0U;
    while (phase >= dashes[dash]) {
        phase -= dashes[dash];
        dash = (dash + 1U) % dashes.size();
    }
    const bool starts_on = (dash % 2U) == 0U;
    bool holding_first = closed && starts_on;
    bool first_done = false;
    first_piece_.clear();
    piece_.clear();
    const std::size_t count = line.size();
    const std::size_t segments = closed ? count : count - 1U;
    Point direction{1.0, 0.0};
    for (std::size_t index = 0U; index < segments; ++index) {
        const Point from = line[index];
        const Point to = line[(index + 1U) % count];
        const double length = stxlib::math::hypot(to.x - from.x, to.y - from.y);
        if (!unit_direction(from, to, direction)) {
            continue;
        }
        double at = 0.0;
        while (at < length) {
            const double piece_length = std::min(dashes[dash] - phase, length - at);
            const bool on = (dash % 2U) == 0U;
            if (on) {
                const Point start = offset_point(from, direction, at);
                if (piece_.empty()) {
                    piece_.push_back(start);
                }
                // A zero-length dash stays one point: a dot, capped.
                const Point reached = offset_point(from, direction, at + piece_length);
                const bool moved =
                    stxlib::math::hypot(reached.x - piece_.back().x, reached.y - piece_.back().y) > coincident;
                if (moved) {
                    piece_.push_back(reached);
                }
            }
            at += piece_length;
            phase += piece_length;
            if (phase < dashes[dash]) {
                continue;
            }
            // The dash ends here: an "on" piece is done.
            if (on) {
                if (holding_first && !first_done) {
                    first_piece_.swap(piece_);
                    first_done = true;
                } else {
                    stroke_polyline(piece_, false, direction);
                }
                piece_.clear();
            }
            phase = 0.0;
            dash = (dash + 1U) % dashes.size();
        }
    }
    // A closed contour that one dash covers whole is stroked closed.
    if (holding_first && !first_done && !piece_.empty()) {
        piece_.clear();
        stroke_polyline(line, true, direction);
        return;
    }
    // A dash still on at the end of a closed contour that began on runs
    // through the start: it and the first piece are one.
    if (holding_first && !piece_.empty()) {
        const std::size_t skip = !first_piece_.empty() ? 1U : 0U;
        piece_.insert(piece_.end(), first_piece_.begin() + static_cast<std::ptrdiff_t>(skip), first_piece_.end());
        first_piece_.clear();
    }
    if (!piece_.empty()) {
        stroke_polyline(piece_, false, direction);
    }
    if (!first_piece_.empty()) {
        stroke_polyline(first_piece_, false, direction);
    }
}

void VectorStroker::stroke(const std::span<const Point> points, const std::span<const FlattenedContour> contours,
                           const VectorStrokeShape& shape) {
    shape_ = shape;
    points_.clear();
    contours_.clear();
    polygon_.clear();
    if (!(shape_.half_width > 0.0) || !std::isfinite(shape_.half_width)) {
        return;
    }
    if (!(shape_.tolerance > 0.0)) {
        shape_.tolerance = shape_.half_width * 0.01;
    }
    shape_.miter_limit = std::max(shape_.miter_limit, 1.0);
    double pattern = 0.0;
    bool dash_lengths_valid = true;
    for (const double dash : shape_.dashes) {
        pattern += dash;
        dash_lengths_valid = dash_lengths_valid && dash >= 0.0 && std::isfinite(dash);
    }
    bool dashed = !shape_.dashes.empty() && pattern > 0.0 && dash_lengths_valid && std::isfinite(pattern);
    coverage_scale_ = 1.0;
    // A pattern shorter than a device pixel is a continuous line at its
    // duty's coverage: stroked solid, so the work is the contour's, not one
    // piece per authored dash. The duty counts the dashes the walk turns on
    // (even indices, as stroke_dashed's parity reads them), each with the
    // width its round or square caps add (half the width at either end), so
    // a pattern of zero-length dots keeps its dots' coverage.
    if (dashed && shape_.device_pixel > pattern && std::isfinite(shape_.device_pixel)) {
        const bool capped = shape_.cap != stx_svg::LineCap::butt;
        const double cap_extension = capped ? shape_.half_width * 2.0 : 0.0;
        double on = 0.0;
        for (std::size_t index = 0U; index < shape_.dashes.size(); index += 2U) {
            on += shape_.dashes[index] + cap_extension;
        }
        coverage_scale_ = std::clamp(on / pattern, 0.0, 1.0);
        dashed = false;
    }
    std::size_t start = 0U;
    for (const FlattenedContour& contour : contours) {
        const std::size_t end = std::min(contour.end, points.size());
        line_.clear();
        for (std::size_t index = start; index < end; ++index) {
            const Point point = points[index];
            const bool repeated = !line_.empty() && stxlib::math::hypot(point.x - line_.back().x,
                                                                        point.y - line_.back().y) <= coincident;
            if (!repeated) {
                line_.push_back(point);
            }
        }
        start = end;
        // A closed contour repeats its start last: dropped, the closing
        // segment is implied.
        if (contour.closed && line_.size() > 1U &&
            stxlib::math::hypot(line_.back().x - line_.front().x, line_.back().y - line_.front().y) <= coincident) {
            line_.pop_back();
        }
        if (line_.empty()) {
            continue;
        }
        const bool closed = contour.closed && line_.size() > 2U;
        if (dashed && line_.size() > 1U) {
            stroke_dashed(line_, closed);
            continue;
        }
        stroke_polyline(line_, closed, Point{1.0, 0.0});
    }
}

void VectorStroker::outline_path(std::vector<PaintPathVerb>& verbs, std::vector<Point>& path_points) const {
    verbs.clear();
    path_points.clear();
    std::size_t start = 0U;
    for (const FlattenedContour& contour : contours_) {
        for (std::size_t index = start; index < contour.end; ++index) {
            verbs.push_back(index == start ? PaintPathVerb::move_to : PaintPathVerb::line_to);
            path_points.push_back(points_[index]);
        }
        verbs.push_back(PaintPathVerb::close);
        start = contour.end;
    }
}

} // namespace gui_forms::detail
