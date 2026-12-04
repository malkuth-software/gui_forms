#pragma once

// The Skia adapter's product maker (drawing plan, sub-plan 11): the keeper's
// generators (detail::PaintProductMaker), run through stx_skia's generators
// (drawing plan sub-plan 6, stx branch claude/stx-draw-kernels at 9498c3c,
// stx_skia/generator_kernels.hpp). Every call to them is in
// paint_product_maker_skia.cpp, so that a difference in their final names
// changes that one file.
//
// Installed by SkiaRaster's constructor (detail::install_paint_product_maker):
// one stateless instance for the process, each keeper holding its own
// scratch (SkiaProductScratch).

#include "../../../core/display/paint_list/paint_keeper.hpp"

namespace gui_forms::render {

// The process's maker.
[[nodiscard]] const detail::PaintProductMaker& skia_paint_product_maker() noexcept;

} // namespace gui_forms::render
