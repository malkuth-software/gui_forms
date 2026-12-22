// Part shapes (T2 plan, phase E8): signed distances, inside tests, pixel
// coverage and hit regions.

#include "gui_forms/engine/part_shape/part_shape.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stxlib/optional.hpp>
#include <stxlib/tracing_marks.hpp>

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

STXLIB_UNTRACED double shape_signed_distance(PartShape shape, Rect box, Point point) noexcept {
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

bool rect_holds(Rect rect, Point point) noexcept {
    const bool inside =
        point.x >= rect.x && point.x < rect.x + rect.width && point.y >= rect.y && point.y < rect.y + rect.height;
    return inside;
}

bool empty_box(Rect box) noexcept {
    const bool empty = !(box.width > 0.0) || !(box.height > 0.0);
    return empty;
}

bool contains_box(Rect outer, Rect inner) noexcept {
    const bool inside = inner.x >= outer.x && inner.y >= outer.y && inner.x + inner.width <= outer.x + outer.width &&
                        inner.y + inner.height <= outer.y + outer.height;
    return inside;
}

// Whether two boxes are one another's part: one holds the other.
bool part_of_one_another(Rect first, Rect second) noexcept {
    const bool nested = contains_box(first, second) || contains_box(second, first);
    return nested;
}

// `rect` cut to `room`; an empty rectangle at the nearer corner where they
// do not meet.
Rect cut_to(Rect rect, Rect room) noexcept {
    const double left = std::max(rect.x, room.x);
    const double top = std::max(rect.y, room.y);
    const double right = std::max(left, std::min(rect.x + rect.width, room.x + room.width));
    const double bottom = std::max(top, std::min(rect.y + rect.height, room.y + room.height));
    const Rect cut{left, top, right - left, bottom - top};
    return cut;
}

// The squared distance from `point` to `rect`: dx = max(0, L - x, x - R),
// dy likewise, dx² + dy². No square root is taken.
double squared_distance_to_rect(Rect rect, Point point) noexcept {
    const double across = std::max({rect.x - point.x, 0.0, point.x - (rect.x + rect.width)});
    const double down = std::max({rect.y - point.y, 0.0, point.y - (rect.y + rect.height)});
    const double squared = across * across + down * down;
    return squared;
}

double squared_distance_to_centre(Rect rect, Point point) noexcept {
    const double across = point.x - (rect.x + rect.width * 0.5);
    const double down = point.y - (rect.y + rect.height * 0.5);
    const double squared = across * across + down * down;
    return squared;
}

Point rect_centre(Rect rect) noexcept {
    const Point centre{rect.x + rect.width * 0.5, rect.y + rect.height * 0.5};
    return centre;
}

// How far inside a region a spacing circle must reach to touch it: a
// circle that only meets an edge does not.
constexpr double spacing_tolerance = 1e-9;
// The step the touch region of a target is probed in along each side
// (assign_hit_regions), in the targets' units.
constexpr double region_probe_step = 0.25;

// The padding a target owns: owned_hit_padding on each axis, or its
// authored reach where that is wider.
Size owned_padding(const HitTarget& target) noexcept {
    const double reach = std::isfinite(target.reach) ? std::max(target.reach, 0.0) : 0.0;
    const Size padding = owned_hit_padding(target.bounds);
    const Size owned{std::max(padding.width, reach), std::max(padding.height, reach)};
    return owned;
}

Rect padded_box(const HitTarget& target) noexcept {
    const Size padding = owned_padding(target);
    const Rect box = target.bounds;
    const Rect padded{box.x - padding.width, box.y - padding.height, box.width + padding.width * 2.0,
                      box.height + padding.height * 2.0};
    return padded;
}

// Whether a target listed above `index` covers its whole box: every point
// of it is the cover's direct hit, so it takes no touch.
bool covered_from_above(std::span<const HitTarget> targets, std::size_t index) noexcept {
    const Rect box = targets[index].bounds;
    for (std::size_t above = 0U; above < index; ++above) {
        const Rect cover = targets[above].bounds;
        if (!empty_box(cover) && contains_box(cover, box)) {
            return true;
        }
    }
    return false;
}

// What the selection reads of a target: its padded box and kind (the
// region's `effective` is probed only by assign_hit_regions).
HitRegion selection_region(std::span<const HitTarget> targets, std::size_t index) noexcept {
    HitRegion region{};
    const Rect box = targets[index].bounds;
    if (empty_box(box) || !box.finite() || covered_from_above(targets, index)) {
        region.kind = HitRegionKind::hidden;
        return region;
    }
    region.kind = hit_target_small(box) ? HitRegionKind::small : HitRegionKind::larger;
    region.padded = padded_box(targets[index]);
    return region;
}

// The topmost target painting `point`: a direct hit, for a click and a
// touch alike.
stxlib::Optional<std::size_t> direct_hit(std::span<const HitTarget> targets, Point point) noexcept {
    for (std::size_t index = 0U; index < targets.size(); ++index) {
        if (hit_target_paints(targets[index], point)) {
            return stxlib::Optional<std::size_t>::of(index);
        }
    }
    return stxlib::Optional<std::size_t>::none();
}

// The click partition: a direct hit, else the nearest authored reach.
stxlib::Optional<std::size_t> click_hit(std::span<const HitTarget> targets, Point point) noexcept {
    const stxlib::Optional<std::size_t> direct = direct_hit(targets, point);
    if (direct.present()) {
        return direct;
    }
    stxlib::Optional<std::size_t> chosen = stxlib::Optional<std::size_t>::none();
    double nearest = 0.0;
    for (std::size_t index = 0U; index < targets.size(); ++index) {
        const HitTarget& target = targets[index];
        if (!(target.reach > 0.0) || !rect_holds(grown_hit_bounds(target), point)) {
            continue;
        }
        const double distance = squared_distance_to_rect(target.bounds, point);
        if (chosen.absent() || distance < nearest) {
            chosen = stxlib::Optional<std::size_t>::of(index);
            nearest = distance;
        }
    }
    return chosen;
}

// Whether `point` lies in `rect` or on its edge: the padded box includes
// its outer edges (a point exactly a padding away is still a candidate).
bool rect_closed_holds(Rect rect, Point point) noexcept {
    const bool inside =
        point.x >= rect.x && point.x <= rect.x + rect.width && point.y >= rect.y && point.y <= rect.y + rect.height;
    return inside;
}

// The fixed-point unit of the grown size: 1/1024 of a layout unit.
constexpr double grown_size_unit = 1024.0;

// The touch selection by `scorer` among the targets whose padded box holds
// `point`: the largest pull; at a tie the drawn box nearer the point
// (squared distance, 0 inside), then the smaller drawn box, then the
// topmost. `regions` is laid out, or empty to work each region out on
// demand.
TouchSelection scored_hit(std::span<const HitTarget> targets, std::span<const HitRegion> regions, Point point,
                          TouchScorer scorer) noexcept {
    TouchSelection selection{};
    double best = 0.0;
    double best_distance = 0.0;
    double best_area = 0.0;
    double sum = 0.0;
    for (std::size_t index = 0U; index < targets.size(); ++index) {
        const HitRegion region = regions.empty() ? selection_region(targets, index) : regions[index];
        if (region.kind == HitRegionKind::hidden || !rect_closed_holds(region.padded, point)) {
            continue;
        }
        const stxlib::Optional<double> score = scorer(targets[index], region, point);
        const double* const value = score.value();
        if (value == nullptr || !std::isfinite(*value) || !(*value > 0.0)) {
            continue;
        }
        ++selection.candidates;
        sum += *value;
        const double distance = squared_distance_to_rect(targets[index].bounds, point);
        const double area = targets[index].bounds.width * targets[index].bounds.height;
        const bool tied = *value == best;
        const bool better = selection.target.absent() || *value > best ||
                            (tied && (distance < best_distance || (distance == best_distance && area < best_area)));
        if (better) {
            selection.target = stxlib::Optional<std::size_t>::of(index);
            best = *value;
            best_distance = distance;
            best_area = area;
        }
    }
    selection.share = sum > 0.0 ? best / sum : 0.0;
    return selection;
}

TouchSelection touch_hit(std::span<const HitTarget> targets, std::span<const HitRegion> regions, Point point,
                         TouchScorer scorer) noexcept {
    if (scorer == nullptr) {
        TouchSelection direct{};
        direct.target = direct_hit(targets, point);
        direct.candidates = direct.target.present() ? 1U : 0U;
        direct.share = direct.target.present() ? 1.0 : 0.0;
        return direct;
    }
    return scored_hit(targets, regions, point, scorer);
}

// How far beyond its edge, along `direction` from `start`, the touch
// selection keeps choosing `index`, at most `limit`, in region_probe_step
// steps, inside `room`.
double probed_reach(std::span<const HitTarget> targets, std::span<const HitRegion> regions, std::size_t index,
                    Point start, Point direction, double limit, Rect room) noexcept {
    double reached = 0.0;
    for (std::size_t count = 1U; region_probe_step * static_cast<double>(count) <= limit + spacing_tolerance;
         ++count) {
        const double step = region_probe_step * static_cast<double>(count);
        // Just inside the probed span: a box's right and bottom edges are
        // outside it.
        const double along = step - region_probe_step * 0.5;
        const Point probe{start.x + direction.x * along, start.y + direction.y * along};
        if (!rect_holds(room, probe)) {
            break;
        }
        const stxlib::Optional<std::size_t> chosen = touch_hit(targets, regions, probe, touch_scorer).target;
        if (chosen != stxlib::Optional<std::size_t>::of(index)) {
            break;
        }
        reached = step;
    }
    return reached;
}

// Whether a circle of `radius` on `centre` reaches inside `rect` (touching
// its edge does not count).
bool circle_reaches(Point centre, double radius, Rect rect) noexcept {
    if (empty_box(rect)) {
        return false;
    }
    const bool reaches = squared_distance_to_rect(rect, centre) < radius * radius - spacing_tolerance;
    return reaches;
}

} // namespace

Size owned_hit_padding(Rect box) noexcept {
    const double width = std::isfinite(box.width) ? box.width : minimum_hit_target;
    const double height = std::isfinite(box.height) ? box.height : minimum_hit_target;
    const Size padding{std::max(owned_hit_band, (minimum_hit_target - width) * 0.5),
                       std::max(owned_hit_band, (minimum_hit_target - height) * 0.5)};
    return padding;
}

bool hit_target_small(Rect bounds) noexcept {
    const bool small = bounds.width < minimum_hit_target || bounds.height < minimum_hit_target;
    return small;
}

Rect grown_hit_bounds(const HitTarget& target) noexcept {
    const double reach = std::isfinite(target.reach) ? std::max(target.reach, 0.0) : 0.0;
    const Rect grown{target.bounds.x - reach, target.bounds.y - reach, target.bounds.width + reach * 2.0,
                     target.bounds.height + reach * 2.0};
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
    const double distance = std::sqrt(squared_distance_to_rect(target.bounds, point));
    return stxlib::Optional<double>::of(distance);
}

stxlib::Optional<double> grown_size_pull(const HitTarget& target, const HitRegion& region, Point point) noexcept {
    const Rect box = target.bounds;
    if (empty_box(box) || !box.finite() || !rect_closed_holds(region.padded, point)) {
        return stxlib::Optional<double>::none();
    }
    const double across = std::max({box.x - point.x, 0.0, point.x - (box.x + box.width)});
    const double down = std::max({box.y - point.y, 0.0, point.y - (box.y + box.height)});
    const double grown = std::min(box.width + across * 2.0, box.height + down * 2.0);
    const double fixed = std::round(grown * grown_size_unit);
    if (!(fixed >= 1.0)) {
        return stxlib::Optional<double>::none();
    }
    const double ratio = minimum_hit_target * grown_size_unit / fixed;
    const double pull = ratio * ratio;
    return stxlib::Optional<double>::of(pull);
}

bool assign_hit_regions(std::span<const HitTarget> targets, Rect room, std::span<HitRegion> regions) noexcept {
    if (targets.size() != regions.size() || targets.size() > maximum_hit_targets) {
        return false;
    }
    for (std::size_t index = 0U; index < targets.size(); ++index) {
        regions[index] = selection_region(targets, index);
    }
    // The region each target is assigned: from the middle of each side of
    // its box, as far out as the selection keeps choosing it.
    for (std::size_t index = 0U; index < targets.size(); ++index) {
        HitRegion& region = regions[index];
        if (region.kind == HitRegionKind::hidden) {
            continue;
        }
        const Rect box = targets[index].bounds;
        const Size padding = owned_padding(targets[index]);
        const Point centre = rect_centre(box);
        const std::span<const HitRegion> laid_out(regions.data(), regions.size());
        const double left = probed_reach(targets, laid_out, index, Point{box.x, centre.y}, Point{-1.0, 0.0},
                                         padding.width, room);
        const double right = probed_reach(targets, laid_out, index, Point{box.x + box.width, centre.y},
                                          Point{1.0, 0.0}, padding.width, room);
        const double top = probed_reach(targets, laid_out, index, Point{centre.x, box.y}, Point{0.0, -1.0},
                                        padding.height, room);
        const double bottom = probed_reach(targets, laid_out, index, Point{centre.x, box.y + box.height},
                                           Point{0.0, 1.0}, padding.height, room);
        region.effective = cut_to(Rect{box.x - left, box.y - top, box.width + left + right, box.height + top + bottom},
                                  room);
    }
    return true;
}

bool assign_hit_padding(std::span<const HitTarget> targets, std::span<HitRegion> regions) noexcept {
    if (targets.size() != regions.size() || targets.size() > maximum_hit_targets) {
        return false;
    }
    for (std::size_t index = 0U; index < targets.size(); ++index) {
        regions[index] = selection_region(targets, index);
    }
    return true;
}

stxlib::Optional<std::size_t> select_touch_target(std::span<const HitTarget> targets,
                                                  std::span<const HitRegion> regions, Point point,
                                                  TouchScorer scorer) noexcept {
    if (targets.size() != regions.size() || targets.size() > maximum_hit_targets) {
        return stxlib::Optional<std::size_t>::none();
    }
    return touch_hit(targets, regions, point, scorer).target;
}

TouchSelection weigh_touch(std::span<const HitTarget> targets, std::span<const HitRegion> regions, Point point,
                           TouchScorer scorer) noexcept {
    if (targets.size() != regions.size() || targets.size() > maximum_hit_targets) {
        return TouchSelection{};
    }
    return touch_hit(targets, regions, point, scorer);
}

stxlib::Optional<std::size_t> hit_region_at(std::span<const HitTarget> targets, std::span<const HitRegion> regions,
                                            Point point, PointerSource source) noexcept {
    if (targets.size() != regions.size() || targets.size() > maximum_hit_targets) {
        return stxlib::Optional<std::size_t>::none();
    }
    if (!owned_band_applies(source)) {
        return click_hit(targets, point);
    }
    return touch_hit(targets, regions, point, touch_scorer).target;
}

stxlib::Optional<std::size_t> partition_hit(std::span<const HitTarget> targets, Point point,
                                            PointerSource source) noexcept {
    if (targets.size() > maximum_hit_targets) {
        return stxlib::Optional<std::size_t>::none();
    }
    if (!owned_band_applies(source)) {
        return click_hit(targets, point);
    }
    return touch_hit(targets, std::span<const HitRegion>{}, point, touch_scorer).target;
}

bool hit_target_meets_minimum(std::span<const HitTarget> targets, std::span<const HitRegion> regions,
                              std::size_t index) noexcept {
    if (index >= targets.size() || targets.size() != regions.size()) {
        return false;
    }
    const HitRegion own = regions[index];
    if (own.kind == HitRegionKind::hidden) {
        return false;
    }
    if (own.effective.width >= minimum_hit_target && own.effective.height >= minimum_hit_target) {
        return true;
    }
    const Rect box = targets[index].bounds;
    const Point centre = rect_centre(box);
    const double radius = minimum_hit_target * 0.5;
    for (std::size_t other = 0U; other < targets.size(); ++other) {
        if (other == index || part_of_one_another(box, targets[other].bounds)) {
            continue;
        }
        const HitRegion theirs = regions[other];
        if (theirs.kind != HitRegionKind::hidden && circle_reaches(centre, radius, theirs.effective)) {
            return false;
        }
    }
    return true;
}

bool click_target_meets_minimum(std::span<const HitTarget> targets, std::size_t index) noexcept {
    if (index >= targets.size()) {
        return false;
    }
    const Rect bounds = targets[index].bounds;
    if (!hit_target_small(bounds)) {
        return true;
    }
    const double radius = minimum_hit_target * 0.5;
    const Point centre = rect_centre(bounds);
    for (std::size_t other = 0U; other < targets.size(); ++other) {
        const Rect neighbour = targets[other].bounds;
        if (other == index || part_of_one_another(bounds, neighbour)) {
            continue;
        }
        // The circle crosses the neighbour's bounds.
        if (squared_distance_to_rect(neighbour, centre) < radius * radius) {
            return false;
        }
        // Two small targets' circles overlap.
        if (hit_target_small(neighbour)) {
            const double squared = squared_distance_to_centre(neighbour, centre);
            if (squared < radius * radius * 4.0) {
                return false;
            }
        }
    }
    return true;
}

bool part_hit(const PartHitRegion& region, Point point) noexcept {
    const bool inside = rect_holds(region.bounds, point);
    return inside;
}

} // namespace gui_forms
