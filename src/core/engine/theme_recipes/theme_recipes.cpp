#include "theme_recipes.hpp"

#include "gui_forms/theme/theme/theme.hpp"

#include "../../theme/contrast/theme_contrast.hpp"
#include "../../theme/theme/visual_context_states.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <stxlib/optional.hpp>
#include <utility>

// The recipe fields of a theme's compiled rules laid over its recipes: the
// floor sheet's family records (fill_family_recipes), a family's recipe as
// perceptual depth reads it (resolve_family_recipe), and the field
// application the style resolver shares. Moved out of theme.cpp so the
// theme area reads no compiled rules.

namespace gui_forms {
namespace detail {

// The declaration of `field` that `fields` sets, or null where it sets
// none or declares the field `initial` (the floor's value).
const RecipeDeclaration* set_recipe_field(const CompiledThemeRules::RecipeResolution& fields,
                                          RecipeField field) noexcept {
    const RecipeDeclaration* const declaration = fields.fields[static_cast<std::size_t>(field)];
    if (declaration == nullptr || (*declaration).initial) {
        return nullptr;
    }
    return declaration;
}

} // namespace detail

namespace {

// The part metrics and shape `fields` sets (RecipeField::block_size on),
// over `metrics`, in place.
void apply_part_metrics(const CompiledThemeRules::RecipeResolution& fields, ControlPartMetrics& metrics) noexcept {
    const RecipeDeclaration* const block = detail::set_recipe_field(fields, RecipeField::block_size);
    if (block != nullptr) {
        metrics.block_size.set((*block).number);
    }
    const RecipeDeclaration* const minimum = detail::set_recipe_field(fields, RecipeField::minimum_inline_size);
    if (minimum != nullptr) {
        metrics.minimum_inline_size.set((*minimum).number);
    }
    const RecipeDeclaration* const lowest = detail::set_recipe_field(fields, RecipeField::minimum_block_size);
    if (lowest != nullptr) {
        metrics.minimum_block_size.set((*lowest).number);
    }
    const RecipeDeclaration* const padding = detail::set_recipe_field(fields, RecipeField::padding_inline);
    if (padding != nullptr) {
        metrics.padding_inline.set((*padding).number);
    }
    const RecipeDeclaration* const gap = detail::set_recipe_field(fields, RecipeField::gap);
    if (gap != nullptr) {
        metrics.gap.set((*gap).number);
    }
    const RecipeDeclaration* const start = detail::set_recipe_field(fields, RecipeField::margin_block_start);
    if (start != nullptr) {
        metrics.margin_block_start.set((*start).number);
    }
    const RecipeDeclaration* const end = detail::set_recipe_field(fields, RecipeField::margin_block_end);
    if (end != nullptr) {
        metrics.margin_block_end.set((*end).number);
    }
    const RecipeDeclaration* const taper = detail::set_recipe_field(fields, RecipeField::taper);
    if (taper != nullptr) {
        metrics.taper = (*taper).number;
    }
    const RecipeDeclaration* const taper_colour = detail::set_recipe_field(fields, RecipeField::taper_colour);
    if (taper_colour != nullptr) {
        metrics.taper_colour.set((*taper_colour).colour);
    }
    const RecipeDeclaration* const flare = detail::set_recipe_field(fields, RecipeField::flare);
    if (flare != nullptr) {
        metrics.flare = (*flare).number;
    }
    const RecipeDeclaration* const flare_colour = detail::set_recipe_field(fields, RecipeField::flare_colour);
    if (flare_colour != nullptr) {
        metrics.flare_colour.set((*flare_colour).colour);
    }
    const RecipeDeclaration* const shadow_width = detail::set_recipe_field(fields, RecipeField::edge_shadow_width);
    if (shadow_width != nullptr) {
        metrics.edge_shadow_width = (*shadow_width).number;
    }
    const RecipeDeclaration* const shadow_colour = detail::set_recipe_field(fields, RecipeField::edge_shadow_colour);
    if (shadow_colour != nullptr) {
        metrics.edge_shadow_colour = (*shadow_colour).colour;
    }
    ControlStripePattern& stripes = metrics.stripes;
    const RecipeDeclaration* const pitch = detail::set_recipe_field(fields, RecipeField::stripe_pitch);
    if (pitch != nullptr) {
        stripes.pitch.set((*pitch).number);
    }
    const RecipeDeclaration* const ratio = detail::set_recipe_field(fields, RecipeField::stripe_ratio);
    if (ratio != nullptr) {
        stripes.ratio.set((*ratio).number);
    }
    const RecipeDeclaration* const angle = detail::set_recipe_field(fields, RecipeField::stripe_angle);
    if (angle != nullptr) {
        stripes.angle_degrees.set((*angle).number);
    }
    const RecipeDeclaration* const lean = detail::set_recipe_field(fields, RecipeField::stripe_lean);
    if (lean != nullptr) {
        stripes.lean.set((*lean).stripe_sense);
    }
    const RecipeDeclaration* const direction = detail::set_recipe_field(fields, RecipeField::stripe_direction);
    if (direction != nullptr) {
        stripes.direction.set((*direction).stripe_sense);
    }
    const RecipeDeclaration* const speed = detail::set_recipe_field(fields, RecipeField::stripe_speed);
    if (speed != nullptr) {
        stripes.speed.set((*speed).number);
    }
    const RecipeDeclaration* const stripe_colour = detail::set_recipe_field(fields, RecipeField::stripe_colour);
    if (stripe_colour != nullptr) {
        stripes.colour.set((*stripe_colour).colour);
    }
    const RecipeDeclaration* const ground = detail::set_recipe_field(fields, RecipeField::stripe_ground_colour);
    if (ground != nullptr) {
        stripes.ground.set((*ground).colour);
    }
    const RecipeDeclaration* const gloss = detail::set_recipe_field(fields, RecipeField::stripe_gloss);
    if (gloss != nullptr) {
        stripes.gloss.set((*gloss).stripe_gloss);
    }
    const RecipeDeclaration* const reduced = detail::set_recipe_field(fields, RecipeField::stripe_reduced_motion);
    if (reduced != nullptr) {
        stripes.reduced_motion.set((*reduced).stripe_reduced_motion);
    }
}

// The node canvas fields `fields` sets (RecipeField::fill_colour on; cp31),
// over `canvas`, in place, with the stroke width (which the dial parts also
// read as ControlVisualRecipe::stroke_width), so a canvas part can tell a
// set width from the floor's. Only a rule naming a part sets the canvas's
// width, the last such rule to match (RecipeResolution::named_part_fields):
// a family rule's `stroke-width` is the dial arc's (the floor's
// `:family(progress)` 6 units), which neither a family record nor the
// lamp (a progress part) takes as a canvas width, even where it outranks
// the part's own rule. A texture of no layers is `none`.
void apply_canvas_paint(const CompiledThemeRules::RecipeResolution& fields, ControlCanvasPaint& canvas) noexcept {
    const RecipeDeclaration* const fill = detail::set_recipe_field(fields, RecipeField::fill_colour);
    if (fill != nullptr) {
        canvas.fill.set((*fill).colour);
    }
    const RecipeDeclaration* const stroke = detail::set_recipe_field(fields, RecipeField::stroke_colour);
    if (stroke != nullptr) {
        canvas.stroke.set((*stroke).colour);
    }
    const RecipeDeclaration* const width =
        fields.named_part_fields[static_cast<std::size_t>(RecipeField::stroke_width)];
    if (width != nullptr && !(*width).initial) {
        canvas.stroke_width.set((*width).number);
    }
    const RecipeDeclaration* const dash = detail::set_recipe_field(fields, RecipeField::stroke_dash);
    if (dash != nullptr) {
        canvas.dash.set((*dash).number);
    }
    const RecipeDeclaration* const gap = detail::set_recipe_field(fields, RecipeField::stroke_gap);
    if (gap != nullptr) {
        canvas.gap.set((*gap).number);
    }
    const RecipeDeclaration* const halo_width = detail::set_recipe_field(fields, RecipeField::halo_width);
    if (halo_width != nullptr) {
        canvas.halo_width.set((*halo_width).number);
    }
    const RecipeDeclaration* const halo = detail::set_recipe_field(fields, RecipeField::halo_colour);
    if (halo != nullptr) {
        canvas.halo.set((*halo).colour);
    }
    const RecipeDeclaration* const corner = detail::set_recipe_field(fields, RecipeField::corner_radius);
    if (corner != nullptr) {
        canvas.corner_radius.set((*corner).number);
    }
    const RecipeDeclaration* const spacing = detail::set_recipe_field(fields, RecipeField::grid_spacing);
    if (spacing != nullptr) {
        canvas.grid_spacing.set((*spacing).number);
    }
    const RecipeDeclaration* const band = detail::set_recipe_field(fields, RecipeField::grid_band);
    if (band != nullptr) {
        canvas.grid_band.set((*band).number);
    }
    const RecipeDeclaration* const texture = detail::set_recipe_field(fields, RecipeField::texture_layers);
    if (texture != nullptr) {
        canvas.texture.set((*texture).texture);
    }
    const RecipeDeclaration* const flow = detail::set_recipe_field(fields, RecipeField::flow_style);
    if (flow != nullptr) {
        canvas.flow.set((*flow).flow_style);
    }
    const RecipeDeclaration* const speed = detail::set_recipe_field(fields, RecipeField::flow_speed);
    if (speed != nullptr) {
        canvas.flow_speed.set((*speed).number);
    }
    const RecipeDeclaration* const flow_spacing = detail::set_recipe_field(fields, RecipeField::flow_spacing);
    if (flow_spacing != nullptr) {
        canvas.flow_spacing.set((*flow_spacing).number);
    }
}

} // namespace

namespace detail {

// The recipe fields `fields` sets, over `recipe` (the floor's copy), in
// place. The outline's style comes first: a ring has no offset, and no
// outline no width.
void apply_recipe_fields(const CompiledThemeRules::RecipeResolution& fields, ControlVisualRecipe& recipe) noexcept {
    const RecipeDeclaration* const text = set_recipe_field(fields, RecipeField::text);
    if (text != nullptr) {
        recipe.text = (*text).colour;
    }
    const RecipeDeclaration* const muted = set_recipe_field(fields, RecipeField::muted_text);
    if (muted != nullptr) {
        recipe.muted_text = (*muted).colour;
    }
    const RecipeDeclaration* const glyph = set_recipe_field(fields, RecipeField::glyph);
    if (glyph != nullptr) {
        recipe.glyph = (*glyph).colour;
    }
    const RecipeDeclaration* const fill_text = set_recipe_field(fields, RecipeField::fill_text);
    if (fill_text != nullptr) {
        recipe.fill_text.set((*fill_text).colour);
    }
    const RecipeDeclaration* const default_width = set_recipe_field(fields, RecipeField::default_outline_width);
    if (default_width != nullptr) {
        recipe.default_width = (*default_width).number;
    }
    const RecipeDeclaration* const default_colour = set_recipe_field(fields, RecipeField::default_outline_colour);
    if (default_colour != nullptr) {
        recipe.default_ring = (*default_colour).colour;
    }
    const RecipeDeclaration* const stroke = set_recipe_field(fields, RecipeField::stroke_width);
    if (stroke != nullptr) {
        recipe.stroke_width = (*stroke).number;
    }
    const RecipeDeclaration* const needle = set_recipe_field(fields, RecipeField::needle_shape);
    if (needle != nullptr) {
        recipe.needle_shape = (*needle).needle_shape;
    }
    const RecipeDeclaration* const ring = set_recipe_field(fields, RecipeField::ring_style);
    if (ring != nullptr) {
        recipe.ring_style = (*ring).ring_style;
    }
    const RecipeDeclaration* const mark_width = set_recipe_field(fields, RecipeField::focus_mark_width);
    if (mark_width != nullptr) {
        recipe.focus_mark_width = (*mark_width).number;
    }
    const RecipeDeclaration* const mark_inset = set_recipe_field(fields, RecipeField::focus_mark_inset);
    if (mark_inset != nullptr) {
        recipe.focus_mark_inset = (*mark_inset).number;
    }
    const RecipeDeclaration* const mark_share = set_recipe_field(fields, RecipeField::focus_mark_share);
    if (mark_share != nullptr) {
        recipe.focus_mark_share = (*mark_share).number;
    }
    const RecipeDeclaration* const scrim = set_recipe_field(fields, RecipeField::scrim_colour);
    if (scrim != nullptr) {
        recipe.scrim = (*scrim).colour;
    }
    const RecipeDeclaration* const style = set_recipe_field(fields, RecipeField::outline_style);
    const bool no_outline = style != nullptr && (*style).outline_style == RecipeOutlineStyle::none;
    if (style != nullptr) {
        switch ((*style).outline_style) {
        case RecipeOutlineStyle::ring:
            recipe.authored_focus_outline = false;
            recipe.dotted_focus = false;
            recipe.focus_offset = 0.0;
            break;
        case RecipeOutlineStyle::solid:
            recipe.authored_focus_outline = true;
            recipe.dotted_focus = false;
            break;
        case RecipeOutlineStyle::dotted:
            recipe.authored_focus_outline = true;
            recipe.dotted_focus = true;
            break;
        case RecipeOutlineStyle::none: recipe.focus_width = 0.0; break;
        // A value outside the enumeration, which the rules refuse
        // (recipe_field_invalid), keeps the floor's outline.
        default: break;
        }
    }
    const RecipeDeclaration* const colour = set_recipe_field(fields, RecipeField::outline_colour);
    if (colour != nullptr) {
        recipe.focus_ring = (*colour).colour;
    }
    const RecipeDeclaration* const width = set_recipe_field(fields, RecipeField::outline_width);
    if (width != nullptr && !no_outline) {
        recipe.focus_width = (*width).number;
    }
    const RecipeDeclaration* const offset = set_recipe_field(fields, RecipeField::outline_offset);
    if (offset != nullptr && recipe.authored_focus_outline) {
        recipe.focus_offset = (*offset).number;
    }
    apply_part_metrics(fields, recipe.part_metrics);
    apply_canvas_paint(fields, recipe.canvas);
    const RecipeDeclaration* const shadow = set_recipe_field(fields, RecipeField::text_shadow);
    if (shadow == nullptr) {
        return;
    }
    if (!(*shadow).shadowed) {
        recipe.text_shadow.reset();
        return;
    }
    ControlTextShadow written{};
    written.offset = (*shadow).shadow_offset;
    written.blur_radius = (*shadow).shadow_blur;
    written.color = (*shadow).colour;
    written.spread = (*shadow).shadow_spread.value_or(0.0);
    recipe.text_shadow.set(written);
}


namespace {

// A declaration set for the slot and not by a state-naming rule: the state
// rule derives the slot from it.
bool derives(const CompiledThemeRules::Resolution& resolution, MaterialField field) noexcept {
    const std::size_t position = static_cast<std::size_t>(field);
    const MaterialDeclaration* const declaration = resolution.materials[position];
    const bool derived =
        declaration != nullptr && !(*declaration).initial && !resolution.materials_state_named[position];
    return derived;
}

// One fill layer through the rule: its colour, or each stop's, layered and
// lowered; an image, procedural or finish layer keeps its pixels and takes
// the lowering as opacity.
void derive_fill_layer(const StateLayerTable& table, double strength, bool disabled, Color content,
                       MaterialFillLayer& layer) noexcept {
    if (layer.kind == MaterialFillKind::solid) {
        Color colour = layered_colour(layer.color, content, strength);
        if (disabled) {
            colour = lowered_colour(colour, table.disabled_ground);
        }
        layer.color = colour;
        return;
    }
    const bool gradient = layer.kind == MaterialFillKind::linear_gradient ||
                          layer.kind == MaterialFillKind::radial_gradient ||
                          layer.kind == MaterialFillKind::conic_gradient;
    if (gradient) {
        for (GradientStop& stop : layer.stops) {
            Color colour = layered_colour(stop.color, content, strength);
            if (disabled) {
                colour = lowered_colour(colour, table.disabled_ground);
            }
            stop.color = colour;
        }
        return;
    }
    if (disabled) {
        layer.opacity = layer.opacity * table.disabled_ground;
    }
}

// The fill layers the rule derives (apply_state_layers): the colour layer
// compose_fills made first, where it shows, and the declared image layers
// it made last, each through derive_fill_layer.
void derive_fills(const StateLayerTable& table, const CompiledThemeRules::Resolution& resolution, double strength,
                  bool disabled, Color content, SurfaceMaterial& material) noexcept {
    const MaterialDeclaration* const colour =
        resolution.materials[static_cast<std::size_t>(MaterialField::background_colour)];
    const MaterialDeclaration* const images = resolution.materials[static_cast<std::size_t>(MaterialField::fills)];
    if (derives(resolution, MaterialField::background_colour) && (*colour).colour.alpha != 0U &&
        !material.fills.empty() && material.fills.front().kind == MaterialFillKind::solid) {
        derive_fill_layer(table, strength, disabled, content, material.fills.front());
    }
    if (derives(resolution, MaterialField::fills)) {
        const std::size_t declared = std::min((*images).fills.size(), material.fills.size());
        for (std::size_t at = material.fills.size() - declared; at < material.fills.size(); ++at) {
            derive_fill_layer(table, strength, disabled, content, material.fills[at]);
        }
    }
}

// The surround a layered face is measured over: white paper, where the
// contrast report's surround begins. The layer keeps each fill's alpha, so
// an opaque face (every stock layered face is one) reads the same over any
// surround; a translucent one is measured as if over paper.
constexpr Color measured_paper = Color::rgba(255, 255, 255);

// Halvings of the search for the capped strength: 2^-12 of the table's
// strength is finer than one step of an 8-bit channel (1/255), so a finer
// strength would not change the layered colour.
constexpr std::size_t cap_halvings = 12U;

// The text a layer keeps readable (StateLayerText) as the contrast report
// measures it: the text, then the muted text.
constexpr std::size_t measured_ink_count = 2U;
using MeasuredInks = std::array<Color, measured_ink_count>;
using InkRatios = std::array<double, measured_ink_count>;

// Whether every ink in `material` derived at `strength` reaches its
// target, the derivation made in `trial` (a copy kept for the search, its
// fills assigned again from `material` each time, so it reuses their
// storage). A face that cannot be sampled reaches none.
bool layer_holds(const StateLayerTable& table, const CompiledThemeRules::Resolution& resolution, double strength,
                 const MeasuredInks& inks, const InkRatios& targets, const SurfaceMaterial& material,
                 SurfaceMaterial& trial) {
    trial.fills = material.fills;
    derive_fills(table, resolution, strength, false, inks[0], trial);
    InkRatios ratios{};
    const std::span<const Color> measured(inks.data(), inks.size());
    if (!worst_text_contrast(trial, measured_paper, measured, std::span<double>(ratios.data(), ratios.size()))) {
        return false;
    }
    bool holds = true;
    for (std::size_t index = 0U; index < measured_ink_count; ++index) {
        holds = holds && ratios[index] >= targets[index];
    }
    return holds;
}

// The strength an enabled part's layer takes (apply_state_layers): the
// table's `strength` where the text keeps its floor over the layered face,
// else the highest strength below it at which it does. Each ink's target
// is the floor, or its own ratio at rest where that is lower already: a
// face below its floor at rest is the theme's, and the layer only never
// lowers it further (each ink apart, since a layer toward the text colour
// can lift a dark muted text while it sinks the text). The search keeps a
// strength measured holding (0 holds by construction), so its answer
// holds even where a ratio does not fall steadily with the strength. A
// face that cannot be sampled is not measured by the report either and
// keeps the table's strength.
double capped_strength(const StateLayerTable& table, const CompiledThemeRules::Resolution& resolution,
                       double strength, const StateLayerText& text, const SurfaceMaterial& material) {
    const MeasuredInks inks{text.text, text.muted_text};
    InkRatios rest{};
    const std::span<const Color> measured(inks.data(), inks.size());
    if (!worst_text_contrast(material, measured_paper, measured, std::span<double>(rest.data(), rest.size()))) {
        return strength;
    }
    InkRatios targets{};
    for (std::size_t index = 0U; index < measured_ink_count; ++index) {
        targets[index] = std::min(text.floor, rest[index]);
    }
    SurfaceMaterial trial = material;
    if (layer_holds(table, resolution, strength, inks, targets, material, trial)) {
        return strength;
    }
    double held = 0.0;
    double over = strength;
    for (std::size_t halving = 0U; halving < cap_halvings; ++halving) {
        const double middle = 0.5 * (held + over);
        const bool holds = layer_holds(table, resolution, middle, inks, targets, material, trial);
        held = holds ? middle : held;
        over = holds ? over : middle;
    }
    return held;
}

void lower_border(const StateLayerTable& table, const CompiledThemeRules::Resolution& resolution,
                  MaterialField colour_field, stxlib::Optional<MaterialBorder>& edge) noexcept {
    MaterialBorder* const border = edge.value();
    if (border == nullptr || !derives(resolution, colour_field)) {
        return;
    }
    (*border).color = lowered_colour((*border).color, table.disabled_content);
}

void lower_text(const StateLayerTable& table, const CompiledThemeRules::RecipeResolution& fields, RecipeField field,
                Color& colour) noexcept {
    const std::size_t position = static_cast<std::size_t>(field);
    if (set_recipe_field(fields, field) == nullptr || fields.fields_state_named[position]) {
        return;
    }
    colour = lowered_colour(colour, table.disabled_content);
}

} // namespace

StateLayerText state_layer_text(const ControlVisualRecipe& recipe, bool high_contrast) noexcept {
    const StateLayerText text{recipe.text, recipe.muted_text, text_contrast_minimum(high_contrast)};
    return text;
}

void apply_state_layers(const StateLayerTable& table, const CompiledThemeRules::Resolution& resolution,
                        const StateLayerText& text, SurfaceMaterial& material) {
    const double table_strength = state_layer_strength(table, resolution.state_layer);
    const bool disabled = resolution.state_disabled;
    if (table_strength <= 0.0 && !disabled) {
        return;
    }
    // The cap holds enabled text to its floor; a disabled part's text is
    // exempt (WCAG 2's inactive components), so its layer is the table's.
    const bool capped = table_strength > 0.0 && !disabled;
    const double strength =
        capped ? capped_strength(table, resolution, table_strength, text, material) : table_strength;
    derive_fills(table, resolution, strength, disabled, text.text, material);
    if (!disabled) {
        return;
    }
    lower_border(table, resolution, MaterialField::border_top_colour, material.border);
    lower_border(table, resolution, MaterialField::border_top_colour, material.border_edges.top);
    lower_border(table, resolution, MaterialField::border_right_colour, material.border_edges.right);
    lower_border(table, resolution, MaterialField::border_bottom_colour, material.border_edges.bottom);
    lower_border(table, resolution, MaterialField::border_left_colour, material.border_edges.left);
}

void apply_disabled_text(const StateLayerTable& table, const CompiledThemeRules::RecipeResolution& fields,
                         ControlVisualRecipe& recipe) noexcept {
    if (!fields.state_disabled) {
        return;
    }
    lower_text(table, fields, RecipeField::text, recipe.text);
    lower_text(table, fields, RecipeField::muted_text, recipe.muted_text);
    lower_text(table, fields, RecipeField::glyph, recipe.glyph);
}

void fill_family_recipes(const CompiledThemeRules& rules, ControlVisualRole role, const ControlVisualRecipe& base,
                         const StateLayerTable& table, ControlRoleRecipes& recipes) {
    recipes = ControlRoleRecipes{};
    // A unit box: the sheet's geometry does not depend on it (header).
    const Size unit_box{1.0, 1.0};
    for (std::size_t index = 0U; index < control_surface_state_count; ++index) {
        for (std::size_t chosen = 0U; chosen < 2U; ++chosen) {
            ControlVisualContext context{};
            context.surface = static_cast<ControlSurfaceState>(index);
            context.selected = chosen == 1U;
            CompiledThemeRules::PartFacts facts{};
            facts.family = control_visual_role_name(role);
            facts.states = visual_context_states(context);
            const CompiledThemeRules::Resolution resolution = rules.resolve(facts);
            const CompiledThemeRules::RecipeResolution fields = rules.resolve_recipe_fields(facts);
            ControlVisualRecipe value = base;
            assemble_material(base.material, resolution.materials, unit_box, value.material);
            apply_recipe_fields(fields, value);
            apply_state_layers(table, resolution, state_layer_text(value, false), value.material);
            apply_disabled_text(table, fields, value);
            ControlVisualRecipe& target = context.selected ? recipes.selected[index] : recipes.ordinary[index];
            target = std::move(value);
        }
    }
}

ControlVisualRecipe resolve_family_recipe(const Theme& theme, ControlVisualRole role, ControlVisualContext context) {
    const ControlVisualRecipe& floor = theme.resolve(role, context);
    if (context.high_contrast) {
        return floor;
    }
    CompiledThemeRules::PartFacts facts{};
    facts.family = control_visual_role_name(role);
    facts.states = visual_context_states(context);
    facts.media.dark_scheme = context.dark;
    const CompiledThemeRules& rules = theme.engine().rules();
    const CompiledThemeRules::Resolution resolution = rules.resolve(facts);
    const CompiledThemeRules::RecipeResolution fields = rules.resolve_recipe_fields(facts);
    ControlVisualRecipe value = floor;
    const Size unit_box{1.0, 1.0};
    assemble_material(floor.material, resolution.materials, unit_box, value.material);
    apply_recipe_fields(fields, value);
    const StateLayerTable& table = theme.structure().state_layers;
    apply_state_layers(table, resolution, state_layer_text(value, context.high_contrast), value.material);
    apply_disabled_text(table, fields, value);
    return value;
}

} // namespace detail
} // namespace gui_forms
