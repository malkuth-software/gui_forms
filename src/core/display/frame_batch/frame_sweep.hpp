#pragma once

// What is hidden is not drawn (the drawing redesign, K-4): a sweep over a
// whole frame batch, last item first, that finds the commands a later
// opaque rectangle hides whole. The frame executor (K-3) calls it before it
// draws and skips what it marks; until the executor exists it is a plain
// function with its tests.
//
// The rules (SKIA_DESIGN.md, K-4):
// - Skip whole, never trim: a command is skipped only when its reach
//   (display_command_reach), placed by its folded state and frame and cut by
//   its clips, lies wholly inside one opaque rectangle found after it, in
//   device pixels outward. Every pixel it would write is then overwritten
//   by an exact copy, so the bytes do not change.
// - An opaque rectangle comes only from: a fill_rect of an opaque colour;
//   a part raster drawn at opacity 1, at the batch's scale, on a whole
//   device pixel, whose recorded opaque interior (or whole raster) it
//   covers; a chunk's opaque cover (DisplayChunk::opaque_cover, whole device
//   pixels for a seamed one); an image the painter draws opaque at opacity
//   1. Each counts in device pixels inward (only pixels it covers whole),
//   cut by the clips in force, and only at frame scale 1, outside every
//   shaped clip and transform.
// - Never across a group scope: a group's own commands are hidden only by
//   what lies inside the same group, and what lies inside a group hides
//   nothing outside it (a group may composite, blend or blur).
// - Scopes' begins and ends, live surfaces and commands of unknown reach are
//   never skipped; nothing inside a transform scope is skipped or counted.
//
// Owner of the storage: the caller (the executor), reused frame to frame.

#include "gui_forms/types/painter/painter.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace gui_forms::detail {

// A device pixel rectangle, [left, right) by [top, bottom).
struct SweepBox final {
    std::int64_t left{};
    std::int64_t top{};
    std::int64_t right{};
    std::int64_t bottom{};
};

// What the sweep skipped: the commands, and their reaches' area in device
// pixels.
struct FrameSweepCounts final {
    std::uint64_t commands_skipped{};
    std::uint64_t pixels_skipped{};
};

// The sweep's storage and answer, owned by the window and reused frame to
// frame (FrameBatch::sweep borrows it for a call): per item, the index in
// `skipped` of its chunk's first command (a group's item has none); one
// byte per command of each chunk item, in order, 1 where the command is
// hidden whole; the opaque rectangles of the scopes open (each scope's
// first at its index in `scope_starts`, at most maximum_sweep_opaque each);
// and the counts of the last sweep.
struct FrameSweepScratch final {
    std::vector<std::size_t> first;
    std::vector<std::uint8_t> skipped;
    std::vector<SweepBox> opaque;
    std::vector<std::size_t> scope_starts;
    FrameSweepCounts counts{};
};

// The most opaque rectangles one scope keeps; past it a new one replaces the
// smallest when it is larger.
inline constexpr std::size_t maximum_sweep_opaque = 16U;

// Sweeps `batch` (FrameBatch::scale its device scale) into `scratch`.
// `measurer` measures text reaches and answers image_draw_opacity. A batch
// holding a chunk in the unfolded form (a root with a live surface, K-1b)
// is not swept: nothing is skipped.
FrameSweepCounts sweep_hidden_commands(const FrameBatch& batch, Painter& measurer, FrameSweepScratch& scratch);

// Releases scratch the window made (SurfaceRoot::frame_sweep_).
GUI_FORMS_API void destroy_frame_sweep(FrameSweepScratch* scratch) noexcept;

} // namespace gui_forms::detail
