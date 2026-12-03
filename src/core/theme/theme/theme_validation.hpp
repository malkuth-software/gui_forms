#pragma once

// Internal: the theme's recipe check, shared with the style resolver
// (src/core/resolver), which checks an authored recipe before it stands
// over the floor's.

#include "gui_forms/theme/types/theme_types.hpp"

namespace gui_forms::detail {

// Whether `value` is a recipe the theme draws: its material and text
// shadow valid, its outline, offsets and stroke finite and within their
// bounds, its needle and ring styles known (valid_control_visual_recipe).
[[nodiscard]] bool valid_recipe(const ControlVisualRecipe& value) noexcept;

} // namespace gui_forms::detail
