#pragma once

// The list writer (drawing plan, sub-plan 1): one call per kind, each
// appending one item to a picture's list in drawing order. Every call takes
// plain arguments with the map and the rectangle clip already resolved
// (PaintPlacement); the writer keeps only the scopes open (groups and
// shaped clips), so that each item names the shaped clip it lies under and
// each end its begin.
//
// Validation, once per item: every coordinate finite and within
// maximum_paint_coordinate, every extent within maximum_paint_extent, the
// map finite. An invalid item is dropped and counted (PaintList::dropped);
// the call answers false. A scope end with no begin is dropped likewise.
//
// solid, replaces and covers (paint_item.hpp) are set here from what the
// call is given: a fill's alpha, a raster's recorded opacity (`solid`), an
// opacity, the map, the shaped clip around. Only fill and pixels items
// replace or cover in this sub-plan; the drawing kinds are left to blend.
//
// Producers: the recorder maps painter calls onto it; internal emitters
// (the theme engine, the presenter, the window) call it directly where they
// hold a finished product. Root thread, while the picture is written.

#include "paint_list.hpp"

#include <span>
#include <string_view>

namespace gui_forms::detail {

class PaintKeeper;
struct KeptPaintProduct;

// The largest coordinate and extent an item may have, in its picture's
// device space: beyond them geometry is treated as bad.
inline constexpr double maximum_paint_coordinate = 16777216.0;
inline constexpr double maximum_paint_extent = 16777216.0;

// The whole plane an item may lie in: the clip of an item drawn under no
// clip, and the box of a drawing whose reach is not known. Within the
// coordinate and extent limits, so that it passes the writer's checks.
inline constexpr Rect whole_paint_plane{-0.5 * maximum_paint_extent, -0.5 * maximum_paint_extent,
                                        maximum_paint_extent, maximum_paint_extent};

// Where an item is drawn: its map and its rectangle clip, resolved by the
// caller (the clip in the picture's device space, after the map).
struct PaintPlacement final {
    PaintMap map{};
    Rect clip{whole_paint_plane};
};

class PaintListWriter final {
public:
    // Writes into `list`, cleared first, items of `plane`.
    PaintListWriter(PaintList& list, PaintPlane plane);
    PaintListWriter(const PaintListWriter&) = delete;
    PaintListWriter& operator=(const PaintListWriter&) = delete;
    PaintListWriter(PaintListWriter&&) = delete;
    PaintListWriter& operator=(PaintListWriter&&) = delete;
    ~PaintListWriter() = default;

    // Straight through.
    // One colour over `rect` (the item's coordinates). A fill that continues
    // a recent fill of the same colour, map, clip and shaped clip (the same
    // left and right edges with its top on that one's bottom, or the same
    // top and bottom with its left on that one's right) is merged into it
    // as it is written, when every item written since is a fill apart from
    // its pixels: one item for a run of rows or spans (merge_fill), never
    // per event. The pixels are the same: a fill snaps each edge alone, so
    // the shared edge snaps once for both.
    bool emit_fill(const PaintPlacement& placement, Rect rect, Color color);
    // Premultiplied pixels. `solid`: every source pixel has full alpha (a
    // raster's recorded opacity, a producer's promise).
    bool emit_pixels(const PaintPlacement& placement, PixelsPayload pixels, bool solid);
    // Kept coverage in a colour, `bounds` the mask's placed rectangle; a
    // payload with no mask is dropped.
    bool emit_coverage(const PaintPlacement& placement, Rect bounds, CoveragePayload coverage);

    // Drawing. `bounds` is everything the item can touch in its own
    // coordinates (a stroke's half width, a shadow's blur included).
    bool emit_shape(const PaintPlacement& placement, Rect bounds, ShapePayload shape);
    bool emit_gradient(const PaintPlacement& placement, Rect bounds, GradientPayload gradient);
    // A gradient whose ramp its producer prepared (`prepared_owner` and its
    // spans set, Painter::fill_prepared_gradient): no ramp is sampled here,
    // and Generate's gradient kernel reads the prepared one.
    bool emit_prepared_gradient(const PaintPlacement& placement, Rect bounds, GradientPayload gradient);
    bool emit_shadow(const PaintPlacement& placement, Rect bounds, ShadowPayload shadow);
    bool emit_glyphs(const PaintPlacement& placement, Rect bounds, GlyphsPayload glyphs);
    // A part raster already multiplied by the shaped clips around it (the
    // recorder's clipped-part product): `raster`'s pixels on the whole
    // device pixels `device_bounds`, one to one, at `opacity`, under the
    // rectangle clip `placement.clip` alone. Like a kept product it has an
    // identity map and is drawn from its pixels, never by the call.
    bool emit_clipped_pixels(const PaintPlacement& placement, std::shared_ptr<const PartRaster> raster,
                             Rect device_bounds, double opacity);

    // Structure. A group's box is its bounds grown by its effect's reach.
    bool begin_group(const PaintPlacement& placement, GroupPayload group);
    bool end_group();
    bool begin_clip_shape(const PaintPlacement& placement, ClipShapePayload clip);
    bool end_clip_shape();

    // A live surface over live.destination. Never solid, never
    // replacing, no covers: the newest frame's cover is asked at Gather.
    bool emit_live(const PaintPlacement& placement, LivePayload live);

    // Copy: `item` of `source` (another list) appended here as it was
    // written there, its payload copied, its box, clip, map and flags kept;
    // it then lies under this list's innermost open clip shape (losing
    // replaces and covers when there is one), and a scope's begin and end
    // pair up here. The recorder places the items an emitter wrote straight
    // to its side list (RecordingPainter::direct_target) this way. False
    // when an end has no begin here.
    bool append_copy(const PaintList& source, const PaintItem& item);

    // A display snapshot's copy (make_display_snapshot), after its items
    // were appended with append_copy: every renderer cache the payloads
    // name is let go (the baker's painter keeps its own, as the snapshot's
    // commands do), and a pixels item mapped from a recorded call draws
    // the snapshot's own copy of that call's raster (`command_rasters`,
    // index for index with the commands; null keeps the raster it has).
    void own_snapshot_payloads(std::span<const std::shared_ptr<const PartRaster>> command_rasters) noexcept;

    // The recorded command the items written next come from
    // (PaintList::source_command): set by the recorder before it maps one
    // call outside every transform group, and ended after it. Only items of
    // the drawing and straight-through kinds whose map is the picture's
    // scale and translation take it (pixels, coverage, shape, gradient,
    // shadow, glyphs; not a fill, which is written in device space, nor a
    // kept product). end_source_command answers how many items took it; when
    // more than one did (a batch of rectangles), none keeps it, so that no
    // item draws the whole call.
    void set_source_command(const PaintSourceCall& call) noexcept;
    // Notes that the items from `first` to the list's end were copied from
    // the recorder's side list before command `command` (PaintList::splices).
    void note_splice(std::uint32_t command, std::uint32_t first);
    std::size_t end_source_command() noexcept;

    // Ends every scope still open (each counted as dropped) and records
    // whether the list was closed. Answers whether it was.
    bool finish();

    [[nodiscard]] const PaintList& list() const noexcept { return list_; }

    // Keeping (drawing plan, sub-plan 11): with a keeper, a shape, gradient
    // or shadow the keep policy finds costly to regenerate is generated now
    // and written as a coverage or pixels item (identity map, its device
    // box), and one kept at an earlier write is written from its product;
    // any other stays the drawing kind it was given as. Without one (the
    // default) every item is written as given. The keeper outlives the
    // writer; set by whoever makes the writer (the recorder, from
    // RecordingPainter::set_paint_keeper; the window for its own pieces).
    void set_keeper(PaintKeeper* keeper) noexcept { keeper_ = keeper; }
    [[nodiscard]] PaintKeeper* keeper() const noexcept { return keeper_; }

private:
    struct OpenScope final {
        std::uint32_t begin{};
        PaintItemKind kind{};
    };

    // Validates and appends; answers the new item's index, or no_paint_index
    // when dropped.
    std::uint32_t append(PaintItemKind kind, const PaintPlacement& placement, Rect bounds, std::uint32_t payload,
                         bool solid, bool replaces_when_solid);
    bool end_scope(PaintItemKind begin_kind, PaintItemKind end_kind);
    [[nodiscard]] std::uint32_t innermost_clip_shape() const noexcept;
    void drop() noexcept { ++list_.dropped_; }

    // Writes a kept product in place of a drawing item: coverage in
    // `color`, or pixels. False when dropped.
    bool emit_kept(const PaintPlacement& placement, const KeptPaintProduct& product, Color color);

    PaintList& list_;
    PaintPlane plane_;
    std::vector<OpenScope> scopes_;
    PaintKeeper* keeper_{};
    // set_source_command's command, the first item that took it, and how
    // many did.
    PaintSourceCall source_{};
    std::size_t sourced_first_{};
    std::size_t sourced_{};
    // The first item a fill may be merged into: past every splice and
    // copied item (merge_fill).
    std::size_t merge_floor_{};
    // The fills looked back over for one to continue.
    static constexpr std::size_t fill_merge_reach = 4U;

    // Merges a fill of `color` over `box` (its placed box) into a recent one
    // it continues (emit_fill); false when there is none.
    [[nodiscard]] bool merge_fill(const PaintPlacement& placement, Rect box, Color color) noexcept;
};

// Whether `rect` is finite and within the size limits.
[[nodiscard]] bool valid_paint_rect(Rect rect) noexcept;
// The largest rectangle with whole-number edges inside `rect` (empty when
// none).
[[nodiscard]] Rect pixel_aligned_inside(Rect rect) noexcept;

} // namespace gui_forms::detail
