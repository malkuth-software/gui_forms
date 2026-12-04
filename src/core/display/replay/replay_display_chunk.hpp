#pragma once

#include "../chunk/display_chunk.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace gui_forms::detail {

[[nodiscard]] std::uint64_t replay_display_chunk(const DisplayChunk& chunk,
                                                 Painter& painter);
// As replay_display_chunk, for the draw walk (D-1): a prepared text whose
// authority is stale, or that the painter refuses, draws nothing and sets
// `stale` instead of throwing, so that a frame drawn straight into the host
// painter is never left half drawn; the walk then owes the control its
// description. A chunk with no prepared text replays as
// replay_display_chunk does (the choice is made once per chunk).
[[nodiscard]] std::uint64_t replay_display_chunk_drawn(const DisplayChunk& chunk, Painter& painter, bool& stale);
// A `legacy` item (drawing plan, sub-plan 2): the chunk's commands
// [legacy.first, legacy.end) replayed through today's painter as
// replay_display_chunk_drawn replays them, after the item's resolved state
// is set inside a save of its own: translate by `legacy.state_offset` when
// it is not zero, then clip_rect to `legacy.state_clip` when
// `legacy.state_clipped`. The range's own saves are balanced at its end: a
// save still open is restored, and a restore with no save of the range's
// own is dropped (the state before `first` is the payload's to carry). A
// range past the chunk's commands is cut to them. Returns the commands
// replayed; `stale` as replay_display_chunk_drawn.
[[nodiscard]] std::uint64_t replay_legacy_commands(const DisplayChunk& chunk, const LegacyPayload& legacy,
                                                   Painter& painter, bool& stale);
// Whether a prepared text `chunk` draws is stale now (its authority no
// longer current), checked when the chunk is made by a description; false
// at once for a chunk that draws none.
[[nodiscard]] bool display_chunk_prepared_text_stale(const DisplayChunk& chunk);
// As replay_display_chunk, for a chunk replayed under `clip` (its own
// coordinates, within the painter's current clip). When the chunk's
// occluder (DisplayChunk::occluder) is a live surface the painter promises
// to cover opaquely, everything before it is replayed only into the parts
// of `clip` it leaves showing, at most four bands, and not at all when it
// covers the clip; then the state open at the surface is restored without
// drawing, and the surface and the rest are replayed. The pixels are those
// of replay_display_chunk. Returns the commands replayed.
[[nodiscard]] std::uint64_t replay_display_chunk_occluded(const DisplayChunk& chunk,
                                                          Painter& painter, Rect clip);

// The occlusion split replay_display_chunk_occluded makes, shared with the
// blend study's walk of the same commands (count_display_blend), so the
// two agree on what was drawn. The rectangle of `clip` the chunk's occluder
// hides, asked of `painter` in its current state, or empty when the chunk
// has no occluder past its first command, the clip is empty or the painter
// promises no cover. Reads only.
[[nodiscard]] Rect display_chunk_hidden_rect(const DisplayChunk& chunk, Painter& painter, Rect clip);
// `clip` less `hidden`: full-width bands above and below it, then the parts
// beside it between them; any may be empty.
[[nodiscard]] std::array<Rect, 4> display_occlusion_bands(Rect clip, Rect hidden) noexcept;
// Whether a command changes only the painter's state (what a replay of the
// saves open at an occluder must reproduce without drawing). Paint groups
// are excluded: none is open at an occluder, and a closed one leaves no
// state behind.
[[nodiscard]] bool display_state_only(DisplayOperation operation) noexcept;

// Replays one command of a control's retained specification (stage B, 2.4)
// as the painter call that recorded it, into the presenting recording:
// horizontal text and box shadows without their caches, so that the
// presenting recording pairs them with the previous chunk's by its own
// ordinals; a material kept as a call (no raster) through
// draw_surface_material; everything else as replay_display_chunk replays it.
void replay_specified_command(const DisplayCommand& command, Painter& painter);

} // namespace gui_forms::detail
