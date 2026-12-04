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

#include "frame_routes.hpp"

#include "../../core/display/paint_list/paint_list.hpp"
#include "gui_forms/types/painter/painter.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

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

// One item as a kernel takes it. Coordinates named "own" are the item's
// own (its payload's); the map takes them to the target's device pixels:
// x' = map_a * x + map_e, y' = map_d * y + map_f (an axis-aligned map: the
// item's map with its picture's device origin added).
struct FrameKernelInput final {
    FrameRouteKind kind{FrameRouteKind::fill_store};
    PaintPlane plane{PaintPlane::control};
    // Whether the item's map keeps rectangles rectangles (no kernel draws
    // another), and whether it lies under a shaped clip (whose coverage no
    // kernel reads yet).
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
    // Device pixels: every pixel the item can reach, and the rectangle
    // clip it is drawn under (the batch's clip within the picture's).
    Rect box{};
    Rect clip{};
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
