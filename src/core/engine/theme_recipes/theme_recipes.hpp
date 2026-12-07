#pragma once

// Internal: how recipe fields from a theme's compiled rules are laid over
// its recipes, shared by the built-in themes' floor sheets, perceptual
// depth and the style resolver (src/core/resolver), which applies them per
// control.

#include "gui_forms/engine/theme_rules/theme_rules.hpp"
#include "gui_forms/theme/types/theme_types.hpp"

namespace gui_forms {
class Theme;
}

namespace gui_forms::detail {

// The declaration of `field` that `fields` sets, or null where it sets
// none or declares the field `initial` (the floor's value).
[[nodiscard]] const RecipeDeclaration* set_recipe_field(const CompiledThemeRules::RecipeResolution& fields,
                                                        RecipeField field) noexcept;

// The recipe fields `fields` sets, over `recipe` (the floor's copy), in
// place. The outline's style comes first: a ring has no offset, and no
// outline no width.
void apply_recipe_fields(const CompiledThemeRules::RecipeResolution& fields, ControlVisualRecipe& recipe) noexcept;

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
// plain colours and lengths (no currentcolor, inherit or em). The high
// contrast and dark records are left at their defaults, as Theme::create
// fills them.
void fill_family_recipes(const CompiledThemeRules& rules, ControlVisualRole role, const ControlVisualRecipe& base,
                         ControlRoleRecipes& recipes);

// Family `role`'s recipe in `context` as a part of the family sees it
// with no control type, ID, class or part (perceptual depth's checks): the
// theme's built-in recipe with the material and recipe fields of the
// theme's `:family()`, state and `*` rules matching it, the media facts
// those of a window in `context`'s scheme. Assembled for a unit box, as
// fill_family_recipes.
[[nodiscard]] ControlVisualRecipe resolve_family_recipe(const Theme& theme, ControlVisualRole role,
                                                        ControlVisualContext context);

} // namespace gui_forms::detail
