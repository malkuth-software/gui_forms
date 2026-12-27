#pragma once
// The clip a text control draws its caret under. The caret is a thin mark
// one logical pixel wide centred on its boundary, so at the first boundary
// of a line (an empty field) half of it lies left of the text's clip. Cut
// there, what is left is half a logical pixel: under one device pixel at a
// fractional scale (0.75 at 1.5), and the per-edge snapping of the fill and
// of the raster's clip (detail::snap_device_edge, halves upward) rounds it
// to nothing for a quarter of the sub-pixel offsets a box can sit at. The
// caret then never shows until a letter moves it off the edge (2026-12-27,
// the preview's contact form at 150 %).
//
// Drawn uncut, the mark spans one logical pixel, which per-edge snapping
// keeps at one device pixel or more at any scale of 1 or above. Its clip is
// the text's widened by one logical pixel on each side: wide enough for
// the whole mark at either edge, and still cutting a caret scrolled out of
// the viewport above or below.

#include "gui_forms/types/geometry/geometry.hpp"

namespace gui_forms::detail {

[[nodiscard]] constexpr Rect caret_clip(const Rect text) noexcept {
    const Rect widened{text.x - 1.0, text.y, text.width + 2.0, text.height};
    return widened;
}

} // namespace gui_forms::detail
