#pragma once

// Direct emission (drawing plan, sub-plan 9): an internal emitter that
// already holds a finished product (the theme engine's baked part raster or
// finish tile, the presenter's kept coverage, the window's backplane, veil
// and band) writes it to the picture's list as an item itself, with no
// painter call and no recorded command behind it.
//
// Two ways in:
// - Into the picture a recorder is writing: the recorder hands out its
//   writer and its resolved placement (DirectPaintTarget, from
//   RecordingPainter::direct_target, which first ends the legacy run
//   pending at its current command, so that the item follows in drawing
//   order what was recorded before it). The window gates it
//   (SurfaceRoot::engine_direct_target): never while a specification runs
//   (a specification keeps commands only), never into a backplane-plane
//   picture (the backplane image's replay, SurfaceRoot::
//   replay_backplane_subtree, draws every backplane-plane chunk from its
//   commands, and must keep drawing all of it), and only from the painter
//   being recorded.
// - Into a picture of its own: the window makes its pieces' chunks with no
//   recorder (surface_root_direct_items.cpp), writing their lists through a
//   PaintListWriter and placing them with picture_placement.
//
// solid, replaces and covers come from the facts the emitter has: a part
// raster's recorded opacity (PartRaster::opaque), the opacity it is drawn
// at, a colour's alpha. A glass part's raster has the backplane image baked
// into it (ThemeEngine::borrow_part_backplane), so it is solid only when its
// recorded opacity says so, like any other raster.
//
// The picture's own device space (the convention every emitter and the
// recorder share): logical coordinates of the picture times its recording
// scale, the picture's logical origin at device (0, 0). An item's map is
// then scale_translation(scale, x * scale, y * scale) for the logical
// translation (x, y) in force, and its rectangle clip the logical clip
// mapped likewise. Root thread, while the picture is written.

#include "paint_list_writer.hpp"

#include "gui_forms/engine/part_raster/part_raster.hpp"

#include <memory>
#include <optional>

namespace gui_forms::detail {

// Where a direct item may be written: the writer of the picture being
// written and the placement in force there, or no writer (the emitter then
// draws through its painter, as before).
struct DirectPaintTarget final {
    PaintListWriter* writer{};
    PaintPlacement placement{};

    [[nodiscard]] bool open() const noexcept { return writer != nullptr; }
};

// The placement of an item drawn at logical translation `origin` under the
// logical clip `logical_clip` (when `clipped`), in a picture recorded at
// `recording_scale` (the convention above).
[[nodiscard]] PaintPlacement picture_placement(double recording_scale, Point origin, bool clipped,
                                               Rect logical_clip) noexcept;

// The logical rectangle, in the picture's coordinates, that the list's
// items can touch (their boxes divided by `recording_scale`): the share of
// the picture's extent its direct items add. None for an empty list or a
// scale that is not finite and positive.
[[nodiscard]] std::optional<Rect> paint_list_logical_extent(const PaintList& list, double recording_scale) noexcept;

// The logical size a part raster covers drawn in place: its extent over its
// scale.
[[nodiscard]] Size part_raster_logical_size(const PartRaster& raster) noexcept;

// A painter's group as a group item's payload: its bounds, opacity,
// composite, isolation and effect, with the effect's reach
// (paint_group_effect_reach; 0 for no effect or an invalid one, which a
// painter ignores).
[[nodiscard]] GroupPayload paint_group_payload(const PaintGroup& group);

// Everything a shadow item can touch in its own coordinates: an outer
// shadow's rectangle moved by its offset and grown by its spread and its
// blur's reach (one and a half blur radii: three standard deviations of a
// blur whose radius is two); an inset shadow's rectangle. The recorder and
// the presenter give the writer and the keeper the same bounds for the same
// shadow, so a kept product is found again.
[[nodiscard]] Rect shadow_item_bounds(const ShadowPayload& shadow) noexcept;

// A part raster as a pixels item drawn in place, its top-left at `origin`
// (the item's own coordinates), at `opacity`: solid when its recorded
// opacity says every pixel is opaque. False when the writer dropped it.
bool emit_part_raster(PaintListWriter& writer, const PaintPlacement& placement, PixelSource source,
                      const std::shared_ptr<const PartRaster>& raster, Point origin, double opacity);
// Stretched over `destination` (the item's own coordinates).
bool emit_part_raster_scaled(PaintListWriter& writer, const PaintPlacement& placement, PixelSource source,
                             const std::shared_ptr<const PartRaster>& raster, Rect destination, double opacity);
// A material's baked raster (the window's backplane, a baked material) over
// `bounds` grown by `outset` on every side, the material kept with it.
bool emit_baked_material(PaintListWriter& writer, const PaintPlacement& placement, PixelSource source,
                         const std::shared_ptr<const SurfaceMaterial>& material,
                         const std::shared_ptr<const PartRaster>& raster, Rect bounds, double outset);

} // namespace gui_forms::detail
