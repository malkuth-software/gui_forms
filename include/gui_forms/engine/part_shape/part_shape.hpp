#pragma once

#include "gui_forms/events/input_events/input_events.hpp"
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
// §7.4): 24 × 24 logical units. A target that misses it on either axis is
// small (hit_target_small); one that meets it on both is larger.
inline constexpr double minimum_hit_target = 24.0;

// The padding every target owns around its drawn box (the owner's rules R1
// to R6, 2026-12-15), in layout units, so it scales with the control
// (owned_hit_padding). It is never drawn and is not a click region: only a
// touch reads it (owner, 2026-12-15: "a click should only ever be real,
// meaning nothing invisible should be clickable").
inline constexpr double owned_hit_band = 4.0;

// Whether a press from `source` (pointer_source of its pointer_id, which
// the host sets from the platform's own report: Windows WM_POINTER
// PT_TOUCH, X11 XI2 touch events) is a touch, which the owned padding
// serves. A mouse, a touchpad and a trackpad hit what is drawn. A pen is
// treated as a click until the owner rules on it; this function is that
// one choice.
[[nodiscard]] constexpr bool owned_band_applies(PointerSource source) noexcept {
    const bool applies = source == PointerSource::touch;
    return applies;
}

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

// Whether `bounds` misses minimum_hit_target on either axis.
[[nodiscard]] GUI_FORMS_API bool hit_target_small(Rect bounds) noexcept;

// The padding a target with drawn box `box` owns on each axis: the one
// function that sets it (owned_hit_band on both axes for now). A target's
// authored reach widens it.
[[nodiscard]] GUI_FORMS_API Size owned_hit_padding(Rect box) noexcept;

// The space `target` claims for a click beyond what it paints: its bounds
// grown on every side by its authored reach (none when it has no reach).
[[nodiscard]] GUI_FORMS_API Rect grown_hit_bounds(const HitTarget& target) noexcept;

// Whether `point` lies on what `target` paints: inside its shape in its
// bounds.
[[nodiscard]] GUI_FORMS_API bool hit_target_paints(const HitTarget& target, Point point) noexcept;

// The distance from `point` to `target`'s painted bounds where `point`
// lies in its grown bounds (grown_hit_bounds) and in `room`; none
// elsewhere. 0 inside the bounds.
[[nodiscard]] GUI_FORMS_API stxlib::Optional<double> hit_target_reach(const HitTarget& target, Rect room,
                                                                     Point point) noexcept;

// What a target is to the touch selection (assign_hit_regions):
// - small: it misses 24 on an axis;
// - larger: 24 or more on both axes;
// - hidden: a target listed above it covers its whole box, or its box is
//   empty; a touch never selects it.
enum class HitRegionKind : std::uint8_t { small, larger, hidden };

// A target's touch geometry, laid out with the targets:
// - padded: its box grown by its owned padding (owned_hit_padding), the
//   space in which a touch may select it;
// - effective: the region the selection actually assigns it, its box and
//   as far out from the middle of each side as select_touch_target with
//   touch_scorer keeps choosing it, cut at the room's edge. The touch
//   minimum (R6) and the window guidelines read it.
struct GUI_FORMS_API HitRegion final {
    Rect padded{};
    Rect effective{};
    HitRegionKind kind{HitRegionKind::larger};

    friend constexpr bool operator==(const HitRegion& left, const HitRegion& right) noexcept {
        return left.padded == right.padded && left.effective == right.effective && left.kind == right.kind;
    }
};

// A touch scorer: how strongly a touch at `point`, which lies in the
// target's padded box and on no target's drawn box, speaks for `target`.
// The highest score wins; none rules the target out. The owner is still
// settling the scoring (2026-12-15); select_touch_target takes it as a
// parameter and touch_scorer names the one in use.
using TouchScorer = stxlib::Optional<double> (*)(const HitTarget& target, const HitRegion& region,
                                                 Point point) noexcept;

// The placeholder scorer: the nearest boundary, scored as the negated
// squared distance from `point` to the target's box (no square root).
[[nodiscard]] GUI_FORMS_API stxlib::Optional<double> nearest_boundary_score(const HitTarget& target,
                                                                            const HitRegion& region,
                                                                            Point point) noexcept;

// The scorer every touch selection uses: the one place to plug in the
// owner's settled math.
inline constexpr TouchScorer touch_scorer = &nearest_boundary_score;

// Lays out the touch geometry of `targets`, listed topmost first, inside
// `room` (the window, or the control's client area for its parts), one
// region per target into `regions`. Run when the targets are laid out,
// never per press. False, `regions` untouched, when the spans differ in
// size or hold more than maximum_hit_targets.
[[nodiscard]] GUI_FORMS_API bool assign_hit_regions(std::span<const HitTarget> targets, Rect room,
                                                   std::span<HitRegion> regions) noexcept;

// The touch selection, a pure function of the settled geometry and the
// reported point (no contact size, shape or orientation is read): a direct
// hit, the topmost target painting `point`, is absolute; otherwise the
// candidates are the targets, not hidden, whose padded box holds `point`,
// and the highest `scorer` score wins, a tie going to the nearer box
// centre, then to the topmost. None where no candidate scores, with a null
// `scorer` where there is no direct hit, or when the spans differ in size.
[[nodiscard]] GUI_FORMS_API stxlib::Optional<std::size_t> select_touch_target(std::span<const HitTarget> targets,
                                                                             std::span<const HitRegion> regions,
                                                                             Point point,
                                                                             TouchScorer scorer) noexcept;

// Which of `targets`, listed topmost first, a press at `point` from
// `source` hits, with `regions` laid out by assign_hit_regions:
// - a click (owned_band_applies false) hits what is drawn: the topmost
//   target painting `point`; elsewhere only an authored reach (hit-expand)
//   claims it, the target nearest its bounds, the topmost at a tie;
// - a touch is select_touch_target with touch_scorer.
// None where nothing is hit, or when the spans differ in size.
[[nodiscard]] GUI_FORMS_API stxlib::Optional<std::size_t> hit_region_at(std::span<const HitTarget> targets,
                                                                       std::span<const HitRegion> regions,
                                                                       Point point, PointerSource source) noexcept;

// hit_region_at for targets with no regions laid out: each target's padded
// box is worked out as the press needs it, so a control that lays out its
// targets keeps their regions and calls hit_region_at instead. None for
// more than maximum_hit_targets targets.
[[nodiscard]] GUI_FORMS_API stxlib::Optional<std::size_t> partition_hit(std::span<const HitTarget> targets,
                                                                       Point point, PointerSource source) noexcept;

// Whether `targets[index]` meets the minimum for a touch (R6), with
// `regions` laid out for `targets` by assign_hit_regions: its effective
// region is at least 24 × 24, or a circle of minimum_hit_target diameter on
// its box's centre touches no other target's effective region. A target
// inside another, or holding another, is that one's part and not measured
// against it. False for an index out of range, a hidden target, and spans
// of different sizes.
[[nodiscard]] GUI_FORMS_API bool hit_target_meets_minimum(std::span<const HitTarget> targets,
                                                          std::span<const HitRegion> regions,
                                                          std::size_t index) noexcept;

// Whether `targets[index]` meets the minimum for a click (WCAG 2.2, 2.5.8,
// on what is drawn): its bounds 24 × 24 or larger, or a circle of
// minimum_hit_target diameter on its centre crossing no other target's
// bounds and no other small target's circle. A target inside another, or
// holding another, is not measured against it. False for an index out of
// range.
[[nodiscard]] GUI_FORMS_API bool click_target_meets_minimum(std::span<const HitTarget> targets,
                                                            std::size_t index) noexcept;

// A part's click region (T1's hand-off) as the only target in its room:
// its box, corners included, and nothing beyond it (a click hits what is
// drawn). A part with neighbours, or a touch, takes hit_region_at over all
// of them instead.
struct GUI_FORMS_API PartHitRegion final {
    Rect bounds{};
    PartShape shape{};
};

[[nodiscard]] GUI_FORMS_API bool part_hit(const PartHitRegion& region, Point point) noexcept;

} // namespace gui_forms
