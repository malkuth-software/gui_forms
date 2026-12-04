#pragma once

// The recorder's half of the paint list (drawing plan, sub-plans 2, 4 and
// 7): a finished recording's commands written as its picture's list, in
// drawing order.
// - Every call with a kind becomes items of its own: aligned fills, part
//   rasters, baked materials, images, image patterns and hatches (tiled
//   pixels) (sub-plan 4: fill and pixels); shapes (marks, bands, segments,
//   markers, checkers and grids as the painter draws them), gradients
//   (radial and focal with their ellipse's radii), shadows, glyphs (kept
//   text with its renderer cache, sub-plan 4) and prepared text (sub-plan
//   7); a
//   live surface its live item. A shaped clip becomes a begin_clip_shape
//   and an end_clip_shape item, its coverage built here and multiplied by
//   the clips around it. A paint group becomes a begin_group and an
//   end_group item around its content, which is clipped to the group's
//   bounds. A transform group with a valid map is written as its content,
//   each item carrying the group's map (which may turn or skew), its
//   bounds a rectangle clip (a clip shape under a map that turns or
//   skews).
// - A call the painter draws nothing for (refused input), a transform
//   group whose map is not valid (and everything in it), and a call with
//   no kind write nothing and are counted (RecordedListCounts); an item
//   the writer refuses for bad geometry is left out, counted by the
//   writer. The one call with no kind, a material kept as a call (a part
//   raster with a material and no raster), comes only from a deferring
//   recorder, and none is finished into a list: meeting one fails fast
//   under published checking.
// Every drawn call is an item: nothing of a list is drawn by replaying a
// range of commands.
//
// Coordinates: items in the picture's device space, its logical
// coordinates times `device_scale` (the recording's raster scale, 1 when it
// has none).
//
// Called by RecordingPainter::finish, on the root thread, before the chunk
// is shared.

#include "paint_list.hpp"

#include "../command/display_command.hpp"
#include "gui_forms/types/painter/painter.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace gui_forms::detail {

// Writes `list` (cleared first) for the commands of a finished recording:
// `extent` its extent in logical coordinates (none: the
// whole plane; empty: nothing drawn), `device_scale` the device pixels per
// logical unit. `measurer` measures text where an item's bounds need it
// (the recorder's own metrics).
class PaintKeeper;

// Items an emitter wrote straight to a recorder's side list
// (RecordingPainter::direct_target): side items [first, end), placed before
// command `command` (after the last when it is the list's size).
struct RecordedSplice final {
    std::size_t command{};
    std::uint32_t first{};
    std::uint32_t end{};
};

// What one write counted beside the writer's own counts (PaintList::
// dropped counts items it refused for bad geometry).
struct RecordedListCounts final {
    // Calls the painter draws nothing for (refused input: an invalid path,
    // too few points, an empty batch, an invalid pattern or style, a part
    // raster with neither raster nor material), transform groups whose map
    // is not valid, and calls with no kind, left out with no item.
    std::size_t dropped_calls{};
};

// `keeper` (may be null) is set on the writer; `side` (may be null when
// `splices` is empty) holds the spliced items, copied in with
// PaintListWriter::append_copy before the items of its command. Answers
// what the walk counted.
RecordedListCounts write_recorded_paint_list(const DisplayCommandList& commands, PaintPlane plane,
                                             std::optional<Rect> extent, double device_scale, Painter& measurer,
                                             PaintList& list, PaintKeeper* keeper = nullptr,
                                             const PaintList* side = nullptr,
                                             std::span<const RecordedSplice> splices = {});

} // namespace gui_forms::detail
