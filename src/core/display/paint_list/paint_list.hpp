#pragma once

// A picture's list (drawing plan, sub-plan 1): its items in drawing order
// and the side tables that own what they draw. Owned by its picture
// (DisplayChunk::paint_list), written when the picture is described or
// presented again, and reused then: clear() keeps every table's storage.
// Written only through PaintListWriter (paint_list_writer.hpp); read by the
// window's plan and the frame's Gather and Generate.

#include "paint_item.hpp"

#include "../command/display_command.hpp"
#include "gui_forms/types/paint_marks/paint_marks.hpp"
#include "gui_forms/types/paint_path/paint_path.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"
#include "gui_forms/types/painter/painter.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace gui_forms {
class LiveSurface;
struct PaintGroupEffect;
} // namespace gui_forms

namespace gui_forms::detail {
struct PreparedTextStorage;

// fill: one colour over a pixel-aligned rectangle (the item's box).
struct FillPayload final {
    Color color{};
};

// Where a pixels item's premultiplied BGRA comes from.
enum class PixelSource : std::uint8_t {
    part_raster,
    material,
    image,
    backplane,
    group_result,
    live_surface,
    // A hatch (`hatch`, paint_marks.hpp HatchPattern): no raster, an 8 by
    // 8 tile of `fore` and `back` squares the painter repeats with nearest
    // sampling (Painter::fill_hatch). Always `tiled`.
    hatch,
};

// pixels: premultiplied BGRA drawn into `destination` (in the item's own
// coordinates, before its map) with an opacity.
struct PixelsPayload final {
    PixelSource source{PixelSource::part_raster};
    Rect destination{};
    // The part of the source drawn (empty: all of it).
    Rect source_region{};
    double opacity{1.0};
    ImageSampling sampling{ImageSampling::linear};
    std::shared_ptr<const PartRaster> part_raster{};
    // A part raster drawn in place (Painter::draw_part_raster): its first
    // pixel on the device pixel nearest `destination`'s top-left, one
    // raster pixel per device pixel, `destination` its own size. False:
    // stretched over `destination` (Painter::draw_part_raster_scaled).
    bool in_place{};
    std::shared_ptr<const SurfaceMaterial> material{};
    // With `material`: the material's box, inside the raster by
    // `material_outset` on every side (Painter::draw_baked_surface_material
    // draws it again at another scale from the material).
    Rect material_box{};
    double material_outset{};
    ImageId image{};
    std::uint64_t image_revision{};
    std::shared_ptr<LiveSurface> live_surface{};
    // A pattern filling `destination` (Painter::fill_image_pattern and
    // Painter::fill_hatch) rather than one picture stretched over it. With
    // `image`: the first tile's top-left at `destination`'s, each tile
    // `tile_size` (logical units, before the map) showing the image's
    // `source_pixel_size` pixels, `wrap` saying what lies beyond the first
    // tile; `source_region` and `sampling` are not read. With source
    // `hatch`: `hatch` alone is read (its own cell and anchor place it);
    // `opacity` is 1.
    bool tiled{};
    Size tile_size{};
    Size source_pixel_size{};
    ImagePatternWrap wrap{ImagePatternWrap::tile};
    HatchPattern hatch{};
    // Mapped from a recorded call (sub-plan 4): the picture's command it
    // came from, and that command's renderer cache, where the painter keeps
    // what drawing the raster through the item's map takes
    // (Painter::prepare_commands). no_paint_index and null for a producer's
    // pixels.
    std::uint32_t command{no_paint_index};
    std::shared_ptr<RetainedDrawCache> retained{};
};

// Kept 8-bit coverage: what kept text and kept shadow masks hand over.
struct CoverageMask final {
    int width{};
    int height{};
    // Bytes from one row to the next (at least width).
    int stride{};
    std::vector<std::uint8_t> coverage;
};

// Where a coverage item's mask comes from.
enum class CoverageSource : std::uint8_t {
    // `mask`, made by its producer.
    mask,
    // Kept text and kept shadows (sub-plan 4): the coverage the painter
    // keeps in the recorded command's renderer cache (`retained`, made by
    // Painter::prepare_commands for that command); while the cache holds
    // none, the command (`command`) is drawn as recorded.
    kept_text,
    kept_shadow,
};

// coverage: a mask placed with its top-left at `origin` (the item's own
// coordinates), drawn in a colour. For kept text `origin` is the run's
// baseline origin, for a kept shadow its rectangle's top-left.
struct CoveragePayload final {
    Point origin{};
    Color color{};
    std::shared_ptr<const CoverageMask> mask{};
    CoverageSource source{CoverageSource::mask};
    std::uint32_t command{no_paint_index};
    std::shared_ptr<RetainedDrawCache> retained{};
};

// The outline a shape, gradient, clip shape or shadow follows.
enum class PaintOutline : std::uint8_t {
    rect,
    rounded_rect,
    line,
    path,
};

struct PaintGeometry final {
    PaintOutline outline{PaintOutline::rect};
    // rect and rounded_rect: the rectangle; path: its bounds.
    Rect rect{};
    PaintCornerRadii radii{};
    // line: its ends.
    Point from{};
    Point to{};
    // path: its verbs and points, kept with the payload.
    std::vector<PaintPathVerb> verbs;
    std::vector<Point> points;
    PolygonFillRule fill_rule{PolygonFillRule::nonzero};
};

// shape: a fill or a stroke of an outline.
struct ShapePayload final {
    PaintGeometry geometry{};
    bool stroked{};
    // A fill's colour (a stroke's is its style's).
    Color color{};
    StrokeStyle stroke{};
};

enum class PaintGradientKind : std::uint8_t {
    linear,
    radial,
    conic,
    focal,
};

// gradient: an outline filled from a ramp.
struct GradientPayload final {
    PaintGeometry geometry{};
    PaintGradientKind gradient{PaintGradientKind::linear};
    // linear: start and end; radial and focal: centre in `start`, focus in
    // `end` (focal); conic: centre in `start`.
    Point start{};
    Point end{};
    // conic: the start angle in degrees. radial and focal: the circular
    // radius, read only through `radii` (the writer fills an empty `radii`
    // from it).
    double radius{};
    // radial and focal: the ellipse's radii, `width` across and `height`
    // down, about `start` (Painter::fill_radial_gradient's `radii`). Both
    // zero: the circle of `radius` (PaintListWriter::emit_gradient sets
    // them so before the item is stored); else both positive.
    Size radii{};
    double focal_radius{};
    GradientSpreadMode spread{GradientSpreadMode::pad};
    std::vector<GradientStop> stops;
};

// shadow: an outer or inset blur of a rounded rectangle.
struct ShadowPayload final {
    Rect rect{};
    PaintCornerRadii radii{};
    Point offset{};
    double blur{};
    double spread{};
    Color color{};
    bool inset{};
};

// glyphs: text not yet rasterised, drawn from its baseline origin
// (`origin`, the item's own coordinates); `rect` is what it can touch.
struct GlyphsPayload final {
    Point origin{};
    Rect rect{};
    std::string text;
    FontSpec font{};
    Color color{};
    TextOrientation orientation{TextOrientation::horizontal};
    double degrees{};
    std::shared_ptr<const PreparedTextStorage> prepared{};
};

// begin_group: items composited together with an effect.
struct GroupPayload final {
    Rect bounds{};
    double opacity{1.0};
    PaintGroupComposite composite{PaintGroupComposite::source_over};
    bool isolated{};
    std::shared_ptr<const PaintGroupEffect> effect{};
    // How far the effect reaches beyond the bounds (in the box already).
    double reach{};
};

// A shaped clip's coverage in its picture's device space, built when the
// list is written (sub-plan 7): 0 to 256 per device pixel, row-major over
// the pixels [left, left + width) by [top, top + height); 0 outside them.
// Already multiplied by the coverage of the shaped clips around it, so an
// item reads only its innermost clip's.
struct ClipShapeCoverage final {
    std::int64_t left{};
    std::int64_t top{};
    std::uint32_t width{};
    std::uint32_t height{};
    std::vector<std::uint16_t> coverage;
};

// begin_clip_shape: a rounded or path clip around the items to its end.
// `coverage` is null where it was not built (a clip larger than the writer
// builds, or under one that was not built): Generate builds it from the
// geometry and the clips around it.
struct ClipShapePayload final {
    PaintGeometry geometry{};
    std::shared_ptr<const ClipShapeCoverage> coverage{};
};

// legacy: the picture's recorded commands [first, end), drawn by today's
// painter from the resolved state at `first`, in the picture's logical
// coordinates: replay_legacy_commands saves, translates by `state_offset`,
// clips to `state_clip` (in the translated coordinates) when
// `state_clipped`, replays the range, restores whatever saves the range
// left open, and restores. The recorder's ranges never restore below the
// depth they start at. A range may start inside a paint group (between a
// begin_group item and its end_group): it is replayed while that group is
// open, so what it draws composites with the group's other items; only a
// transform group holding a call with no kind stays whole in one range. A
// range under a begin_clip_shape item (PaintItem::clip_shape) is drawn
// inside that clip's scope: the range does not hold the shaped clip's own
// call.
struct LegacyPayload final {
    std::uint32_t first{};
    std::uint32_t end{};
    Point state_offset{};
    bool state_clipped{};
    Rect state_clip{};
};

// live: a live surface placed over `destination` (the item's own
// coordinates) at `opacity`, drawn where the batch reaches it from the
// newest frame (Painter::draw_live_surface, through acquire_latest only:
// generate_paint_item).
struct LivePayload final {
    std::shared_ptr<LiveSurface> surface{};
    Rect destination{};
    double opacity{1.0};
};

// The recorded call an item was mapped from and the state the recorder
// followed to it, as a legacy range carries it (LegacyPayload): the
// translation summed in logical coordinates, and the rectangle clip in the
// translated coordinates when there is one.
struct PaintSourceCall final {
    std::uint32_t command{no_paint_index};
    Point offset{};
    bool clipped{};
    Rect clip{};
};

// Where items an emitter wrote straight to the recorder's side list were
// placed (RecordedSplice): items [first, end) of the list, drawn before the
// picture's command `command` (after the last when it is the command
// count). Read by visual inspection, which lists them among the commands.
struct PaintSplice final {
    std::uint32_t command{};
    std::uint32_t first{};
    std::uint32_t end{};
};

class PaintList final {
public:
    PaintList() = default;
    PaintList(const PaintList&) = delete;
    PaintList& operator=(const PaintList&) = delete;
    PaintList(PaintList&&) noexcept = default;
    PaintList& operator=(PaintList&&) noexcept = default;
    ~PaintList() = default;

    [[nodiscard]] std::span<const PaintItem> items() const noexcept {
        return std::span<const PaintItem>(items_.data(), items_.size());
    }
    [[nodiscard]] std::size_t size() const noexcept { return items_.size(); }
    [[nodiscard]] bool empty() const noexcept { return items_.empty(); }
    [[nodiscard]] const PaintItem& item(std::size_t index) const noexcept { return items_[index]; }

    // An item's payload, by the item (its kind must be the table's; an end
    // item has none).
    [[nodiscard]] const FillPayload& fill(const PaintItem& item) const noexcept { return fills_[item.payload]; }
    [[nodiscard]] const PixelsPayload& pixels(const PaintItem& item) const noexcept { return pixels_[item.payload]; }
    [[nodiscard]] const CoveragePayload& coverage(const PaintItem& item) const noexcept {
        return coverage_[item.payload];
    }
    [[nodiscard]] const ShapePayload& shape(const PaintItem& item) const noexcept { return shapes_[item.payload]; }
    [[nodiscard]] const GradientPayload& gradient(const PaintItem& item) const noexcept {
        return gradients_[item.payload];
    }
    [[nodiscard]] const ShadowPayload& shadow(const PaintItem& item) const noexcept {
        return shadows_[item.payload];
    }
    [[nodiscard]] const GlyphsPayload& glyphs(const PaintItem& item) const noexcept {
        return glyphs_[item.payload];
    }
    [[nodiscard]] const GroupPayload& group(const PaintItem& item) const noexcept { return groups_[item.payload]; }
    [[nodiscard]] const ClipShapePayload& clip_shape(const PaintItem& item) const noexcept {
        return clip_shapes_[item.payload];
    }
    [[nodiscard]] const LegacyPayload& legacy(const PaintItem& item) const noexcept {
        return legacy_[item.payload];
    }
    [[nodiscard]] const LivePayload& live(const PaintItem& item) const noexcept { return live_[item.payload]; }

    // The recorded command the item at `index` was mapped from, when the
    // recorder wrote it from exactly one call outside every transform group
    // with its map the picture's scale and the translation in force there
    // (PaintListWriter::set_source_command): a painter with no kernel for
    // the item draws it by that call, as recorded (Painter::draw_frame's
    // default). no_paint_index for a producer's item, a fill (written in
    // device space), a scope, a legacy range, or one of several items of
    // one call.
    [[nodiscard]] std::uint32_t source_command(std::size_t index) const noexcept {
        const PaintSourceCall* const call = source_call(index);
        return call != nullptr ? (*call).command : no_paint_index;
    }
    // The call and the state it was recorded in, or null (source_command).
    [[nodiscard]] const PaintSourceCall* source_call(std::size_t index) const noexcept {
        if (index >= sources_.size() || sources_[index] == no_paint_index) return nullptr;
        return &source_calls_[sources_[index]];
    }

    // The side items placed among the commands, in command order.
    [[nodiscard]] std::span<const PaintSplice> splices() const noexcept {
        return std::span<const PaintSplice>(splices_.data(), splices_.size());
    }

    // How many items of `kind` the list holds.
    [[nodiscard]] std::size_t count_of(PaintItemKind kind) const noexcept {
        return kind_counts_[static_cast<std::size_t>(kind)];
    }
    // Items the writer dropped for bad geometry (not finite, beyond the size
    // limits) or a scope end with no begin, since the last clear.
    [[nodiscard]] std::size_t dropped() const noexcept { return dropped_; }
    // Recorded calls the recorder left out with no item because the painter
    // draws nothing for them (RecordedListCounts::dropped_calls), as
    // RecordingPainter::finish noted them after writing the list; zero for
    // a list no recorder wrote.
    [[nodiscard]] std::size_t dropped_calls() const noexcept { return dropped_calls_; }
    // Notes the recorder's count of calls left out (RecordingPainter::finish,
    // once, after write_recorded_paint_list wrote the list); clear() zeroes
    // it.
    void note_dropped_calls(std::size_t count) noexcept { dropped_calls_ = count; }
    // Whether every scope begun was ended (PaintListWriter::finish).
    [[nodiscard]] bool closed() const noexcept { return closed_; }

    // Empties the list for rewriting; the tables keep their storage.
    void clear() noexcept;

private:
    friend class PaintListWriter;

    std::vector<PaintItem> items_;
    // Index for index with items_: the index in source_calls_ of the item's
    // call, or no_paint_index (source_call).
    std::vector<std::uint32_t> sources_;
    std::vector<PaintSourceCall> source_calls_;
    std::vector<PaintSplice> splices_;
    std::vector<FillPayload> fills_;
    std::vector<PixelsPayload> pixels_;
    std::vector<CoveragePayload> coverage_;
    std::vector<ShapePayload> shapes_;
    std::vector<GradientPayload> gradients_;
    std::vector<ShadowPayload> shadows_;
    std::vector<GlyphsPayload> glyphs_;
    std::vector<GroupPayload> groups_;
    std::vector<ClipShapePayload> clip_shapes_;
    std::vector<LegacyPayload> legacy_;
    std::vector<LivePayload> live_;
    std::array<std::size_t, paint_item_kind_count> kind_counts_{};
    std::size_t dropped_{};
    std::size_t dropped_calls_{};
    bool closed_{true};
};

} // namespace gui_forms::detail
