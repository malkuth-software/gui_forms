#pragma once

#include "gui_forms/types/part_raster/part_raster.hpp"
#include "gui_forms/engine/primitive_registry/primitive_registry.hpp"

namespace gui_forms::detail {

// A primitive's slice plan (E7r) as a sliced part raster's slices: an axis
// the plan slices is sliced, any other is kept at the reference's length.
[[nodiscard]] PartRasterSlices part_raster_slices(const PrimitiveSlicePlan& plan) noexcept;

// Assembles `destination` from `reference` along the plan (E7r), as
// PartRaster::create_sliced's rasters are assembled when read. The plan's
// lengths fit both rasters (slice_plan); the two rasters do not overlap.
void assemble_slices(const PartRaster& reference, const PrimitiveSlicePlan& plan,
                     const PartRasterView& destination) noexcept;

} // namespace gui_forms::detail
