#pragma once

#include "gui_forms/theme/perception/perception.hpp"

#include <string>

namespace gui_forms::detail {

// The sheets a seeded theme (build_perceptual_theme, `lodestone`) is built
// from, written from its derived palettes: a floor sheet of `:family()`
// blocks for one scheme (the light one, or the dark one evaluated as the
// authored dark variant), and a parts sheet covering both schemes (its dark
// rules under `@media (prefers-color-scheme: dark)`). Each family takes its
// layer's plates: window the back layer; panel, strips and tabs the
// surface; cards, fields, choices and push buttons the raised layer;
// tooltips the overlay; rows and menu items the selected plate; filled
// controls the accent; the active tool the reserved gold.
[[nodiscard]] std::string perceptual_floor_sheet(const PerceptualPalette& palette);
[[nodiscard]] std::string perceptual_parts_sheet(const PerceptualPalette& light, const PerceptualPalette& dark);

} // namespace gui_forms::detail
