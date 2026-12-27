#pragma once

// The slice assembly of a part raster (PartRaster::create_sliced, E7r):
// the one place a sliced raster's pixels are written from its reference.

#include "gui_forms/types/part_raster/part_raster.hpp"

namespace gui_forms::detail {

// Writes `destination` as `reference` assembled along `slices`: each row is
// the reference row the down axis picks, and across a sliced axis its first
// `start` and last `end` pixels are copied and the run of `period` pixels
// from `start` repeated between them. The slices fit both rasters
// (PartRaster::create_sliced checks them); the rasters do not overlap.
void assemble_part_raster(const PartRaster& reference, const PartRasterSlices& slices,
                          const PartRasterView& destination) noexcept;

} // namespace gui_forms::detail
