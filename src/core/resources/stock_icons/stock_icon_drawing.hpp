#pragma once
// An stx_svg drawing as stock icon vectors (private to GUI.Forms Core): the
// built-in pack's drawings (stock_icons.cpp) and a theme's recolourable
// stock icon replacements (theme_compiler.cpp, DESIGN_OUTPUT_FIRST.md Q6)
// go through the same conversion.

#include "gui_forms/resources/stock_icons/stock_icon_vectors.hpp"

#include "stx_svg/drawing.hpp"

#include <cstdint>
#include <memory>

namespace gui_forms::detail {

// `drawing` on a `grid`-unit square (its frame placed there): each fill and
// stroke a layer, its path through its map, stroke widths scaled with it;
// paint colours are dropped (the icon takes the caller's). Layers whose
// path does not draw, or whose stroke is wider than the grid, are left
// out; null when none is left.
[[nodiscard]] std::shared_ptr<const StockIconVectors> stock_icon_vectors_from_drawing(const stx_svg::Drawing& drawing,
                                                                                      std::uint32_t grid);

} // namespace gui_forms::detail
