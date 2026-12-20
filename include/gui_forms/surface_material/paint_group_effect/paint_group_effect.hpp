#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/surface_material/colour_matrix/colour_matrix.hpp"
#include "gui_forms/surface_material/types/surface_material_types.hpp"
#include "gui_forms/types/paint_marks/paint_marks.hpp"
#include "gui_forms/types/painter/painter.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace gui_forms {

// A paint group's effect stage (capability review decision 1, owner
// 2026-11-16): the filter and mask of a part surface's material, applied
// to a paint group's image (PaintGroup::effect), so that content drawn by
// many commands (a control's face and what it paints inside it) is
// filtered and masked as one, through the same kernels a material uses.
//
// In order, over the group's premultiplied image:
// A drop shadow, when present, takes its coverage from the group's
// alpha and lies behind the image. The combined image then takes the
// following stages.
// 1. `colour_filter`: each pixel through the color stages (matrix, then
//    table), as a material's color filter is (pixel_kernel's
//    colour_staged), rounded once to bytes.
// 2. `blur`: the engine's integer three-box blur (box_blur), radius in
//    logical units as a material's filter_blur (2σ), 0 to
//    maximum_paint_group_effect_blur. The image spreads past the group's
//    bounds by up to paint_group_effect_reach logical units: the group draws
//    there too, beneath its content's own limit.
// 3. `masks`: the mask layers of a material (SurfaceMaterial::masks), laid
//    over the group's bounds as a material's masks are over its box (mask
//    positions and sizes are relative to the bounds), each pixel's alpha
//    weighted by the joined mask. Image masks are refused: a painter holds
//    no window resources. Beyond the bounds the mask is 0.
// Then the image is composited by the group's opacity and composite.
//
// 4. `vector_mask`: a mask drawn from paths (PaintGroupMask), each pixel
//    weighted by it, after the material masks.
// A painter that cannot isolate the group, or whose mask bake exceeds the
// material bake budget, draws the group without its effect and counts a
// group refusal (Painter::begin_group).
struct PaintGroupMask;
struct GUI_FORMS_API PaintGroupEffect final {
    MaterialColourFilter colour_filter;
    double blur{};
    // Up to SurfaceMaterial::maximum_mask_layers layers, bottom first.
    std::vector<MaterialMaskLayer> masks{};
    // Shared read-only, so that a painter keeps its raster while the same
    // mask returns (compared by identity).
    std::shared_ptr<const PaintGroupMask> vector_mask{};
    // In logical units. The shadow uses the group's existing coverage,
    // so a glyph run is recorded and rasterized exactly once.
    stxlib::Optional<MaterialDropShadow> drop_shadow{};
    // Grow the alpha by this radius along each axis before blurring.
    // Zero unless the group carries a shadow. The source stays sharp.
    double shadow_spread{};

    friend bool operator==(const PaintGroupEffect& left, const PaintGroupEffect& right) noexcept {
        return left.colour_filter == right.colour_filter && left.blur == right.blur && left.masks == right.masks &&
               left.vector_mask == right.vector_mask && left.drop_shadow == right.drop_shadow &&
               left.shadow_spread == right.shadow_spread;
    }
    friend bool operator!=(const PaintGroupEffect& left, const PaintGroupEffect& right) noexcept {
        return !(left == right);
    }
};

// A group's vector mask (one mechanism for an exact clip by overlapping
// shapes, each under its own rule, and for SVG's masks, the vector-drawn
// masks draft 1 accepts): destination-in, the group's image times a weight
// a pixel. The weight is the layer read by `mode`, times each clip's
// coverage (the union of its shapes', each under its own rule), times the
// region's coverage when `has_region` is set. The layer is `shapes` drawn
// source-over, in order, onto transparency; `coverage` mode draws no layer
// and reads 1, so a clip alone is a mask of clips and no shapes.
//
// Coordinates: a shape's path through its `map`, then the mask's `map`,
// lands in the group's bounds-local logical units (the bounds' top-left at
// the origin), which the painter takes to its device pixels as it takes
// the bounds; the region (a quadrilateral) takes the mask's map alone.
// Beyond the bounds the group draws nothing, so nothing is weighed there.
enum class PaintGroupMaskMode : std::uint8_t {
    // The layer's alpha.
    alpha,
    // 0.2126 R + 0.7152 G + 0.0722 B of the premultiplied layer (its
    // luminance times its alpha, on the sRGB-encoded values, as CSS and
    // SVG luminance masks compute it).
    luminance,
    // No layer: the clips and region alone.
    coverage,
};

// A shape's gradient fill (in place of its color when `ramp` has an
// owner): as PreparedGradientFill's geometry, in the gradient's own space,
// which `map` takes to the shape's space.
struct GUI_FORMS_API PaintGroupMaskGradient final {
    PreparedGradientKind kind{PreparedGradientKind::linear};
    Point start{};
    Point end{};
    Size radii{};
    Point focus{};
    double focus_radius{};
    GradientSpreadMode spread{GradientSpreadMode::pad};
    PreparedGradientRamp ramp{};
    PaintTransform map{};
};

// One shape: its path through `map` under `rule`, painted (in a layer) with
// `colour` or `gradient` at `opacity`; in a clip only its coverage counts.
struct GUI_FORMS_API PaintGroupMaskShape final {
    SharedPaintPath path{};
    PaintTransform map{};
    PolygonFillRule rule{PolygonFillRule::nonzero};
    Color colour{Color::rgba(255, 255, 255)};
    double opacity{1.0};
    PaintGroupMaskGradient gradient{};
};

// A clip: the union of its shapes' coverage. A clip of no shapes covers
// nothing.
struct GUI_FORMS_API PaintGroupMaskClip final {
    std::vector<PaintGroupMaskShape> shapes{};
};

// The most shapes a vector mask holds, its layer's and its clips' together.
inline constexpr std::size_t maximum_paint_group_mask_shapes = 4096U;

struct GUI_FORMS_API PaintGroupMask final {
    PaintGroupMaskMode mode{PaintGroupMaskMode::alpha};
    std::vector<PaintGroupMaskShape> shapes{};
    std::vector<PaintGroupMaskClip> clips{};
    PaintTransform map{};
    bool has_region{false};
    std::array<Point, 4> region{};
};

// Whether `mask` can be drawn: a known mode, at most
// maximum_paint_group_mask_shapes shapes in all, each a valid path through
// a valid map under a known rule at a finite opacity, a gradient (where its
// ramp has an owner) with a valid ramp and map, finite geometry and, but
// for a linear one, positive radii and a focal radius from 0 below 1; a
// valid mask map and a finite region.
[[nodiscard]] GUI_FORMS_API bool valid_paint_group_mask(const PaintGroupMask& mask) noexcept;

// The largest effect blur, in logical units (glass's cap of 8 doubled for
// a group's larger content).
inline constexpr double maximum_paint_group_effect_blur = 16.0;
inline constexpr double maximum_paint_group_shadow_offset = 16.0;
inline constexpr double maximum_paint_group_shadow_spread = 8.0;

// Whether `effect` is valid: each blur finite and from 0 to the cap,
// each shadow offset within maximum_paint_group_shadow_offset, and color
// stages and masks a material could hold (valid_surface_material), with no
// image mask layer, and a valid vector mask where one is set.
[[nodiscard]] GUI_FORMS_API bool valid_paint_group_effect(const PaintGroupEffect& effect) noexcept;

// How far, in logical units on every side, a valid effect's image reaches
// past the group's bounds: 1.5 × blur rounded up, plus 3 for each
// nonzero blur, plus the spread and the furthest shifted shadow edge
// with rounding. Three boxes of half width h reach 3h device pixels, and h, rounded
// from √(blur² × scale² + 1) / 2 − 1/2, is at most blur × scale / 2 + 1/2;
// the 3 covers that half pixel's 1.5 device pixels at any scale from
// minimum_device_scale (1/2). A control that paints an effect group grants that
// overflow and invalidates its changed content grown by it, so that damage
// covers the blur's spread.
[[nodiscard]] GUI_FORMS_API double paint_group_effect_reach(const PaintGroupEffect& effect) noexcept;

// The material whose baked alpha is `effect`'s joined mask over a box: one
// opaque white fill under `effect.masks`. Throws std::bad_alloc when it
// cannot be held.
[[nodiscard]] GUI_FORMS_API SurfaceMaterial paint_group_effect_mask_material(const PaintGroupEffect& effect);

} // namespace gui_forms
