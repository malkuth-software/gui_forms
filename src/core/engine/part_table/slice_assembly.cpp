#include "slice_assembly.hpp"

#include "../../types/part_raster/part_raster_assembly.hpp"

namespace gui_forms::detail {
namespace {

PartRasterSliceAxis slice_axis(const SliceAxis& axis) noexcept {
    PartRasterSliceAxis converted{};
    converted.sliced = axis.outcome == SliceAxisOutcome::sliced;
    converted.start = axis.start;
    converted.end = axis.end;
    converted.period = axis.period;
    return converted;
}

} // namespace

PartRasterSlices part_raster_slices(const PrimitiveSlicePlan& plan) noexcept {
    PartRasterSlices slices{};
    slices.across = slice_axis(plan.across);
    slices.down = slice_axis(plan.down);
    return slices;
}

void assemble_slices(const PartRaster& reference, const PrimitiveSlicePlan& plan,
                     const PartRasterView& destination) noexcept {
    assemble_part_raster(reference, part_raster_slices(plan), destination);
}

} // namespace gui_forms::detail
