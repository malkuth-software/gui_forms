#pragma once

// The raster of GUI.Drawing's fill_triangles command (GraphicsRecorder::
// fill_triangles states the rules): the command's corners through its
// transform and clip, handed to the shaded-triangle raster GUI.Forms keeps in
// one copy (src/core/raster/shaded_triangles/shaded_triangles.hpp), which the
// graphics engine's meshes draw through too. Shaded triangles are drawn
// straight into a BGRA8 premultiplied target, as the executor's text
// composite is, with no Skia, so every host gives the same bytes.

#include "skia_executor.hpp"

#include "../../../core/raster/shaded_triangles/shaded_triangles.hpp"

#include <cstdint>
#include <vector>

namespace gui_drawing::render {

// The farthest a corner may lie from the device origin, in device pixels,
// after the command's transform (the shared raster's bound).
inline constexpr double maximum_shaded_triangle_coordinate = gui_forms::raster::maximum_shaded_triangle_coordinate;

// The pixels a fill_triangles command draws into: `height` rows of `width`
// BGRA8 premultiplied pixels, `row_bytes` apart (a multiple of 4), owned by
// the caller and written in place.
using ShadedTriangleTarget = gui_forms::raster::ShadedTriangleTarget;

// Storage reused by every fill_triangles command of one execution: the
// command's triangles, their order by top edge, and the shared raster's band
// storage. Cleared, never released, between commands.
struct ShadedTriangleScratch final {
    std::vector<gui_forms::raster::ShadedTriangle> triangles;
    std::vector<std::uint32_t> order;
    gui_forms::raster::ShadedBandScratch band;
};

// The error drawing `command` (a fill_triangles command) would end with,
// found without drawing: a malformed command (counts that differ or are
// not whole triangles) is invalid_argument, and a corner that is not
// finite or lies beyond maximum_shaded_triangle_coordinate after the
// transform is dimension_limit_exceeded.
[[nodiscard]] RasterError shaded_triangles_refusal(const DrawingCommand& command) noexcept;

// Draws `command` (a fill_triangles command) into `target` under its
// state's transform, clip, smoothing and compositing. Refuses as
// shaded_triangles_refusal does, and a target wider or taller than
// maximum_shaded_triangle_coordinate is dimension_limit_exceeded; a refusal
// writes no pixel. Fills `scratch`, whose storage grows to the command's
// triangles and to one band of samples across the clipped target; throws
// std::bad_alloc when it cannot, after which the target is unchanged.
[[nodiscard]] RasterError draw_shaded_triangles(const DrawingCommand& command, ShadedTriangleTarget target,
                                                ShadedTriangleScratch& scratch);

} // namespace gui_drawing::render
