#pragma once

// Internal: the anatomy states a visual context shows, shared by the theme,
// the recipe evaluation (src/core/engine/theme_recipes) and the style
// resolver (src/core/resolver).

#include "gui_forms/theme/types/theme_types.hpp"

namespace gui_forms::detail {

// The anatomy states a visual context shows (Theme::resolve's first form).
[[nodiscard]] AnatomyStateSet visual_context_states(ControlVisualContext context) noexcept;

} // namespace gui_forms::detail
