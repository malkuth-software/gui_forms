#pragma once

// The largest screen the process has seen, in logical pixels: what a
// window's raster reserves for (owner, 2026-12-29: rasters reserve for the
// largest screen at scale 2; src/render/skia/raster/skia_raster.cpp), and
// on the web, where a window sits in a page element, the window's own size
// instead (owner, 2026-12-30).
// HostWindowing::query_monitors notes every monitor it reports, on every
// host; until one is reported the extent is a full-HD screen. A window
// larger than the reservation still draws: its raster's block moves once
// to a larger reservation (stxlib/growable_block.hpp, Moves::when_full).

#include "gui_forms/types/geometry/geometry.hpp"

namespace gui_forms::detail {

// The device scale a raster's reservation is made at.
inline constexpr double raster_reservation_scale = 2.0;

// Raises the largest screen to cover `logical` (width and height each); a
// size that is not positive changes nothing.
void note_screen_size(Size logical) noexcept;

// The largest screen noted, or 1920 x 1080 before any.
[[nodiscard]] Size largest_screen_size() noexcept;

// Notes that the host's windows sit in page elements (the web hosts, at
// their start): a window there is as large as its element at the page's
// scale, never the screen, so its raster reserves for the window itself
// and moves once to a larger reservation when its element outgrows it.
// Never undone.
void note_windows_in_page_elements() noexcept;

// Whether a host noted that its windows sit in page elements.
[[nodiscard]] bool windows_in_page_elements() noexcept;

} // namespace gui_forms::detail
