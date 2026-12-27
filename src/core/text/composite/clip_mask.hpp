#pragma once

#include "gui_forms/types/geometry/geometry.hpp"
#include "gui_forms/types/paint_marks/paint_marks.hpp"
#include "gui_forms/types/paint_path/paint_path.hpp"

#include <stx_skia/blit_kernels.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace gui_forms::detail {

// Path clip coverage for the shared composite (docs/user/generation.md,
// "Blending"):
// a device-space coverage mask that composite_text_coverage and
// composite_part_raster multiply into their clip coverage
// (TextCompositeClip::mask), so text and part rasters follow a clip_path
// through the same integer blend instead of giving way to Skia draws.
//
// The rasterizer is stx_skia's (stx_skia::blit::polygon_coverage, the one
// implementation); this header keeps the toolkit's types. It takes a path
// already flattened and placed in device pixels. Every vertex is rounded
// once to 1/256 of a pixel; after that all arithmetic is integer, so the
// same path gives the same mask on every machine. Across a row, coverage is the exact covered length in 1/256 of
// a pixel; down a pixel, the inside is sampled on clip_mask_sub_rows rows
// at the centres of equal bands (a horizontal edge at a multiple of 1/16
// of a pixel, and every edge whose crossings are linear across the pixel,
// such as a diagonal through its corners, come out exact). A pixel's
// coverage is the rounded mean of its rows, 0..256.

// Rows sampled down one pixel (the vertical precision, 1/16 of a pixel).
inline constexpr std::int64_t clip_mask_sub_rows = stx_skia::blit::polygon_sub_rows;
// Device coordinates beyond this many pixels from the origin are refused,
// so that every product of two coordinate differences in 1/256-pixel
// fixed point stays inside 64-bit integers.
inline constexpr double clip_mask_coordinate_limit = stx_skia::blit::polygon_coordinate_limit;
// The most pixels across or down a mask.
inline constexpr std::uint32_t maximum_clip_mask_extent = stx_skia::blit::maximum_extent;

// The device pixels a mask covers: its top-left pixel and its size. A pixel
// outside them has coverage 0.
struct ClipMaskBounds final {
    std::int64_t left{};
    std::int64_t top{};
    std::uint32_t width{};
    std::uint32_t height{};
};

// Storage the rasterizer reuses from call to call: it grows to the largest
// path and mask seen and is never shrunk. One workspace per execution
// context; a call borrows it for its duration only. The edges, crossings
// and row accumulators are the blitters' polygon workspace; the points and
// contour ends are the path restated in their terms.
struct ClipMaskWorkspace final {
    stx_skia::blit::PolygonWorkspace polygon;
    std::vector<stx_skia::blit::PolygonPoint> points;
    std::vector<std::size_t> contour_ends;
};

enum class ClipMaskStatus : std::uint8_t {
    success,
    // An unknown rule, contour ends that do not fit the points, a mask
    // larger than maximum_clip_mask_extent or than `coverage`, or a point
    // that is not finite.
    invalid_geometry,
    // A point beyond clip_mask_coordinate_limit.
    out_of_range
};

// Fills `coverage` (bounds.width * bounds.height entries, row-major with
// stride bounds.width) with the coverage, 0..256, of the device-space
// polylines `points` and `contours` (as flatten_paint_path writes them)
// filled by `rule`. An open contour is closed by a straight edge, as a fill
// closes it. Validates everything before writing; on failure `coverage` is
// left as it was. Grows `workspace` when it is too small, the only
// allocation, before anything is written: std::bad_alloc from that growth
// leaves `coverage` as it was. `points` and `coverage` cannot overlap
// (different types).
[[nodiscard]] ClipMaskStatus rasterize_clip_mask(std::span<const Point> points,
                                                 std::span<const FlattenedContour> contours, PolygonFillRule rule,
                                                 ClipMaskBounds bounds, ClipMaskWorkspace& workspace,
                                                 std::span<std::uint16_t> coverage);

// Multiplies `coverage` (the mask at `bounds`, as rasterize_clip_mask
// fills it) by an enclosing mask's coverage at the same device pixels,
// (c * e + 128) / 256 per pixel, 0 where the enclosing mask does not reach:
// the intersection of two path clips. `enclosing_bounds` and
// `enclosing` describe the enclosing mask, which must not overlap
// `coverage`. False, with nothing written, when either mask's entries are
// fewer than its bounds need.
[[nodiscard]] bool intersect_clip_mask(ClipMaskBounds enclosing_bounds, std::span<const std::uint16_t> enclosing,
                                       ClipMaskBounds bounds, std::span<std::uint16_t> coverage) noexcept;

} // namespace gui_forms::detail
