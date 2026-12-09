#pragma once

// The image painter: every raster the frame kernels draw from pixels (a part
// raster in place, a material's bake, a registered image, an image pattern,
// a live surface's frame), one kernel for every map from its pixels to the
// device's.
//
// The map's shape is fixed before any pixel is touched (FrameImagePlan, made
// by the route): a scale and an origin per axis, a wrap, and the device
// rectangle with its edges' treatment. paint_frame_image then builds, once
// per call, each device column's and row's two source taps and weight (the
// wrap folded into the taps), and each edge pixel's coverage. The pixel loops
// read those tables and decide nothing:
// - one to one on both axes, whole edges: the source's rows themselves,
//   blitted (a pattern's tiles, each a block of the source);
// - otherwise rows in bands that stay in cache: each source row pair blended
//   once over the columns the taps reach (vertical), then each device pixel
//   from two of those (horizontal), the edge coverage applied to the band's
//   edge pixels, the band blended once.
//
// Sampling is Skia's linear filter as drawImageRect and image shaders sample
// (each device pixel's centre mapped back, the two nearest source pixels per
// axis weighted by the fraction), in premultiplied colour, with 12-bit
// weights and one rounding at the end.

#include "frame_image_plan.hpp"

#include "stx_skia/blit_kernels.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace gui_forms::render::frame {

// The pixels painted (premultiplied BGRA8, borrowed). `solid`: every alpha is
// 255; `solid_interior` (source pixels, empty when right <= left): those
// pixels' alphas are 255.
struct FrameImageView final {
    std::span<const std::uint8_t> pixels{};
    std::uint32_t width{};
    std::uint32_t height{};
    std::size_t row_bytes{};
    bool solid{};
    stx_skia::blit::PixelRect solid_interior{};
};

// The painter's tables and band, reserved on demand and reused (one per
// worker, in FrameKernelScratch).
struct FrameImageScratch final {
    // Per device column: the two taps' offsets into the vertical row (in
    // channels) and the second's weight (0..4096); per device row: the two
    // source rows and the second's weight.
    std::vector<std::uint32_t> column_first{};
    std::vector<std::uint32_t> column_second{};
    std::vector<std::uint32_t> column_weight{};
    std::vector<std::uint32_t> row_first{};
    std::vector<std::uint32_t> row_second{};
    std::vector<std::uint32_t> row_weight{};
    // One axis's unwrapped lower taps, between axis_taps' two passes.
    std::vector<std::int64_t> tap_lower{};
    // Antialiased edges: per device column its coverage in a whole row
    // (0..255) and its fraction in an edge row (0..256); per device row its
    // alpha (0..255, 256 for a whole row).
    std::vector<std::uint16_t> column_cover{};
    std::vector<std::uint16_t> column_fraction{};
    std::vector<std::uint16_t> row_alpha{};
    // One source row pair blended (4096 times the colour, per channel), and
    // the band of device rows painted.
    std::vector<std::uint32_t> vertical{};
    std::vector<std::uint8_t> band{};
    // A blit's blocks (one to one).
    std::vector<stx_skia::blit::PixelsRow> blocks{};
    std::vector<stx_skia::blit::CopyRow> copies{};
};

// The most blocks a one-to-one blit is cut into (a pattern's tiles in view);
// a plan that needs more is painted through bands.
inline constexpr std::size_t maximum_frame_image_blocks = 256U;

// Paints `source` under `plan` into `target` within `clip`, source-over at
// `opacity` (copied where `replaces` and the plan is one to one with whole
// edges). False on a plan or source the painter cannot read (no pixels
// written); true when drawn, nothing to draw included.
[[nodiscard]] bool paint_frame_image(const FrameImageView& source, const FrameImagePlan& plan, std::uint8_t opacity,
                                     bool replaces, const stx_skia::blit::BlitTarget& target,
                                     const stx_skia::blit::BlitClip& clip, FrameImageScratch& scratch);

// Skia's antialiased rectangle edges for a device edge `value` (SkScalar):
// the edge in 1/256 of a pixel as AntiFillRect takes it (through SkFixed).
[[nodiscard]] std::int64_t frame_image_dot8(double value) noexcept;

} // namespace gui_forms::render::frame
