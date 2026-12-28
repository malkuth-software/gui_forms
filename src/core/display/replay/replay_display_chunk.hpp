#pragma once

#include "../chunk/display_chunk.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace gui_forms::detail {

[[nodiscard]] std::uint64_t replay_display_chunk(const DisplayChunk& chunk,
                                                 Painter& painter);
// The one recorded call an item came from (PaintSourceCall), replayed
// through today's painter in the state the recorder followed to it: inside
// a save of its own, translated by `call.offset` when it is not zero, then
// clipped to `call.clip` (in the translated coordinates) when
// `call.clipped`, the command `call.command` replayed as
// replay_display_chunk replays it, and restored. Returns the commands
// replayed (1, or 0 for a command past the chunk's). The call is a drawing
// call: the recorder names no state call as an item's source.
[[nodiscard]] std::uint64_t replay_source_call(const DisplayChunk& chunk, const PaintSourceCall& call,
                                               Painter& painter);

// Replays one command of a control's retained specification (stage B, 2.4)
// as the painter call that recorded it, into the presenting recording:
// horizontal text and box shadows without their caches, so that the
// presenting recording pairs them with the previous chunk's by its own
// ordinals; a material kept as a call (no raster) through
// draw_surface_material; everything else as replay_display_chunk replays it.
void replay_specified_command(const DisplayCommand& command, Painter& painter);

} // namespace gui_forms::detail
