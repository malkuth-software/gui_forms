#pragma once

// Internal: how recipe fields from the cascade are laid over a recipe,
// shared by the theme's floor sheet (floor_sheet.hpp) and the style
// resolver (src/core/resolver), which applies them per control.

#include "gui_forms/engine/theme_rules/theme_rules.hpp"
#include "gui_forms/theme/types/theme_types.hpp"

namespace gui_forms::detail {

// The anatomy states a visual context shows (Theme::resolve's first form).
[[nodiscard]] AnatomyStateSet visual_context_states(ControlVisualContext context) noexcept;

// The declaration of `field` that `fields` sets, or null where it sets
// none or declares the field `initial` (the floor's value).
[[nodiscard]] const RecipeDeclaration* set_recipe_field(const CompiledThemeRules::RecipeResolution& fields,
                                                        RecipeField field) noexcept;

// The recipe fields `fields` sets, over `recipe` (the floor's copy), in
// place. The outline's style comes first: a ring has no offset, and no
// outline no width.
void apply_recipe_fields(const CompiledThemeRules::RecipeResolution& fields, ControlVisualRecipe& recipe) noexcept;

} // namespace gui_forms::detail
