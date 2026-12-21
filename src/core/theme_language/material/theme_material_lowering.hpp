#pragma once

// The material properties' lowering (stage T3, PLAN.md P6b to P6f): CSS's
// background, border, border-radius, box-shadow, filter and mask-image
// families and the language's glow and surface-finish, read from a
// declaration's value, become the engine's material fields (EC1), and
// CSS's color, outline family and text-shadow the recipe's own fields
// (RecipeField, P6f); each longhand is one field, so that each cascades as
// CSS cascades it. The compiler reads the value and handles the CSS-wide
// keywords; this lowers what is left into a result record and reports
// nothing itself.

#include "../diagnostics/theme_diagnostics.hpp"
#include "../value/theme_value.hpp"

#include "gui_forms/theme/theme_rules/theme_rules.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::theme_language {

// The CSS properties lowered onto material fields, then those lowered onto
// recipe fields (recipe_property): each family's shorthands, then its
// longhands. The edges' and the corners' come in CSS's order (top, right,
// bottom, left; top-left, top-right, bottom-right, bottom-left), each
// edge's in the order of its fields (style, width, colour).
enum class MaterialProperty : std::uint8_t {
    background,
    background_color,
    background_image,
    background_blend_mode,
    background_position,
    background_size,
    background_repeat,
    border,
    border_top,
    border_right,
    border_bottom,
    border_left,
    border_style,
    border_width,
    border_color,
    border_top_style,
    border_top_width,
    border_top_color,
    border_right_style,
    border_right_width,
    border_right_color,
    border_bottom_style,
    border_bottom_width,
    border_bottom_color,
    border_left_style,
    border_left_width,
    border_left_color,
    border_image,
    border_radius,
    border_top_left_radius,
    border_top_right_radius,
    border_bottom_right_radius,
    border_bottom_left_radius,
    box_shadow,
    filter,
    glow,
    glow_placement,
    mask_image,
    // The mask layers' longhands (E9.6, owner 2026-11-16): MaterialField::
    // mask_modes, mask_composites, mask_positions, mask_sizes, mask_repeats.
    mask_mode,
    mask_composite,
    mask_position,
    mask_size,
    mask_repeat,
    reflection,
    surface_finish,
    // The part's seat in its panel: `seat: none | <height> [<colour>]`.
    seat,
    // The final quantization's dither (MaterialDither): `none`, `ordered`
    // or `blue-noise`.
    gradient_dither,
    // A gradient's transitions as a coarse ordered dither: `gradient-stucco:
    // none | <length>` (owner 2026-11-29).
    gradient_stucco,
    // A static rim relief (MaterialRimRelief): `rim-relief: none | <sunk |
    // raised> <length> <strength>`, and its colours, `rim-shade: <colour>`
    // and `rim-light: <colour>` (owner 2026-11-29).
    rim_relief,
    rim_shade,
    rim_light,
    // An image composited over the finished face (MaterialOverlay):
    // `overlay-image: none | url(...) <position> [/ <size>] [<blend-mode>]`
    // (owner 2026-11-29).
    overlay_image,
    // The material's own transform (MaterialTransform): `transform: none |
    // rotate() | scale()`, owner 2026-11-16.
    transform,
    // The material's clip path (MaterialClipPath): `clip-path: none |
    // polygon() | path()`, owner 2026-11-16.
    clip_path,
    // The four inner lines one unit inside the border (T4 floor sheet,
    // owner option 1): `keylines: <top> <right> <bottom> <left>`.
    keylines,
    color,
    outline,
    outline_color,
    outline_offset,
    outline_style,
    outline_width,
    text_shadow,
    // The font longhands (T4 fonts): recipe fields, the control's primary
    // text font.
    font_family,
    font_size,
    font_style,
    font_weight,
    letter_spacing,
    // The recipe's other colours (T4 floor sheet, owner option 1).
    muted_color,
    glyph_color,
    default_outline,
    // The text's colour over a fill (the value bar study, section 3.6).
    fill_text_color,
    // A part's metrics and shape (look integration): recipe fields read by
    // the control that lays the part out (RecipeField::block_size on).
    height,
    min_width,
    min_height,
    padding_inline,
    gap,
    margin_top,
    margin_bottom,
    taper,
    flare,
    edge_shadow,
    // The dial parts' geometry and the scrim (row 2.5; owner option (a)).
    needle_shape,
    scrim_color,
    stroke_width,
    // How ProgressRing draws its ring (`ring-style: dots | arc`), on the
    // control (RecipeField::ring_style).
    ring_style,
    // A progress fill's stripe pattern (the barber pole, owner rulings of
    // 2026-11-11): recipe fields of a named part (RecipeField::stripe_pitch
    // on), read by the stripe effect.
    stripe_angle,
    stripe_color,
    stripe_direction,
    stripe_gloss,
    stripe_ground,
    stripe_lean,
    stripe_pitch,
    stripe_ratio,
    stripe_reduced_motion,
    stripe_speed,
    // The node canvas's part fields (cp31; NODE_GRAPH_SPEC gaps N2, 2 and
    // 3): recipe fields of a named part (RecipeField::fill_colour on), read
    // by resolve_canvas_look.
    background_texture,
    corner_radius,
    fill_color,
    flow,
    flow_spacing,
    flow_speed,
    grid_band,
    grid_spacing,
    halo,
    stroke_color,
    stroke_dash,
    // `focus-mark`: an inner focus cue's keyboard mark
    // (RecipeField::focus_mark_width, focus_mark_inset, focus_mark_share).
    focus_mark,
};

// An image resource the theme's manifest lists, bound to the engine's image
// (T3 P6d): `url("resource:<resource>")` draws `image`, of `pixel_size`
// source pixels, at `pixels_per_logical_pixel` source pixels per logical
// unit as its own size (CSS's natural size; 2 for an image drawn for twice
// the density). The manifest's loader binds each (P10); `resource`
// borrows the binding's storage.
struct ThemeImageResource final {
    std::string_view resource{};
    ImageId image{};
    Size pixel_size{};
    double pixels_per_logical_pixel{1.0};
};

// The property `name` (lower case) names, or none for another property.
[[nodiscard]] std::optional<MaterialProperty> material_property(std::string_view name) noexcept;

// Whether `name`, in any ASCII case, is one of CSS's blend modes the
// engine does not composite (CSS_COVERAGE section 7): an error, not an
// unknown keyword.
[[nodiscard]] bool css_blend_mode_not_admitted(std::string_view name) noexcept;

// The material fields `property` sets, in order, into `fields`, which is
// cleared first: what CSS's `initial` resets. None for a recipe property.
void material_property_fields(MaterialProperty property, std::vector<MaterialField>& fields);

// Whether `property` sets the recipe's own fields (P6f) rather than the
// material's: they are the control's, so a rule naming a part or a role
// cannot declare them.
[[nodiscard]] bool recipe_property(MaterialProperty property) noexcept;

// Whether `property` is one of a progress fill's stripe properties
// (`stripe-pitch` to `stripe-reduced-motion`): part fields, admitted only on
// a named part.
[[nodiscard]] bool stripe_property(MaterialProperty property) noexcept;

// Whether `property` is one of the node canvas's part properties
// (`fill-color` to `flow-spacing`, `background-texture`): part fields,
// admitted only on a named part.
[[nodiscard]] bool canvas_property(MaterialProperty property) noexcept;

// The recipe fields a recipe property sets, in order (`count` of the
// capacity are live): what CSS's `initial` resets. None for a material
// property.
struct RecipePropertyFields final {
    std::array<RecipeField, 3> fields{};
    std::size_t count{};
};
[[nodiscard]] RecipePropertyFields recipe_property_fields(MaterialProperty property) noexcept;

enum class MaterialLoweringOutcome : std::uint8_t {
    // `declarations` hold the fields the value sets.
    lowered,
    // A warning (`problem`): the declaration is dropped, the rule kept.
    dropped,
    // An error (`problem`) refuses the sheet.
    refused,
};

// What one lowering found wrong: the diagnostic the compiler reports, at
// the sheet token `token`.
struct MaterialLoweringProblem final {
    DiagnosticCode code{DiagnosticCode::value_syntax};
    std::uint32_t token{};
    std::string detail{};
};

// A theme-declared filter (`@filter <id> { ... }`; capability review,
// owner 2026-11-16), as `filter: url(#<id>)` composes it: the colour
// matrix its `color-matrix` declarations compose, in order, then the
// table its `component-transfer` declaration makes, if any. `name`
// borrows the sheet's text for the compile.
struct NamedThemeFilter final {
    std::string_view name{};
    MaterialColourStages stages{};
};

// The most `@filter` rules a sheet declares.
inline constexpr std::size_t maximum_theme_filters = 64U;

// Lowers one declaration of an `@filter` block into `filter`:
// - `color-matrix`: 20 numbers (SVG feColorMatrix type="matrix", rows of
//   red, green, blue and alpha, each four factors and an offset on
//   straight colour in [0, 1]), or `saturate(<number>)`,
//   `hue-rotate(<angle>)` or `luminance-to-alpha`; each composes after the
//   matrix so far. After a component-transfer it is refused.
// - `component-transfer`: up to four `<channel> <function>` pairs, the
//   channel `red`, `green`, `blue` or `alpha` (each at most once), the
//   function `identity`, `table(<n>...)`, `discrete(<n>...)` (1 to 32
//   values), `linear(<slope> <intercept>)` or
//   `gamma(<amplitude> <exponent> <offset>)` (feComponentTransfer's
//   feFuncX types); unnamed channels are identity. At most one per block.
// `property` is the declaration's name in lower case; false, filling
// `problem`, for an unknown property or a value out of its form, with
// `filter` then unspecified.
[[nodiscard]] bool lower_theme_filter_declaration(std::string_view property, const ThemeValue& value,
                                                  std::uint32_t start, NamedThemeFilter& filter,
                                                  MaterialLoweringProblem& problem);

// One declaration's lowering, caller-owned and reused: a lowering
// replaces the contents and keeps the capacity.
struct MaterialLowering final {
    // What the lowering reads an em length as, in logical units (P8c): the
    // compiler lowers a value with em lengths at 0 and at 1, and the
    // difference of each length is its em coefficient; with
    // `keep_gradients`, no gradient is resolved at the lowering, so that
    // each keeps its lengths.
    double em{};
    // What the lowering reads a physical length (`dpx`, gui-study item 25)
    // as, per device pixel: lowered at 0 and at 1, the difference of each
    // length is its count of device pixels (MaterialDeclaration::
    // dpx_lengths).
    double device_pixel{};
    bool keep_gradients{};
    // Whether `font-family` resolves live application font families by name
    // after the bundled families (ThemeCompileInput::admit_app_fonts).
    bool admit_app_fonts{};
    // What the lowering reads CSS's currentcolor as (written, or a shadow's
    // or a glow's default): the compiler lowers again at another colour, and
    // the colours that differ are current; `read_current_colour` says the
    // lowering read it.
    Color current_colour{Color::rgba(0, 0, 0, 255)};
    bool read_current_colour{};
    MaterialLoweringOutcome outcome{MaterialLoweringOutcome::refused};
    std::vector<MaterialDeclaration> declarations{};
    // A recipe property's fields.
    std::vector<RecipeDeclaration> recipe_fields{};
    MaterialLoweringProblem problem{};
    // The sheet's `@filter` rules that `filter: url(#<id>)` may name,
    // borrowed from the compiler for the lowering; the last of a name wins.
    std::span<const NamedThemeFilter> filters{};
    // Warnings about a declaration that still applies (outcome `lowered`):
    // the compiler reports each and keeps the declaration, as for a
    // `font-family` entry naming a family that is not bundled (W113).
    std::vector<MaterialLoweringProblem> warnings{};
};

// Lowers `value`, a value of `property` that is not a CSS-wide keyword,
// into `lowering`. `start` is the token the value starts at, where a
// problem with the whole value points; `images` binds the image resources
// a value may name. `value` and `images` are borrowed for the call; the
// declarations own what they hold.
void lower_material_value(MaterialProperty property, const ThemeValue& value, std::uint32_t start,
                          std::span<const ThemeImageResource> images, MaterialLowering& lowering);

} // namespace gui_forms::theme_language
