#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/types/geometry/geometry.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <stxlib/optional.hpp>

namespace gui_forms {

// A part's shape: what a primitive draws within the
// part's box and what its hit region derives from. Themes choose among
// shapes through a primitive's `shape` parameter and never set hit regions
// (design language §7.4 rule 1).
enum class PartShapeKind : std::uint8_t {
    // A rectangle with all four corners rounded by the shape's radius,
    // clamped to half the shorter side.
    rounded_rectangle,
    // Both ends of the long axis rounded by half the shorter side.
    pill,
    // The circle inscribed in the box, centered.
    circle,
    // Only the start (left, or top for an upright box) or the end of the
    // long axis rounded by half the shorter side: one end of a pill, as
    // an actuator attached to its neighbor has.
    cap_start,
    cap_end,
    count,
};

inline constexpr std::size_t part_shape_kind_count = static_cast<std::size_t>(PartShapeKind::count);

// The shapes' registered names, in PartShapeKind order: the choices of a
// primitive's `shape` parameter.
inline constexpr std::array<std::string_view, part_shape_kind_count> part_shape_names{
    "rounded_rectangle", "pill", "circle", "cap_start", "cap_end"};

// The four corners' radii of a shape drawn in a box, in the box's units:
// top-left, top-right, bottom-right and bottom-left.
struct GUI_FORMS_API PartCornerRadii final {
    double top_left{};
    double top_right{};
    double bottom_right{};
    double bottom_left{};

    friend constexpr bool operator==(PartCornerRadii left, PartCornerRadii right) noexcept {
        return left.top_left == right.top_left && left.top_right == right.top_right &&
               left.bottom_right == right.bottom_right && left.bottom_left == right.bottom_left;
    }
};

struct GUI_FORMS_API PartShape final {
    PartShapeKind kind{PartShapeKind::rounded_rectangle};
    // The corner radius of a rounded rectangle, in logical units.
    double corner_radius{};
    // A rounded rectangle whose corners differ (E9.6): when `per_corner` is
    // set, `corners` replaces `corner_radius`, each clamped to half the
    // shorter side. Other kinds ignore both.
    bool per_corner{};
    PartCornerRadii corners{};

    friend constexpr bool operator==(PartShape left, PartShape right) noexcept {
        return left.kind == right.kind && left.corner_radius == right.corner_radius &&
               left.per_corner == right.per_corner && left.corners == right.corners;
    }
};

// The radii of `shape`'s corners drawn in `box`, clamped to half its
// shorter side. A circle reports half the shorter side at every corner,
// though it is the inscribed circle, not a rounded box.
[[nodiscard]] GUI_FORMS_API PartCornerRadii part_corner_radii(PartShape shape, Rect box) noexcept;

// The signed distance from `point` to the edge of `shape` drawn in `box`,
// in the box's units: negative inside, positive outside.
[[nodiscard]] GUI_FORMS_API double shape_signed_distance(PartShape shape, Rect box, Point point) noexcept;

// Whether `point` lies inside `shape` drawn in `box`, all in the same
// units. The box's left and top edges are inside, its right and bottom
// edges outside.
[[nodiscard]] GUI_FORMS_API bool shape_contains(PartShape shape, Rect box, Point point) noexcept;

// How much of the device pixel (x, y) `shape` covers when drawn in `box`
// (logical units) at `scale` device pixels per unit, from 0 to 1: one half
// minus the signed distance of the pixel's center in device pixels,
// clamped. The same inputs give the same coverage on every host.
[[nodiscard]] GUI_FORMS_API double shape_coverage(PartShape shape, Rect box, double scale, std::int64_t x,
                                    std::int64_t y) noexcept;

// The least pointer target (owner ruling of 2026-12-15, design language
// §7.4): 24 × 24 logical units, or a smaller target with no other target
// inside a circle of this diameter on its centre. One rule for mouse, pen
// and touch.
inline constexpr double minimum_hit_target = 24.0;

// One target of a hit partition: its painted bounds and the shape drawn in
// them, and `reach`, an authored growth beyond the bounds on every side
// (a seam's or a composite part's `hit-expand`), in the bounds' units.
struct GUI_FORMS_API HitTarget final {
    Rect bounds{};
    PartShape shape{};
    double reach{};

    friend constexpr bool operator==(const HitTarget& left, const HitTarget& right) noexcept {
        return left.bounds == right.bounds && left.shape == right.shape && left.reach == right.reach;
    }
};

// The most targets one partition reads (partition_hit refuses more).
inline constexpr std::size_t maximum_hit_targets = 4096U;

// The space `target` may claim beyond what it paints: its bounds grown on
// every side by its reach, then about their centre on each axis shorter
// than minimum_hit_target to that length.
[[nodiscard]] GUI_FORMS_API Rect grown_hit_bounds(const HitTarget& target) noexcept;

// Whether `point` lies on what `target` paints: inside its shape in its
// bounds.
[[nodiscard]] GUI_FORMS_API bool hit_target_paints(const HitTarget& target, Point point) noexcept;

// The distance from `point` to `target`'s painted bounds where `point`
// lies in its grown bounds and in `room` (the space targets may grow
// into, such as their control's client area); none elsewhere. 0 inside
// the bounds.
[[nodiscard]] GUI_FORMS_API stxlib::Optional<double> hit_target_reach(const HitTarget& target, Rect room,
                                                                     Point point) noexcept;

// The hit-region partition (owner ruling of 2026-12-15): which of
// `targets`, listed topmost first, a pointer at `point` hits.
// - Painted bounds always win: the topmost target painting `point`
//   (hit_target_paints) takes it, whatever another target's growth covers.
// - Elsewhere a region grows only into space no target paints, within
//   `room`: among the targets whose grown bounds hold `point`, the nearest
//   by distance to its painted bounds takes it, so the boundary between
//   two grown regions is their midline; at equal distances the topmost.
// - None where no region reaches `point`, or for more than
//   maximum_hit_targets targets.
// The same partition serves mouse, pen and touch.
[[nodiscard]] GUI_FORMS_API stxlib::Optional<std::size_t> partition_hit(std::span<const HitTarget> targets, Rect room,
                                                                       Point point) noexcept;

// Whether `targets[index]` meets the minimum (WCAG 2.2, 2.5.8's spacing
// exception): its bounds 24 × 24 or larger, or a circle of
// minimum_hit_target diameter on its centre crossing no other target's
// bounds and no other undersized target's circle. False for an index out
// of range.
[[nodiscard]] GUI_FORMS_API bool hit_target_meets_minimum(std::span<const HitTarget> targets,
                                                          std::size_t index) noexcept;

// A part's hit region (T1's hand-off) as the only target in its room: a
// point hits when it lies inside the shape in the bounds or inside the
// grown bounds (grown_hit_bounds with no reach). A part with neighbours
// takes partition_hit over all of them instead, so that its growth never
// crosses another target's painted bounds or its midline.
struct GUI_FORMS_API PartHitRegion final {
    Rect bounds{};
    PartShape shape{};
};

[[nodiscard]] GUI_FORMS_API bool part_hit(const PartHitRegion& region, Point point) noexcept;

} // namespace gui_forms
