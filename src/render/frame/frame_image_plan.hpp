#pragma once

// The image painter's plan (frame_image_painter.hpp): the map from a
// raster's pixels to the device's, fixed by the route before any pixel is
// touched. Plain, so the kernel input (frame_kernel.hpp) and the corpus hold
// it without Skia's or stx_skia's headers.

#include <cstddef>
#include <cstdint>

namespace gui_forms::render::frame {

// What lies beyond the source's edges along the map: its edge pixels
// (clamp: one picture), the source again (tile) or mirrored (mirror).
enum class FrameImageWrap : std::uint8_t { clamp, tile, mirror };

// How the device rectangle's edges are filled: on whole device pixels as
// given (whole), each edge rounded to the nearest (rounded: an aliased
// rectangle), or Skia's antialiased rectangle (SkScan::AntiFillRect: edges in
// 1/256 of a pixel, partial pixels covered by their fraction).
enum class FrameImageEdges : std::uint8_t { whole, rounded, antialiased };

inline constexpr std::size_t frame_image_wrap_count = 3U;
inline constexpr std::size_t frame_image_edges_count = 3U;

// A source pixel (sx, sy) covers device [origin_x + sx * scale_x, origin_x +
// (sx + 1) * scale_x) across, likewise down; the painter fills the device
// rectangle [left, right) x [top, bottom) (before its edges' treatment) from
// the source under that map and the wrap. `planned` false: no plan (the item
// is not the image painter's).
struct FrameImagePlan final {
    bool planned{};
    double scale_x{1.0};
    double scale_y{1.0};
    double origin_x{};
    double origin_y{};
    double left{};
    double top{};
    double right{};
    double bottom{};
    FrameImageWrap wrap{FrameImageWrap::clamp};
    FrameImageEdges edges{FrameImageEdges::whole};
};

} // namespace gui_forms::render::frame
