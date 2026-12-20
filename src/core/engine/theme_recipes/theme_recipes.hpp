#pragma once

// Internal: how recipe fields from a theme's compiled rules are laid over
// its recipes, shared by the built-in themes' floor sheets, perceptual
// depth and the style resolver (src/core/resolver), which applies them per
// control.

#include "gui_forms/engine/theme_rules/theme_rules.hpp"
#include "gui_forms/theme/types/theme_types.hpp"

namespace gui_forms {
class Theme;
class Control;
}

namespace gui_forms::detail {

// The visible recipe of an actuator. Its measured minimum has no
// paint operation of its own.
[[nodiscard]] ResolvedControlRecipe actuator_ink(const Control& control, ControlVisualRole role,
                                                 ControlVisualContext context, AnatomyStateSet states,
                                                 std::string_view part, std::string_view control_type);

// The size floor of a named part in the control's current cascade.
[[nodiscard]] Size minimum_part_size(const Control& control, ControlVisualRole role,
                                     std::string_view part, ControlVisualContext context);

// The declaration of `field` that `fields` sets, or null where it sets
// none or declares the field `initial` (the floor's value).
[[nodiscard]] const RecipeDeclaration* set_recipe_field(const CompiledThemeRules::RecipeResolution& fields,
                                                        RecipeField field) noexcept;

// The recipe fields `fields` sets, over `recipe` (the floor's copy), in
// place. The outline's style comes first: a ring has no offset, and no
// outline no width.
void apply_recipe_fields(const CompiledThemeRules::RecipeResolution& fields, ControlVisualRecipe& recipe) noexcept;

// The text a state layer keeps readable (gui-study item 27): the part's
// text, which is also the colour the layer lays, its muted text, and the
// floor both hold over the layered ground (text_contrast_minimum).
struct StateLayerText final {
    Color text{};
    Color muted_text{};
    double floor{};
};

// `recipe`'s text and muted text, with the floor of the presentation
// (`high_contrast`, GUI.Forms' own high contrast).
[[nodiscard]] StateLayerText state_layer_text(const ControlVisualRecipe& recipe, bool high_contrast) noexcept;

// The state derivation (gui-study item 27; gui_forms/theme/state_layers)
// over a material assembled from `resolution`'s fields, in place: each fill
// layer a declaration set whose rule names no derived state (the colour
// layer, from `background-color`; the image layers, from the `background`
// layers) takes `text.text` laid over it at the layer's strength, then,
// disabled, keeps `table.disabled_ground` of its alpha; a disabled part's
// border colours so set keep `table.disabled_content` of theirs. Layers the
// floor gave are left alone: the floor's record for the state is derived
// already. Nothing for a part with no layer and no disabled state.
//
// The strength is capped at the floor: an enabled part's layer is the
// table's strength where `text.text` and `text.muted_text` still reach
// `text.floor` over the layered face, else the highest strength below it at
// which both do (measured as the contrast report measures a face). A face
// below the floor at rest keeps its rest ratio: the layer never lowers it.
// The text colours are never changed. A disabled part's text is exempt
// from the floor (WCAG 2 exempts inactive components) and takes the
// table's strength. Copies `material` while it measures, so it allocates.
void apply_state_layers(const StateLayerTable& table, const CompiledThemeRules::Resolution& resolution,
                        const StateLayerText& text, SurfaceMaterial& material);

// As apply_state_layers for the recipe's text colours: a disabled
// control's text, muted text and glyph colours that `fields` set without
// naming a derived state keep `table.disabled_content` of their alpha.
void apply_disabled_text(const StateLayerTable& table, const CompiledThemeRules::RecipeResolution& fields,
                         ControlVisualRecipe& recipe) noexcept;

// Fills `recipes` (reset first; caller storage, a family is some 9 KB)
// with family `role`'s ordinary and selected recipes for every surface
// state, evaluated from a floor sheet's compiled `rules` (T4 floor sheet,
// owner option 1): each recipe is `base` (the structure: its material the
// empty floor the sheet's material fields are assembled onto) with the
// material fields and recipe fields of the rules matching the family in
// that state, as Theme::resolve applies them. The facts name no control
// type, ID, class, part or ancestor, so only rules of `:family()`, state
// and `*` compounds match. Assembled for a unit box: a floor sheet writes
// box-independent geometry (gradients without corners, absolute corners),
// plain colours and lengths (no currentcolor, inherit or em). Every state
// slot no state-naming rule sets follows `table` (apply_state_layers and
// apply_disabled_text, the content colour the record's text, the floor
// the ordinary presentation's). The high contrast and dark records are
// left at their defaults, as Theme::create fills them.
void fill_family_recipes(const CompiledThemeRules& rules, ControlVisualRole role, const ControlVisualRecipe& base,
                         const StateLayerTable& table, ControlRoleRecipes& recipes);

// Family `role`'s recipe in `context` as a part of the family sees it
// with no control type, ID, class or part (perceptual depth's checks): the
// theme's built-in recipe with the material and recipe fields of the
// theme's `:family()`, state and `*` rules matching it, the media facts
// those of a window in `context`'s scheme. Assembled for a unit box, as
// fill_family_recipes.
[[nodiscard]] ControlVisualRecipe resolve_family_recipe(const Theme& theme, ControlVisualRole role,
                                                        ControlVisualContext context);

} // namespace gui_forms::detail
