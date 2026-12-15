// Part shapes (T2 plan, phase E8): signed distances, inside tests, pixel
// coverage and hit regions.

#include "gui_forms/engine/part_shape/part_shape.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stxlib/optional.hpp>

// The same inputs give the same distances and coverage on every host: no
// fused multiply-add (T2 plan, "Numerics"); sqrt is exact in IEEE 754.
// Only in the reference arithmetic (GUI_FORMS_REFERENCE_ARITHMETIC, owner
// 2026-11-16): deployment builds leave contraction on (CMakeLists.txt,
// "Floating-point contraction").
#if defined(__clang__) && defined(GUI_FORMS_REFERENCE_ARITHMETIC)
#pragma clang fp contract(off)
#endif

namespace gui_forms {

PartCornerRadii part_corner_radii(PartShape shape, Rect box) noexcept {
    const double half = std::min(box.width, box.height) * 0.5;
    const bool across = box.width >= box.height;
    // Square corners: the count sentinel's and the fallback's radii.
    const PartCornerRadii square{};
    switch (shape.kind) {
    case PartShapeKind::rounded_rectangle: {
        if (shape.per_corner) {
            const PartCornerRadii each{std::clamp(shape.corners.top_left, 0.0, half),
                                       std::clamp(shape.corners.top_right, 0.0, half),
                                       std::clamp(shape.corners.bottom_right, 0.0, half),
                                       std::clamp(shape.corners.bottom_left, 0.0, half)};
            return each;
        }
        const double radius = std::clamp(shape.corner_radius, 0.0, half);
        const PartCornerRadii rounded{radius, radius, radius, radius};
        return rounded;
    }
    case PartShapeKind::pill:
    case PartShapeKind::circle: {
        const PartCornerRadii round_ends{half, half, half, half};
        return round_ends;
    }
    case PartShapeKind::cap_start: {
        // The start is the left of a box lying across, the top of one
        // standing upright.
        const PartCornerRadii start =
            across ? PartCornerRadii{half, 0.0, 0.0, half} : PartCornerRadii{half, half, 0.0, 0.0};
        return start;
    }
    case PartShapeKind::cap_end: {
        const PartCornerRadii end =
            across ? PartCornerRadii{0.0, half, half, 0.0} : PartCornerRadii{0.0, 0.0, half, half};
        return end;
    }
    case PartShapeKind::count:
        // The count sentinel is no shape.
        return square;
    }
    // A kind outside the enumeration has square corners.
    return square;
}

double shape_signed_distance(PartShape shape, Rect box, Point point) noexcept {
    const double centre_x = box.x + box.width * 0.5;
    const double centre_y = box.y + box.height * 0.5;
    const double dx = point.x - centre_x;
    const double dy = point.y - centre_y;
    if (shape.kind == PartShapeKind::circle) {
        const double radius = std::min(box.width, box.height) * 0.5;
        const double distance = std::sqrt(dx * dx + dy * dy) - radius;
        return distance;
    }
    // The radius of the corner whose quadrant holds the point.
    const PartCornerRadii radii = part_corner_radii(shape, box);
    double radius = 0.0;
    if (dx < 0.0) {
        radius = dy < 0.0 ? radii.top_left : radii.bottom_left;
    } else {
        radius = dy < 0.0 ? radii.top_right : radii.bottom_right;
    }
    // A rounded box's distance: the point's offset beyond the inner
    // rectangle whose corners are the arcs' centres.
    const double qx = std::fabs(dx) - (box.width * 0.5 - radius);
    const double qy = std::fabs(dy) - (box.height * 0.5 - radius);
    const double outside_x = std::max(qx, 0.0);
    const double outside_y = std::max(qy, 0.0);
    const double outside = std::sqrt(outside_x * outside_x + outside_y * outside_y);
    const double inside = std::min(std::max(qx, qy), 0.0);
    const double distance = outside + inside - radius;
    return distance;
}

bool shape_contains(PartShape shape, Rect box, Point point) noexcept {
    if (!(point.x >= box.x && point.x < box.x + box.width && point.y >= box.y && point.y < box.y + box.height)) {
        return false;
    }
    const bool inside = shape_signed_distance(shape, box, point) <= 0.0;
    return inside;
}

double shape_coverage(PartShape shape, Rect box, double scale, std::int64_t x, std::int64_t y) noexcept {
    const Point centre{(static_cast<double>(x) + 0.5) / scale, (static_cast<double>(y) + 0.5) / scale};
    const double device_distance = shape_signed_distance(shape, box, centre) * scale;
    const double coverage = std::clamp(0.5 - device_distance, 0.0, 1.0);
    return coverage;
}

namespace {

// `extent` grown about its centre to `least` where it is shorter: the
// start moved back by half the shortfall.
double grown_start(double start, double extent, double least) noexcept {
    const double shortfall = std::max(least - extent, 0.0);
    const double moved = start - shortfall * 0.5;
    return moved;
}

bool rect_holds(Rect rect, Point point) noexcept {
    const bool inside =
        point.x >= rect.x && point.x < rect.x + rect.width && point.y >= rect.y && point.y < rect.y + rect.height;
    return inside;
}

// The distance from `point` to `rect`, 0 inside it.
double distance_to_rect(Rect rect, Point point) noexcept {
    const double across = std::max({rect.x - point.x, 0.0, point.x - (rect.x + rect.width)});
    const double down = std::max({rect.y - point.y, 0.0, point.y - (rect.y + rect.height)});
    const double distance = std::sqrt(across * across + down * down);
    return distance;
}

Point rect_centre(Rect rect) noexcept {
    const Point centre{rect.x + rect.width * 0.5, rect.y + rect.height * 0.5};
    return centre;
}

bool undersized(Rect bounds) noexcept {
    const bool small = bounds.width < minimum_hit_target || bounds.height < minimum_hit_target;
    return small;
}

} // namespace

Rect grown_hit_bounds(const HitTarget& target) noexcept {
    const double reach = std::isfinite(target.reach) ? std::max(target.reach, 0.0) : 0.0;
    const Rect reached{target.bounds.x - reach, target.bounds.y - reach, target.bounds.width + reach * 2.0,
                       target.bounds.height + reach * 2.0};
    const double width = std::max(reached.width, minimum_hit_target);
    const double height = std::max(reached.height, minimum_hit_target);
    const Rect grown{grown_start(reached.x, reached.width, minimum_hit_target),
                     grown_start(reached.y, reached.height, minimum_hit_target), width, height};
    return grown;
}

bool hit_target_paints(const HitTarget& target, Point point) noexcept {
    if (!rect_holds(target.bounds, point)) {
        return false;
    }
    const bool painted = shape_contains(target.shape, target.bounds, point);
    return painted;
}

stxlib::Optional<double> hit_target_reach(const HitTarget& target, Rect room, Point point) noexcept {
    if (!rect_holds(room, point) || !rect_holds(grown_hit_bounds(target), point)) {
        return stxlib::Optional<double>::none();
    }
    const double distance = distance_to_rect(target.bounds, point);
    return stxlib::Optional<double>::of(distance);
}

stxlib::Optional<std::size_t> partition_hit(std::span<const HitTarget> targets, Rect room, Point point) noexcept {
    if (targets.size() > maximum_hit_targets) {
        return stxlib::Optional<std::size_t>::none();
    }
    // Painted bounds win, the topmost first.
    for (std::size_t index = 0U; index < targets.size(); ++index) {
        if (hit_target_paints(targets[index], point)) {
            return stxlib::Optional<std::size_t>::of(index);
        }
    }
    // Unclaimed space: the nearest grown region, the topmost at a tie (a
    // strictly smaller distance replaces the choice).
    stxlib::Optional<std::size_t> chosen = stxlib::Optional<std::size_t>::none();
    double nearest = 0.0;
    for (std::size_t index = 0U; index < targets.size(); ++index) {
        const stxlib::Optional<double> reach = hit_target_reach(targets[index], room, point);
        const double* const distance = reach.value();
        if (distance == nullptr) {
            continue;
        }
        if (chosen.absent() || *distance < nearest) {
            chosen = stxlib::Optional<std::size_t>::of(index);
            nearest = *distance;
        }
    }
    return chosen;
}

bool hit_target_meets_minimum(std::span<const HitTarget> targets, std::size_t index) noexcept {
    if (index >= targets.size()) {
        return false;
    }
    const Rect bounds = targets[index].bounds;
    if (!undersized(bounds)) {
        return true;
    }
    const double radius = minimum_hit_target * 0.5;
    const Point centre = rect_centre(bounds);
    for (std::size_t other = 0U; other < targets.size(); ++other) {
        if (other == index) {
            continue;
        }
        const Rect neighbour = targets[other].bounds;
        // The circle crosses the neighbour's bounds.
        if (distance_to_rect(neighbour, centre) < radius) {
            return false;
        }
        // Two undersized targets' circles overlap.
        if (undersized(neighbour)) {
            const Point far = rect_centre(neighbour);
            const double across = far.x - centre.x;
            const double down = far.y - centre.y;
            if (std::sqrt(across * across + down * down) < radius * 2.0) {
                return false;
            }
        }
    }
    return true;
}

bool part_hit(const PartHitRegion& region, Point point) noexcept {
    const HitTarget target{region.bounds, region.shape, 0.0};
    if (hit_target_paints(target, point)) {
        return true;
    }
    const bool in_growth = rect_holds(grown_hit_bounds(target), point);
    return in_growth;
}

} // namespace gui_forms
