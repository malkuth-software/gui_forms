#pragma once

// One kernel draw of Generate (drawing plan, sub-plan 10), in the target's
// device pixels: what Generate hands a kernel for one paint item
// (FrameKernelInput), made from the item, its list and the batch's scale
// (frame_kernel_input), and the draw itself (draw_frame_kernel_input).
//
// The input is plain and borrows its payload's arrays (path points, a
// raster's or a mask's bytes, gradient stops) from the item's list, or from
// the corpus reader's record (frame_corpus.hpp), for one draw. The lab's
// proofs (gui_forms_tests/lab) draw the corpus through this same function,
// so a kernel the lab proves equivalent is equivalent in Generate.
//
// Each kernel reproduces the geometry of the old painter route it replaces
// (SkiaRaster's calls under the canvas transform the default sets): a
// filled or stroked rectangle snaps its edges to whole device pixels
// (owner decision L-Q8, detail::snap_device_edge) and is filled without
// antialiasing; a rounded rectangle snaps its bounds and keeps its corners'
// antialiasing, each corner at most half the shorter side; a line and a
// stroked path are Skia's stroker's outline at the map's resolution scale;
// a stroke no wider than a device pixel on both axes, which Skia draws as a
// hairline, is a hairline when exactly one pixel wide and is otherwise left
// to the painter (frame_kernel_takes).

#include "frame_image_plan.hpp"
#include "frame_routes.hpp"

#include "../../core/display/paint_list/paint_list.hpp"
#include "gui_forms/types/painter/painter.hpp"
#include "gui_forms/types/part_raster/part_raster.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace gui_forms::render::frame {

// The frame's pixels, premultiplied BGRA8, borrowed for one draw.
struct FrameTarget final {
    std::uint8_t* pixels{};
    std::size_t row_bytes{};
    std::uint32_t width{};
    std::uint32_t height{};
    bool opaque{};
    // The canvas clip the kernels keep within, as disjoint device rectangles
    // (a frame's damage region within its rectangle clips): a kernel writes
    // the pixels directly, past any clip the canvas holds, so Generate draws
    // each item once per rectangle it meets. The whole target when not
    // clipped.
    bool clipped{};
    std::span<const Rect> clip_rects{};
};

// A rectangle of whole device pixels, [left, right) by [top, bottom).
struct FramePixelRect final {
    std::int64_t left{};
    std::int64_t top{};
    std::int64_t right{};
    std::int64_t bottom{};

    [[nodiscard]] constexpr bool empty() const noexcept { return right <= left || bottom <= top; }
};

// Why a glyph run's kept coverage is used or not (kept_text_coverage, in
// the order it asks): `current` is used; every other state leaves the run
// to the painter. The corpus records it (frame_corpus.hpp, version 5), so
// the numbers are kept: a new state is added at the end.
enum class FrameTextState : std::uint8_t {
    current,
    // Not kept text: no renderer cache (draw_text_utf8); a turned run under
    // an even scale that keeps no oriented coverage, or a rotated one by no
    // finite angle.
    not_kept,
    // Not written: the number stays taken, as the corpus records it.
    retired,
    turned,
    // A map that does not scale both axes alike and up, rotates or skews,
    // or is not finite.
    map,
    // The cache holds no shaping, the engine that made it is gone, or it
    // holds other text or another font.
    no_memo,
    engine_gone,
    other_text,
    // The shaping is current, its coverage is not: none was made (a run too
    // large to cover whole), it was made at another scale or phase, or it
    // lacks glyphs or was made under another face profile.
    no_coverage,
    other_scale,
    other_phase,
    partial_run,
    // Kept coverage made for this scale and phase that holds no pixel (a
    // run of spaces): the run draws nothing, and the kernel draws it so.
    blank,
    // A turned or rotated run whose kept coverage was made for another
    // canvas matrix or device phase (OrientedRunKey), or none was made.
    other_turn,
    count,
};

inline constexpr std::size_t frame_text_state_count = static_cast<std::size_t>(FrameTextState::count);

// One item as a kernel takes it. Coordinates named "own" are the item's
// own (its payload's); the map takes them to the target's device pixels:
// x' = map_a * x + map_e, y' = map_d * y + map_f (an axis-aligned map: the
// item's map with its picture's device origin added).
struct FrameKernelInput final {
    FrameRouteKind kind{FrameRouteKind::fill_store};
    PaintPlane plane{PaintPlane::control};
    // Whether the item's map keeps rectangles rectangles (the shape kernels
    // draw another as Skia does under it, no other kernel does), and whether
    // it lies under a shaped clip (whose coverage, clip_coverage below, the
    // kernels draw under).
    bool axis_aligned{true};
    bool shaped_clip{};
    // Whether the painter draws it inside a transform group (its map over
    // the picture's scale is more than a translation; never coverage). The
    // painter's own composites give way to Skia's draws there (SkiaRaster's
    // TextClipState::transformed), whose clip snaps to whole pixels; the
    // kinds the composites draw (pixels_in_place, coverage_mask, glyphs)
    // follow it, and otherwise clip to the clip's fractional edges.
    bool transformed{};
    double map_a{1.0};
    double map_d{1.0};
    double map_e{};
    double map_f{};
    // The rest of a map that turns or skews (axis_aligned false; zero
    // otherwise): x' = map_a x + map_c y + map_e, y' = map_b x + map_d y +
    // map_f.
    double map_b{};
    double map_c{};
    // Device pixels: every pixel the item can reach, and the rectangle
    // clip it is drawn under (the batch's clip within the picture's).
    Rect box{};
    Rect clip{};
    // Under a shaped clip: the innermost clip's coverage as the list built
    // it (ClipShapePayload::coverage, already the product of the clips
    // around it), 0..256 per device pixel over [clip_left, clip_left +
    // clip_width) by [clip_top, clip_top + clip_height). Empty where none
    // was built or the picture's device origin is not a whole pixel: no
    // kernel takes the item then.
    std::span<const std::uint16_t> clip_coverage{};
    std::int64_t clip_left{};
    std::int64_t clip_top{};
    std::uint32_t clip_width{};
    std::uint32_t clip_height{};
    // Under a shaped clip: the innermost clip's own outline (clip_geometry
    // when known), its map to device pixels (the picture's device origin
    // added), and whether another shaped clip encloses it. The painter's
    // own draws lie under Skia's antialiased clip of that outline, whose
    // supersampled coverage is not the list's exact area: the kernels of
    // those kinds build it from the outline (clip_identity, the clip's
    // address in its list, lets one build serve every item under it); the
    // composites' kinds keep clip_coverage, the mask the painter's
    // composites follow.
    bool clip_geometry{};
    bool clip_nested{};
    // pixels: a raster inside a transform group that shrinks it whose
    // reduced copy the painter did not keep (PartImageMemo, made by
    // prepare_commands at the settle): no kernel takes it.
    bool unprepared{};
    // Whether its picture is drawn at a scale frame other than 1 (the
    // batch item's ScaleFrame): the painter draws a material there again
    // from its layers. Not recorded in the corpus: read as whether the map
    // differs from the frame's device scale.
    bool scaled_frame{};
    // pixels: the registered image it draws (no part raster, source_region
    // empty; or an image pattern's, whose tile size is then own_size and
    // its image's recorded pixel size shown_width x shown_height), zero
    // otherwise. The generator reads its pixels, or the reduced copy the
    // settle made for a shrunk draw, from the painter's registry
    // (FrameGenerator::set_image_source), sets the source and plans it.
    ImageId image{};
    // pixels, with `image`: the whole source pixels of it drawn
    // (draw_image_region_sampled, linear, not shrunk), or empty for the
    // whole image. The generator reads only those pixels, so the draw's
    // samples never reach past the region (Skia's strict source rectangle),
    // and the painter fills the destination as an aliased rectangle.
    FramePixelRect image_region{};
    detail::PaintOutline clip_outline{detail::PaintOutline::rect};
    Rect clip_rect{};
    PaintCornerRadii clip_radii{};
    std::span<const PaintPathVerb> clip_verbs{};
    std::span<const Point> clip_points{};
    PolygonFillRule clip_fill_rule{PolygonFillRule::nonzero};
    detail::PaintMap clip_map{};
    const void* clip_identity{};
    // A fill's, a shape's (a stroke's from `stroke`), a mask's, a
    // shadow's or glyphs' colour. glyphs: `from` is the run's baseline
    // origin and `rect` what it can touch, in own coordinates.
    Color colour{};

    // Shapes, gradients and shadows, in own coordinates: the rectangle (a
    // path's bounds), its corners, a line's ends, a path.
    Rect rect{};
    PaintCornerRadii radii{};
    Point from{};
    Point to{};
    std::span<const PaintPathVerb> verbs{};
    std::span<const Point> points{};
    PolygonFillRule fill_rule{PolygonFillRule::nonzero};
    StrokeStyle stroke{};

    // pixels_in_place (premultiplied BGRA8), coverage_mask and glyphs (8-bit
    // coverage; for glyphs, kept text's run coverage when current, else
    // empty): the source's bytes, its size and row stride, and the device
    // pixel its top-left lands on.
    std::span<const std::uint8_t> source{};
    // pixels: a sliced part raster (PartRaster::create_sliced), whose
    // pixels the generator leases for the frame and sets as the source
    // (FrameGenerator::resolve_sliced); null for any other.
    const PartRaster* sliced_raster{};
    std::uint32_t source_width{};
    std::uint32_t source_height{};
    std::size_t source_row_bytes{};
    std::int64_t left{};
    std::int64_t top{};
    // pixels_in_place: its opacity as a byte, whether it replaces what is
    // under it, whether every pixel is opaque, and its opaque interior
    // (source pixels).
    std::uint8_t opacity{255U};
    bool replaces{};
    bool solid{};
    FramePixelRect interior{};
    // pixels_in_place and pixels_other: one raster pixel per device pixel
    // (the raster's scale is the picture's, and it is drawn in place, as a
    // material's bake, or over exactly its own size once its corners land
    // on device pixels). `rect` is where its first pixel goes, in own
    // coordinates (a material's box less its outset).
    bool one_to_one{};
    // pixels: where its pixels come from, and whether a pattern tiles them
    // (no source then).
    detail::PixelSource pixel_source{detail::PixelSource::part_raster};
    bool tiled{};
    // A part raster's own size in own coordinates (its extent over its
    // scale; the destination's size for one stretched), and the device
    // pixels its corners land on, from the one its first pixel lands on
    // (composite_part_scaled): what it is shown across when not one to one.
    Size own_size{};
    std::uint32_t shown_width{};
    std::uint32_t shown_height{};
    // pixels_in_place and pixels_other: the image painter's plan (the map
    // from the source's pixels to the device's, its wrap and its edges;
    // plan_frame_image), made once the source is known. Not planned: the
    // item is not the image painter's.
    FrameImagePlan image_plan{};
    // A live surface's pixels item: the surface, whose latest frame the
    // generator leases for the frame and reads as the source
    // (FrameGenerator::resolve_live). Borrowed from the payload; not
    // recorded in the corpus (its source is).
    LiveSurface* live_surface{};

    // glyphs: whether its kept coverage is used and why not, and the run
    // (borrowed from the payload or the corpus record): its UTF-8 text, its
    // font, and a turn (degrees, or a vertical orientation).
    FrameTextState text_state{FrameTextState::not_kept};
    std::string_view text{};
    FontSpec font{};
    double text_degrees{};
    TextOrientation orientation{TextOrientation::horizontal};

    // gradient: `gradient_radius` is a conic's start angle in degrees, or
    // a radial's circle when `gradient_radii` (the ellipse, width across
    // and height down) is both zero.
    detail::PaintGradientKind gradient{detail::PaintGradientKind::linear};
    Point gradient_start{};
    Point gradient_end{};
    double gradient_radius{};
    Size gradient_radii{};
    double focal_radius{};
    GradientSpreadMode spread{GradientSpreadMode::pad};
    std::span<const GradientStop> stops{};
    // The stops' ramp, sampled when the item was written (GradientRamp,
    // paint_list.hpp): the stops' offsets and each span's samples. Empty
    // when the payload has none (the kernel then does not take it).
    std::span<const float> ramp_offsets{};
    std::span<const std::uint32_t> ramp_samples{};

    // shadow: `rect` and `radii` are its rounded rectangle, `colour` its
    // colour.
    Point shadow_offset{};
    double shadow_blur{};
    double shadow_spread{};
    bool inset{};
};

// One worker's scratch for the kernels (frame_kernel_scratch.hpp, which
// holds stx_skia's types: this header holds none, so the corpus's readers
// and writers need no Skia headers).
struct FrameKernelScratch;

// The input for paint item `item` of a frame batch at `batch_scale`; false
// for an item that is not a paint item of a kind Generate tells apart
// (FrameRouteKind), which `input` is then not.
[[nodiscard]] bool frame_kernel_input(const FrameBatchItem& item, double batch_scale, FrameKernelInput& input) noexcept;

// Whether the kernel for `input`'s kind draws it as placed (its route
// aside): a map that scales both axes, and the per-kind limits above.
[[nodiscard]] bool frame_kernel_takes(const FrameKernelInput& input) noexcept;

// An image pattern's share of a pixels input, from a payload or from the
// painter's own fill_image_pattern: its image, its tile's own size, the
// image's pixel size (shown_width x shown_height, which resolving the image
// checks it against) and its wrap; nothing where they are not usable (an
// unknown wrap, a tile that is not positive and finite, a pixel size that is
// not whole or past the blitters' extent).
void frame_pattern_input(ImageId image, Size tile, Size source, ImagePatternWrap wrap,
                         FrameKernelInput& input) noexcept;

// Plans a pixels item's draw by the image painter (FrameKernelInput::
// image_plan, frame_image_painter.hpp) from its source, rectangle, map and
// kind: frame_kernel_input plans what it knows, and the generator plans
// again once it has read an image's or a live frame's pixels. Leaves it
// unplanned where the image painter does not draw it.
void plan_frame_image(FrameKernelInput& input) noexcept;

// Draws `input` onto `target`, within its clip, the target and the device
// rows [band_top, band_bottom). True when drawn (an item reaching no pixel
// is drawn as nothing); false when its kind has no kernel or a kernel
// refused it, nothing then written. May reserve `scratch` (throws on
// exhaustion, nothing written).
[[nodiscard]] bool draw_frame_kernel_input(const FrameKernelInput& input, const FrameTarget& target, double band_top,
                                           double band_bottom, FrameKernelScratch& scratch);

// The device pixels `input` can change on `target`: its box outward to
// whole pixels, grown by one pixel for antialiased edges, within its clip
// and the target. The corpus captures these.
[[nodiscard]] FramePixelRect frame_kernel_area(const FrameKernelInput& input, const FrameTarget& target) noexcept;

} // namespace gui_forms::render::frame
