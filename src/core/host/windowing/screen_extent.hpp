#pragma once

// The largest screen the process has seen, in logical pixels: what a
// window's raster reserves for (owner, 2026-12-29: rasters reserve for the
// largest screen at scale 2; src/render/skia/raster/skia_raster.cpp).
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

} // namespace gui_forms::detail
