#pragma once

// The recorder's half of the paint list (drawing plan, sub-plan 2): a
// finished recording's commands written as its picture's list. Sub-plan 2
// writes one legacy item per picture, covering every command, with the
// picture's extent and the state at its first command, so that the window's
// plan and the frame's Gather and Generate read a list for every picture
// before any call is mapped onto a kind of its own.
//
// Coordinates: items in the picture's device space, its logical
// coordinates times `device_scale` (the recording's raster scale, 1 when it
// has none); a legacy payload's state in logical coordinates, as replay
// issues it (LegacyPayload).
//
// Called by RecordingPainter::finish, on the root thread, before the chunk
// is shared.

#include "paint_list.hpp"

#include "../command/display_command.hpp"
#include "gui_forms/types/painter/painter.hpp"

#include <optional>

namespace gui_forms::detail {

// Writes `list` (cleared first) for the commands of a finished recording:
// `folded` its form, `extent` its extent in logical coordinates (none: the
// whole plane; empty: nothing drawn), `device_scale` the device pixels per
// logical unit. `measurer` measures text where an item's bounds need it
// (the recorder's own metrics).
void write_recorded_paint_list(const DisplayCommandList& commands, bool folded, PaintPlane plane,
                               std::optional<Rect> extent, double device_scale, Painter& measurer,
                               PaintList& list);

} // namespace gui_forms::detail
