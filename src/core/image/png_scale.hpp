#pragma once

#include <cstddef>
#include <vector>

namespace gui_forms::image {

// The pixel density a PNG declares, so that it opens at its real size
// (owner, 2026-11-29: "all gui.forms should be DPI correct"). A picture
// drawn at `scale` device pixels a logical point is marked 72 x scale
// pixels an inch, the convention macOS reads (a Retina screenshot is
// 144): a 2x capture then shows one image pixel to one device pixel
// instead of at double size. Viewers that ignore the density lose nothing.
inline constexpr double png_points_per_inch = 72.0;

// Inserts a pHYs chunk (pixels a metre, both axes) after `png`'s IHDR.
// False, `png` unchanged, when the scale is not finite and above zero,
// `png` is not a PNG that begins with its IHDR, or it declares a density
// already.
[[nodiscard]] bool mark_png_scale(std::vector<std::byte>& png, double scale);

} // namespace gui_forms::image
