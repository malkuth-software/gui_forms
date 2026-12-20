#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/surface_material/colour_matrix/colour_matrix.hpp"
#include "gui_forms/surface_material/material_fill_layer/material_fill_layer.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include <stxlib/optional.hpp>

namespace gui_forms {

// A border's line (E9.6): CSS `solid`, `dashed` or `dotted`. A dash is
// three widths long with a gap of two; a dot is a round dot one width
// across, one every two widths. Each runs along the border's center line
// from the top-left corner's end, clockwise, and its period is stretched
// so that a whole number of dashes or dots goes round. The engine's
// material kernel draws them on a uniform border, for a part's face and for
// paint_surface_material where it bakes; a minimal painter's layers draw
// every border solid, and the kernel draws a single edge
// (MaterialBorderEdges) solid.
enum class MaterialBorderStyle : std::uint8_t {
    solid,
    dashed,
    dotted,
};

struct GUI_FORMS_API MaterialBorder final {
    Color color{Color::rgba(76, 94, 111)};
    double width{1.0};
    MaterialBorderStyle style{MaterialBorderStyle::solid};
    friend constexpr bool operator==(const MaterialBorder& left,
                                     const MaterialBorder& right) noexcept {
        return left.color == right.color && left.width == right.width &&
               left.style == right.style;
    }
};

// A drop shadow of the part's own drawn alpha (E9.6, CSS `filter:
// drop-shadow()`): the baked raster's alpha, blurred by `blur_radius`
// (σ = blur / 2, as a shadow's), moved by `offset`, in `color`, drawn
// beneath the raster. Unlike a MaterialShadow it follows whatever the
// material draws, such as a glyph or a round shape.
struct GUI_FORMS_API MaterialDropShadow final {
    Point offset{0.0, 1.0};
    double blur_radius{2.0};
    Color color{Color::rgba(0, 0, 0, 96)};
    friend constexpr bool operator==(const MaterialDropShadow& left,
                                     const MaterialDropShadow& right) noexcept {
        return left.offset == right.offset &&
               left.blur_radius == right.blur_radius && left.color == right.color;
    }
};

// A material's four corner radii (E9.6, CSS `border-*-radius`), in logical
// units: top-left, top-right, bottom-right and bottom-left. Each is drawn
// at most half the box's shorter side.
struct GUI_FORMS_API MaterialCornerRadii final {
    double top_left{};
    double top_right{};
    double bottom_right{};
    double bottom_left{};
    friend constexpr bool operator==(const MaterialCornerRadii& left,
                                     const MaterialCornerRadii& right) noexcept {
        return left.top_left == right.top_left &&
               left.top_right == right.top_right &&
               left.bottom_right == right.bottom_right &&
               left.bottom_left == right.bottom_left;
    }
};
struct GUI_FORMS_API MaterialShadow final {
    Point offset{0.0, 2.0};
    double blur_radius{4.0};
    double spread{};
    Color color{Color::rgba(20, 30, 42, 72)};
    bool inset{};
    friend constexpr bool operator==(const MaterialShadow& left,
                                     const MaterialShadow& right) noexcept {
        return left.offset == right.offset &&
               left.blur_radius == right.blur_radius &&
               left.spread == right.spread && left.color == right.color &&
               left.inset == right.inset;
    }
};
// Where a glow lies in its material (owner, E9.4 follow-up):
// - `under`: a halo beneath the face, which the fills cover; it marks the
//   current selection, such as a selected tab or the item under arrow-key
//   focus;
// - `over`: light added over the face, clipped to the face's shape; it
//   marks other emphasis, such as the default button (never in place of
//   the default action's perimeter, M105).
enum class MaterialGlowPlacement : std::uint8_t { under, over };

// A soft colored emission of the material's box (E9-C): the box grown by
// `spread` on every side and blurred by `blur_radius` (σ = blur_radius / 2,
// as a shadow's), centered on the box. The engine's material bake adds it
// as light, each premultiplied channel at most 1:
// - `under`, to the outer shadows beneath it, with the fills drawn over
//   it.
// - `over`, to the finished face (after its keylines), within the box's
//   coverage.
// paint_surface_material adds them so too where it bakes through the
// kernel. A minimal painter's layers composite each as an outer shadow at
// no offset (an over glow clipped to the face, after the keylines): that is
// source-over, not added, so its under glow differs where it lies over a
// shadow and its over glow is the dimmer.
// Its reach, spread + 2 × blur_radius (where its blur is below one 8-bit
// step), is at most SurfaceMaterial::maximum_glow_reach in both
// placements, so that an under glow stays within the part's granted
// overflow; an over glow lies within the box and needs no overflow.
struct GUI_FORMS_API MaterialGlow final {
    Color color{Color::rgba(255, 255, 255, 96)};
    double blur_radius{2.0};
    double spread{};
    MaterialGlowPlacement placement{MaterialGlowPlacement::under};
    friend constexpr bool operator==(const MaterialGlow& left,
                                     const MaterialGlow& right) noexcept {
        return left.color == right.color &&
               left.blur_radius == right.blur_radius &&
               left.spread == right.spread && left.placement == right.placement;
    }
};
enum class MaterialEdge : std::uint8_t { top, right, bottom, left };

// One ordered physical keyline. An inset of zero places the stroke immediately
// inside the owned edge; positive insets allow a separate highlight or lowlight
// to sit behind/inside an outer boundary without requiring a nested control.
struct GUI_FORMS_API MaterialKeyline final {
    MaterialEdge edge{MaterialEdge::top};
    Color color{Color::rgba(255, 255, 255, 128)};
    double width{1.0};
    double inset{};
    friend constexpr bool operator==(const MaterialKeyline& left,
                                     const MaterialKeyline& right) noexcept {
        return left.edge == right.edge && left.color == right.color &&
               left.width == right.width && left.inset == right.inset;
    }
};
// What a reflection copies.
enum class MaterialReflectionSource : std::uint8_t {
    // The part's finished face within its box (fills, borders, keylines,
    // glows, filters and mask, as the engine baked them; text is not
    // reflected, owner T5-Q14).
    face,
    // The window's backplane under the box, as glass samples it (the
    // backplane plane alone, never other controls). A part in the backplane
    // plane, or a window that lends no backplane, draws no reflection.
    backplane,
};
// A reflection: `source` within the
// part's box, mirrored about the box's `edge`, `gap` logical units beyond
// it, for `reach` units, faded by a linear opacity from `start_opacity`
// next to the edge to `end_opacity` at the far end. gap + reach is at most
// SurfaceMaterial::maximum_reflection_reach, within the part's granted
// overflow; reach is above 0 and both opacities lie in [0, 1]. The
// reflection is composited beneath what the face drew past that edge (its
// outer shadows and glows). The engine's material primitive draws it, and
// omits it under high contrast and reduced transparency (T5-Q16); the
// built-in path, paint_surface_material, draws none.
struct GUI_FORMS_API MaterialReflection final {
    MaterialEdge edge{MaterialEdge::bottom};
    double gap{};
    double reach{8.0};
    double start_opacity{0.5};
    double end_opacity{};
    MaterialReflectionSource source{MaterialReflectionSource::face};
    friend constexpr bool operator==(const MaterialReflection& left,
                                     const MaterialReflection& right) noexcept {
        return left.edge == right.edge && left.gap == right.gap &&
               left.reach == right.reach &&
               left.start_opacity == right.start_opacity &&
               left.end_opacity == right.end_opacity &&
               left.source == right.source;
    }
};
// Single edges (CSS border-color with differing sides). On a square box
// each is a band along its edge; on a rounded one (corner_radius above 0,
// every present edge the same width) they draw as one ring, each pixel in
// the color of the edge it lies nearest (split along 45-degree lines from
// the corners, as CSS splits a rounded box's edge colors), and the
// material's keylines draw as rings the same way.
struct GUI_FORMS_API MaterialBorderEdges final {
    stxlib::Optional<MaterialBorder> top;
    stxlib::Optional<MaterialBorder> right;
    stxlib::Optional<MaterialBorder> bottom;
    stxlib::Optional<MaterialBorder> left;
    [[nodiscard]] static MaterialBorderEdges from_parts(
        const MaterialBorder* top, const MaterialBorder* right,
        const MaterialBorder* bottom, const MaterialBorder* left);
    [[nodiscard]] bool empty() const noexcept {
        return top.absent() && right.absent() && bottom.absent() && left.absent();
    }
    friend bool operator==(const MaterialBorderEdges& left_value,
                           const MaterialBorderEdges& right_value) noexcept {
        return left_value.top == right_value.top &&
               left_value.right == right_value.right &&
               left_value.bottom == right_value.bottom &&
               left_value.left == right_value.left;
    }
};
// How the engine's material kernel quantizes the finished pixels to 8 bits
// (gradient dithering, CSS-like `gradient-dither`): `none` rounds each
// channel, as before; `ordered` adds an 8 x 8 Bayer threshold and
// `blue_noise` a 64 x 64 blue-noise threshold per device pixel, so that a
// smooth, low-contrast gradient over a large face shows no bands. The
// pattern is anchored to the box's first device pixel, moves with the
// surface and is identical on every host (dither.hpp in the engine's
// kernels). It applies wherever the kernel quantizes the material: every
// fill (linear, radial and conic gradients, a finish or pattern composited
// over them), shadows and edges. The part filters, the mask and a
// reflection read the dithered bytes and round their own results; a
// minimal painter's layers (paint_surface_material without the kernel)
// round.
enum class MaterialDither : std::uint8_t {
    none,
    ordered,
    blue_noise,
};
// A material's own linear transform (theme `transform: rotate() |
// scale()`, owner 2026-11-16) about its box's center: a point p of the
// face is drawn at c + L (p - c), where c is the center and L maps (x, y)
// to (xx x + xy y, yx x + yy y). The identity by default. Both paths
// draw it as a transform group (Painter::begin_transform) cut to the box
// grown by its visual outsets, so the turned or scaled face never paints
// outside what the part already damages. Valid when every entry is finite
// and at most maximum_entry in size, and the determinant is at least
// minimum_paint_transform_determinant in size.
struct GUI_FORMS_API MaterialTransform final {
    static constexpr double maximum_entry = 64.0;
    double xx{1.0};
    double yx{0.0};
    double xy{0.0};
    double yy{1.0};
    [[nodiscard]] bool identity() const noexcept {
        return xx == 1.0 && yx == 0.0 && xy == 0.0 && yy == 1.0;
    }
    friend constexpr bool operator==(const MaterialTransform& left, const MaterialTransform& right) noexcept {
        return left.xx == right.xx && left.yx == right.yx && left.xy == right.xy && left.yy == right.yy;
    }
};
// One verb of a material clip path, with the points it takes from
// MaterialClipPath::points: move and line one, quadratic two (control,
// end), cubic three (two controls, end), close none.
enum class MaterialClipVerb : std::uint8_t {
    move,
    line,
    quadratic,
    cubic,
    close,
};
// A clip path point in the box: x = box.x + x_units + x_fraction *
// box.width, and y likewise (a CSS length or percentage of the box).
struct GUI_FORMS_API MaterialClipPoint final {
    double x_units{};
    double x_fraction{};
    double y_units{};
    double y_fraction{};
    friend constexpr bool operator==(const MaterialClipPoint& left, const MaterialClipPoint& right) noexcept {
        return left.x_units == right.x_units && left.x_fraction == right.x_fraction &&
               left.y_units == right.y_units && left.y_fraction == right.y_fraction;
    }
};
enum class MaterialClipRule : std::uint8_t {
    nonzero,
    even_odd,
};
// The most bytes a theme string holds between its quotes (E505 string_too_long):
// the theme language's maximum_string_bytes is this value, and a clip path's
// point cap is derived from it.
inline constexpr std::size_t maximum_theme_string_bytes = 4U * 1024U;

// A material's clip path (theme `clip-path: polygon() | path()`, owner
// 2026-11-16): only the inside of this outline, filled by `rule`, is
// drawn: the face, its shadows, glows, filters and reflection alike. It
// lies in the box's coordinates and turns with the material's transform.
// Both paths draw it through Painter::clip_path, so a raster composite
// under it takes its coverage mask. Valid when the first verb is a move,
// the verbs take exactly `points`, there are at most maximum_points points,
// and every coordinate is finite with units at most maximum_units and
// fractions at most maximum_fraction in size.
struct GUI_FORMS_API MaterialClipPath final {
    // What one theme string of path data can hold: a byte of path data
    // adds at most two points (the densest form, an arc, lowers to at most
    // twelve points from at least ten bytes; a repeated Z adds one move a
    // byte), so 8192 points.
    static constexpr std::size_t maximum_points = 2U * maximum_theme_string_bytes;
    static constexpr double maximum_units = 100000.0;
    static constexpr double maximum_fraction = 100.0;
    std::vector<MaterialClipVerb> verbs;
    std::vector<MaterialClipPoint> points;
    MaterialClipRule rule{MaterialClipRule::nonzero};
    friend bool operator==(const MaterialClipPath& left, const MaterialClipPath& right) noexcept {
        return left.verbs == right.verbs && left.points == right.points && left.rule == right.rule;
    }
};
// How a mask layer's sample becomes its weight (CSS `mask-mode`, and the
// theme language's inverse forms, owner 2026-11-16): the sample's alpha;
// its luminance, 0.2126 R + 0.7152 G + 0.0722 B of the premultiplied
// sample (so its luminance times its alpha, on the sRGB-encoded values, as
// CSS's luminance masks compute it); or one minus either.
enum class MaterialMaskMode : std::uint8_t {
    alpha,
    luminance,
    inverse_alpha,
    inverse_luminance,
};
// How a mask layer joins the layers beneath it (CSS `mask-composite`), on
// weights w (this layer) and c (the layers beneath, combined) in [0, 1]:
// add c' = w + c (1 - w); subtract c' = w (1 - c); intersect c' = w c;
// exclude c' = w (1 - c) + c (1 - w). The bottom layer's is not read.
enum class MaterialMaskComposite : std::uint8_t {
    add,
    subtract,
    intersect,
    exclude,
};
// One layer of a material's mask (E9.6, CSS `mask-image` with its
// longhands): a solid, gradient or image fill, read by `mode` and joined
// to the layers beneath by `composite`. An image layer's size, position
// and repetition are its fill's image_scale, image_anchor, image_offset
// and image_mode, as a background image's are.
struct GUI_FORMS_API MaterialMaskLayer final {
    MaterialFillLayer source{};
    MaterialMaskMode mode{MaterialMaskMode::alpha};
    MaterialMaskComposite composite{MaterialMaskComposite::add};
    friend bool operator==(const MaterialMaskLayer& left, const MaterialMaskLayer& right) noexcept {
        return left.source == right.source && left.mode == right.mode && left.composite == right.composite;
    }
};
// Which way a rim relief turns (`rim-relief: sunk | raised`): a sunk rim
// lies in shade along the edges facing the light (upper left) and catches
// it along the far ones, as a well pressed into the surface does; a raised
// rim is the reverse, a bevel standing out of it.
enum class MaterialRimReliefMode : std::uint8_t {
    sunk,
    raised,
    // A contact band outside the face. These modes keep their reach on
    // press, reversing the light without changing layout or hit testing.
    outer_raised,
    outer_sunk,
};
// A static rim relief (`rim-relief`, `rim-shade`, `rim-light`; owner
// 2026-11-29): Plan Paint's dithered cloth-bulge law laid as a band round
// the part's outline. At each dot of the dither lattice (one
// k x k device-pixel dot in every 2k x 2k cell, k the display scale
// rounded) within `band` logical units of the outline, the field is
// 1 - (d / band)^2.2 at depth d; the outline's outward normal faces the
// light from the upper left by n . (-0.6, -0.8), the far edges at 0.7 of
// that; the signed tone is rescaled to the part's own extremes, times
// `strength`, and quantized onto three steps per side by the 4 x 4 Bayer
// threshold. Lit steps mix the face's first-fill color toward `light`,
// shaded steps toward `shade`, at 1/3, 2/3 and 1; an absent color is the
// face's moved about 12% in OKLab lightness. The engine's material
// primitive draws it over the fills and under the inset shadows; the
// built-in path, paint_surface_material, draws none. Exterior dots
// composite over the actual ground using the three opacity steps.
// `band` is positive, at most SurfaceMaterial::maximum_rim_band inside
// or maximum_outer_band outside. `strength` lies in [0, 1].
struct GUI_FORMS_API MaterialRimRelief final {
    MaterialRimReliefMode mode{MaterialRimReliefMode::sunk};
    double band{6.0};
    double strength{1.0};
    std::optional<Color> shade;
    std::optional<Color> light;
    // The face color the steps mix from; absent, the face's first colored
    // fill. The theme engine sets it when it paints a large part's wash
    // apart from the bake (lift_material_wash), so the rim still mixes from
    // the wash it lies on.
    std::optional<Color> face;
    // The material primitive grants eight logical units of overflow.
    // An exterior dot interpolates from the surface beneath the part by
    // source-over, so the same bake can stand over different pigments.
    static constexpr double maximum_outer_band = 8.0;
    [[nodiscard]] constexpr bool outside() const noexcept {
        return mode == MaterialRimReliefMode::outer_raised || mode == MaterialRimReliefMode::outer_sunk;
    }
    friend constexpr bool operator==(const MaterialRimRelief& left, const MaterialRimRelief& right) noexcept {
        return left.mode == right.mode && left.band == right.band && left.strength == right.strength &&
               left.shade == right.shade && left.light == right.light && left.face == right.face;
    }
};
// An image composited over the finished face (`overlay-image`, owner
// 2026-11-29), such as candy's baked window light: not a fill, so the
// material primitive never rasterizes it and it weighs nothing in the bake
// budget or the slicing. The theme engine records it as one painter image
// draw after the part's raster or built-in recipe, within the part's box,
// clipped to its rounded outline, joined to the face by `blend` (an
// isolated paint group with that composite where it is not normal). Placed
// as one tile of a background layer is: its size is image_pixel_size /
// image_scale logical units, its top-left corner at `image_anchor` of the
// room the box leaves around it (fractions in [0, 1] across and down) plus
// `image_offset` in logical units; with `stretch` it covers the box (CSS
// `100% 100%`). Drawn once, never tiled. paint_surface_material and the
// material primitive draw none of it.
struct GUI_FORMS_API MaterialOverlay final {
    ImageId image{};
    Size image_pixel_size{};
    // Source pixels per logical unit of the drawn size.
    double image_scale{1.0};
    Point image_anchor{};
    Point image_offset{};
    bool stretch{};
    MaterialBlendMode blend{MaterialBlendMode::normal};
    friend constexpr bool operator==(const MaterialOverlay& left, const MaterialOverlay& right) noexcept {
        return left.image == right.image && left.image_pixel_size == right.image_pixel_size &&
               left.image_scale == right.image_scale && left.image_anchor == right.image_anchor &&
               left.image_offset == right.image_offset && left.stretch == right.stretch &&
               left.blend == right.blend;
    }
};
struct GUI_FORMS_API SurfaceMaterial final {
    static constexpr std::size_t maximum_fill_layers = 8U;
    static constexpr std::size_t maximum_shadows = 4U;
    static constexpr std::size_t maximum_keylines = 8U;
    // The largest stucco cell, in logical units.
    static constexpr double maximum_stucco = 32.0;
    // The widest rim relief band, in logical units.
    static constexpr double maximum_rim_band = 64.0;
    static constexpr std::size_t maximum_glows = 2U;
    // The farthest a glow reaches outside the box, in logical units: the
    // engine material's granted overflow on every side.
    static constexpr double maximum_glow_reach = 8.0;
    // The farthest the part filters reach outside the box, in logical
    // units: the drop shadow's larger offset component plus 1.5 × its blur,
    // plus 1.5 × the filter blur. The engine material's outsets hold it.
    static constexpr double maximum_filter_reach = 8.0;
    // The farthest a reflection reaches outside the box, gap and reach
    // together, in logical units (T5-Q15: the blur and glow cap).
    static constexpr double maximum_reflection_reach = 8.0;
    // The most mask layers, and the most of them that are images: an image
    // mask's resampled variant has one slot (image_mask_variant_layer).
    static constexpr std::size_t maximum_mask_layers = 4U;
    static constexpr std::size_t maximum_image_mask_layers = 1U;
    std::vector<MaterialFillLayer> fills{
        MaterialFillLayer::solid(Color::rgba(255, 255, 255))};
    std::vector<MaterialShadow> shadows;
    std::vector<MaterialGlow> glows;
    stxlib::Optional<MaterialBorder> border;
    MaterialBorderEdges border_edges;
    std::vector<MaterialKeyline> keylines;
    double corner_radius{};
    // Corners that differ (E9.6): when present they replace corner_radius
    // in the engine's material primitive. The built-in path,
    // paint_surface_material, rounds every corner by corner_radius, so a
    // theme sets that to the radius the fallback should draw.
    stxlib::Optional<MaterialCornerRadii> corner_radii;
    // The part filters (E9.6, CSS `filter`), applied to the baked raster in
    // this order: the color filter to each pixel, then the drop shadow
    // beneath, then the blur over the whole. A theme's filter list lowers
    // to that order. The engine's material primitive draws them; the
    // built-in path, paint_surface_material, draws none of them, and the
    // window's backplane image draws only the color filter.
    MaterialColourFilter colour_filter;
    stxlib::Optional<MaterialDropShadow> drop_shadow;
    // CSS `filter: blur(σ)` as filter_blur = 2σ logical units, the blur
    // radius convention of shadows; 0 for none.
    double filter_blur{};
    // The surface finish (E9.6, CSS coverage row 9), from 0, the material
    // as authored, to 1, a full gloss derived from its first fill
    // (finished_surface_material, which both paths draw). A finish above 0
    // needs a solid or linear first fill and room for one more keyline.
    double finish{};
    // The mask (E9.6, CSS `mask-image`, `mask-mode`, `mask-composite`):
    // up to maximum_mask_layers layers, bottom first (CSS lists the top
    // layer first), at most maximum_image_mask_layers of them images. Each
    // layer's weight at a pixel is its fill's sample there read by its mode
    // (an image's times its opacity); the weights combine from the bottom
    // up by each upper layer's composite, and the result multiplies the
    // whole finished part, its shadows and glows included. Outside the box
    // each layer extends at its edge value, so that a shadow fades with the
    // face beside it. Empty for none. The engine's material primitive draws
    // it; the built-in path, paint_surface_material, draws the material
    // unmasked.
    std::vector<MaterialMaskLayer> masks;
    // A reflection of the finished face (MaterialReflection), drawn after
    // the mask; none by default.
    stxlib::Optional<MaterialReflection> reflection;
    // The final quantization (MaterialDither); none by default.
    MaterialDither dither{MaterialDither::none};
    // The material's own transform (MaterialTransform); the identity by
    // default.
    MaterialTransform transform;
    // The material's clip path (MaterialClipPath); none by default.
    std::optional<MaterialClipPath> clip_path;
    // A gradient's transitions drawn as a coarse ordered dither, in cells of
    // this many logical units: where two
    // stops meet, the deeper color scatters over the lighter one in square
    // cells by a 4 x 4 Bayer threshold, instead of blending smoothly, as a
    // dry-brush edge breaks one wash into another. 0 draws gradients smooth.
    // From 0 to maximum_stucco.
    double stucco{};
    // A static rim relief (MaterialRimRelief), or none.
    std::optional<MaterialRimRelief> rim_relief;
    // An image composited over the finished face (MaterialOverlay), or
    // none.
    std::optional<MaterialOverlay> overlay;
    [[nodiscard]] static SurfaceMaterial from_parts(
        const MaterialFillLayer* fills, std::size_t fill_count,
        const MaterialShadow* shadows, std::size_t shadow_count,
        const MaterialBorder* border, double corner_radius);
    [[nodiscard]] static SurfaceMaterial from_parts(
        const MaterialFillLayer* fills, std::size_t fill_count,
        const MaterialShadow* shadows, std::size_t shadow_count,
        const MaterialBorder* border, const MaterialBorderEdges* border_edges,
        double corner_radius);
    [[nodiscard]] static SurfaceMaterial from_parts(
        const MaterialFillLayer* fills, std::size_t fill_count,
        const MaterialShadow* shadows, std::size_t shadow_count,
        const MaterialBorder* border, const MaterialBorderEdges* border_edges,
        const MaterialKeyline* keylines, std::size_t keyline_count,
        double corner_radius);
    friend bool operator==(const SurfaceMaterial& left,
                           const SurfaceMaterial& right) noexcept(noexcept(
        left.fills == right.fills && left.shadows == right.shadows &&
        left.glows == right.glows &&
        left.border == right.border && left.border_edges == right.border_edges &&
        left.keylines == right.keylines &&
        left.corner_radius == right.corner_radius &&
        left.corner_radii == right.corner_radii &&
        left.colour_filter == right.colour_filter &&
        left.drop_shadow == right.drop_shadow &&
        left.filter_blur == right.filter_blur && left.finish == right.finish &&
        left.masks == right.masks && left.reflection == right.reflection &&
        left.dither == right.dither && left.stucco == right.stucco && left.transform == right.transform &&
        left.clip_path == right.clip_path && left.rim_relief == right.rim_relief &&
        left.overlay == right.overlay)) {
        return left.fills == right.fills && left.shadows == right.shadows &&
               left.glows == right.glows &&
               left.border == right.border &&
               left.border_edges == right.border_edges &&
               left.keylines == right.keylines &&
               left.corner_radius == right.corner_radius &&
               left.corner_radii == right.corner_radii &&
               left.colour_filter == right.colour_filter &&
               left.drop_shadow == right.drop_shadow &&
               left.filter_blur == right.filter_blur &&
               left.finish == right.finish && left.masks == right.masks &&
               left.reflection == right.reflection &&
               left.dither == right.dither && left.stucco == right.stucco && left.transform == right.transform &&
               left.clip_path == right.clip_path && left.rim_relief == right.rim_relief &&
               left.overlay == right.overlay;
    }
};

} // namespace gui_forms
