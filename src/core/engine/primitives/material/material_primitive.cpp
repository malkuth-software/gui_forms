#include "../../../collections/array.hpp"
#include "material_primitive.hpp"
#include "../../../failure/fail_fast.hpp"

#include "material_bake_policy.hpp"
#include "material_image.hpp"
#include "../kernel/backplane_read.hpp"
#include "../kernel/box_blur.hpp"
#include "../kernel/dither.hpp"
#include "../finish/finish_kernel.hpp"
#include "../kernel/pixel_kernel.hpp"
#include "../procedural/procedural_pattern.hpp"

#include "stxlib/math.hpp"
#include "gui_forms/types/part_raster/part_raster.hpp"
#include "gui_forms/engine/part_shape/part_shape.hpp"
#include "gui_forms/types/linear_light/linear_light.hpp"
#include "gui_forms/surface_material/painting/surface_material_painting.hpp"
#include "gui_forms/surface_material/presets/material_presets.hpp"
#include "gui_forms/theme/perception/perception.hpp"
#include "gui_forms/theme/types/theme_types.hpp"

#include <stdexcept>
#include <stxlib/optional.hpp>
#include <algorithm>
#include <limits>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <memory>
#include <new>
#include <numeric>
#include <optional>
#include <span>
#include <utility>
#include <string_view>
#include <vector>

// Identical bytes on every host: no fused multiply-add.
// Only in the reference arithmetic (GUI_FORMS_REFERENCE_ARITHMETIC, owner
// 2026-11-16): deployment builds leave contraction on (CMakeLists.txt,
// "Floating-point contraction").
#if defined(__clang__) && defined(GUI_FORMS_REFERENCE_ARITHMETIC)
#pragma clang fp contract(off)
#endif

namespace gui_forms::engine_primitives {
namespace {

// -- the descriptor ----------------------------------------------------------------

// The recipe roles in ControlVisualRole's order, then `family`: the recipe
// of the part's own family (PartPaint::family, T3 EC1), so that a theme's
// material fields on any part keep that part's recipe as their floor.
constexpr stx::Array<std::string_view, 18> recipe_names{
    "window", "panel", "card", "button", "accent_button", "command_button", "choice", "editor",
    "menu_item", "selection", "progress", "tool_tip", "link", "visited_link", "notice", "badge", "popup", "family"};
constexpr double family_recipe = 17.0;
static_assert(recipe_names.size() == static_cast<std::size_t>(ControlVisualRole::count) + 1U,
              "one choice per recipe role, then the family's");

constexpr PartRole material_roles[] = {PartRole::region, PartRole::face,  PartRole::actuator, PartRole::well,
                                   PartRole::track,  PartRole::thumb, PartRole::chip, PartRole::plot,
                                      PartRole::selection};

// The states part_visual_context reads to choose the recipe's state. The
// raster is also redrawn whenever the material lent for the state differs.
constexpr AnatomyState material_states[] = {
    AnatomyState::hot,         AnatomyState::pressed,       AnatomyState::captured,  AnatomyState::selected,
    AnatomyState::checked,     AnatomyState::current,       AnatomyState::open,      AnatomyState::active_tool,
    AnatomyState::focus_visible, AnatomyState::preselect,   AnatomyState::disabled,  AnatomyState::unavailable};

enum MaterialParameter : std::size_t {
    material_recipe,
    material_shape,
    material_parameter_count,
};

// The default recipe is the part's family's (EC1; the button's, position 3,
// before engine 0.3). The shape (E9.6) is the box's outline; a rounded
// rectangle takes its radii from the material.
constexpr PrimitiveParameterDeclaration material_parameters[] = {
    {"recipe", PrimitiveParameterKind::choice, 0.0, 0.0, family_recipe, {}, false, recipe_names},
    {"shape", PrimitiveParameterKind::choice, 0.0, 0.0, 0.0, {}, false, part_shape_names},
};
static_assert(std::size(material_parameters) == material_parameter_count, "one declaration per material parameter");

// The declared cost is the most the load check admits; a material's real
// bake is bounded by its effort instead (accepts, material_bake_policy.hpp).
constexpr PrimitiveDescriptor material_descriptor{
    "material",
    EngineVersion{0, 2},
    material_roles,
    material_states,
    material_parameters,
    PrimitiveCost{512U, 64U, 0U},
    Insets{material_outset, material_outset, material_outset, material_outset},
    0U};

// -- the look: every layer resolved to device pixels, before the loops -----------

struct ResolvedShadow final {
    // The shadow's rectangle (an outer shadow's shape, an inset shadow's
    // hole), the outline drawn in it, the largest of its corners' radii
    // (where it differs from the rectangle: see beyond_straight), and 1 / σ'.
    Rect shape{};
    PartShape outline{};
    double radius{};
    double inverse_sigma{};
    Color colour{};
    // An inset shadow whose hole is empty covers the whole box.
    bool solid{};
    // A glow (MaterialGlow): an outer shadow at no offset whose colour is
    // added to what lies beneath it rather than composited over it.
    bool additive{};
    // An over glow: its coverage is kept while the outer layers are
    // evaluated and added after the face's layers, within the box.
    bool over{};
};

// The outer shadows, then the glows (under and over).
constexpr std::size_t maximum_outer = SurfaceMaterial::maximum_shadows + SurfaceMaterial::maximum_glows;

// The glow's reach is within the material's outsets, so that the
// destination holds all of it (valid_surface_material).
static_assert(SurfaceMaterial::maximum_glow_reach <= material_outset, "a glow stays within the material's outsets");

// How a gradient's colour between two stops enters the pixel arithmetic,
// chosen once per bake from the material's dither (resolve_look_at).
enum class StopEncoding : std::uint8_t {
    // Rounded to the nearest sRGB byte by the engine's integer tables
    // (interpolate_linear_light, or interpolate_srgb for a layer mixed in
    // sRGB), as the Skia painter's stops are: the undithered bake.
    nearest_byte,
    // Kept between sRGB bytes (ramp_colour), so that the
    // dither's threshold, not an earlier rounding, chooses each pixel's
    // byte. Rounded to a byte first, every pixel of a ramp would already be
    // whole and every threshold would leave it as it is: the three dither
    // modes would bake the same bytes.
    continuous,
};

// One stop of a gradient layer's ramp (MaterialRamp): its offset and
// colour, and its colour channels premultiplied by its alpha in the layer's
// space: linear light's 16-bit level (linear_light_of_srgb) times alpha, at
// most 65535 × 255, or the sRGB byte times alpha.
struct RampStop final {
    double offset{};
    Color colour{};
    std::array<std::uint32_t, 3> premultiplied{};
};

// A gradient layer's ramp, built once per bake in the layer's interpolation
// space (build_ramp): its stops with their channels already decoded and
// premultiplied in that space, so that a pixel mixes two rows by its weight
// and encodes once (ramp_colour), the integers interpolate_linear_light and
// interpolate_srgb compute, and so their bytes exactly. The rows are the
// stops, not sampled colours: a sampled table exact to the byte would need a
// row for every weight step, 65,537 a span.
struct MaterialRamp final {
    std::array<RampStop, maximum_gradient_stops> stops{};
    std::size_t count{};
    GradientInterpolation interpolation{GradientInterpolation::linear_light};
};

struct ResolvedFill final {
    MaterialFillKind kind{MaterialFillKind::solid};
    Color colour{};
    // A linear gradient's t = (x − origin_x) × step_x + (y − origin_y) ×
    // step_y; a radial gradient's centre and inverse radii.
    double origin_x{};
    double origin_y{};
    double step_x{};
    double step_y{};
    double inverse_radius_x{};
    double inverse_radius_y{};
    // A focused radial gradient's focus in the unit circle's coordinates
    // (offsets from the centre over the radii) and 1 / (1 − |focus|²).
    bool focused{};
    double focus_x{};
    double focus_y{};
    double focal_scale{1.0};
    // A conic gradient's centre is the origin; t is the turn clockwise from
    // up past `from_turn` (in [0, 1)), times the turns to one period.
    double from_turn{};
    double periods_per_turn{1.0};
    GradientSpreadMode spread{GradientSpreadMode::pad};
    StopEncoding stop_encoding{StopEncoding::nearest_byte};
    // A gradient's stucco cell in device pixels (SurfaceMaterial::stucco):
    // 0 blends its stops smoothly.
    double stucco_cell{};
    MaterialBlendMode blend{MaterialBlendMode::normal};
    // Borrowed from the material for the bake: the stucco reads the stops,
    // the colour the ramp built from them.
    std::span<const GradientStop> stops{};
    MaterialRamp ramp{};
    // An image fill's opacity and its resampled layer (MaterialImages).
    double opacity{1.0};
    std::size_t image{};
};

// One mask layer (E9.6): its fill, how its sample is read, and how it
// joins the layers beneath.
struct ResolvedMask final {
    ResolvedFill fill{};
    MaterialMaskMode mode{MaterialMaskMode::alpha};
    MaterialMaskComposite composite{MaterialMaskComposite::add};
};

struct ResolvedBand final {
    Rect band{};
    Color colour{};
    bool clipped{};
};

constexpr std::size_t maximum_bands = 4U + SurfaceMaterial::maximum_keylines;

// A ring of a rounded box's single edges or of one keyline (a box with
// corners draws them as rings, as CSS draws a rounded box's edge colours):
// the pixels between `outer` and `inner`, each drawn in the colour of the
// box edge it lies nearest, split along the 45-degree lines from the box's
// corners. `colours` holds the four edges' colours (top, right, bottom,
// left); an edge without a colour leaves its part of the ring clear.
struct ResolvedRing final {
    Rect outer{};
    PartShape outer_shape{};
    Rect inner{};
    PartShape inner_shape{};
    std::array<std::optional<Color>, 4> colours{};
};

constexpr std::size_t maximum_rings = 1U + SurfaceMaterial::maximum_keylines;

constexpr double quarter_turn = 3.14159265358979323846264338327950288 * 0.5;

// A dashed or dotted border's path (E9.6): the border's centre line, half
// its width inside the box, walked clockwise from the end of the top-left
// corner (from the top, for a circle). `starts` holds the arc length at
// which each of the line's eight pieces begins: the top edge, the top-right
// arc, the right edge, the bottom-right arc, the bottom edge, the
// bottom-left arc, the left edge and the top-left arc. `period` is one dash
// and its gap (or one dot and its gap), stretched so that a whole number go
// round; `dash` is a dash's length.
struct BorderPath final {
    MaterialBorderStyle style{MaterialBorderStyle::solid};
    bool circle{};
    Rect line{};
    PartCornerRadii radii{};
    std::array<double, 8> starts{};
    double period{};
    double dash{};
    double width{};
};

struct MaterialLook final {
    Rect box{};
    PartShape box_shape{};
    // Two bands of pixel centres the box covers fully, avoiding its rounded
    // corners: there its coverage is exactly 1 without its signed distance.
    Rect wide_interior{};
    Rect tall_interior{};
    std::array<ResolvedShadow, maximum_outer> outer{};
    std::size_t outer_count{};
    std::array<ResolvedShadow, SurfaceMaterial::maximum_shadows> inset{};
    std::size_t inset_count{};
    // The fills that draw: a solid fill of alpha 0 composites nothing and is
    // left out (blending a zero unit over a pixel leaves its bytes as they
    // are). Each keeps its index among the material's fills (`image`).
    std::array<ResolvedFill, SurfaceMaterial::maximum_fill_layers> fills{};
    std::size_t fill_count{};
    // Whether any layer reads the box's coverage; when none does, the pixel
    // loop does not compute it.
    bool reads_inside{};
    // Whether a fill blends other than source-over: the fills are then
    // gathered into one face before it meets the shadows (MaterialBlendMode).
    bool face_blends{};
    // The colour filter, applied to each finished pixel (E9.6).
    bool filtered{};
    MaterialColourMatrix filter{};
    // The colour filter's table stage after `filter`, if it has one.
    std::optional<MaterialColourTable> table{};
    bool border{};
    Color border_colour{};
    Rect border_inner{};
    PartShape border_inner_shape{};
    BorderPath border_path{};
    // The border's single edges, then the keylines.
    std::array<ResolvedBand, maximum_bands> bands{};
    std::size_t band_count{};
    // A rounded box's single edges, then its keylines, as rings.
    std::array<ResolvedRing, maximum_rings> rings{};
    std::size_t ring_count{};
    // The mask's layers (E9.6), bottom first, each evaluated at each pixel
    // centre moved into the box, so that outside the box it extends at its
    // edge value; an image layer's variant is MaterialImages' mask_layer.
    std::array<ResolvedMask, SurfaceMaterial::maximum_mask_layers> masks{};
    std::size_t mask_count{};
};

// An image mask's variant slot (E9.6), after the fills'.
constexpr std::size_t mask_layer = image_mask_variant_layer;
static_assert(mask_layer == SurfaceMaterial::maximum_fill_layers, "one variant per fill, then the mask's");

// The material a bake draws (E9.6): for a finish above 0, the material it
// describes (finished_surface_material), made into `storage`, which the
// caller keeps through its use; any other material as it is. Storage that
// cannot be allocated leaves the material drawn unfinished: the bakes are
// noexcept and still write every pixel.
const SurfaceMaterial& baked_material(const SurfaceMaterial& material,
                                      std::optional<SurfaceMaterial>& storage) noexcept {
    if (!(material.finish > 0.0)) {
        return material;
    }
    // Out of memory (or a size past what can be allocated), the material is
    // drawn without its finish, as before; any other refusal breaks the
    // finish's own invariant (its gloss stops are constant) and fails fast.
    try {
        storage = finished_surface_material(material);
    } catch (const std::bad_alloc&) {
        return material;
    } catch (const std::length_error&) {
        return material;
    } catch (const std::logic_error& error) {
        detail::fail_fast("material.finish", error.what());
    }
    return *storage;
}

double inverse_sigma_of(double blur, double scale) noexcept {
    const double sigma = blur * 0.5 * scale;
    // The pixel's own box filter adds a variance of 1/12.
    const double widened = std::sqrt(sigma * sigma + 1.0 / 12.0);
    const double inverse = 1.0 / widened;
    return inverse;
}

PartShape rounded(double radius) noexcept {
    PartShape shape{};
    shape.kind = PartShapeKind::rounded_rectangle;
    shape.corner_radius = radius;
    return shape;
}

Rect material_box(const PrimitiveTarget& target, double outset) noexcept {
    const double scale = target.scale.value;
    const Rect box{outset * scale, outset * scale, target.logical_size.width * scale,
                   target.logical_size.height * scale};
    return box;
}

double material_radius(const SurfaceMaterial& material, const PrimitiveTarget& target) noexcept {
    const double logical =
        target.corner_radius.present() ? std::max(0.0, *target.corner_radius.value()) : material.corner_radius;
    const double radius = logical * target.scale.value;
    return radius;
}

// The material's outline in device pixels (E9.6). A uniform outline is
// the rounded rectangle of one radius that every material had before E9.6;
// its layers keep that arithmetic exactly. Otherwise it is the parameter's
// shape: a rounded rectangle with the material's four corners, a pill, a
// circle or a capped end.
struct MaterialOutline final {
    PartShapeKind kind{PartShapeKind::rounded_rectangle};
    bool uniform{true};
    double radius{};
    PartCornerRadii corners{};
};

MaterialOutline material_outline(const SurfaceMaterial& material, const PrimitiveTarget& target,
                                 PartShapeKind kind) noexcept {
    MaterialOutline outline{};
    outline.kind = kind;
    outline.radius = material_radius(material, target);
    // A part's own radius overrides the material's corners.
    const bool own_radius = target.corner_radius.present();
    if (kind == PartShapeKind::rounded_rectangle && (own_radius || material.corner_radii.absent())) {
        return outline;
    }
    outline.uniform = false;
    if (kind == PartShapeKind::rounded_rectangle) {
        const double scale = target.scale.value;
        const MaterialCornerRadii& corners = (*material.corner_radii.value());
        outline.corners = PartCornerRadii{corners.top_left * scale, corners.top_right * scale,
                                          corners.bottom_right * scale, corners.bottom_left * scale};
    }
    return outline;
}

// The outline drawn in `rect`, its corners grown by `by` device pixels (a
// negative `by` shrinks them; a pill's, a circle's and a cap's follow the
// rectangle), and the largest of its drawn corners' radii. A circle's
// largest radius is half the rectangle's longer side, so that every pixel
// beyond its straight parts (there are none) is measured.
struct GrownOutline final {
    PartShape shape{};
    double radius{};
};

GrownOutline grown(const MaterialOutline& outline, Rect rect, double by) noexcept {
    GrownOutline result{};
    if (outline.uniform) {
        result.radius = std::max(0.0, outline.radius + by);
        result.shape = rounded(result.radius);
        return result;
    }
    result.shape.kind = outline.kind;
    if (outline.kind == PartShapeKind::circle) {
        result.radius = std::max(rect.width, rect.height) * 0.5;
        return result;
    }
    if (outline.kind == PartShapeKind::rounded_rectangle) {
        const PartCornerRadii& corners = outline.corners;
        result.shape.per_corner = true;
        result.shape.corners =
            PartCornerRadii{std::max(0.0, corners.top_left + by), std::max(0.0, corners.top_right + by),
                            std::max(0.0, corners.bottom_right + by), std::max(0.0, corners.bottom_left + by)};
    }
    const PartCornerRadii drawn = part_corner_radii(result.shape, rect);
    const double top = std::max(drawn.top_left, drawn.top_right);
    const double bottom = std::max(drawn.bottom_right, drawn.bottom_left);
    result.radius = std::max(top, bottom);
    return result;
}

Point resolved_point(Point point, MaterialCoordinateSpace space, Rect box, double scale) noexcept {
    if (space == MaterialCoordinateSpace::normalized) {
        const Point normalized{box.x + point.x * box.width, box.y + point.y * box.height};
        return normalized;
    }
    const Point logical{box.x + point.x * scale, box.y + point.y * scale};
    return logical;
}

// A CSS angle's unit direction: 0 degrees points up, 90 right (as
// resolve_css_linear_gradient, with the engine's sine and cosine).
Point css_direction(double angle_degrees) noexcept {
    double angle = std::fmod(angle_degrees, 360.0);
    if (angle < 0.0) {
        angle = angle + 360.0;
    }
    if (angle == 0.0 || angle == 360.0) {
        return Point{0.0, -1.0};
    }
    if (angle == 90.0) {
        return Point{1.0, 0.0};
    }
    if (angle == 180.0) {
        return Point{0.0, 1.0};
    }
    if (angle == 270.0) {
        return Point{-1.0, 0.0};
    }
    constexpr double degrees_to_radians = 3.14159265358979323846264338327950288 / 180.0;
    double turned_sine = 0.0;
    double turned_cosine = 0.0;
    stxlib::math::sincos(angle * degrees_to_radians, turned_sine, turned_cosine);
    const Point direction{turned_sine, -turned_cosine};
    return direction;
}

bool gradient_kind(MaterialFillKind kind) noexcept {
    const bool gradient = kind == MaterialFillKind::linear_gradient || kind == MaterialFillKind::radial_gradient ||
                          kind == MaterialFillKind::conic_gradient;
    return gradient;
}

// A channel's level in `space`, before premultiplying (RampStop).
std::uint32_t ramp_level(std::uint8_t channel, GradientInterpolation space) noexcept {
    if (space == GradientInterpolation::srgb) {
        return channel;
    }
    const std::uint32_t linear = gui_forms::detail::linear_light_decode_table[channel];
    return linear;
}

// The layer's ramp (MaterialRamp); a valid layer has at most
// maximum_gradient_stops stops.
MaterialRamp build_ramp(const MaterialFillLayer& layer) noexcept {
    MaterialRamp ramp{};
    ramp.interpolation = layer.interpolation;
    ramp.count = std::min(layer.stops.size(), ramp.stops.size());
    for (std::size_t index = 0U; index < ramp.count; ++index) {
        const GradientStop& stop = layer.stops[index];
        RampStop& row = ramp.stops[index];
        const std::uint32_t alpha = stop.color.alpha;
        row.offset = stop.offset;
        row.colour = stop.color;
        row.premultiplied = {ramp_level(stop.color.red, ramp.interpolation) * alpha,
                             ramp_level(stop.color.green, ramp.interpolation) * alpha,
                             ramp_level(stop.color.blue, ramp.interpolation) * alpha};
    }
    return ramp;
}

ResolvedFill resolve_fill(const MaterialFillLayer& layer, Rect box, double scale) noexcept {
    ResolvedFill fill{};
    fill.kind = layer.kind;
    fill.colour = layer.color;
    fill.spread = layer.spread;
    fill.blend = layer.blend;
    fill.stops = std::span<const GradientStop>(layer.stops.data(), layer.stops.size());
    if (gradient_kind(layer.kind)) {
        fill.ramp = build_ramp(layer);
    }
    fill.opacity = layer.opacity;
    // A procedural fill draws its ground until its pattern is lent (E10).
    if (layer.kind == MaterialFillKind::procedural) {
        fill.colour = layer.procedural.ground;
    }
    // A finish whose painting failed for want of storage draws its paint,
    // as a solid.
    if (layer.kind == MaterialFillKind::finish) {
        fill.colour = layer.finish.paint;
    }
    if (layer.kind == MaterialFillKind::linear_gradient) {
        Point start{};
        Point end{};
        if (layer.linear_geometry == MaterialLinearGeometry::css_angle) {
            const Point direction = css_direction(layer.angle_degrees);
            const Point centre{box.x + box.width * 0.5, box.y + box.height * 0.5};
            const double half = (std::abs(direction.x) * box.width + std::abs(direction.y) * box.height) * 0.5;
            start = Point{centre.x - direction.x * half, centre.y - direction.y * half};
            end = Point{centre.x + direction.x * half, centre.y + direction.y * half};
        } else {
            start = resolved_point(layer.start, layer.coordinate_space, box, scale);
            end = resolved_point(layer.end, layer.coordinate_space, box, scale);
        }
        const double across = end.x - start.x;
        const double down = end.y - start.y;
        const double length_squared = across * across + down * down;
        fill.origin_x = start.x;
        fill.origin_y = start.y;
        if (length_squared > 0.0) {
            fill.step_x = across / length_squared;
            fill.step_y = down / length_squared;
        }
    }
    if (layer.kind == MaterialFillKind::radial_gradient) {
        const Point centre = resolved_point(layer.center, layer.coordinate_space, box, scale);
        const bool normalized = layer.coordinate_space == MaterialCoordinateSpace::normalized;
        const double radius_x = normalized ? layer.radii.width * box.width : layer.radii.width * scale;
        const double radius_y = normalized ? layer.radii.height * box.height : layer.radii.height * scale;
        fill.origin_x = centre.x;
        fill.origin_y = centre.y;
        if (radius_x > 0.0) {
            fill.inverse_radius_x = 1.0 / radius_x;
        }
        if (radius_y > 0.0) {
            fill.inverse_radius_y = 1.0 / radius_y;
        }
        if (layer.focused) {
            const Point focus = resolved_point(layer.focus, layer.coordinate_space, box, scale);
            const double across = (focus.x - centre.x) * fill.inverse_radius_x;
            const double down = (focus.y - centre.y) * fill.inverse_radius_y;
            const double inside = 1.0 - (across * across + down * down);
            // A valid layer's focus is strictly inside; a focus rounding onto
            // the edge draws as a centred gradient.
            if (inside > 0.0 && std::isfinite(inside)) {
                fill.focused = true;
                fill.focus_x = across;
                fill.focus_y = down;
                fill.focal_scale = 1.0 / inside;
            }
        }
    }
    if (layer.kind == MaterialFillKind::conic_gradient) {
        const Point centre = resolved_point(layer.center, layer.coordinate_space, box, scale);
        const double turns = layer.angle_degrees / 360.0;
        fill.origin_x = centre.x;
        fill.origin_y = centre.y;
        fill.from_turn = turns - std::floor(turns);
        fill.periods_per_turn = 360.0 / layer.period_degrees;
    }
    return fill;
}

void add_band(MaterialLook& look, Rect band, Color colour, bool clipped) noexcept {
    if (band.width <= 0.0 || band.height <= 0.0 || look.band_count == maximum_bands) {
        return;
    }
    look.bands[look.band_count] = ResolvedBand{band, colour, clipped};
    look.band_count = look.band_count + 1U;
}

// The ring between `outline` grown in `box` by -`inset` and by
// -(`inset` + `width`) device pixels, without colours; none when it does not
// fit across the box.
std::optional<ResolvedRing> rounded_ring(const MaterialOutline& outline, Rect box, double inset,
                                         double width) noexcept {
    const double depth = inset + width;
    if (width <= 0.0 || depth * 2.0 > std::min(box.width, box.height)) {
        return std::nullopt;
    }
    ResolvedRing ring{};
    ring.outer = Rect{box.x + inset, box.y + inset, box.width - inset * 2.0, box.height - inset * 2.0};
    ring.outer_shape = grown(outline, ring.outer, -inset).shape;
    ring.inner = Rect{box.x + depth, box.y + depth, box.width - depth * 2.0, box.height - depth * 2.0};
    ring.inner_shape = grown(outline, ring.inner, -depth).shape;
    return ring;
}

void add_ring(MaterialLook& look, const ResolvedRing& ring) noexcept {
    if (look.ring_count == maximum_rings) {
        return;
    }
    look.rings[look.ring_count] = ring;
    look.ring_count = look.ring_count + 1U;
}

std::size_t edge_index(MaterialEdge edge) noexcept {
    switch (edge) {
    case MaterialEdge::top: return 0U;
    case MaterialEdge::right: return 1U;
    case MaterialEdge::bottom: return 2U;
    case MaterialEdge::left: return 3U;
    }
    // An edge outside the enumeration counts as the top.
    return 0U;
}

// The index (top, right, bottom, left) of the edge of `box` nearest the
// point: the 45-degree split from each corner. A tie goes to the earlier
// edge.
std::size_t nearest_edge(Rect box, double x, double y) noexcept {
    const std::array<double, 4> distances{y - box.y, box.right() - x, box.bottom() - y, x - box.x};
    std::size_t nearest = 0U;
    for (std::size_t index = 1U; index < distances.size(); ++index) {
        if (distances[index] < distances[nearest]) {
            nearest = index;
        }
    }
    return nearest;
}

// A keyline's band (as paint_material_keyline places it), in device pixels;
// none when the keyline does not fit across the box.
void add_keyline(MaterialLook& look, const MaterialKeyline& keyline, double scale, bool clipped) noexcept {
    const Rect box = look.box;
    const double inset = keyline.inset * scale;
    const double width = keyline.width * scale;
    const double reach = (inset + width * 0.5) * 2.0;
    switch (keyline.edge) {
    case MaterialEdge::top:
        if (reach > box.height) {
            return;
        }
        add_band(look, Rect{box.x + inset, box.y + inset, box.width - inset * 2.0, width}, keyline.color, clipped);
        return;
    case MaterialEdge::right:
        if (reach > box.width) {
            return;
        }
        add_band(look, Rect{box.right() - inset - width, box.y + inset, width, box.height - inset * 2.0},
                 keyline.color, clipped);
        return;
    case MaterialEdge::bottom:
        if (reach > box.height) {
            return;
        }
        add_band(look, Rect{box.x + inset, box.bottom() - inset - width, box.width - inset * 2.0, width},
                 keyline.color, clipped);
        return;
    case MaterialEdge::left:
        if (reach > box.width) {
            return;
        }
        add_band(look, Rect{box.x + inset, box.y + inset, width, box.height - inset * 2.0}, keyline.color, clipped);
        return;
    }
    // An edge outside the enumeration draws no keyline.
    return;
}

// A dashed or dotted border's path in `box`, `width` device pixels wide; a
// solid one where the line has no length.
BorderPath border_path(MaterialBorderStyle style, const MaterialOutline& outline, Rect box, double width) noexcept {
    BorderPath path{};
    if (style == MaterialBorderStyle::solid) {
        return path;
    }
    const double half = width * 0.5;
    path.line = Rect{box.x + half, box.y + half, box.width - width, box.height - width};
    if (path.line.width <= 0.0 || path.line.height <= 0.0) {
        return path;
    }
    double length = 0.0;
    if (outline.kind == PartShapeKind::circle && !outline.uniform) {
        path.circle = true;
        length = std::min(path.line.width, path.line.height) * 0.5 * quarter_turn * 4.0;
    } else {
        const GrownOutline line = grown(outline, path.line, -half);
        const PartCornerRadii radii = part_corner_radii(line.shape, path.line);
        const Rect& at = path.line;
        path.radii = radii;
        path.starts[1] = (at.right() - radii.top_right) - (at.x + radii.top_left);
        path.starts[2] = path.starts[1] + quarter_turn * radii.top_right;
        path.starts[3] = path.starts[2] + (at.bottom() - radii.bottom_right) - (at.y + radii.top_right);
        path.starts[4] = path.starts[3] + quarter_turn * radii.bottom_right;
        path.starts[5] = path.starts[4] + (at.right() - radii.bottom_right) - (at.x + radii.bottom_left);
        path.starts[6] = path.starts[5] + quarter_turn * radii.bottom_left;
        path.starts[7] = path.starts[6] + (at.bottom() - radii.bottom_left) - (at.y + radii.top_left);
        length = path.starts[7] + quarter_turn * radii.top_left;
    }
    // A dash of three widths and a gap of two; a dot one width across, one
    // every two widths.
    const bool dashed = style == MaterialBorderStyle::dashed;
    const double natural = dashed ? width * 5.0 : width * 2.0;
    const double count = std::max(1.0, std::floor(length / natural + 0.5));
    path.style = style;
    path.width = width;
    path.period = length / count;
    path.dash = dashed ? path.period * 0.6 : 0.0;
    return path;
}

// The look with the box's top-left corner at `box_origin`, in the
// destination's device pixels.
MaterialLook resolve_look_at(const SurfaceMaterial& material, const PrimitiveTarget& target,
                             Point box_origin, PartShapeKind kind) noexcept {
    const double scale = target.scale.value;
    MaterialLook look{};
    look.box = Rect{box_origin.x, box_origin.y, target.logical_size.width * scale,
                    target.logical_size.height * scale};
    const MaterialOutline outline = material_outline(material, target, kind);
    const GrownOutline drawn = grown(outline, look.box, 0.0);
    const double radius = drawn.radius;
    look.box_shape = drawn.shape;
    const Rect box = look.box;
    // A centre at least half a pixel inside the straight edges, and clear of
    // the corners' radius along the other axis, has a signed distance of at
    // most −0.5, where shape_coverage gives exactly 1.
    const double clear = std::max(radius, 0.5);
    look.wide_interior = Rect{box.x + 0.5, box.y + clear, box.width - 1.0, box.height - clear * 2.0};
    look.tall_interior = Rect{box.x + clear, box.y + 0.5, box.width - clear * 2.0, box.height - 1.0};
    for (const MaterialShadow& shadow : material.shadows) {
        const double spread = shadow.spread * scale;
        const double offset_x = shadow.offset.x * scale;
        const double offset_y = shadow.offset.y * scale;
        ResolvedShadow resolved{};
        resolved.inverse_sigma = inverse_sigma_of(shadow.blur_radius, scale);
        resolved.colour = shadow.color;
        if (!shadow.inset) {
            resolved.shape = Rect{box.x + offset_x - spread, box.y + offset_y - spread, box.width + spread * 2.0,
                                  box.height + spread * 2.0};
            const GrownOutline grown_outline = grown(outline, resolved.shape, spread);
            resolved.outline = grown_outline.shape;
            resolved.radius = grown_outline.radius;
            if (resolved.shape.width <= 0.0 || resolved.shape.height <= 0.0) {
                continue;
            }
            look.outer[look.outer_count] = resolved;
            look.outer_count = look.outer_count + 1U;
            continue;
        }
        resolved.shape = Rect{box.x + offset_x + spread, box.y + offset_y + spread, box.width - spread * 2.0,
                              box.height - spread * 2.0};
        const GrownOutline hole = grown(outline, resolved.shape, -spread);
        resolved.outline = hole.shape;
        resolved.radius = hole.radius;
        resolved.solid = resolved.shape.width <= 0.0 || resolved.shape.height <= 0.0;
        look.inset[look.inset_count] = resolved;
        look.inset_count = look.inset_count + 1U;
    }
    for (const MaterialGlow& glow : material.glows) {
        const double spread = glow.spread * scale;
        ResolvedShadow resolved{};
        resolved.inverse_sigma = inverse_sigma_of(glow.blur_radius, scale);
        resolved.colour = glow.color;
        resolved.additive = true;
        resolved.over = glow.placement == MaterialGlowPlacement::over;
        resolved.shape = Rect{box.x - spread, box.y - spread, box.width + spread * 2.0, box.height + spread * 2.0};
        // A uniform glow of negative spread may have a negative radius: as
        // zero, it bounds nothing (outer_coverage).
        const GrownOutline grown_outline = grown(outline, resolved.shape, spread);
        resolved.outline = grown_outline.shape;
        resolved.radius = outline.uniform ? radius + spread : grown_outline.radius;
        if (resolved.shape.width <= 0.0 || resolved.shape.height <= 0.0) {
            continue;
        }
        look.outer[look.outer_count] = resolved;
        look.outer_count = look.outer_count + 1U;
    }
    // A dithered bake keeps its gradients between bytes for the dither's
    // threshold (StopEncoding).
    const StopEncoding stop_encoding =
        material.dither == MaterialDither::none ? StopEncoding::nearest_byte : StopEncoding::continuous;
    for (std::size_t index = 0U; index < material.fills.size(); ++index) {
        const MaterialFillLayer& layer = material.fills[index];
        if (layer.kind == MaterialFillKind::solid && layer.color.alpha == 0U) {
            continue;
        }
        look.fills[look.fill_count] = resolve_fill(layer, box, scale);
        look.fills[look.fill_count].image = index;
        look.fills[look.fill_count].stop_encoding = stop_encoding;
        look.fills[look.fill_count].stucco_cell = material.stucco * scale;
        look.fill_count = look.fill_count + 1U;
        if (layer.blend != MaterialBlendMode::normal) {
            look.face_blends = true;
        }
    }
    // A valid material holds at most maximum_mask_layers layers.
    const std::size_t mask_count = std::min(material.masks.size(), look.masks.size());
    for (std::size_t index = 0U; index < mask_count; ++index) {
        const MaterialMaskLayer& layer = material.masks[index];
        ResolvedMask& resolved = look.masks[index];
        resolved.fill = resolve_fill(layer.source, box, scale);
        resolved.fill.image = mask_layer;
        resolved.fill.stop_encoding = stop_encoding;
        resolved.mode = layer.mode;
        resolved.composite = layer.composite;
    }
    look.mask_count = mask_count;
    if (material.border.present()) {
        const double width = (*material.border.value()).width * scale;
        look.border = true;
        look.border_colour = (*material.border.value()).color;
        look.border_inner = Rect{box.x + width, box.y + width, std::max(0.0, box.width - width * 2.0),
                                 std::max(0.0, box.height - width * 2.0)};
        look.border_inner_shape = grown(outline, look.border_inner, -width).shape;
        look.border_path = border_path((*material.border.value()).style, outline, box, width);
    }
    const MaterialBorderEdges& edges = material.border_edges;
    // A rounded box draws its single edges and keylines as rings (their
    // widths are equal: valid_surface_material); a square one as bands.
    const bool rounded_edges = radius > 0.0 && !edges.empty();
    if (rounded_edges) {
        const std::array<const stxlib::Optional<MaterialBorder>*, 4> sides{&edges.top, &edges.right, &edges.bottom,
                                                                            &edges.left};
        double width = 0.0;
        for (const stxlib::Optional<MaterialBorder>* side : sides) {
            const MaterialBorder* const border = (*side).value();
            if (border != nullptr) {
                width = std::max(width, (*border).width * scale);
            }
        }
        std::optional<ResolvedRing> ring = rounded_ring(outline, box, 0.0, width);
        if (ring) {
            for (std::size_t index = 0U; index < sides.size(); ++index) {
                const MaterialBorder* const border = (*sides[index]).value();
                if (border != nullptr) {
                    (*ring).colours[index] = (*border).color;
                }
            }
            add_ring(look, *ring);
        }
    }
    // A rounded box's keylines are rings that follow its corners, whatever
    // its border: as straight bands clipped to the box their square ends
    // showed inside the curve, so the lines seemed not to meet (owner,
    // 2026-11-29). Each ring is split at the 45-degree lines.
    if (radius > 0.0) {
        for (const MaterialKeyline& keyline : material.keylines) {
            std::optional<ResolvedRing> line = rounded_ring(outline, box, keyline.inset * scale, keyline.width * scale);
            if (!line) {
                continue;
            }
            (*line).colours[edge_index(keyline.edge)] = keyline.color;
            add_ring(look, *line);
        }
    }
    // A square box's single edges and keylines are bands drawn top, left,
    // then bottom, right: the lit edges first, so the shadowed bottom and
    // right edges cover the corners they share with them, as a Windows
    // bevel draws (the dark bottom-left and top-right corner pixels).
    if (edges.top.present() && !rounded_edges) {
        const double width = (*edges.top.value()).width * scale;
        add_band(look, Rect{box.x, box.y, box.width, width}, (*edges.top.value()).color, false);
    }
    if (edges.left.present() && !rounded_edges) {
        const double width = (*edges.left.value()).width * scale;
        add_band(look, Rect{box.x, box.y, width, box.height}, (*edges.left.value()).color, false);
    }
    if (edges.bottom.present() && !rounded_edges) {
        const double width = (*edges.bottom.value()).width * scale;
        add_band(look, Rect{box.x, box.bottom() - width, box.width, width}, (*edges.bottom.value()).color, false);
    }
    if (edges.right.present() && !rounded_edges) {
        const double width = (*edges.right.value()).width * scale;
        add_band(look, Rect{box.right() - width, box.y, width, box.height}, (*edges.right.value()).color, false);
    }
    if (radius <= 0.0) {
        constexpr stx::Array<MaterialEdge, 4> lit_first{MaterialEdge::top, MaterialEdge::left, MaterialEdge::bottom,
                                                        MaterialEdge::right};
        for (const MaterialEdge edge : lit_first.view()) {
            for (const MaterialKeyline& keyline : material.keylines) {
                if (keyline.edge == edge) {
                    add_keyline(look, keyline, scale, false);
                }
            }
        }
    }
    if (material.colour_filter) {
        look.filtered = true;
        look.filter = *material.colour_filter;
        const MaterialColourTable* const table = material.colour_filter.table();
        if (table != nullptr) {
            look.table = *table;
        }
    }
    bool over_glows = false;
    for (std::size_t index = 0U; index < look.outer_count; ++index) {
        if (look.outer[index].over) {
            over_glows = true;
        }
    }
    look.reads_inside = look.fill_count > 0U || look.inset_count > 0U || look.border || over_glows ||
                        look.ring_count > 0U || material.rim_relief.has_value();
    for (std::size_t index = 0U; index < look.band_count; ++index) {
        if (look.bands[index].clipped) {
            look.reads_inside = true;
        }
    }
    return look;
}

MaterialLook resolve_look(const SurfaceMaterial& material, const PrimitiveTarget& target, double outset,
                          PartShapeKind kind) noexcept {
    const Rect box = material_box(target, outset);
    const MaterialLook look = resolve_look_at(material, target, Point{box.x, box.y}, kind);
    return look;
}

// -- image fills -------------------------------------------------------------------

// Each image fill's lent variant and where its pixels show, by fill index:
// for destination column x and row y, the variant's byte at rows[y] +
// columns[x], or none where either is outside_offset (beyond a single
// image's tile). `variant` is null for a fill that is not an image, or whose
// variant was not lent or whose maps could not be stored (it then draws
// nothing). Borrowed from the target for the bake.
// The offset of a column or row that shows no image.
constexpr std::size_t outside_offset = std::numeric_limits<std::size_t>::max();

// A variant pixel index as a byte offset at `stride` bytes per index.
std::size_t image_offset(std::uint32_t index, std::size_t stride) noexcept {
    if (index == outside_image) {
        return outside_offset;
    }
    const std::size_t offset = static_cast<std::size_t>(index) * stride;
    return offset;
}

struct MaterialImageLayer final {
    const PartRaster* variant{};
    std::vector<std::size_t> columns;
    std::vector<std::size_t> rows;
    // A finish fill's pixels (prepare_finishes), painted for this bake and
    // released with it: the destination's extent, the box's pixels painted
    // and the rest transparent. `variant` borrows it.
    std::shared_ptr<PartRaster> painted;
};

// A rim relief's dots for one bake (MaterialRimRelief, prepare_rim): the
// lattice of one `side` x `side` dot in every 2·side x 2·side cell, from
// the box's top-left corner rounded to a device pixel (`origin_x`,
// `origin_y`), dot (i, j) covering device columns [(2i + 1)·side,
// (2i + 2)·side) and rows likewise from it; each dot's signed step, row by
// row (positive a lit step, negative a shaded one, 0 no dot); and the three
// colours of each side in step order. `drawn` false when the material has
// no relief, its strength is 0, the box holds no dot or the steps could not
// be stored.
struct RimDots final {
    bool drawn{};
    // Coverage of an inner dot is inside; an outer dot uses 1 - inside.
    double origin_coverage{};
    double coverage_slope{1.0};
    std::uint32_t side{1U};
    std::int64_t origin_x{};
    std::int64_t origin_y{};
    std::size_t columns{};
    std::size_t rows{};
    std::vector<std::int8_t> steps;
    std::array<Color, 3> lit{};
    std::array<Color, 3> shaded{};
};

// What a bake prepares beside the look: the image fills' maps, then the
// rim relief's dots.
struct MaterialImages final {
    std::array<MaterialImageLayer, maximum_image_variants> layers{};
    RimDots rim{};
};

// Maps a procedural fill's lent pattern onto the destination (E10): a
// tile repeats from the box's first device pixel, one tile pixel to one
// destination pixel; the fresco is stretched over the box as an image is.
// A pattern made for another extent is not composited.
void map_pattern(const ProceduralFill& pattern, Rect box, double scale, const PartRaster& variant,
                 DeviceExtent extent, MaterialImageLayer& mapped) noexcept {
    const DeviceExtent wanted = procedural_extent(pattern, box, scale);
    if (!(variant.extent() == wanted)) {
        return;
    }
    const bool stretched = pattern.pattern == ProceduralPattern::fresco;
    try {
        std::vector<std::uint32_t> map{};
        if (stretched) {
            ImageAxisPlacement across{};
            across.start = box.x;
            across.length = box.width;
            across.source_length = wanted.width;
            map_image_variant(across, wanted.width, 0U, 0U, extent.width, map);
        } else {
            map_procedural_tile(box.x, wanted.width, extent.width, map);
        }
        mapped.columns.resize(map.size());
        for (std::size_t column = 0U; column < map.size(); ++column) {
            mapped.columns[column] = static_cast<std::size_t>(map[column]) * part_raster_bytes_per_pixel;
        }
        if (stretched) {
            ImageAxisPlacement down{};
            down.start = box.y;
            down.length = box.height;
            down.source_length = wanted.height;
            map_image_variant(down, wanted.height, 0U, 0U, extent.height, map);
        } else {
            map_procedural_tile(box.y, wanted.height, extent.height, map);
        }
        mapped.rows.resize(map.size());
        for (std::size_t row = 0U; row < map.size(); ++row) {
            mapped.rows[row] = static_cast<std::size_t>(map[row]) * variant.row_bytes();
        }
        mapped.variant = &variant;
    } catch (const std::bad_alloc&) {
        mapped = MaterialImageLayer{};
    } catch (const std::length_error&) {
        mapped = MaterialImageLayer{};
    }
}

// Maps image layer `layer`'s lent variant, the variant slot `index`'s,
// onto the destination. A variant made for another size is not mapped, and
// storage that cannot be allocated leaves `mapped` without a variant.
void map_image(const MaterialFillLayer& layer, std::size_t index, Rect box, double scale, const PartRaster& variant,
               DeviceExtent extent, MaterialImageLayer& mapped) noexcept {
    const ImageVariantRequest wanted = image_variant_request(layer, index, box, scale);
    if (!(variant.extent() == wanted.extent)) {
        return;
    }
    try {
        std::vector<std::uint32_t> map{};
        const ImageAxisPlacement across =
            image_placement_across(layer, box.x, box.width, scale, layer.image_pixel_size.width);
        map_image_variant(across, wanted.extent.width, wanted.fixed[0], wanted.fixed[2], extent.width, map);
        mapped.columns.resize(map.size());
        for (std::size_t column = 0U; column < map.size(); ++column) {
            mapped.columns[column] = image_offset(map[column], part_raster_bytes_per_pixel);
        }
        const ImageAxisPlacement down =
            image_placement_down(layer, box.y, box.height, scale, layer.image_pixel_size.height);
        map_image_variant(down, wanted.extent.height, wanted.fixed[1], wanted.fixed[3], extent.height, map);
        mapped.rows.resize(map.size());
        for (std::size_t row = 0U; row < map.size(); ++row) {
            mapped.rows[row] = image_offset(map[row], variant.row_bytes());
        }
        mapped.variant = &variant;
    } catch (const std::bad_alloc&) {
        mapped = MaterialImageLayer{};
    } catch (const std::length_error&) {
        mapped = MaterialImageLayer{};
    }
}

// Gives a map's outputs whose centres lie before `start` the entry of the
// first output whose centre does not, and those past `end` the last such
// output's: a mask extends outward at its edge value (E9.6).
void extend_at_box(std::vector<std::size_t>& map, double start, double end) noexcept {
    if (map.empty()) {
        return;
    }
    const double last_output = static_cast<double>(map.size() - 1U);
    const double first = std::clamp(std::ceil(start - 0.5), 0.0, last_output);
    const double last = std::clamp(std::floor(end - 0.5), 0.0, last_output);
    if (first > last) {
        return;
    }
    const std::size_t first_index = static_cast<std::size_t>(first);
    const std::size_t last_index = static_cast<std::size_t>(last);
    const std::size_t first_entry = map[first_index];
    const std::size_t last_entry = map[last_index];
    for (std::size_t output = 0U; output < first_index; ++output) {
        map[output] = first_entry;
    }
    for (std::size_t output = last_index + 1U; output < map.size(); ++output) {
        map[output] = last_entry;
    }
}

// The device rectangle a finish is anchored to and painted over: the
// box's, its origin and size rounded to whole pixels, so that a region
// bake (bake_material_region) shifted by whole pixels anchors it alike.
FinishRect finish_surface(Rect box) noexcept {
    const double left = std::floor(box.x + 0.5);
    const double top = std::floor(box.y + 0.5);
    const double right = std::floor(box.right() + 0.5);
    const double bottom = std::floor(box.bottom() + 0.5);
    const FinishRect surface{static_cast<std::int64_t>(left), static_cast<std::int64_t>(top),
                             static_cast<std::int64_t>(right - left), static_cast<std::int64_t>(bottom - top)};
    return surface;
}

// Paints each finish fill (skeudoindustrial surfaces, phase 1) over the
// box, into a raster of the destination's extent that the bake owns: the
// finish kernel needs no variant, only its two scratch rows. Storage that
// cannot be allocated leaves that layer without pixels, and the fill draws
// its paint as a solid (resolve_fill): fill() is noexcept and still writes
// every pixel.
void prepare_finishes(const SurfaceMaterial& material, const PrimitiveTarget& target, const MaterialLook& look,
                      DeviceExtent extent, MaterialImages& images) noexcept {
    const double scale = target.scale.value;
    const FinishRect surface = finish_surface(look.box);
    const FinishRect whole{0, 0, static_cast<std::int64_t>(extent.width), static_cast<std::int64_t>(extent.height)};
    FinishScratch scratch{};
    for (std::size_t index = 0U; index < material.fills.size(); ++index) {
        const MaterialFillLayer& layer = material.fills[index];
        if (layer.kind != MaterialFillKind::finish) {
            continue;
        }
        try {
            if (scratch.upper.empty()) {
                reserve_finish_scratch(scratch, extent.width);
            }
            std::shared_ptr<PartRaster> painted = PartRaster::create(extent, target.scale);
            if (!painted) {
                continue;
            }
            const PartRasterView view = (*painted).view();
            static_cast<void>(paint_finish(layer.finish, scale, surface, whole, view, scratch));
            MaterialImageLayer& mapped = images.layers[index];
            mapped.painted = std::move(painted);
            mapped.variant = mapped.painted.get();
        } catch (const std::bad_alloc&) {
            continue;
        } catch (const std::length_error&) {
            // A scratch or raster larger than can be allocated: the finish
            // is skipped, as for an allocation that fails.
            continue;
        }
    }
}

// The material's image mask layer's fill (E9.6; a valid material has at
// most one), or null.
const MaterialFillLayer* image_mask_source(const SurfaceMaterial& material) noexcept {
    for (const MaterialMaskLayer& layer : material.masks) {
        if (layer.source.kind == MaterialFillKind::image) {
            return &layer.source;
        }
    }
    return nullptr;
}

// Maps each image fill's lent variant, each procedural fill's lent
// pattern and an image mask's lent variant onto the destination, after
// painting the finish fills. Storage that cannot be allocated leaves that
// layer without a variant: fill() is noexcept and still writes every pixel.
void prepare_images(const SurfaceMaterial& material, const PrimitiveTarget& target, const MaterialLook& look,
                    DeviceExtent extent, MaterialImages& images) noexcept {
    prepare_finishes(material, target, look, extent, images);
    if (target.variants == nullptr) {
        return;
    }
    const double scale = target.scale.value;
    for (std::size_t index = 0U; index < material.fills.size(); ++index) {
        const MaterialFillLayer& layer = material.fills[index];
        if (layer.kind != MaterialFillKind::image && layer.kind != MaterialFillKind::procedural) {
            continue;
        }
        const std::shared_ptr<const PartRaster>& lent = (*target.variants).layers[index];
        if (!lent) {
            continue;
        }
        const PartRaster& variant = *lent;
        if (layer.kind == MaterialFillKind::procedural) {
            map_pattern(layer.procedural, look.box, scale, variant, extent, images.layers[index]);
            continue;
        }
        map_image(layer, index, look.box, scale, variant, extent, images.layers[index]);
    }
    const MaterialFillLayer* const image_mask = image_mask_source(material);
    if (image_mask == nullptr) {
        return;
    }
    const std::shared_ptr<const PartRaster>& lent_mask = (*target.variants).layers[mask_layer];
    if (!lent_mask) {
        return;
    }
    MaterialImageLayer& mask = images.layers[mask_layer];
    map_image(*image_mask, mask_layer, look.box, scale, *lent_mask, extent, mask);
    if (mask.variant == nullptr) {
        return;
    }
    extend_at_box(mask.columns, look.box.x, look.box.right());
    extend_at_box(mask.rows, look.box.y, look.box.bottom());
}

// -- the rim relief (MaterialRimRelief) ---------------------------------------------

// Plan Paint's dithered cloth-bulge law (bulge_primitives.cpp) laid as a
// band inside the part's outline (owner, 2026-11-29; the working reference
// is drawRim in mockups/gui-material-candidate-1.html).

// The ordered 4 x 4 threshold, indexed by lattice row then column, as the
// dithered bulge's.
constexpr std::array<double, 16> rim_bayer{0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0,
                                           3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0};
// The field's exponent: 1 - t^q, q = 2.2, as the bulge's.
constexpr double rim_exponent = 2.2;
// The light comes from the upper left; the edges turned away from it take
// 0.7 of their facing.
constexpr double rim_light_x = -0.6;
constexpr double rim_light_y = -0.8;
constexpr double rim_far_side = 0.7;
// The face's colour moved in OKLab lightness for an absent rim colour.
constexpr double rim_default_lightness = 0.12;

// A dot's side in device pixels at display scale s: k = max(1, floor(s +
// 0.5)), as the dithered bulge's lattice.
std::uint32_t rim_dot_side(double scale) noexcept {
    const double rounded = std::floor(scale + 0.5);
    const double side = std::max(1.0, rounded);
    return static_cast<std::uint32_t>(side);
}

// The device pixels along either axis after which a rim relief's dots
// repeat: four lattice cells of 2k pixels, the Bayer threshold's period.
// 1 for a material with no relief.
std::uint32_t rim_period(const SurfaceMaterial& material, double scale) noexcept {
    if (!material.rim_relief.has_value()) {
        return 1U;
    }
    const std::uint32_t period = 8U * rim_dot_side(scale);
    return period;
}

// The period that slices and repeated spans must keep: the least common
// multiple of the dither's (`dither_side`) and the rim relief's, so that
// every copy lies on the same cell of both patterns.
std::uint32_t pattern_period(const SurfaceMaterial& material, std::uint32_t dither_side, double scale) noexcept {
    const std::uint32_t dither = std::max(dither_side, 1U);
    const std::uint32_t rim = rim_period(material, scale);
    const std::uint32_t period = std::lcm(dither, rim);
    return period;
}

// The relief's field in device pixels: the outline, the band, half a
// logical unit (the step of the slope's central difference) and which way
// it turns.
struct RimField final {
    PartShape shape{};
    Rect box{};
    double band{};
    double half_step{};
    bool raised{};
    double depth_sign{1.0};
};

// How far inside the outline a point lies: positive inside.
double rim_depth(const RimField& field, double x, double y) noexcept {
    const double depth = -shape_signed_distance(field.shape, field.box, Point{x, y});
    return depth;
}

// The signed tone at a lattice point, at full strength: the field 1 -
// (d / band)^2.2 within the band, times the outward normal's facing to the
// light (the distance field's slope, reversed), the far side at 0.7; a sunk
// rim's tone is its negative. 0 outside the band.
double rim_tone(const RimField& field, double x, double y) noexcept {
    const double depth = field.depth_sign * rim_depth(field, x, y);
    if (!(depth > 0.0) || !(depth < field.band)) {
        return 0.0;
    }
    const double ratio = depth / field.band;
    const double weight = 1.0 - stxlib::math::pow(ratio, rim_exponent);
    const double step = field.half_step;
    const double normal_x = rim_depth(field, x - step, y) - rim_depth(field, x + step, y);
    const double normal_y = rim_depth(field, x, y - step) - rim_depth(field, x, y + step);
    const double length = std::sqrt(normal_x * normal_x + normal_y * normal_y);
    const double divisor = length > 0.0 ? length : 1.0;
    const double facing = (normal_x * rim_light_x + normal_y * rim_light_y) / divisor;
    const double side = facing > 0.0 ? 1.0 : rim_far_side;
    const double turned = weight * facing * side;
    const double tone = field.raised ? turned : -turned;
    return tone;
}

// Three steps per side, as the dithered bulge's: s = clamp(v, 0, 0.999) ·
// 3, step = floor(s), one more where the remainder passes the threshold.
std::int8_t rim_step(double value, double threshold) noexcept {
    const double scaled = std::clamp(value, 0.0, 0.999) * 3.0;
    const double floor_step = std::floor(scaled);
    std::int32_t step = static_cast<std::int32_t>(floor_step);
    if (scaled - floor_step > threshold) {
        step = step + 1;
    }
    return static_cast<std::int8_t>(step);
}

// The face's colour, which the steps are mixed from: the first fill that has
// one (a solid's colour, a gradient's first stop, a painted finish's paint).
// An image or a pattern laid over the face (candy's baked light) has none and
// is passed over; with no coloured fill at all, a middle grey stands for it.
Color rim_face_colour(const SurfaceMaterial& material) noexcept {
    for (const MaterialFillLayer& layer : material.fills) {
        switch (layer.kind) {
        case MaterialFillKind::solid: return layer.color;
        case MaterialFillKind::linear_gradient:
        case MaterialFillKind::radial_gradient:
        case MaterialFillKind::conic_gradient:
            if (!layer.stops.empty()) {
                return layer.stops.front().color;
            }
            break;
        case MaterialFillKind::finish: return layer.finish.paint;
        case MaterialFillKind::image:
        case MaterialFillKind::procedural:
        default: break;
        }
    }
    return Color::rgba(128, 128, 128);
}

// `face` moved by `change` in OKLab lightness, keeping its alpha.
Color rim_moved(Color face, double change) noexcept {
    OklchColour lch = oklch_of(face);
    lch.lightness = std::clamp(lch.lightness + change, 0.0, 1.0);
    Color moved = colour_from_oklch(lch);
    moved.alpha = face.alpha;
    return moved;
}

// `face` mixed toward `end` by `share` in OKLab, the alpha linearly.
Color rim_mixed(Color face, Color end, double share) noexcept {
    Color mixed = mix_in_oklab(face, end, share);
    const double alpha = static_cast<double>(face.alpha) +
                         (static_cast<double>(end.alpha) - static_cast<double>(face.alpha)) * share;
    mixed.alpha = static_cast<std::uint8_t>(std::clamp(std::floor(alpha + 0.5), 0.0, 255.0));
    return mixed;
}

// The lattice point of dot `index` along an axis whose box starts at
// `start`: the dot's first device pixel's corner, (2n + 1)·k past it.
double rim_sample(double start, std::uint32_t side, std::size_t index) noexcept {
    const double odd = 2.0 * static_cast<double>(index) + 1.0;
    const double sample = start + odd * static_cast<double>(side);
    return sample;
}

// The dots of one lattice row the passes visit: [0, first_end) and
// [second_first, columns). A row within the reach of the top or bottom
// edge visits every dot; any other row only those within the reach of the
// left or right edge, since farther in no dot lies within the band.
struct RimRowSpans final {
    std::size_t first_end{};
    std::size_t second_first{};
};

// The lattice and the reach beyond which a dot is wholly past the band.
struct RimLattice final {
    RimField field{};
    Rect samples{};
    std::uint32_t side{1U};
    std::size_t columns{};
    std::size_t rows{};
    double reach{};
    std::size_t near_left{};
    std::size_t near_right{};
};

RimRowSpans rim_row_spans(const RimLattice& lattice, std::size_t row) noexcept {
    const Rect& box = lattice.samples;
    const double y = rim_sample(box.y, lattice.side, row);
    const bool near_edge = y - box.y < lattice.reach || box.bottom() - y < lattice.reach;
    if (near_edge) {
        return RimRowSpans{lattice.columns, lattice.columns};
    }
    const RimRowSpans spans{lattice.near_left, lattice.near_right};
    return spans;
}

double rim_threshold(std::size_t column, std::size_t row) noexcept {
    const std::size_t index = (row & 3U) * 4U + (column & 3U);
    const double threshold = (rim_bayer[index] + 0.5) / 16.0;
    return threshold;
}

// One dot's step under the rescaled rule: the tone times the strength over
// its side's extreme, quantized; positive on the lit side.
std::int8_t rim_dot_step(double tone, double strength, double positive, double negative,
                         double threshold) noexcept {
    if (tone > 0.0 && positive > 0.0) {
        return rim_step(strength * tone / positive, threshold);
    }
    if (tone < 0.0 && negative > 0.0) {
        const std::int8_t step = rim_step(strength * -tone / negative, threshold);
        return static_cast<std::int8_t>(-step);
    }
    return 0;
}

// Prepares the rim relief's dots for a bake whose box is `look.box`: one
// pass finds the part's own extremes of each side over every dot within the
// band, the second quantizes each dot against them. The tone is a pure
// function of the dot's position in the box, so a slice reference, which
// holds every distinct dot of the part (its corners, its edges and at least
// one whole period of the lattice between them), finds the part's extremes.
// Storage that cannot be allocated leaves the relief undrawn: the bake is
// noexcept and still writes every pixel.
void prepare_rim(const SurfaceMaterial& material, const PrimitiveTarget& target, const MaterialLook& look,
                 RimDots& rim) noexcept {
    rim = RimDots{};
    if (!material.rim_relief.has_value()) {
        return;
    }
    const MaterialRimRelief& relief = *material.rim_relief;
    if (!(relief.strength > 0.0)) {
        return;
    }
    const double scale = target.scale.value;
    RimLattice lattice{};
    lattice.side = rim_dot_side(scale);
    const double cell = 2.0 * static_cast<double>(lattice.side);
    // The outside lattice extends on both sides by whole cells. Keeping
    // the phase relative to the original face makes a sliced bake agree
    // with a full one, including at fractional display scales.
    static_assert(MaterialRimRelief::maximum_outer_band <= material_outset);
    const bool outside = relief.outside();
    const double pad = outside ? std::ceil(relief.band * scale / cell) * cell : 0.0;
    lattice.samples = Rect{look.box.x - pad, look.box.y - pad, look.box.width + 2.0 * pad,
                           look.box.height + 2.0 * pad};
    const Rect& box = lattice.samples;
    lattice.columns = static_cast<std::size_t>(std::max(0.0, std::floor(box.width / cell)));
    lattice.rows = static_cast<std::size_t>(std::max(0.0, std::floor(box.height / cell)));
    if (lattice.columns == 0U || lattice.rows == 0U) {
        return;
    }
    const bool raised = relief.mode == MaterialRimReliefMode::raised ||
                        relief.mode == MaterialRimReliefMode::outer_raised;
    lattice.field = RimField{look.box_shape, look.box, relief.band * scale, 0.5 * scale,
                             raised, outside ? -1.0 : 1.0};
    // A rounded rectangle's outline lies within its largest radius of the
    // box's edges, so a point farther than the band and that radius from
    // every edge is deeper than the band. Any other outline is measured at
    // every dot.
    const PartCornerRadii radii = part_corner_radii(look.box_shape, look.box);
    const double largest = std::max({radii.top_left, radii.top_right, radii.bottom_right, radii.bottom_left});
    const bool rounded_box = look.box_shape.kind == PartShapeKind::rounded_rectangle;
    lattice.reach = rounded_box ? pad + lattice.field.band + lattice.field.half_step + largest + 1.0
                                : std::numeric_limits<double>::infinity();
    while (lattice.near_left < lattice.columns &&
           rim_sample(box.x, lattice.side, lattice.near_left) - box.x < lattice.reach) {
        lattice.near_left = lattice.near_left + 1U;
    }
    lattice.near_right = lattice.columns;
    while (lattice.near_right > lattice.near_left &&
           box.right() - rim_sample(box.x, lattice.side, lattice.near_right - 1U) < lattice.reach) {
        lattice.near_right = lattice.near_right - 1U;
    }
    // The first pass: the largest tone of each side.
    double positive = 0.0;
    double negative = 0.0;
    for (std::size_t row = 0U; row < lattice.rows; ++row) {
        const double y = rim_sample(box.y, lattice.side, row);
        const RimRowSpans spans = rim_row_spans(lattice, row);
        for (std::size_t column = 0U; column < lattice.columns; ++column) {
            if (column == spans.first_end) {
                column = spans.second_first;
            }
            if (column >= lattice.columns) {
                break;
            }
            const double tone = rim_tone(lattice.field, rim_sample(box.x, lattice.side, column), y);
            positive = std::max(positive, tone);
            negative = std::max(negative, -tone);
        }
    }
    if (!(positive > 0.0) && !(negative > 0.0)) {
        return;
    }
    // A lattice whose dot count would pass the vector's limit is left
    // undrawn, as storage that cannot be allocated is: the bake is noexcept.
    if (lattice.columns > rim.steps.max_size() / lattice.rows) {
        return;
    }
    try {
        rim.steps.assign(lattice.columns * lattice.rows, std::int8_t{0});
    } catch (const std::bad_alloc&) {
        rim.steps.clear();
        return;
    } catch (const std::length_error&) {
        // Not reached after the bound above; assign declares it.
        rim.steps.clear();
        return;
    }
    // The second pass: each dot's step against the extremes.
    for (std::size_t row = 0U; row < lattice.rows; ++row) {
        const double y = rim_sample(box.y, lattice.side, row);
        const RimRowSpans spans = rim_row_spans(lattice, row);
        for (std::size_t column = 0U; column < lattice.columns; ++column) {
            if (column == spans.first_end) {
                column = spans.second_first;
            }
            if (column >= lattice.columns) {
                break;
            }
            const double tone = rim_tone(lattice.field, rim_sample(box.x, lattice.side, column), y);
            rim.steps[row * lattice.columns + column] =
                rim_dot_step(tone, relief.strength, positive, negative, rim_threshold(column, row));
        }
    }
    // The steps mixed from the face's first-fill colour toward each side's
    // deepest colour, at 1/3, 2/3 and 1.
    const Color face = relief.face.has_value() ? *relief.face : rim_face_colour(material);
    const Color shade = relief.shade.has_value() ? *relief.shade : rim_moved(face, -rim_default_lightness);
    const Color light = relief.light.has_value() ? *relief.light : rim_moved(face, rim_default_lightness);
    for (std::size_t step = 0U; step < 3U; ++step) {
        const double share = static_cast<double>(step + 1U) / 3.0;
        rim.lit[step] = rim_mixed(face, light, share);
        rim.shaded[step] = rim_mixed(face, shade, share);
    }
    if (outside) {
        // The tint is resolved against the actual ground at composition.
        // No sampling of siblings and no cache key tied to window position.
        rim.origin_coverage = 1.0;
        rim.coverage_slope = -1.0;
        for (std::size_t index = 0U; index < rim.lit.size(); ++index) {
            rim.lit[index] = light;
            rim.shaded[index] = shade;
            const unsigned level = static_cast<unsigned>(index) + 1U;
            rim.lit[index].alpha = static_cast<std::uint8_t>((level * light.alpha + 1U) / 3U);
            rim.shaded[index].alpha = static_cast<std::uint8_t>((level * shade.alpha + 1U) / 3U);
        }
    }
    rim.side = lattice.side;
    rim.origin_x = static_cast<std::int64_t>(std::floor(box.x + 0.5));
    rim.origin_y = static_cast<std::int64_t>(std::floor(box.y + 0.5));
    rim.columns = lattice.columns;
    rim.rows = lattice.rows;
    rim.drawn = true;
}

// The lattice index of the dot covering device offset `offset` from the
// lattice's origin along one axis, if a dot covers it: offsets
// [(2n + 1)·side, (2n + 2)·side) are dot n's.
bool rim_lattice_index(std::int64_t offset, std::uint32_t side, std::size_t count, std::size_t& index) noexcept {
    if (offset < 0) {
        return false;
    }
    const std::uint64_t cell = static_cast<std::uint64_t>(offset) / side;
    if ((cell & 1U) == 0U) {
        return false;
    }
    const std::uint64_t dot = (cell - 1U) / 2U;
    if (dot >= count) {
        return false;
    }
    index = static_cast<std::size_t>(dot);
    return true;
}

// The colour of the rim dot covering device pixel (x, y), or null where no
// dot shows.
const Color* rim_colour_at(const RimDots& rim, std::int64_t x, std::int64_t y) noexcept {
    std::size_t column = 0U;
    std::size_t row = 0U;
    if (!rim_lattice_index(x - rim.origin_x, rim.side, rim.columns, column)) {
        return nullptr;
    }
    if (!rim_lattice_index(y - rim.origin_y, rim.side, rim.rows, row)) {
        return nullptr;
    }
    const std::int8_t step = rim.steps[row * rim.columns + column];
    if (step > 0) {
        return &rim.lit[static_cast<std::size_t>(step - 1)];
    }
    if (step < 0) {
        return &rim.shaded[static_cast<std::size_t>(-step - 1)];
    }
    return nullptr;
}

// -- the pixel ---------------------------------------------------------------------

// A shadow's coverage is separable but for its rounded corners: the blurred
// box's integral across, which depends only on the pixel's column, times
// its integral down, which depends only on its row, bounded by the blurred
// distance to the rounded shape.
double across_integral(const ResolvedShadow& shadow, double centre_x) noexcept {
    const Rect& shape = shadow.shape;
    const double inverse = shadow.inverse_sigma;
    const double across =
        gaussian_integral((shape.right() - centre_x) * inverse) - gaussian_integral((shape.x - centre_x) * inverse);
    return across;
}

double down_integral(const ResolvedShadow& shadow, double centre_y) noexcept {
    const Rect& shape = shadow.shape;
    const double inverse = shadow.inverse_sigma;
    const double down =
        gaussian_integral((shape.bottom() - centre_y) * inverse) - gaussian_integral((shape.y - centre_y) * inverse);
    return down;
}

// The product bounded by the blurred distance to the rounded shape. A
// product of zero or less is returned as it is: the bound is never
// negative, so the minimum would be the product.
double rounded_bound(const ResolvedShadow& shadow, double product, double centre_x, double centre_y) noexcept {
    if (product <= 0.0) {
        return product;
    }
    const double distance = shape_signed_distance(shadow.outline, shadow.shape, Point{centre_x, centre_y});
    const double edge = gaussian_integral(-distance * shadow.inverse_sigma);
    const double coverage = std::min(product, edge);
    return coverage;
}

// An inset shadow's hole: the product, bounded everywhere when rounded.
double blurred_coverage(const ResolvedShadow& shadow, double centre_x, double centre_y) noexcept {
    const double product = across_integral(shadow, centre_x) * down_integral(shadow, centre_y);
    if (shadow.radius <= 0.0) {
        return product;
    }
    const double coverage = rounded_bound(shadow, product, centre_x, centre_y);
    return coverage;
}

// Whether a centre lies beyond the straight part of the shape's edges
// along one axis: within `radius` of its start or end, or outside it. A
// rounded shape differs from its rectangle only where a centre is beyond
// both axes' straight parts (its corner squares, and outward from them).
// Elsewhere the rounded bound is the bound of the rectangle, a half-plane
// through its nearest edge, which a blurred rectangle never exceeds; so an
// outer shadow's coverage is the bare product there and only its corners
// evaluate the signed distance.
bool beyond_straight(double start, double end, double radius, double centre) noexcept {
    const bool beyond = centre < start + radius || centre > end - radius;
    return beyond;
}

double outer_coverage(const ResolvedShadow& shadow, double across, double down, bool corner_column, bool corner_row,
                      double centre_x, double centre_y) noexcept {
    const double product = across * down;
    if (shadow.radius <= 0.0 || !corner_column || !corner_row) {
        return product;
    }
    const double coverage = rounded_bound(shadow, product, centre_x, centre_y);
    return coverage;
}

// The outer shadows' separable terms for a bake: for every column of the
// destination (shadow-major, `width` per shadow) the integral across and
// whether it is a corner column, filled once per bake; for the row being
// baked the integral down and whether it is a corner row, filled once per
// row. Empty `across` (its storage could not be allocated) makes each pixel
// evaluate its terms itself, to the same bytes.
struct OuterIntegrals final {
    std::vector<double> across;
    std::vector<std::uint8_t> corner_columns;
    std::size_t width{};
    std::array<double, maximum_outer> down{};
    std::array<bool, maximum_outer> corner_rows{};
};

void fill_columns(const MaterialLook& look, std::size_t width, OuterIntegrals& integrals) noexcept {
    integrals.width = width;
    if (look.outer_count == 0U) {
        return;
    }
    try {
        integrals.across.assign(look.outer_count * width, 0.0);
        integrals.corner_columns.assign(look.outer_count * width, std::uint8_t{0U});
    } catch (...) {
        integrals.across.clear();
        integrals.corner_columns.clear();
        return;
    }
    for (std::size_t index = 0U; index < look.outer_count; ++index) {
        const ResolvedShadow& shadow = look.outer[index];
        const std::size_t first = index * width;
        for (std::size_t column = 0U; column < width; ++column) {
            const double centre_x = static_cast<double>(column) + 0.5;
            integrals.across[first + column] = across_integral(shadow, centre_x);
            const bool corner = beyond_straight(shadow.shape.x, shadow.shape.right(), shadow.radius, centre_x);
            integrals.corner_columns[first + column] = corner ? std::uint8_t{1U} : std::uint8_t{0U};
        }
    }
}

void fill_row(const MaterialLook& look, std::uint32_t row, OuterIntegrals& integrals) noexcept {
    const double centre_y = static_cast<double>(row) + 0.5;
    for (std::size_t index = 0U; index < look.outer_count; ++index) {
        const ResolvedShadow& shadow = look.outer[index];
        integrals.down[index] = down_integral(shadow, centre_y);
        integrals.corner_rows[index] = beyond_straight(shadow.shape.y, shadow.shape.bottom(), shadow.radius, centre_y);
    }
}

double spread_position(double t, GradientSpreadMode spread) noexcept {
    switch (spread) {
    case GradientSpreadMode::pad: {
        const double padded = std::clamp(t, 0.0, 1.0);
        return padded;
    }
    case GradientSpreadMode::repeat: {
        const double repeated = t - std::floor(t);
        return repeated;
    }
    case GradientSpreadMode::reflect: {
        const double period = t - 2.0 * std::floor(t * 0.5);
        const double reflected = period > 1.0 ? 2.0 - period : period;
        return reflected;
    }
    }
    return std::clamp(t, 0.0, 1.0);
}

// The sRGB level, in bytes and fractions of a byte, of `level` on linear
// light's 16-bit scale (LinearLightLevel's): linear between the decode
// table's neighbouring entries, so that each byte's own entry gives that
// byte exactly and the level rises with `level`. It is within 1/40 of a
// byte of the exact sRGB curve (checked 2026-11-16 against the curve in
// doubles at every quarter step of the scale; the largest gap is near
// black, where the table's entries are 20 apart). Integer tables and one
// division, no libm: the same value on every host.
double continuous_srgb_of_linear_light(double level) noexcept {
    const std::array<std::uint16_t, 256>& table = gui_forms::detail::linear_light_decode_table;
    // !(level > 0.0) takes NaN to black as well.
    if (!(level > 0.0)) {
        return 0.0;
    }
    if (level >= static_cast<double>(table[255U])) {
        return 255.0;
    }
    // The last entry at or below `level`: table[0] is 0, below it, and
    // table[255] above it, so the entry and the next one exist.
    const std::uint16_t* const first = table.data();
    const std::uint16_t* const last = first + table.size();
    const std::uint16_t* const above = std::upper_bound(first, last, level);
    const std::size_t byte = static_cast<std::size_t>(above - first) - 1U;
    const double low = static_cast<double>(table[byte]);
    const double high = static_cast<double>(table[byte + 1U]);
    const double fraction = (level - low) / (high - low);
    const double encoded = static_cast<double>(byte) + fraction;
    return encoded;
}

// One colour channel `weight` (`later`) of the way between two ramp rows
// (`keep` = 65536 − weight), rounded to the nearest sRGB byte: in linear
// light, linear_light_channel's integers (from_linear × from_alpha, the
// row's channel, times keep); in sRGB, interpolate_srgb's. `alpha_sum`, not
// zero, is from_alpha × keep + to_alpha × later.
std::uint8_t ramp_byte(std::uint32_t from, std::uint32_t to, std::uint64_t keep, std::uint64_t later,
                       std::uint64_t alpha_sum, GradientInterpolation space) noexcept {
    const std::uint64_t premultiplied =
        static_cast<std::uint64_t>(from) * keep + static_cast<std::uint64_t>(to) * later;
    const std::uint64_t level = (premultiplied + alpha_sum / 2U) / alpha_sum;
    if (space == GradientInterpolation::srgb) {
        const std::uint8_t encoded = static_cast<std::uint8_t>(std::min<std::uint64_t>(level, 255U));
        return encoded;
    }
    const std::uint16_t bounded = static_cast<std::uint16_t>(std::min<std::uint64_t>(level, 65535U));
    const std::uint8_t encoded = srgb_of_linear_light(LinearLightLevel{bounded});
    return encoded;
}

// As ramp_byte, with the sRGB level left between bytes
// (StopEncoding::continuous) and `alpha_sum` as a double: the premultiplied
// sum, below 2^41, and alpha_sum, below 2^24, are exact in double, so the
// level is their quotient rounded once. In linear light it is then encoded
// by continuous_srgb_of_linear_light; in sRGB it is the level already.
double ramp_level_between(std::uint32_t from, std::uint32_t to, std::uint64_t keep, std::uint64_t later,
                          double alpha_sum, GradientInterpolation space) noexcept {
    const std::uint64_t premultiplied =
        static_cast<std::uint64_t>(from) * keep + static_cast<std::uint64_t>(to) * later;
    const double level = static_cast<double>(premultiplied) / alpha_sum;
    if (space == GradientInterpolation::srgb) {
        return std::min(level, 255.0);
    }
    const double encoded = continuous_srgb_of_linear_light(level);
    return encoded;
}

// The ramp's colour at `t` in [0, 1], premultiplied and scaled by
// `coverage`; the ramp's stops are valid (valid_gradient_stops: at least
// two, from 0 to 1, increasing). The two neighbouring stops are mixed
// premultiplied in the layer's space: in linear light by default (owner,
// 2026-11-16; gui_forms/types/linear_light/linear_light.hpp), as the Skia
// painter's gradients are, or in sRGB for a layer written `in srgb`. A stop
// fading to transparent fades the other stop's colour, never towards black.
// By `encoding`, the colour is exact to the sRGB byte, the bytes
// interpolate_gradient gives, or kept between bytes for the dither
// (StopEncoding). The ends and equal colours are the stops' bytes exactly; a
// zero alpha sum is transparent black.
Unit ramp_colour(const MaterialRamp& ramp, double t, double coverage, StopEncoding encoding) noexcept {
    std::size_t next = 1U;
    while (next + 1U < ramp.count && t > ramp.stops[next].offset) {
        next = next + 1U;
    }
    const RampStop& low = ramp.stops[next - 1U];
    const RampStop& high = ramp.stops[next];
    const double span = high.offset - low.offset;
    const double f = std::clamp((t - low.offset) / span, 0.0, 1.0);
    const std::uint32_t weight = linear_light_weight(f);
    if (weight == 0U || low.colour == high.colour) {
        return premultiply(low.colour, coverage);
    }
    if (weight >= linear_light_weight_one) {
        return premultiply(high.colour, coverage);
    }
    const std::uint64_t later = weight;
    const std::uint64_t keep = linear_light_weight_one - weight;
    const std::uint64_t from_alpha = low.colour.alpha;
    const std::uint64_t to_alpha = high.colour.alpha;
    const std::uint64_t alpha_sum = from_alpha * keep + to_alpha * later;
    if (alpha_sum == 0U) {
        return Unit{};
    }
    const GradientInterpolation space = ramp.interpolation;
    if (encoding == StopEncoding::continuous) {
        const double total = static_cast<double>(alpha_sum);
        // alpha_sum is alpha in 1/(255 × 65536).
        constexpr double alpha_scale = 255.0 * static_cast<double>(linear_light_weight_one);
        const double alpha = total / alpha_scale * coverage;
        const double red = ramp_level_between(low.premultiplied[0], high.premultiplied[0], keep, later, total, space);
        const double green =
            ramp_level_between(low.premultiplied[1], high.premultiplied[1], keep, later, total, space);
        const double blue = ramp_level_between(low.premultiplied[2], high.premultiplied[2], keep, later, total, space);
        const Unit between{red / 255.0 * alpha, green / 255.0 * alpha, blue / 255.0 * alpha, alpha};
        return between;
    }
    const std::uint8_t alpha = static_cast<std::uint8_t>((alpha_sum + 32768U) >> 16U);
    const Color mixed{ramp_byte(low.premultiplied[0], high.premultiplied[0], keep, later, alpha_sum, space),
                      ramp_byte(low.premultiplied[1], high.premultiplied[1], keep, later, alpha_sum, space),
                      ramp_byte(low.premultiplied[2], high.premultiplied[2], keep, later, alpha_sum, space), alpha};
    const Unit colour = premultiply(mixed, coverage);
    return colour;
}

// The 4 x 4 Bayer thresholds, each over 16, offset by half a step: a
// stuccoed transition's cell takes the next stop where its share passes
// the threshold of its place in the 4-cell pattern.
constexpr std::array<std::array<double, 4>, 4> stucco_thresholds{{
    {0.5 / 16.0, 8.5 / 16.0, 2.5 / 16.0, 10.5 / 16.0},
    {12.5 / 16.0, 4.5 / 16.0, 14.5 / 16.0, 6.5 / 16.0},
    {3.5 / 16.0, 11.5 / 16.0, 1.5 / 16.0, 9.5 / 16.0},
    {15.5 / 16.0, 7.5 / 16.0, 13.5 / 16.0, 5.5 / 16.0},
}};

// `t` moved onto one of its two neighbouring stops for a stuccoed
// gradient (SurfaceMaterial::stucco): the next stop where the share of the
// way between them passes the threshold of the pixel's cell, else the
// earlier. The cells are anchored to the bake's device pixels.
double stucco_position(std::span<const GradientStop> stops, double t, std::size_t x, std::size_t y,
                       double cell) noexcept {
    std::size_t next = 1U;
    while (next + 1U < stops.size() && t > stops[next].offset) {
        next = next + 1U;
    }
    const GradientStop& low = stops[next - 1U];
    const GradientStop& high = stops[next];
    const double span = high.offset - low.offset;
    if (span <= 0.0) {
        return t;
    }
    const double share = std::clamp((t - low.offset) / span, 0.0, 1.0);
    const std::size_t column = static_cast<std::size_t>(static_cast<double>(x) / cell) % 4U;
    const std::size_t row = static_cast<std::size_t>(static_cast<double>(y) / cell) % 4U;
    const double result = share > stucco_thresholds[row][column] ? high.offset : low.offset;
    return result;
}

Unit fill_colour(const ResolvedFill& fill, const MaterialImages& images, std::size_t x, std::size_t y,
                 double centre_x, double centre_y, double coverage) noexcept {
    switch (fill.kind) {
    case MaterialFillKind::solid: {
        const Unit solid = premultiply(fill.colour, coverage);
        return solid;
    }
    case MaterialFillKind::linear_gradient: {
        const double t = (centre_x - fill.origin_x) * fill.step_x + (centre_y - fill.origin_y) * fill.step_y;
        double position = spread_position(t, fill.spread);
        if (fill.stucco_cell > 0.0) {
            position = stucco_position(fill.stops, position, x, y, fill.stucco_cell);
        }
        const Unit linear = ramp_colour(fill.ramp, position, coverage, fill.stop_encoding);
        return linear;
    }
    case MaterialFillKind::radial_gradient: {
        const double across = (centre_x - fill.origin_x) * fill.inverse_radius_x;
        const double down = (centre_y - fill.origin_y) * fill.inverse_radius_y;
        double t = std::sqrt(across * across + down * down);
        if (fill.focused) {
            // In the unit circle, the offset t whose circle (radius t, centre
            // f(1 − t)) passes through u: with d = u − f, the positive root
            // of (1 − |f|²)t² − 2(d·f)t − |d|² = 0.
            const double from_x = across - fill.focus_x;
            const double from_y = down - fill.focus_y;
            const double toward = from_x * fill.focus_x + from_y * fill.focus_y;
            const double inside = 1.0 / fill.focal_scale;
            const double reach = toward * toward + inside * (from_x * from_x + from_y * from_y);
            t = (toward + std::sqrt(reach)) * fill.focal_scale;
        }
        const Unit radial = ramp_colour(fill.ramp, spread_position(t, fill.spread), coverage, fill.stop_encoding);
        return radial;
    }
    case MaterialFillKind::conic_gradient: {
        // The angle clockwise from up, with y growing downward, as a turn
        // past the from-angle in [0, 1).
        constexpr double inverse_whole_turn = 1.0 / (2.0 * 3.14159265358979323846264338327950288);
        const double angle = stxlib::math::atan2(centre_x - fill.origin_x, fill.origin_y - centre_y);
        const double turn = angle * inverse_whole_turn - fill.from_turn;
        const double past = turn - std::floor(turn);
        const double t = past * fill.periods_per_turn;
        const Unit conic = ramp_colour(fill.ramp, spread_position(t, fill.spread), coverage, fill.stop_encoding);
        return conic;
    }
    case MaterialFillKind::image: {
        const MaterialImageLayer& layer = images.layers[fill.image];
        if (layer.variant == nullptr) {
            return Unit{};
        }
        if (layer.rows[y] == outside_offset || layer.columns[x] == outside_offset) {
            return Unit{};
        }
        const BorrowedSpan<std::uint8_t> pixels = (*layer.variant).pixels();
        const std::size_t at = layer.rows[y] + layer.columns[x];
        // The variant's bytes to [0, 1], weighted by coverage and opacity.
        const double weight = coverage * fill.opacity / 255.0;
        const Unit image{static_cast<double>(pixels[at + 2U]) * weight, static_cast<double>(pixels[at + 1U]) * weight,
                         static_cast<double>(pixels[at]) * weight, static_cast<double>(pixels[at + 3U]) * weight};
        return image;
    }
    case MaterialFillKind::procedural: {
        const MaterialImageLayer& layer = images.layers[fill.image];
        // Not ready: the ground, as a solid (E10).
        if (layer.variant == nullptr) {
            const Unit ground = premultiply(fill.colour, coverage * fill.opacity);
            return ground;
        }
        const BorrowedSpan<std::uint8_t> pixels = (*layer.variant).pixels();
        const std::size_t at = layer.rows[y] + layer.columns[x];
        const double weight = coverage * fill.opacity / 255.0;
        const Unit pattern{static_cast<double>(pixels[at + 2U]) * weight, static_cast<double>(pixels[at + 1U]) * weight,
                           static_cast<double>(pixels[at]) * weight,
                           static_cast<double>(pixels[at + 3U]) * weight};
        return pattern;
    }
    case MaterialFillKind::finish: {
        const MaterialImageLayer& layer = images.layers[fill.image];
        // Not painted (no storage): the paint, as a solid.
        if (layer.variant == nullptr) {
            const Unit paint = premultiply(fill.colour, coverage * fill.opacity);
            return paint;
        }
        // The painted raster has the destination's extent: pixel (x, y) is
        // the destination's own.
        const PartRaster& painted = *layer.variant;
        const BorrowedSpan<std::uint8_t> pixels = painted.pixels();
        const std::size_t at = y * painted.row_bytes() + x * part_raster_bytes_per_pixel;
        const double weight = coverage * fill.opacity / 255.0;
        const Unit finish{static_cast<double>(pixels[at + 2U]) * weight, static_cast<double>(pixels[at + 1U]) * weight,
                          static_cast<double>(pixels[at]) * weight, static_cast<double>(pixels[at + 3U]) * weight};
        return finish;
    }
    }
    return Unit{};
}

// Adds `light` to `target`, each premultiplied channel at most 1: a glow
// brightens the shadow beneath it instead of covering it.
void add_light(Unit& target, Unit light) noexcept {
    target.red = std::min(target.red + light.red, 1.0);
    target.green = std::min(target.green + light.green, 1.0);
    target.blue = std::min(target.blue + light.blue, 1.0);
    target.alpha = std::min(target.alpha + light.alpha, 1.0);
}

bool centre_within(Rect band, double x, double y) noexcept {
    const bool within = x >= band.x && x <= band.right() && y >= band.y && y <= band.bottom();
    return within;
}

// The arc length along a border's path (BorderPath) of the point on it
// nearest to (x, y).
double path_position(const BorderPath& path, double x, double y) noexcept {
    const Rect& line = path.line;
    const double dx = x - (line.x + line.width * 0.5);
    const double dy = y - (line.y + line.height * 0.5);
    if (path.circle) {
        // Clockwise from up, with y growing downward.
        // Negations are written 0.0 - v here, never -0: STXlib's atan2
        // follows Annex F at signed zeros (atan2(+0, -0) = pi, atan2(-0, -1)
        // = -pi), and a point on an axis keeps the angle it had.
        const double angle = stxlib::math::atan2(dx, 0.0 - dy);
        const double turned = angle < 0.0 ? angle + quarter_turn * 4.0 : angle;
        const double position = turned * std::min(line.width, line.height) * 0.5;
        return position;
    }
    const PartCornerRadii& radii = path.radii;
    const bool left = dx < 0.0;
    const bool top = dy < 0.0;
    double radius = 0.0;
    if (left) {
        radius = top ? radii.top_left : radii.bottom_left;
    } else {
        radius = top ? radii.top_right : radii.bottom_right;
    }
    const double qx = std::fabs(dx) - (line.width * 0.5 - radius);
    const double qy = std::fabs(dy) - (line.height * 0.5 - radius);
    if (qx > 0.0 && qy > 0.0) {
        // On the quadrant's arc: the angle about its centre, clockwise from
        // where the arc begins.
        const double ax = x - (left ? line.x + radius : line.right() - radius);
        const double ay = y - (top ? line.y + radius : line.bottom() - radius);
        double angle = 0.0;
        std::size_t piece = 0U;
        if (top && !left) {
            // 0.0 - v, never -0, as for the circle above.
            angle = stxlib::math::atan2(ax, 0.0 - ay);
            piece = 1U;
        } else if (!top && !left) {
            angle = stxlib::math::atan2(ay, ax);
            piece = 3U;
        } else if (!top && left) {
            angle = stxlib::math::atan2(0.0 - ax, ay);
            piece = 5U;
        } else {
            angle = stxlib::math::atan2(0.0 - ay, 0.0 - ax);
            piece = 7U;
        }
        const double position = path.starts[piece] + std::clamp(angle, 0.0, quarter_turn) * radius;
        return position;
    }
    if (qy >= qx) {
        const double along_top = x - (line.x + radii.top_left);
        const double along_bottom = path.starts[4] + (line.right() - radii.bottom_right) - x;
        const double position = top ? along_top : along_bottom;
        return position;
    }
    const double along_right = path.starts[2] + y - (line.y + radii.top_right);
    const double along_left = path.starts[6] + (line.bottom() - radii.bottom_left) - y;
    const double position = left ? along_left : along_right;
    return position;
}

// How much of a border's ring, covering `ring` of pixel (x, y), its dashes
// or dots cover: a dash by the pixel's span along the path (one device
// pixel) within it, a dot by the pixel's distance from its centre.
double patterned_ring(const MaterialLook& look, double ring, double x, double y) noexcept {
    const BorderPath& path = look.border_path;
    const double position = path_position(path, x, y);
    const double phase = position - std::floor(position / path.period) * path.period;
    if (path.style == MaterialBorderStyle::dashed) {
        // This dash, and the next one where the pixel spans the period's end.
        const double here = interval_overlap(phase - 0.5, 0.0, path.dash);
        const double next = interval_overlap(phase - 0.5, path.period, path.period + path.dash);
        const double covered = std::min(1.0, here + next) * ring;
        return covered;
    }
    const double along = phase - path.period * 0.5;
    const double across = shape_signed_distance(look.box_shape, look.box, Point{x, y}) + path.width * 0.5;
    const double distance = std::sqrt(along * along + across * across) - path.width * 0.5;
    const double dot = std::clamp(0.5 - distance, 0.0, 1.0);
    const double covered = std::min(dot, ring);
    return covered;
}

// One fill layer joined to the face beneath it by its blend mode.
void join_layer(Unit& face, Unit layer, MaterialBlendMode blend) noexcept {
    switch (blend) {
    case MaterialBlendMode::normal:
        blend_over(face, layer);
        return;
    case MaterialBlendMode::multiply:
        blend_multiply(face, layer);
        return;
    case MaterialBlendMode::screen:
        blend_screen(face, layer);
        return;
    case MaterialBlendMode::overlay:
    case MaterialBlendMode::darken:
    case MaterialBlendMode::lighten:
    case MaterialBlendMode::color_dodge:
    case MaterialBlendMode::color_burn:
    case MaterialBlendMode::hard_light:
    case MaterialBlendMode::soft_light:
    case MaterialBlendMode::difference:
    case MaterialBlendMode::exclusion:
        blend_separable(face, layer, blend);
        return;
    }
    // A mode outside the enumeration is drawn source-over.
    blend_over(face, layer);
}

// A finished pixel through the material's colour filter, if it has one.
Unit finished(const MaterialLook& look, Unit pixel) noexcept {
    if (!look.filtered) {
        return pixel;
    }
    const MaterialColourTable* const table = look.table ? &*look.table : nullptr;
    const Unit filtered = colour_staged(look.filter, table, pixel);
    return filtered;
}

// How much of pixel (x, y) the box covers.
double box_coverage(const MaterialLook& look, std::int64_t x, std::int64_t y, double centre_x,
                    double centre_y) noexcept {
    if (centre_within(look.wide_interior, centre_x, centre_y) || centre_within(look.tall_interior, centre_x, centre_y)) {
        return 1.0;
    }
    const double coverage = shape_coverage(look.box_shape, look.box, 1.0, x, y);
    return coverage;
}

Unit material_pixel(const MaterialLook& look, const MaterialImages& images, const OuterIntegrals& integrals,
                    std::int64_t x, std::int64_t y) noexcept {
    Unit result{};
    const double centre_x = static_cast<double>(x) + 0.5;
    const double centre_y = static_cast<double>(y) + 0.5;
    const bool cached = !integrals.across.empty();
    // The over glows' coverage, by their index among the outer layers.
    std::array<double, maximum_outer> over_coverage{};
    for (std::size_t index = 0U; index < look.outer_count; ++index) {
        const ResolvedShadow& shadow = look.outer[index];
        double coverage = 0.0;
        if (cached) {
            const std::size_t at = index * integrals.width + static_cast<std::size_t>(x);
            coverage = outer_coverage(shadow, integrals.across[at], integrals.down[index],
                                      integrals.corner_columns[at] != 0U, integrals.corner_rows[index], centre_x,
                                      centre_y);
        } else {
            const Rect& shape = shadow.shape;
            const bool corner_column = beyond_straight(shape.x, shape.right(), shadow.radius, centre_x);
            const bool corner_row = beyond_straight(shape.y, shape.bottom(), shadow.radius, centre_y);
            coverage = outer_coverage(shadow, across_integral(shadow, centre_x), down_integral(shadow, centre_y),
                                      corner_column, corner_row, centre_x, centre_y);
        }
        if (shadow.over) {
            over_coverage[index] = coverage;
        } else if (shadow.additive) {
            add_light(result, premultiply(shadow.colour, coverage));
        } else {
            blend_over(result, premultiply(shadow.colour, coverage));
        }
    }
    if (!look.reads_inside) {
        return finished(look, result);
    }
    const double inside = box_coverage(look, x, y, centre_x, centre_y);
    if (inside > 0.0) {
        if (look.face_blends) {
            // The fills gathered into one face, then over the shadows.
            Unit face{};
            for (std::size_t index = 0U; index < look.fill_count; ++index) {
                const ResolvedFill& fill = look.fills[index];
                const Unit layer = fill_colour(fill, images, static_cast<std::size_t>(x),
                                               static_cast<std::size_t>(y), centre_x, centre_y, inside);
                join_layer(face, layer, fill.blend);
            }
            blend_over(result, face);
        } else {
            for (std::size_t index = 0U; index < look.fill_count; ++index) {
                blend_over(result, fill_colour(look.fills[index], images, static_cast<std::size_t>(x),
                                               static_cast<std::size_t>(y), centre_x, centre_y, inside));
            }
        }
    }
    // Interior and exterior dots share the same lookup. The outline's
    // fractional coverage lets their respective sides meet the face.
    if (images.rim.drawn) {
        const Color* const dot = rim_colour_at(images.rim, x, y);
        if (dot != nullptr) {
            const double cover = images.rim.origin_coverage + images.rim.coverage_slope * inside;
            blend_over(result, premultiply(*dot, cover));
        }
    }
    if (inside > 0.0) {
        for (std::size_t index = 0U; index < look.inset_count; ++index) {
            const ResolvedShadow& shadow = look.inset[index];
            const double shaded = shadow.solid ? 1.0 : 1.0 - blurred_coverage(shadow, centre_x, centre_y);
            blend_over(result, premultiply(shadow.colour, shaded * inside));
        }
        if (look.border) {
            const double inner = shape_coverage(look.border_inner_shape, look.border_inner, 1.0, x, y);
            const double ring = std::max(0.0, inside - inner);
            const bool patterned = look.border_path.style != MaterialBorderStyle::solid && ring > 0.0;
            const double drawn = patterned ? patterned_ring(look, ring, centre_x, centre_y) : ring;
            blend_over(result, premultiply(look.border_colour, drawn));
        }
        // A rounded box's edge and keyline rings, each pixel in its nearest
        // edge's colour.
        const std::size_t nearest = look.ring_count > 0U ? nearest_edge(look.box, centre_x, centre_y) : 0U;
        for (std::size_t index = 0U; index < look.ring_count; ++index) {
            const ResolvedRing& ring = look.rings[index];
            if (!ring.colours[nearest]) {
                continue;
            }
            const double outer = shape_coverage(ring.outer_shape, ring.outer, 1.0, x, y);
            const double inner = shape_coverage(ring.inner_shape, ring.inner, 1.0, x, y);
            const double drawn = std::max(0.0, std::min(outer, inside) - inner);
            blend_over(result, premultiply(*ring.colours[nearest], drawn));
        }
    }
    const double px = static_cast<double>(x);
    const double py = static_cast<double>(y);
    for (std::size_t index = 0U; index < look.band_count; ++index) {
        const ResolvedBand& band = look.bands[index];
        const double across = interval_overlap(px, band.band.x, band.band.right());
        const double down = interval_overlap(py, band.band.y, band.band.bottom());
        const double clip = band.clipped ? inside : 1.0;
        blend_over(result, premultiply(band.colour, across * down * clip));
    }
    // Over glows: light added to the finished face, within the box.
    if (inside > 0.0) {
        for (std::size_t index = 0U; index < look.outer_count; ++index) {
            const ResolvedShadow& shadow = look.outer[index];
            if (!shadow.over) {
                continue;
            }
            add_light(result, premultiply(shadow.colour, over_coverage[index] * inside));
        }
    }
    return finished(look, result);
}

// -- the part filters (E9.6) ----------------------------------------------------------

// The drop shadow's and the blur's box halves (box_blur_half) and the
// shadow's offset, in device pixels. The offset is rounded to whole pixels.
struct PartFilters final {
    bool shadow{};
    std::uint32_t shadow_half{};
    std::size_t spread_pixels{};
    std::int64_t shadow_x{};
    std::int64_t shadow_y{};
    Color shadow_colour{};
    std::uint32_t blur_half{};
};

void set_shadow_filter(PartFilters& filters, const MaterialDropShadow& shadow, double scale) noexcept {
    filters.shadow = true;
    filters.shadow_half = box_blur_half(shadow.blur_radius, scale);
    filters.shadow_x = static_cast<std::int64_t>(std::floor(shadow.offset.x * scale + 0.5));
    filters.shadow_y = static_cast<std::int64_t>(std::floor(shadow.offset.y * scale + 0.5));
    filters.shadow_colour = shadow.color;
}

PartFilters part_filters(const SurfaceMaterial& material, double scale) noexcept {
    PartFilters filters{};
    if (material.drop_shadow.present()) {
        set_shadow_filter(filters, *material.drop_shadow.value(), scale);
    }
    filters.blur_half = box_blur_half(material.filter_blur, scale);
    return filters;
}

// How far, in device pixels, the filters carry a change of the layers
// beneath them: three box halves per blur, and the shadow's offset.
double filter_reach_pixels(const PartFilters& filters) noexcept {
    double reach = static_cast<double>(filters.blur_half) * 3.0;
    if (filters.shadow) {
        const double moved = static_cast<double>(std::max(std::abs(filters.shadow_x), std::abs(filters.shadow_y)));
        reach = reach + moved + static_cast<double>(filters.shadow_half) * 3.0;
    }
    return reach;
}

// The destination's pixels copied into `grown`, an image grown by `margin`
// transparent pixels on every side: every channel, four lanes a pixel, or
// with `lanes` 1 the alpha alone.
void load_grown(const PartRasterView& destination, std::size_t margin, std::size_t lanes,
                std::span<std::uint32_t> grown) noexcept {
    const std::size_t width = destination.extent.width;
    const std::size_t height = destination.extent.height;
    const std::size_t stride = (width + margin * 2U) * lanes;
    const std::size_t skipped = part_raster_bytes_per_pixel - lanes;
    for (std::size_t row = 0U; row < height; ++row) {
        const std::size_t read = row * destination.row_bytes;
        const std::size_t write = (row + margin) * stride + margin * lanes;
        for (std::size_t column = 0U; column < width; ++column) {
            const std::size_t from = read + column * part_raster_bytes_per_pixel + skipped;
            const std::size_t to = write + column * lanes;
            for (std::size_t lane = 0U; lane < lanes; ++lane) {
                grown[to + lane] = destination.pixels[from + lane];
            }
        }
    }
}

// Prepares `work` for a blur of `half` over the destination, `lanes` lanes
// a pixel; false when its storage cannot be held.
bool make_room(const PartRasterView& destination, std::uint32_t half, std::size_t lanes, BoxBlurWork& work) noexcept {
    const std::size_t margin = static_cast<std::size_t>(half) * 3U;
    const std::size_t columns = static_cast<std::size_t>(destination.extent.width) + margin * 2U;
    const std::size_t rows = static_cast<std::size_t>(destination.extent.height) + margin * 2U;
    try {
        prepare_box_blur(work, columns, rows, lanes);
    } catch (const std::exception&) {
        // std::bad_alloc or std::length_error: the step is left undone.
        return false;
    }
    return true;
}

std::uint32_t higher_alpha(std::uint32_t left, std::uint32_t right) noexcept {
    return std::max(left, right);
}

// The source and target are disjoint spans of equal length. Take the
// maximum of the centre and its two neighbours `distance` away. The
// ends have one neighbour or none. The second transform may overwrite
// its first input in place, never the source of a later comparison.
void extend_alpha(std::span<const std::uint32_t> source, std::span<std::uint32_t> target,
                  std::size_t distance) noexcept {
    const std::size_t edge = std::min(distance, source.size());
    const std::size_t overlap = source.size() - edge;
    const std::span<const std::uint32_t> leading = source.first(overlap);
    const std::span<const std::uint32_t> shifted = source.last(overlap);
    const std::span<const std::uint32_t> trailing = source.last(edge);
    const std::span<std::uint32_t> end = target.last(edge);
    std::transform(leading.begin(), leading.end(), shifted.begin(), target.begin(), higher_alpha);
    std::copy(trailing.begin(), trailing.end(), end.begin());
    const std::span<std::uint32_t> previous = target.last(overlap);
    std::transform(previous.begin(), previous.end(), leading.begin(), previous.begin(), higher_alpha);
}

// Square dilation of the single alpha lane, with the blur's own two
// images. At an edge, a sample may travel only towards the interior.
// From radius r the next step d must therefore cover every distance
// by [0, r] and [d, d + r] on each side independently. Taking d at
// most r + 1 leaves no holes and never needs an intermediate outside
// the image. Vertical neighbours are whole rows apart, so a single pass
// suffices across the entire buffer. No padding or edge tests inside.
void spread_alpha(BoxBlurWork& work, std::size_t columns, std::size_t rows, std::size_t radius) noexcept {
    const std::span<std::uint32_t> first = work.first;
    const std::span<std::uint32_t> second = work.second;
    std::size_t grown = 0U;
    while (grown < radius) {
        const std::size_t step = std::min(radius - grown, grown + 1U);
        for (std::size_t row = 0U; row < rows; ++row) {
            const std::size_t start = row * columns;
            extend_alpha(first.subspan(start, columns), second.subspan(start, columns), step);
        }
        extend_alpha(second, first, step * columns);
        grown += step;
    }
}

// Draw the drop shadow beneath the destination. Only the alpha grows.
// The three-box pass needs the centre and its margin, all held in
// work.first. Beyond that image the original alpha is zero.
bool add_drop_shadow(const PartFilters& filters, const PartRasterView& destination, BoxBlurWork& work) noexcept {
    if (!make_room(destination, filters.shadow_half, 1U, work)) {
        return false;
    }
    const std::size_t width = destination.extent.width;
    const std::size_t height = destination.extent.height;
    const std::size_t margin = static_cast<std::size_t>(filters.shadow_half) * 3U;
    const std::size_t columns = width + margin * 2U;
    const std::size_t rows = height + margin * 2U;
    load_grown(destination, margin, 1U, work.first);
    spread_alpha(work, columns, rows, filters.spread_pixels);
    blur_three_boxes(work, columns, rows, 1U, filters.shadow_half);
    // The blurred alpha is width × height pixels at the start of `first`,
    // one lane a pixel.
    const std::span<const std::uint32_t> first = work.first;
    const std::size_t stride = columns;
    const std::int64_t wide = static_cast<std::int64_t>(width);
    const std::int64_t high = static_cast<std::int64_t>(height);
    const std::int64_t shift_x = filters.shadow_x;
    const std::int64_t shift_y = filters.shadow_y;
    // Only pixels whose shifted source lies inside the blurred alpha can be
    // covered: rows [first_row, end_row) and columns [first_column,
    // end_column). Every other pixel has no shadow and is left as it is.
    const std::int64_t first_row = std::max<std::int64_t>(0, shift_y);
    const std::int64_t end_row = std::min<std::int64_t>(high, high + shift_y);
    const std::int64_t first_column = std::max<std::int64_t>(0, shift_x);
    const std::int64_t end_column = std::min<std::int64_t>(wide, wide + shift_x);
    for (std::int64_t row = first_row; row < end_row; ++row) {
        const std::size_t start = static_cast<std::size_t>(row) * destination.row_bytes;
        const std::size_t source_start = static_cast<std::size_t>(row - shift_y) * stride;
        for (std::int64_t column = first_column; column < end_column; ++column) {
            const std::size_t at = source_start + static_cast<std::size_t>(column - shift_x);
            const double coverage = static_cast<double>(first[at]) / 255.0;
            if (coverage <= 0.0) {
                continue;
            }
            const std::size_t offset = start + static_cast<std::size_t>(column) * part_raster_bytes_per_pixel;
            const Unit drawn{static_cast<double>(destination.pixels[offset + 2U]) / 255.0,
                             static_cast<double>(destination.pixels[offset + 1U]) / 255.0,
                             static_cast<double>(destination.pixels[offset]) / 255.0,
                             static_cast<double>(destination.pixels[offset + 3U]) / 255.0};
            // The raster over its shadow.
            Unit shadowed = premultiply(filters.shadow_colour, coverage);
            blend_over(shadowed, drawn);
            store(destination, offset, shadowed);
        }
    }
    return true;
}

// Blurs the destination's pixels, every channel.
void blur_destination(const PartFilters& filters, const PartRasterView& destination, BoxBlurWork& work) noexcept {
    if (!make_room(destination, filters.blur_half, box_blur_lanes, work)) {
        return;
    }
    const std::size_t width = destination.extent.width;
    const std::size_t height = destination.extent.height;
    const std::size_t margin = static_cast<std::size_t>(filters.blur_half) * 3U;
    const std::size_t columns = width + margin * 2U;
    const std::size_t rows = height + margin * 2U;
    load_grown(destination, margin, box_blur_lanes, work.first);
    blur_three_boxes(work, columns, rows, box_blur_lanes, filters.blur_half);
    const std::span<const std::uint32_t> first = work.first;
    const std::size_t stride = columns * box_blur_lanes;
    for (std::size_t row = 0U; row < height; ++row) {
        const std::size_t start = row * destination.row_bytes;
        for (std::size_t column = 0U; column < width; ++column) {
            const std::size_t from = row * stride + column * box_blur_lanes;
            const std::size_t to = start + column * part_raster_bytes_per_pixel;
            for (std::size_t lane = 0U; lane < box_blur_lanes; ++lane) {
                destination.pixels[to + lane] = static_cast<std::uint8_t>(first[from + lane]);
            }
        }
    }
}

// The drop shadow, then the blur, over a finished bake. Work images that
// cannot be allocated leave that step undone: the bake is noexcept and its
// pixels stay as drawn.
void apply_part_filters(const SurfaceMaterial& material, const PrimitiveTarget& target,
                        const PartRasterView& destination) noexcept {
    const PartFilters filters = part_filters(material, target.scale.value);
    if (!filters.shadow && filters.blur_half == 0U) {
        return;
    }
    BoxBlurWork work{};
    if (filters.shadow) {
        static_cast<void>(add_drop_shadow(filters, destination, work));
    }
    if (filters.blur_half > 0U) {
        blur_destination(filters, destination, work);
    }
}

// -- the reflection (stage T5, C7) ----------------------------------------------------

std::int64_t nearest_pixel(double value) noexcept {
    const std::int64_t pixel = static_cast<std::int64_t>(std::floor(value + 0.5));
    return pixel;
}

Unit load_unit(std::span<const std::uint8_t> pixels, std::size_t offset) noexcept {
    const Unit unit{static_cast<double>(pixels[offset + 2U]) / 255.0,
                    static_cast<double>(pixels[offset + 1U]) / 255.0,
                    static_cast<double>(pixels[offset]) / 255.0,
                    static_cast<double>(pixels[offset + 3U]) / 255.0};
    return unit;
}

// The pixels a reflection copies (MaterialReflection::source): the
// destination itself for the face, or the backplane image lent with the
// target, whose pixel (x + margin, y + margin) lies under destination pixel
// (x, y). Borrowed for the pass.
struct ReflectionSource final {
    std::span<const std::uint8_t> pixels{};
    std::size_t row_bytes{};
    std::uint32_t margin{};
};

// Mirrors the source within the box about the reflection's edge into
// the destination past it (MaterialReflection), in device pixels: the box's
// edges rounded to the nearest pixel boundary, the gap and the reach
// rounded to whole pixels. Line k past the gap (a row for the top and
// bottom edges, a column for the others) shows line k inside the box from
// that edge, along the box's extent on the edge, at the opacity the
// reflection's linear ramp has at the line's centre, beneath what is
// already drawn there. Lines past the destination or past the box's far
// side are not drawn. It reads pixels inside the box only and writes pixels
// outside it only, so it never reads its own writes. A backplane source
// covers the destination grown by its margin (PrimitiveTarget::backplane).
void apply_reflection(const MaterialReflection& reflection, const Rect& box, double scale,
                      const ReflectionSource& source_pixels, const PartRasterView& destination) noexcept {
    const std::int64_t width = static_cast<std::int64_t>(destination.extent.width);
    const std::int64_t height = static_cast<std::int64_t>(destination.extent.height);
    const std::int64_t left = std::clamp<std::int64_t>(nearest_pixel(box.x), 0, width);
    const std::int64_t top = std::clamp<std::int64_t>(nearest_pixel(box.y), 0, height);
    const std::int64_t right = std::clamp<std::int64_t>(nearest_pixel(box.right()), 0, width);
    const std::int64_t bottom = std::clamp<std::int64_t>(nearest_pixel(box.bottom()), 0, height);
    const std::int64_t gap = nearest_pixel(reflection.gap * scale);
    const std::int64_t reach = nearest_pixel(reflection.reach * scale);
    if (reach <= 0 || left >= right || top >= bottom) {
        return;
    }
    const bool rows = reflection.edge == MaterialEdge::top || reflection.edge == MaterialEdge::bottom;
    const std::int64_t along_first = rows ? left : top;
    const std::int64_t along_end = rows ? right : bottom;
    const std::int64_t inside = rows ? bottom - top : right - left;
    const std::int64_t limit = rows ? height : width;
    const std::int64_t lines = std::min(reach, inside);
    const double step = (reflection.end_opacity - reflection.start_opacity) / static_cast<double>(reach);
    for (std::int64_t line = 0; line < lines; ++line) {
        std::int64_t source = 0;
        std::int64_t target = 0;
        switch (reflection.edge) {
        case MaterialEdge::top:
            source = top + line;
            target = top - 1 - gap - line;
            break;
        case MaterialEdge::bottom:
            source = bottom - 1 - line;
            target = bottom + gap + line;
            break;
        case MaterialEdge::left:
            source = left + line;
            target = left - 1 - gap - line;
            break;
        case MaterialEdge::right:
        default:
            source = right - 1 - line;
            target = right + gap + line;
            break;
        }
        // Each line lies further out than the last: once past the
        // destination, every later one is too.
        if (target < 0 || target >= limit) {
            break;
        }
        const double opacity = reflection.start_opacity + step * (static_cast<double>(line) + 0.5);
        if (opacity <= 0.0) {
            continue;
        }
        for (std::int64_t along = along_first; along < along_end; ++along) {
            const std::int64_t source_x = rows ? along : source;
            const std::int64_t source_y = rows ? source : along;
            const std::int64_t target_x = rows ? along : target;
            const std::int64_t target_y = rows ? target : along;
            const std::size_t read_y = static_cast<std::size_t>(source_y) + source_pixels.margin;
            const std::size_t read_x = static_cast<std::size_t>(source_x) + source_pixels.margin;
            const std::size_t read = read_y * source_pixels.row_bytes + read_x * part_raster_bytes_per_pixel;
            const std::size_t write = static_cast<std::size_t>(target_y) * destination.row_bytes +
                                      static_cast<std::size_t>(target_x) * part_raster_bytes_per_pixel;
            const Unit face = load_unit(source_pixels.pixels, read);
            if (face.alpha <= 0.0) {
                continue;
            }
            Unit reflected{face.red * opacity, face.green * opacity, face.blue * opacity, face.alpha * opacity};
            blend_over(reflected, load_unit(destination.pixels, write));
            store(destination, write, reflected);
        }
    }
}

// The mask's weights are formed a run of columns at a time, so that each
// layer's mode and composite are chosen once per run, never per pixel.
constexpr std::size_t mask_run = 64U;
using MaskRun = std::array<double, mask_run>;

// Luminance of a premultiplied sample (MaterialMaskMode::luminance): the
// luminance of its colour times its alpha, in [0, 1].
double sample_luminance(const Unit& sample) noexcept {
    const double luminance = 0.2126 * sample.red + 0.7152 * sample.green + 0.0722 * sample.blue;
    return luminance;
}

// `layer`'s weights over columns [first, first + count) of `row` into
// `weights` (count <= mask_run): each sample at its pixel centre moved
// into the box, so that outside the box the layer extends at its edge
// value (an image layer's maps are extended so, extend_at_box), then read
// by the layer's mode.
void mask_layer_weights(const MaterialLook& look, const ResolvedMask& layer, const MaterialImages& images,
                        std::uint32_t row, std::uint32_t first, std::size_t count, MaskRun& weights) noexcept {
    const Rect& box = look.box;
    const double centre_y = std::max(box.y, std::min(static_cast<double>(row) + 0.5, box.bottom()));
    std::array<Unit, mask_run> samples{};
    for (std::size_t index = 0U; index < count; ++index) {
        const std::size_t column = static_cast<std::size_t>(first) + index;
        const double centre_x = std::max(box.x, std::min(static_cast<double>(column) + 0.5, box.right()));
        samples[index] = fill_colour(layer.fill, images, column, row, centre_x, centre_y, 1.0);
    }
    switch (layer.mode) {
    case MaterialMaskMode::alpha:
        for (std::size_t index = 0U; index < count; ++index) {
            weights[index] = samples[index].alpha;
        }
        return;
    case MaterialMaskMode::luminance:
        for (std::size_t index = 0U; index < count; ++index) {
            weights[index] = sample_luminance(samples[index]);
        }
        return;
    case MaterialMaskMode::inverse_alpha:
        for (std::size_t index = 0U; index < count; ++index) {
            weights[index] = 1.0 - samples[index].alpha;
        }
        return;
    case MaterialMaskMode::inverse_luminance:
        for (std::size_t index = 0U; index < count; ++index) {
            weights[index] = 1.0 - sample_luminance(samples[index]);
        }
        return;
    default:
        // A value outside the enumeration takes the fallback after the switch.
        break;
    }
    // A mode outside the enumeration (refused by valid_surface_material)
    // reads alpha.
    for (std::size_t index = 0U; index < count; ++index) {
        weights[index] = samples[index].alpha;
    }
}

// `layer` (an upper layer's weights) joined onto `combined` (the layers
// beneath) by `composite` (MaterialMaskComposite), over `count` entries.
void join_mask_weights(MaterialMaskComposite composite, const MaskRun& layer, std::size_t count,
                       MaskRun& combined) noexcept {
    switch (composite) {
    case MaterialMaskComposite::add:
        for (std::size_t index = 0U; index < count; ++index) {
            combined[index] = layer[index] + combined[index] * (1.0 - layer[index]);
        }
        return;
    case MaterialMaskComposite::subtract:
        for (std::size_t index = 0U; index < count; ++index) {
            combined[index] = layer[index] * (1.0 - combined[index]);
        }
        return;
    case MaterialMaskComposite::intersect:
        for (std::size_t index = 0U; index < count; ++index) {
            combined[index] = layer[index] * combined[index];
        }
        return;
    case MaterialMaskComposite::exclude:
        for (std::size_t index = 0U; index < count; ++index) {
            const double above = layer[index] * (1.0 - combined[index]);
            const double beneath = combined[index] * (1.0 - layer[index]);
            combined[index] = above + beneath;
        }
        return;
    default:
        // A value outside the enumeration takes the fallback after the switch.
        break;
    }
    // A composite outside the enumeration (refused by
    // valid_surface_material) adds.
    for (std::size_t index = 0U; index < count; ++index) {
        combined[index] = layer[index] + combined[index] * (1.0 - layer[index]);
    }
}

// Multiplies every pixel of the finished raster by the mask's combined
// weight (E9.6, owner 2026-10-23): after the part filters, so that the
// shadows, the drop shadow and the blur fade with the face beside them.
// One alpha layer gives the bytes the single alpha mask always gave. An
// image layer whose variant was not lent leaves the raster unmasked, as
// the built-in path draws it.
void apply_mask(const MaterialLook& look, const MaterialImages& images, const PartRasterView& destination) noexcept {
    if (look.mask_count == 0U) {
        return;
    }
    for (std::size_t index = 0U; index < look.mask_count; ++index) {
        const bool image = look.masks[index].fill.kind == MaterialFillKind::image;
        if (image && images.layers[mask_layer].variant == nullptr) {
            return;
        }
    }
    MaskRun combined{};
    MaskRun layer{};
    for (std::uint32_t row = 0U; row < destination.extent.height; ++row) {
        const std::size_t start = static_cast<std::size_t>(row) * destination.row_bytes;
        for (std::uint32_t first = 0U; first < destination.extent.width; first = first + static_cast<std::uint32_t>(mask_run)) {
            const std::size_t count = std::min<std::size_t>(mask_run, destination.extent.width - first);
            mask_layer_weights(look, look.masks[0], images, row, first, count, combined);
            for (std::size_t index = 1U; index < look.mask_count; ++index) {
                mask_layer_weights(look, look.masks[index], images, row, first, count, layer);
                join_mask_weights(look.masks[index].composite, layer, count, combined);
            }
            for (std::size_t index = 0U; index < count; ++index) {
                const std::size_t column = static_cast<std::size_t>(first) + index;
                const std::size_t offset = start + column * part_raster_bytes_per_pixel;
                // The weight over 255: a byte times it is the masked unit.
                const double weight = combined[index] / 255.0;
                const Unit masked{static_cast<double>(destination.pixels[offset + 2U]) * weight,
                                  static_cast<double>(destination.pixels[offset + 1U]) * weight,
                                  static_cast<double>(destination.pixels[offset]) * weight,
                                  static_cast<double>(destination.pixels[offset + 3U]) * weight};
                store(destination, offset, masked);
            }
        }
    }
}

// -- the bake effort ---------------------------------------------------------------

// Whether a fill blends other than source-over (MaterialBlendMode).
bool blends_apart(const MaterialFillLayer& fill) noexcept {
    const bool apart = fill.blend != MaterialBlendMode::normal;
    return apart;
}

DeviceExtent destination_extent(const PrimitiveTarget& target, double outset) noexcept {
    const double scale = target.scale.value;
    const double width = std::ceil((target.logical_size.width + outset * 2.0) * scale);
    const double height = std::ceil((target.logical_size.height + outset * 2.0) * scale);
    const DeviceExtent extent{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
    return extent;
}

std::uint64_t extra_stops(const MaterialFillLayer& layer) noexcept {
    const std::uint64_t stops = layer.stops.size();
    const std::uint64_t extra = stops > 2U ? stops - 2U : 0U;
    return extra;
}

// One fill layer's effort weight per pixel, in effort units.
std::uint64_t fill_weight(const MaterialFillLayer& layer, const MaterialEffortWeights& weights) noexcept {
    switch (layer.kind) {
    case MaterialFillKind::solid: {
        // A solid fill of alpha 0 is not drawn (resolve_look).
        const std::uint64_t solid = layer.color.alpha != 0U ? weights.solid : 0U;
        return solid;
    }
    case MaterialFillKind::linear_gradient: {
        const std::uint64_t linear = weights.linear + extra_stops(layer) * weights.gradient_stop;
        return linear;
    }
    case MaterialFillKind::radial_gradient: {
        const std::uint64_t radial = weights.radial + extra_stops(layer) * weights.gradient_stop;
        return radial;
    }
    case MaterialFillKind::conic_gradient: {
        const std::uint64_t conic = weights.conic + extra_stops(layer) * weights.gradient_stop;
        return conic;
    }
    case MaterialFillKind::image:
        // Compositing the prepared variant only: its resampling is not
        // the bake's (owner, 2026-10-22).
        return weights.image;
    case MaterialFillKind::procedural:
        // Compositing the generated pattern, as an image's variant is
        // composited; its generation is an idle frame's, bounded apart
        // (procedural_generation_effort).
        return weights.image;
    case MaterialFillKind::finish: {
        // Painted during the bake, over the box (charged here over the
        // whole destination, a slight overcharge for the outsets), then
        // composited as an image's variant is.
        const std::uint64_t finish = weights.image + finish_effort_weight(layer.finish.kind);
        return finish;
    }
    }
    return 0U;
}

} // namespace

bool apply_alpha_shadow(const MaterialDropShadow& shadow, double scale, std::size_t spread_pixels,
                        const PartRasterView& destination, BoxBlurWork& work) noexcept {
    PartFilters filters{};
    set_shadow_filter(filters, shadow, scale);
    filters.spread_pixels = spread_pixels;
    const bool drawn = add_drop_shadow(filters, destination, work);
    return drawn;
}

double gaussian_integral(double u) noexcept {
    // Φ(u) = 1/2 + v · P(v²), v = u / 3.5, P fitted by least squares to the
    // exact integral (maximum error 3.8e-4). Beyond ±3.5 it is exactly 0 or
    // 1, so that a covered interior is opaque; the step there, under 4e-4,
    // is less than a fifth of an 8-bit step.
    constexpr double c0 = 1.3941422783609632;
    constexpr double c1 = -2.782308136192413;
    constexpr double c2 = 4.603387247455512;
    constexpr double c3 = -4.9815632521829425;
    constexpr double c4 = 3.0698264846092123;
    constexpr double c5 = -0.8038758147952942;
    if (u >= 3.5) {
        return 1.0;
    }
    if (u <= -3.5) {
        return 0.0;
    }
    const double v = u / 3.5;
    const double w = v * v;
    const double p = c0 + w * (c1 + w * (c2 + w * (c3 + w * (c4 + w * c5))));
    const double value = std::clamp(0.5 + v * p, 0.0, 1.0);
    return value;
}

std::span<const std::string_view> material_recipe_names() noexcept {
    const std::span<const std::string_view> names(recipe_names.data(), recipe_names.size());
    return names;
}

namespace {

// How many of `extent` device pixels, along one axis, lie beyond the
// straight part of a rounded outer shadow's edge and within its reach,
// where its blur is not exactly zero: at most its reach plus its radius,
// and a pixel for the partial one, on each side.
double corner_span(double start, double end, const ResolvedShadow& shadow, std::uint32_t extent) noexcept {
    const double reach = 3.5 / shadow.inverse_sigma;
    const double length = static_cast<double>(extent);
    const double before = std::clamp(start + shadow.radius, 0.0, length) - std::clamp(start - reach, 0.0, length);
    const double after = std::clamp(end + reach, 0.0, length) - std::clamp(end - shadow.radius, 0.0, length);
    const double span = std::min(length, before + after + 2.0);
    return span;
}

// The pixels at which the rounded outer shadows evaluate their signed
// distance (outer_coverage), summed over the shadows: each shadow's
// columns times its rows, rounded up to a whole pixel.
std::uint64_t corner_pixels(const MaterialLook& look, DeviceExtent extent) noexcept {
    std::uint64_t pixels = 0U;
    for (std::size_t index = 0U; index < look.outer_count; ++index) {
        const ResolvedShadow& shadow = look.outer[index];
        if (shadow.radius <= 0.0) {
            continue;
        }
        const Rect& shape = shadow.shape;
        const double columns = corner_span(shape.x, shape.right(), shadow, extent.width);
        const double rows = corner_span(shape.y, shape.bottom(), shadow, extent.height);
        const std::uint64_t covered = static_cast<std::uint64_t>(std::ceil(columns * rows));
        pixels = pixels + covered;
    }
    return pixels;
}

// The pixels a reflection's pass may write, at most: its reach in device
// pixels, rounded up, times the destination's side along its edge (which
// includes the outsets, so it bounds the box's side).
std::uint64_t reflected_pixels(const MaterialReflection& reflection, double scale, DeviceExtent extent) noexcept {
    const bool rows = reflection.edge == MaterialEdge::top || reflection.edge == MaterialEdge::bottom;
    const std::uint64_t along = rows ? std::uint64_t{extent.width} : std::uint64_t{extent.height};
    const std::uint64_t lines = static_cast<std::uint64_t>(std::ceil(reflection.reach * scale));
    return lines * along;
}

// material_bake_effort's sum for `authored` quantized with `dither` in
// place of its own (material_affordable_dither weighs each lower mode).
BakeEffort bake_effort_at(const SurfaceMaterial& authored, const PrimitiveTarget& target, double outset,
                          PartShapeKind shape, MaterialDither dither) noexcept {
    std::optional<SurfaceMaterial> finish_storage{};
    const SurfaceMaterial& material = baked_material(authored, finish_storage);
    const MaterialEffortWeights& weights = material_effort_weights;
    const DeviceExtent extent = destination_extent(target, outset);
    // A material's layers are few (SurfaceMaterial's maxima), so the weight
    // per pixel is some thousands of units, and with sides of at most
    // 2^32 pixels the products stay far within 64 bits for any part a
    // raster can hold (maximum_part_raster_side).
    std::uint64_t per_pixel = weights.base;
    for (const MaterialFillLayer& layer : material.fills) {
        per_pixel = per_pixel + fill_weight(layer, weights);
    }
    // Each mask layer (E9.6) is a fill's evaluation and its pass.
    for (const MaterialMaskLayer& layer : material.masks) {
        per_pixel = per_pixel + fill_weight(layer.source, weights) + weights.mask;
    }
    for (const MaterialShadow& shadow : material.shadows) {
        per_pixel = per_pixel + (shadow.inset ? weights.inset_shadow : weights.outer_shadow);
    }
    // A glow is an outer shadow's kernel with an addition for its blend.
    per_pixel = per_pixel + material.glows.size() * std::uint64_t{weights.outer_shadow};
    if (material.border.present()) {
        per_pixel = per_pixel + weights.border;
    }
    if (material.border.present() && (*material.border.value()).style != MaterialBorderStyle::solid) {
        per_pixel = per_pixel + weights.border_pattern;
    }
    const MaterialBorderEdges& edges = material.border_edges;
    const std::uint64_t edge_count = std::uint64_t{edges.top.present()} + std::uint64_t{edges.right.present()} +
                                     std::uint64_t{edges.bottom.present()} + std::uint64_t{edges.left.present()};
    per_pixel = per_pixel + edge_count * weights.border_edge;
    per_pixel = per_pixel + material.keylines.size() * std::uint64_t{weights.keyline};
    if (material.colour_filter) {
        per_pixel = per_pixel + weights.colour_filter;
    }
    if (material.drop_shadow.present()) {
        per_pixel = per_pixel + weights.drop_shadow;
    }
    if (material.filter_blur > 0.0) {
        per_pixel = per_pixel + weights.filter_blur;
    }
    if (std::any_of(material.fills.begin(), material.fills.end(), &blends_apart)) {
        per_pixel = per_pixel + weights.fill_blend;
    }
    // The dither's threshold per stored pixel (MaterialDither).
    if (dither != MaterialDither::none) {
        per_pixel = per_pixel + weights.dither;
    }
    // A rim relief's lookup per pixel and its dots' preparation
    // (MaterialRimRelief).
    if (material.rim_relief.has_value()) {
        per_pixel = per_pixel + weights.rim_relief;
    }
    const std::uint64_t pixels = std::uint64_t{extent.width} * extent.height;
    const std::uint64_t corners = corner_pixels(resolve_look(material, target, outset, shape), extent);
    const std::uint64_t reflected =
        material.reflection.present() ? reflected_pixels((*material.reflection.value()), target.scale.value, extent)
            : std::uint64_t{0};
    const BakeEffort effort{pixels * per_pixel + corners * weights.outer_corner + reflected * weights.reflection};
    return effort;
}

} // namespace

BakeEffort material_bake_effort(const SurfaceMaterial& authored, const PrimitiveTarget& target, double outset,
                                PartShapeKind shape) noexcept {
    const BakeEffort effort = bake_effort_at(authored, target, outset, shape, authored.dither);
    return effort;
}

// -- slicing (E7r) -------------------------------------------------------------------

namespace {

// How a material's pixels vary along one axis of its box, in device
// pixels: how far in from the box's start (the leading reach, `start`) and
// from its end (the trailing reach, `end`) they change with position along
// the axis, and the shortest box at which every layer is drawn as in a
// longer one (a keyline, an inset shadow's hole or the border's inner edge
// that would vanish in a shorter box, or a radius that would be clamped).
// `varies` when a layer changes all along the axis. The two reaches are
// apart: most layers widen both alike, but one that lies against a single
// edge (a single edge's band, an image anchored at a corner) widens only
// that edge's, so the reference holds a short leading band, the repeated
// middle and a long trailing band, or the reverse.
struct AxisReach final {
    double start{};
    double end{};
    double minimum_length{};
    bool varies{};
};

// Where a blurred shadow edge changes: its shape's corner radius plus the
// reach of Φ, which is exactly 0 or 1 from 3.5 σ' on.
double shadow_reach(double blur, double scale, double corner) noexcept {
    const double sigma = 1.0 / inverse_sigma_of(blur, scale);
    const double reach = corner + 3.5 * sigma;
    return reach;
}

void reach_at_least(AxisReach& reach, double start, double end, double minimum_length) noexcept {
    reach.start = std::max(reach.start, start);
    reach.end = std::max(reach.end, end);
    reach.minimum_length = std::max(reach.minimum_length, minimum_length);
}

// A keyline's or a single edge's reach along the axis. A band on an edge
// across the axis (top or bottom, for the across axis) spans the box less
// its inset and changes only at its two ends; one on an edge along it (left
// or right) lies within `inset` + `width` of that end.
void band_reach(AxisReach& reach, MaterialEdge edge, double inset, double width, bool across) noexcept {
    const bool at_start = across ? edge == MaterialEdge::left : edge == MaterialEdge::top;
    const bool at_end = across ? edge == MaterialEdge::right : edge == MaterialEdge::bottom;
    if (at_start) {
        reach_at_least(reach, inset + width + 1.0, 0.0, inset * 2.0 + width + 1.0);
    } else if (at_end) {
        reach_at_least(reach, 0.0, inset + width + 1.0, inset * 2.0 + width + 1.0);
    } else {
        reach_at_least(reach, inset + 1.0, inset + 1.0, inset * 2.0 + 1.0);
    }
}

// Whether a fill layer's colour changes along the axis: a solid's never, a
// linear gradient's when it runs along it, every other kind's always.
bool fill_varies(const MaterialFillLayer& layer, Rect box, double scale, bool across) noexcept {
    if (layer.kind == MaterialFillKind::solid) {
        return false;
    }
    if (layer.kind != MaterialFillKind::linear_gradient) {
        return true;
    }
    const ResolvedFill fill = resolve_fill(layer, box, scale);
    const double step = across ? fill.step_x : fill.step_y;
    const bool varies = step != 0.0;
    return varies;
}

// The reach along the axis of an image fill drawn once (MaterialImageMode::
// single, CSS `no-repeat`) and anchored at the box's start or end along it
// (image_anchor 0 or 1): it shows only within its placed tile, and nothing
// around it, so it changes only within the tile. Anchored at the start, the
// tile lies a fixed distance from the box's start, whatever the box's
// length, and widens only the leading reach, to the tile's far edge; at the
// end, likewise the trailing reach, to its near edge. The placement is the
// bake's own (image_placement_across/down), so the reach is measured on the
// tile the bake draws, its size fixed by the fill's image scale and its
// offset included. One more pixel covers a pixel whose centre lies on the
// tile's edge. False when the layer changes all along the axis: another
// mode (tiled, mirrored, extended, stretched or a nine-patch, each filling
// the box), or an anchor between the ends, whose tile moves with the box's
// length. A tile longer than the box gives a reach past it, which the plan
// finds too small to slice.
bool image_reach(const MaterialFillLayer& layer, Rect box, double scale, bool across, AxisReach& reach) noexcept {
    if (layer.kind != MaterialFillKind::image || layer.image_mode != MaterialImageMode::single) {
        return false;
    }
    const double anchor = across ? layer.image_anchor.x : layer.image_anchor.y;
    const bool at_start = anchor == 0.0;
    const bool at_end = anchor == 1.0;
    if (!at_start && !at_end) {
        return false;
    }
    const double box_start = across ? box.x : box.y;
    const double box_length = across ? box.width : box.height;
    const ImageAxisPlacement placement =
        across ? image_placement_across(layer, box_start, box_length, scale, layer.image_pixel_size.width)
               : image_placement_down(layer, box_start, box_length, scale, layer.image_pixel_size.height);
    const double tile = placement.tile_length;
    if (!std::isfinite(tile) || !std::isfinite(placement.tile_origin)) {
        return false;
    }
    // An empty tile shows nothing anywhere: no reach.
    if (!(tile > 0.0)) {
        return true;
    }
    if (at_start) {
        const double far_edge = placement.tile_origin + tile - box_start;
        reach_at_least(reach, std::max(0.0, far_edge) + 1.0, 0.0, 0.0);
        return true;
    }
    const double near_edge = box_start + box_length - placement.tile_origin;
    reach_at_least(reach, 0.0, std::max(0.0, near_edge) + 1.0, 0.0);
    return true;
}

AxisReach axis_reach(const SurfaceMaterial& material, const PrimitiveTarget& target, bool across,
                     double outset, PartShapeKind kind) noexcept {
    const double scale = target.scale.value;
    // The largest corner stands for all four: the reach is at least it. A
    // corner is drawn at most half the box's shorter side, so a larger
    // uniform radius reaches no further (and no pixel differs).
    const MaterialOutline outline = material_outline(material, target, kind);
    const Rect box = material_box(target, outset);
    const double largest = grown(outline, box, 0.0).radius;
    const double radius = std::min(largest, std::min(box.width, box.height) * 0.5);
    AxisReach reach{};
    // A dashed or dotted border changes all the way round.
    if (material.border.present() &&
        (*material.border.value()).style != MaterialBorderStyle::solid) {
        reach.varies = true;
    }
    // The box's own edge, and its corners' arcs.
    reach_at_least(reach, radius + 1.0, radius + 1.0, radius * 2.0 + 1.0);
    // A fill varies all along the axis unless it is solid, a gradient
    // across it, or an image drawn once at one end of it (image_reach),
    // which widens only that end's reach.
    for (const MaterialFillLayer& layer : material.fills) {
        if (image_reach(layer, box, scale, across, reach)) {
            continue;
        }
        if (fill_varies(layer, box, scale, across)) {
            reach.varies = true;
        }
    }
    // A stuccoed gradient's cells change along both axes.
    if (material.stucco > 0.0) {
        reach.varies = true;
    }
    // A rim relief's dots change only within its band of the outline and
    // its corners' arcs (half a logical unit more for the slope's step),
    // each dot reaching one dot's side past the point it is sampled at.
    // Between the bands it draws nothing, and within the bands of the edges
    // along the axis its dots repeat by the lattice's own period, which
    // the slices and repeated spans keep (pattern_period): a nine-patch,
    // never varying all along the axis. Its band lies at both ends, so it
    // widens the leading and trailing reach alike.
    if (material.rim_relief.has_value()) {
        const double side = static_cast<double>(rim_dot_side(scale));
        const double band = (*material.rim_relief).band * scale;
        const double inner = std::max(radius, band) + 0.5 * scale + side + 2.0;
        reach_at_least(reach, inner, inner, inner * 2.0);
    }
    // A mask layer (E9.6) varies as a fill does.
    for (const MaterialMaskLayer& layer : material.masks) {
        if (fill_varies(layer.source, box, scale, across)) {
            reach.varies = true;
        }
    }
    for (const MaterialShadow& shadow : material.shadows) {
        const double spread = shadow.spread * scale;
        const double offset = (across ? shadow.offset.x : shadow.offset.y) * scale;
        if (!shadow.inset) {
            const double corner = std::max(0.0, radius + spread);
            const double blurred = shadow_reach(shadow.blur_radius, scale, corner);
            reach_at_least(reach, offset - spread + blurred + 1.0, -offset - spread + blurred + 1.0,
                           1.0 - spread * 2.0);
            continue;
        }
        const double corner = std::max(0.0, radius - spread);
        const double blurred = shadow_reach(shadow.blur_radius, scale, corner);
        reach_at_least(reach, offset + spread + blurred + 1.0, -offset + spread + blurred + 1.0,
                       spread * 2.0 + 1.0);
    }
    // A glow changes as an outer shadow at no offset does.
    for (const MaterialGlow& glow : material.glows) {
        const double spread = glow.spread * scale;
        const double blurred = shadow_reach(glow.blur_radius, scale, radius + spread);
        reach_at_least(reach, blurred - spread + 1.0, blurred - spread + 1.0, 1.0 - spread * 2.0);
    }
    if (material.border.present()) {
        const double width = (*material.border.value()).width * scale;
        const double inner = std::max(radius, width) + 1.0;
        reach_at_least(reach, inner, inner, width * 2.0 + 1.0);
    }
    const MaterialBorderEdges& edges = material.border_edges;
    // Rounded single edges and keylines are rings. Even a lone top
    // keyline reaches in by its full depth on the neighbouring sides
    // before the straight run begins.
    if (radius > 0.0 && (!edges.empty() || !material.keylines.empty())) {
        double depth = 0.0;
        if (edges.top.present()) {
            depth = std::max(depth, (*edges.top.value()).width * scale);
        }
        if (edges.right.present()) {
            depth = std::max(depth, (*edges.right.value()).width * scale);
        }
        if (edges.bottom.present()) {
            depth = std::max(depth, (*edges.bottom.value()).width * scale);
        }
        if (edges.left.present()) {
            depth = std::max(depth, (*edges.left.value()).width * scale);
        }
        for (const MaterialKeyline& keyline : material.keylines) {
            depth = std::max(depth, (keyline.inset + keyline.width) * scale);
        }
        const double inner = std::max(radius, depth) + 1.0;
        reach_at_least(reach, inner, inner, depth * 2.0 + 1.0);
    }
    if (edges.top.present()) {
        band_reach(reach, MaterialEdge::top, 0.0, (*edges.top.value()).width * scale, across);
    }
    if (edges.right.present()) {
        band_reach(reach, MaterialEdge::right, 0.0, (*edges.right.value()).width * scale,
                                          across);
    }
    if (edges.bottom.present()) {
        band_reach(reach, MaterialEdge::bottom, 0.0, (*edges.bottom.value()).width * scale,
                                           across);
    }
    if (edges.left.present()) {
        band_reach(reach, MaterialEdge::left, 0.0, (*edges.left.value()).width * scale, across);
    }
    for (const MaterialKeyline& keyline : material.keylines) {
        band_reach(reach, keyline.edge, keyline.inset * scale, keyline.width * scale, across);
    }
    // The drop shadow and the blur carry every change further in.
    const double carried = filter_reach_pixels(part_filters(material, scale));
    reach.start = reach.start + carried;
    reach.end = reach.end + carried;
    reach.minimum_length = reach.minimum_length + carried * 2.0;
    // A reflection (T5 C7) about the top or bottom edge copies the rows
    // within its reach of that edge, so those rows stay whole along the down
    // axis; one about the left or right edge likewise the columns.
    // One of the backplane differs with where the part lies, so it varies
    // along both axes.
    if (material.reflection.present() && (*material.reflection.value()).source == MaterialReflectionSource::backplane) {
        reach.varies = true;
    }
    if (material.reflection.present()) {
        const MaterialReflection& reflection = (*material.reflection.value());
        const bool rows = reflection.edge == MaterialEdge::top || reflection.edge == MaterialEdge::bottom;
        if (rows != across) {
            const double lines = (reflection.gap + reflection.reach) * scale + 1.0;
            reach_at_least(reach, lines, lines, lines * 2.0);
        }
    }
    return reach;
}

// One axis's plan, and the reference's logical length and device extent
// along it.
struct AxisPlan final {
    SliceAxis axis{};
    double reference_length{};
    std::uint32_t reference_extent{};
};

bool whole_number(double value) noexcept {
    const bool whole = std::isfinite(value) && std::floor(value) == value;
    return whole;
}

// The most reference lengths tried past the shortest, looking for one whose
// logical length times the scale gives back exactly its device length.
constexpr std::uint32_t reference_length_tries = 8U;

AxisPlan plan_axis(const AxisReach& reach, double logical, double scale, std::uint32_t extent,
                   double logical_outset, std::uint32_t period) noexcept {
    AxisPlan plan{};
    plan.reference_length = logical;
    plan.reference_extent = extent;
    if (reach.varies) {
        return plan;
    }
    // Slices sit on device-pixel boundaries: the box must start and end on
    // them, or the reference's far end would not have the part's phase.
    const double outset = logical_outset * scale;
    const double length = logical * scale;
    if (!whole_number(outset) || !whole_number(length) || static_cast<double>(extent) != outset + length + outset) {
        plan.axis.outcome = SliceAxisOutcome::fractional;
        return plan;
    }
    // A dithered material's pattern repeats every `period` pixels
    // (dither_period): the reference holds one whole period past `start`
    // and is shorter than the part by whole periods, so that the copied
    // run and the far end keep the part's own pattern (SliceAxis::period).
    // Undithered, the period is 1 and every length is tried in turn.
    const double start = std::ceil(reach.start);
    const double end = std::ceil(reach.end);
    const double whole_period = static_cast<double>(period);
    const double shortest = std::max({start + end + 3.0, start + end + whole_period, std::ceil(reach.minimum_length)});
    if (!(length > shortest)) {
        plan.axis.outcome = SliceAxisOutcome::too_small;
        return plan;
    }
    // Whole numbers below 2^32 (the extent's range): the remainder is exact.
    const std::uint64_t surplus = static_cast<std::uint64_t>(length - shortest);
    const double phase = static_cast<double>(surplus % std::uint64_t{period});
    for (std::uint32_t attempt = 0U; attempt <= reference_length_tries; ++attempt) {
        const double device = shortest + phase + static_cast<double>(attempt) * whole_period;
        if (!(device < length)) {
            break;
        }
        const double reference = device / scale;
        const double reference_extent = std::ceil((reference + logical_outset + logical_outset) * scale);
        if (reference * scale != device || reference_extent != outset + device + outset) {
            continue;
        }
        plan.axis.outcome = SliceAxisOutcome::sliced;
        plan.axis.start = static_cast<std::uint32_t>(outset + start);
        plan.axis.end = static_cast<std::uint32_t>(outset + end);
        plan.axis.period = period;
        plan.reference_length = reference;
        plan.reference_extent = static_cast<std::uint32_t>(reference_extent);
        return plan;
    }
    plan.axis.outcome = SliceAxisOutcome::fractional;
    return plan;
}

// material_slice_plan for `authored` quantized with `dither` in place of
// its own: the period the reference keeps is that dither's.
PrimitiveSlicePlan slice_plan_at(const SurfaceMaterial& authored, const PrimitiveTarget& target, DeviceExtent extent,
                                 double outset, PartShapeKind shape, MaterialDither dither) noexcept {
    std::optional<SurfaceMaterial> finish_storage{};
    const SurfaceMaterial& material = baked_material(authored, finish_storage);
    const double scale = target.scale.value;
    const AxisReach across_reach = axis_reach(material, target, true, outset, shape);
    const AxisReach down_reach = axis_reach(material, target, false, outset, shape);
    const std::uint32_t period = pattern_period(material, dither_period(dither), scale);
    const AxisPlan across = plan_axis(across_reach, target.logical_size.width, scale, extent.width, outset, period);
    const AxisPlan down = plan_axis(down_reach, target.logical_size.height, scale, extent.height, outset, period);
    PrimitiveSlicePlan plan{};
    plan.slices = true;
    plan.across = across.axis;
    plan.down = down.axis;
    plan.reference_size = Size{across.reference_length, down.reference_length};
    plan.reference_extent = DeviceExtent{across.reference_extent, down.reference_extent};
    return plan;
}

// The effort of baking a raster of `extent` for `target` with `dither`:
// the slice reference's where that dither's plan slices an axis, else the
// whole raster's.
BakeEffort sliced_bake_effort(const SurfaceMaterial& material, const PrimitiveTarget& target, DeviceExtent extent,
                              double outset, PartShapeKind shape, MaterialDither dither) noexcept {
    const PrimitiveSlicePlan plan = slice_plan_at(material, target, extent, outset, shape, dither);
    const bool sliced =
        plan.across.outcome == SliceAxisOutcome::sliced || plan.down.outcome == SliceAxisOutcome::sliced;
    PrimitiveTarget baked = target;
    if (sliced) {
        baked.logical_size = plan.reference_size;
    }
    const BakeEffort effort = bake_effort_at(material, baked, outset, shape, dither);
    return effort;
}

// The next weaker dither: blue noise gives way to the ordered table, the
// ordered table to none. None stays none.
MaterialDither weaker_dither(MaterialDither dither) noexcept {
    switch (dither) {
    case MaterialDither::blue_noise:
        return MaterialDither::ordered;
    case MaterialDither::ordered:
    case MaterialDither::none:
    default:
        break;
    }
    return MaterialDither::none;
}

} // namespace

PrimitiveSlicePlan material_slice_plan(const SurfaceMaterial& authored, const PrimitiveTarget& target,
                                       DeviceExtent extent, double outset, PartShapeKind shape) noexcept {
    const PrimitiveSlicePlan plan = slice_plan_at(authored, target, extent, outset, shape, authored.dither);
    return plan;
}

MaterialDither material_affordable_dither(const SurfaceMaterial& material, const PrimitiveTarget& target,
                                          DeviceExtent extent, double outset, PartShapeKind shape) noexcept {
    // At most three modes are weighed, strongest first.
    MaterialDither dither = material.dither;
    while (dither != MaterialDither::none) {
        const BakeEffort effort = sliced_bake_effort(material, target, extent, outset, shape, dither);
        if (effort <= maximum_material_bake_effort) {
            return dither;
        }
        dither = weaker_dither(dither);
    }
    return MaterialDither::none;
}

bool lift_material_wash(const SurfaceMaterial& material, SurfaceMaterial& washless) {
    if (material.fills.empty()) {
        return false;
    }
    bool graded = false;
    for (const MaterialFillLayer& layer : material.fills) {
        const bool plain = layer.kind == MaterialFillKind::solid || layer.kind == MaterialFillKind::linear_gradient;
        if (!plain || layer.blend != MaterialBlendMode::normal || layer.opacity < 1.0) {
            return false;
        }
        if (layer.kind == MaterialFillKind::linear_gradient) {
            if (layer.linear_geometry != MaterialLinearGeometry::css_angle || layer.stops.empty()) {
                return false;
            }
            // The painter's gradient fills mix in linear light; a layer mixed
            // in sRGB stays in the bake, which mixes it exactly.
            if (layer.interpolation != GradientInterpolation::linear_light) {
                return false;
            }
            graded = true;
        }
    }
    const bool whole_face_read = !material.masks.empty() || static_cast<bool>(material.colour_filter) ||
                                 material.drop_shadow.present() || material.filter_blur > 0.0 ||
                                 material.reflection.present() || material.finish > 0.0 || material.stucco > 0.0 ||
                                 !material.transform.identity() || material.clip_path.has_value();
    if (!graded || whole_face_read) {
        return false;
    }
    washless = material;
    if (washless.rim_relief.has_value() && !(*washless.rim_relief).face.has_value()) {
        (*washless.rim_relief).face = rim_face_colour(material);
    }
    washless.fills.assign(1U, MaterialFillLayer::solid(Color::rgba(0, 0, 0, 0)));
    return true;
}

// -- MaterialPrimitive -------------------------------------------------------------

namespace {

PartShapeKind shape_kind(const PrimitiveParameterBlock& parameters) noexcept {
    const double position = parameters.values[material_shape].number;
    const PartShapeKind kind = static_cast<PartShapeKind>(static_cast<std::uint8_t>(position));
    return kind;
}

} // namespace

const PrimitiveDescriptor& MaterialPrimitive::descriptor() const noexcept {
    return material_descriptor;
}

stxlib::Optional<ControlVisualRole> MaterialPrimitive::theme_material(const PrimitiveParameterBlock& parameters,
                                                                   ControlVisualRole family) const noexcept {
    const double position = parameters.values[material_recipe].number;
    if (position == family_recipe) {
        return stxlib::Optional<ControlVisualRole>::of(family);
    }
    const ControlVisualRole role = static_cast<ControlVisualRole>(static_cast<std::uint8_t>(position));
    return stxlib::Optional<ControlVisualRole>::of(role);
}

PartShape MaterialPrimitive::shape(const PrimitiveParameterBlock& parameters) const noexcept {
    // A rounded rectangle's radii are the material's, which the parameters
    // do not hold: its hit region is the box, as before E9.6.
    PartShape outline{};
    outline.kind = shape_kind(parameters);
    return outline;
}

bool MaterialPrimitive::accepts(const PrimitiveParameterBlock& parameters,
                                const PrimitiveTarget& target) const noexcept {
    if (target.material == nullptr) {
        return false;
    }
    const SurfaceMaterial& material = *target.material;
    if (!valid_surface_material(material)) {
        return false;
    }
    const Rect box = material_box(target, material_outset);
    for (const MaterialFillLayer& layer : material.fills) {
        if (layer.kind == MaterialFillKind::procedural) {
            // A pattern whose generation would stall an idle frame, or which
            // would crowd the shared cache, is refused (E10): the cost-bound
            // fallback.
            const DeviceExtent pattern = procedural_extent(layer.procedural, box, target.scale.value);
            if (!procedural_pattern_bounded(layer.procedural, pattern)) {
                return false;
            }
            continue;
        }
        if (layer.kind != MaterialFillKind::image) {
            continue;
        }
        if (target.images == nullptr || !material_image_available(*target.images, layer)) {
            return false;
        }
    }
    const MaterialFillLayer* const image_mask = image_mask_source(material);
    if (image_mask != nullptr) {
        if (target.images == nullptr || !material_image_available(*target.images, *image_mask)) {
            return false;
        }
    }
    // A part assembled from slices bakes only its reference. The engine
    // lends a material whose dither it has already lowered to the
    // affordable one (affordable_dither), so a dither alone never refuses.
    const PartShapeKind kind = shape_kind(parameters);
    const DeviceExtent extent = destination_extent(target, material_outset);
    const BakeEffort effort = sliced_bake_effort(material, target, extent, material_outset, kind, material.dither);
    const bool within = effort <= maximum_material_bake_effort;
    return within;
}

MaterialDither MaterialPrimitive::affordable_dither(const PrimitiveParameterBlock& parameters,
                                                    const PrimitiveTarget& target) const noexcept {
    if (target.material == nullptr) {
        return MaterialDither::none;
    }
    const DeviceExtent extent = destination_extent(target, material_outset);
    const MaterialDither dither =
        material_affordable_dither(*target.material, target, extent, material_outset, shape_kind(parameters));
    return dither;
}

PrimitiveSlicePlan MaterialPrimitive::slice_plan(const PrimitiveParameterBlock& parameters,
                                                 const PrimitiveTarget& target, DeviceExtent extent) const noexcept {
    if (target.material == nullptr) {
        return PrimitiveSlicePlan{};
    }
    const PrimitiveSlicePlan plan =
        material_slice_plan(*target.material, target, extent, material_outset, shape_kind(parameters));
    return plan;
}

std::size_t MaterialPrimitive::image_variants(const PrimitiveParameterBlock&, const PrimitiveTarget& target,
                                              std::span<ImageVariantRequest> requests) const noexcept {
    if (target.material == nullptr) {
        return 0U;
    }
    const SurfaceMaterial& material = *target.material;
    const Rect box = material_box(target, material_outset);
    std::size_t count = 0U;
    for (std::size_t index = 0U; index < material.fills.size() && count < requests.size(); ++index) {
        const MaterialFillLayer& layer = material.fills[index];
        if (layer.kind == MaterialFillKind::procedural) {
            ImageVariantRequest pattern{};
            pattern.layer = index;
            pattern.scale = target.scale;
            pattern.extent = procedural_extent(layer.procedural, box, target.scale.value);
            pattern.procedural.set(layer.procedural);
            requests[count] = pattern;
            count = count + 1U;
            continue;
        }
        if (layer.kind != MaterialFillKind::image) {
            continue;
        }
        requests[count] = image_variant_request(layer, index, box, target.scale.value);
        count = count + 1U;
    }
    // An image mask's variant (E9.6), in its own slot.
    const MaterialFillLayer* const image_mask = image_mask_source(material);
    if (image_mask != nullptr && count < requests.size()) {
        requests[count] = image_variant_request(*image_mask, mask_layer, box, target.scale.value);
        count = count + 1U;
    }
    return count;
}

void MaterialPrimitive::derive(const PrimitiveParameterBlock&, const PrimitiveTarget&, std::span<double>) const noexcept {}

void MaterialPrimitive::fill(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
                             std::span<const double>, const PartRasterView& destination) const noexcept {
    // accepts() has passed: the target lends a valid material.
    bake_material(*target.material, target, destination, material_outset, shape_kind(parameters));
}

namespace {

// Where a bake's pixels repeat, decided once before its row loop: in
// columns [first_column, end_column) every row holds its pixel at
// first_column, and rows [first_row, end_row) are row first_row's bytes.
// An empty range (end at or before first) repeats nothing.
struct BakeSpans final {
    std::uint32_t first_column{};
    std::uint32_t end_column{};
    std::uint32_t first_row{};
    std::uint32_t end_row{};
};

// Device pixels [first, end) of one axis.
struct PixelSpan final {
    std::uint32_t first{};
    std::uint32_t end{};
};

// The pixels of one axis that repeat in a look that does not vary all
// along it: those lying more than reach.start past the box's start and
// reach.end before its end (axis_reach, whose layers change only nearer
// the box's edges than that), one pixel further in on each side so that a
// pixel's whole extent clears the reach at any phase of the box. The
// reach includes the part filters' and a reflection's, which only widens
// the edges.
PixelSpan repeating_span(const AxisReach& reach, const double box_start, const double box_end,
                         const std::uint32_t extent) noexcept {
    PixelSpan span{};
    if (reach.varies) {
        return span;
    }
    const double low = std::ceil(box_start + reach.start) + 1.0;
    const double high = std::floor(box_end - reach.end) - 1.0;
    if (!(low >= 0.0) || !(high > low)) {
        return span;
    }
    const double limit = static_cast<double>(extent);
    span.first = static_cast<std::uint32_t>(std::min(low, limit));
    span.end = static_cast<std::uint32_t>(std::min(high, limit));
    if (span.end <= span.first) {
        return PixelSpan{};
    }
    return span;
}

BakeSpans bake_spans(const SurfaceMaterial& material, const PrimitiveTarget& target, const MaterialLook& look,
                     const double outset, const PartShapeKind shape, const DeviceExtent extent) noexcept {
    // An inscribed circle curves all along both axes: axis_reach measures
    // its corners against the whole box, so a box longer than it is wide
    // would repeat pixels inside the curve. Nothing repeats.
    if (shape == PartShapeKind::circle) {
        return BakeSpans{};
    }
    const AxisReach across = axis_reach(material, target, true, outset, shape);
    const AxisReach down = axis_reach(material, target, false, outset, shape);
    const PixelSpan columns = repeating_span(across, look.box.x, look.box.right(), extent.width);
    const PixelSpan rows = repeating_span(down, look.box.y, look.box.bottom(), extent.height);
    BakeSpans spans{};
    spans.first_column = columns.first;
    spans.end_column = columns.end;
    spans.first_row = rows.first;
    spans.end_row = rows.end;
    return spans;
}

// The look's pixels into columns [from, to) of one row, which begins at
// byte `start` of `destination`, each quantized by `dither` (rounded when
// it has no ranks; chosen before the loop).
void bake_columns(const MaterialLook& look, const MaterialImages& images, const OuterIntegrals& integrals,
                  const PartRasterView& destination, const DitherPlane& dither, const std::uint32_t row,
                  const std::size_t start, const std::uint32_t from, const std::uint32_t to) noexcept {
    if (dither.ranks == nullptr) {
        for (std::uint32_t column = from; column < to; ++column) {
            const Unit pixel = material_pixel(look, images, integrals, static_cast<std::int64_t>(column),
                                              static_cast<std::int64_t>(row));
            store(destination, start + static_cast<std::size_t>(column) * part_raster_bytes_per_pixel, pixel);
        }
        return;
    }
    // The row of the table this row reads, and the cell of column `from`,
    // advanced one cell per column.
    const std::uint32_t table_row = dither_cell(dither, static_cast<std::int64_t>(row), dither.anchor_y);
    const std::uint16_t* const ranks = dither.ranks + static_cast<std::size_t>(table_row) * dither.side;
    std::uint32_t cell = dither_cell(dither, static_cast<std::int64_t>(from), dither.anchor_x);
    for (std::uint32_t column = from; column < to; ++column) {
        const Unit pixel = material_pixel(look, images, integrals, static_cast<std::int64_t>(column),
                                          static_cast<std::int64_t>(row));
        const double threshold = dither_threshold(dither, ranks[cell]);
        store_dithered(destination, start + static_cast<std::size_t>(column) * part_raster_bytes_per_pixel, pixel,
                       threshold);
        cell = (cell + 1U) & dither.mask;
    }
}

// Copies each pixel of columns [from, to) of the row at byte `start` from
// the pixel `period` columns before it, which is already final: the run of
// `period` pixels before `from` repeats over the columns. With period 1,
// the pixel before `from` is copied over them all.
void repeat_run(const PartRasterView& destination, const std::size_t start, const std::uint32_t period,
                const std::uint32_t from, const std::uint32_t to) noexcept {
    std::uint8_t* const row = destination.pixels.data() + start;
    for (std::uint32_t column = from; column < to; ++column) {
        // Distinct pixels: the source lies `period` (at least 1) before.
        std::memcpy(row + static_cast<std::size_t>(column) * part_raster_bytes_per_pixel,
                    row + static_cast<std::size_t>(column - period) * part_raster_bytes_per_pixel,
                    part_raster_bytes_per_pixel);
    }
}

// The look's pixels into every pixel of `destination`, with `images`
// prepared for it (prepare_images, prepare_rim), quantized by `dither`.
// Where `spans` says pixels repeat, a run of `period` pixels (the dither's
// and the rim relief's together, pattern_period; one pixel for neither) is
// baked and copied, so that every copy lies on the same cell of the
// pattern as its source: across a row, the pixels left of the span and the
// span's first run are baked, then the run repeats over the span and the
// pixels right of it are baked; down the rows, the span's first run of
// rows is baked and each later row copies the row a period above it.
void bake_look(const MaterialLook& look, const MaterialImages& images, const PartRasterView& destination,
               const BakeSpans& spans, const DitherPlane& dither, const std::uint32_t period) noexcept {
    const std::uint32_t width = destination.extent.width;
    const bool repeats_columns = spans.end_column > spans.first_column;
    const bool repeats_rows = spans.end_row > spans.first_row;
    const std::size_t row_pixel_bytes = static_cast<std::size_t>(width) * part_raster_bytes_per_pixel;
    const std::size_t period_bytes = static_cast<std::size_t>(period) * destination.row_bytes;
    // The first column copied: past the span's first run, at most its end.
    const std::uint64_t run_end = std::uint64_t{spans.first_column} + period;
    const std::uint32_t copied_from = static_cast<std::uint32_t>(std::min<std::uint64_t>(run_end, spans.end_column));
    const std::uint64_t first_copied_row = std::uint64_t{spans.first_row} + period;
    OuterIntegrals integrals{};
    fill_columns(look, width, integrals);
    for (std::uint32_t row = 0U; row < destination.extent.height; ++row) {
        const std::size_t start = static_cast<std::size_t>(row) * destination.row_bytes;
        if (repeats_rows && std::uint64_t{row} >= first_copied_row && row < spans.end_row) {
            // Distinct rows of one raster, a period apart: the copy's
            // ranges do not overlap.
            std::memcpy(destination.pixels.data() + start, destination.pixels.data() + (start - period_bytes),
                        row_pixel_bytes);
            continue;
        }
        fill_row(look, row, integrals);
        if (!repeats_columns) {
            bake_columns(look, images, integrals, destination, dither, row, start, 0U, width);
            continue;
        }
        bake_columns(look, images, integrals, destination, dither, row, start, 0U, copied_from);
        repeat_run(destination, start, period, copied_from, spans.end_column);
        bake_columns(look, images, integrals, destination, dither, row, start, spans.end_column, width);
    }
}

// The dither plane of `material` for a bake whose box is `look.box`,
// anchored at the box's top-left corner rounded to the nearest device
// pixel (dither.hpp), as the finishes are (finish_surface).
DitherPlane material_dither(const SurfaceMaterial& material, const MaterialLook& look) noexcept {
    const std::int64_t anchor_x = static_cast<std::int64_t>(std::floor(look.box.x + 0.5));
    const std::int64_t anchor_y = static_cast<std::int64_t>(std::floor(look.box.y + 0.5));
    const DitherPlane plane = dither_plane(material.dither, anchor_x, anchor_y);
    return plane;
}

} // namespace

void bake_material(const SurfaceMaterial& authored, const PrimitiveTarget& target,
                   const PartRasterView& destination, double outset, PartShapeKind shape) noexcept {
    std::optional<SurfaceMaterial> finish_storage{};
    const SurfaceMaterial& material = baked_material(authored, finish_storage);
    const MaterialLook look = resolve_look(material, target, outset, shape);
    MaterialImages images{};
    prepare_images(material, target, look, destination.extent, images);
    prepare_rim(material, target, look, images.rim);
    const BakeSpans spans = bake_spans(material, target, look, outset, shape, destination.extent);
    const DitherPlane dither = material_dither(material, look);
    const std::uint32_t period = pattern_period(material, dither.side, target.scale.value);
    bake_look(look, images, destination, spans, dither, period);
    apply_part_filters(material, target, destination);
    apply_mask(look, images, destination);
    if (material.reflection.present()) {
        const MaterialReflection& reflection = (*material.reflection.value());
        ReflectionSource source{destination.pixels, destination.row_bytes, 0U};
        const bool from_backplane = reflection.source == MaterialReflectionSource::backplane;
        // A window that lends no backplane image leaves no reflection.
        bool drawn = !from_backplane;
        // The window's image is lent at this destination's place in it: read
        // in place where the destination grown by the margin lies inside it,
        // else through a copy whose pixels past the image are its nearest
        // edge's (backplane_read.hpp).
        std::vector<std::uint8_t> edge_copy{};
        if (from_backplane && backplane_lent(target)) {
            const PartRaster& backplane = *target.backplane;
            const std::size_t grown = static_cast<std::size_t>(target.backplane_margin) * 2U;
            const std::size_t columns = static_cast<std::size_t>(destination.extent.width) + grown;
            const std::size_t rows = static_cast<std::size_t>(destination.extent.height) + grown;
            if (backplane_inside(target, columns, rows)) {
                // Plain for the ReflectionSource, which this pass reads while the backplane is lent.
                const std::span<const std::uint8_t> pixels = unchecked_view(backplane.pixels());
                const std::size_t start = static_cast<std::size_t>(target.backplane_row) * backplane.row_bytes() +
                                          static_cast<std::size_t>(target.backplane_column) * 4U;
                source = ReflectionSource{pixels.subspan(start), backplane.row_bytes(), target.backplane_margin};
                drawn = true;
            } else {
                try {
                    edge_copy.assign(columns * rows * 4U, std::uint8_t{0});
                    copy_backplane_bytes(target, columns, rows, std::span<std::uint8_t>(edge_copy), columns * 4U);
                    source = ReflectionSource{std::span<const std::uint8_t>(edge_copy), columns * 4U,
                                              target.backplane_margin};
                    drawn = true;
                } catch (const std::exception&) {
                    // std::bad_alloc or std::length_error: no reflection.
                    drawn = false;
                }
            }
        }
        if (drawn) {
            apply_reflection(reflection, look.box, target.scale.value, source, destination);
        }
    }
}

void bake_material_region(const SurfaceMaterial& authored, const PrimitiveTarget& target, Point device_origin,
                          const PartRasterView& destination) noexcept {
    std::optional<SurfaceMaterial> finish_storage{};
    const SurfaceMaterial& material = baked_material(authored, finish_storage);
    const MaterialLook look =
        resolve_look_at(material, target, Point{-device_origin.x, -device_origin.y}, PartShapeKind::rounded_rectangle);
    MaterialImages images{};
    prepare_images(material, target, look, destination.extent, images);
    prepare_rim(material, target, look, images.rim);
    // Every pixel baked: the region bake is the whole bake's reference.
    const DitherPlane dither = material_dither(material, look);
    bake_look(look, images, destination, BakeSpans{}, dither, dither.side);
    apply_mask(look, images, destination);
}

} // namespace gui_forms::engine_primitives
