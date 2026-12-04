#pragma once

// Generate's default for one paint item (drawing plan, sub-plan 2):
// Painter::draw_frame's default draws an item that is not legacy through
// the painter's own calls, in the chunk's coordinates (the painter stands
// at the chunk's origin and clip, as for a chunk item). A painter that
// draws kinds itself (the Skia raster's kernels, sub-plan 10) overrides
// draw_frame and leaves only what it does not draw to this.
//
// Coordinates: an item's payload is in its own coordinates, its map takes
// them to the picture's device space, and `picture_scale` (the frame's
// device scale times the item's frame scale) is the device pixels per unit
// of the chunk's coordinates. A map that is a scale of picture_scale and a
// translation draws under one translate; any other map draws inside a
// transform group. A scope (a group, a shaped clip) is opened over its
// bounds mapped to the chunk's coordinates, and closed by its end.

#include "../paint_list/paint_list.hpp"

#include "gui_forms/types/painter/painter.hpp"

namespace gui_forms::detail {

// Draws `item` of `list` (any kind but legacy). False, drawing nothing,
// for a kind the painter has no call for (a coverage mask with no mask, a
// material, backplane or group-result raster with no raster, a live item
// with no surface) or a map it cannot invert: the caller counts it
// dropped. A live item draws its surface's newest frame
// (Painter::draw_live_surface) under its clip and map.
// Any valid map is drawn, turned and skewed ones inside a transform group.
// A prepared text (GlyphsPayload::prepared) whose layout is no longer
// current, or that the painter refuses, draws nothing, returns true and
// sets `stale` (left as it was otherwise): the caller marks its frame
// stale (FrameBatch::stale), as replaying the recorded call does.
[[nodiscard]] bool generate_paint_item(Painter& painter, const PaintList& list, const PaintItem& item,
                                       double picture_scale, bool& stale);
// As above for a caller with no stale report: a stale prepared text
// returns false, so it is counted with what could not be drawn.
[[nodiscard]] bool generate_paint_item(Painter& painter, const PaintList& list, const PaintItem& item,
                                       double picture_scale);

} // namespace gui_forms::detail
