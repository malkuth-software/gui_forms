#pragma once

// The shaded-triangle raster, one copy for its two callers: GUI.Drawing's
// fill_triangles command (src/render/skia/executor/shaded_triangle_raster,
// which maps a command's corners through its transform and clip) and the
// graphics engine's meshes (src/graphics, GraphicsScene::add_mesh). Triangles
// are drawn straight into a BGRA8 premultiplied target. It uses no Skia: the
// samples, the top-left ownership rule and the linear-light shading are
// GUI.Forms' own, with the linear-light conversions of
// gui_forms/types/linear_light/linear_light.hpp, so every host gives the same
// bytes.
//
// The sequence: make_shaded_triangle once per triangle (corners rounded to
// 1/16 pixel, oriented, edge biases and corner colours fixed), then
// order_shaded_triangles once per list (numbers by top edge), then
// draw_shaded_triangles per clip box, as often as the caller needs: a caller
// that keeps its triangles and order (a retained mesh) draws them into
// several boxes without preparing them again.

#include "gui_forms/types/paint_types/paint_types.hpp"

#include <stxlib/vector.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace gui_forms::raster {

// Device units per pixel: corners and samples are counted in 1/16 pixel.
inline constexpr std::int64_t shaded_units_per_pixel = 16;

// The farthest a corner may lie from the device origin, in device pixels:
// corners are rounded to 1/16 pixel and the edge functions of a triangle's
// corners, summed over a pixel's 16 samples, stay below 2^62 within it. A
// target may be no wider or taller than this either.
inline constexpr double maximum_shaded_triangle_coordinate = 8388608.0;

// The pixels a draw writes into: `height` rows of `width` BGRA8
// premultiplied pixels, `row_bytes` apart (a multiple of 4), owned by the
// caller and written in place.
struct ShadedTriangleTarget final {
    std::byte* pixels{};
    std::size_t row_bytes{};
    std::uint32_t width{};
    std::uint32_t height{};
};

// One corner given to make_shaded_triangle: its position in device pixels and
// its straight-alpha colour (alpha 0 draws nothing there).
struct ShadedCorner final {
    double x{};
    double y{};
    Color color{};
};

// One triangle in device units (1/16 pixel), oriented so that its doubled
// signed area is positive, with what shading needs per corner.
struct ShadedTriangle final {
    // The corners, x then y, in 1/16 device pixel.
    std::array<std::int64_t, 3> x{};
    std::array<std::int64_t, 3> y{};
    // The doubled area in (1/16 pixel)^2, positive.
    std::int64_t area{};
    // Per edge (edge i lies opposite corner i): 0 when a sample on it
    // belongs to the triangle (a top or left edge), else 1, so that a
    // sample is inside when every edge function is at least its bias.
    std::array<std::int64_t, 3> bias{};
    // The bounding box of the corners, in 1/16 device pixel.
    std::int64_t left{};
    std::int64_t top{};
    std::int64_t right{};
    std::int64_t bottom{};
    // Per corner: its alpha (0 to 255) and its red, green and blue as
    // linear light (0 to 65535) times its alpha.
    std::array<std::uint64_t, 3> alpha{};
    std::array<std::uint64_t, 3> red{};
    std::array<std::uint64_t, 3> green{};
    std::array<std::uint64_t, 3> blue{};
};

// What make_shaded_triangle did.
enum class ShadedTriangleMade : std::uint8_t {
    made,         // `triangle` holds it
    degenerate,   // its corners lie on one line after rounding: nothing to draw
    out_of_range, // a corner is not finite or lies beyond maximum_shaded_triangle_coordinate
};

// Samples per pixel: one at the centre, or 4 by 4 at (2i + 1) / 8 of a pixel
// across and down (both whole 1/16 pixel units).
enum class ShadedSampling : std::uint8_t { one, four_by_four };

// How a pixel's shaded samples meet the target: source over it, or replacing
// it in proportion to the covered samples (GUI.Drawing's source copy).
enum class ShadedCompositing : std::uint8_t { source_over, source_copy };

// Whole pixels [left, right) x [top, bottom) a draw may write, inside the
// target.
struct ShadedPixelBox final {
    std::int64_t left{};
    std::int64_t top{};
    std::int64_t right{};
    std::int64_t bottom{};
};

// Storage one draw reuses: the triangles crossing the current band of rows
// and, per sample of that band, the number of the triangle that owns it (its
// index plus one; 0 for none). Cleared, never released, between draws.
struct ShadedBandScratch final {
    stxlib::Vector<std::uint32_t> active;
    stxlib::Vector<std::uint32_t> owners;
};

// Whether a corner at (x, y) device pixels can be drawn: both finite and
// within maximum_shaded_triangle_coordinate of the origin.
[[nodiscard]] bool shaded_corner_in_range(double x, double y) noexcept;

// Writes into `triangle` the triangle of `corners`: rounded to 1/16 pixel,
// oriented positively, the corner first in reading order (top, then left)
// made corner 0, so a triangle given in any order or turned either way is
// the same record and shades to the same bytes. `triangle` is written only
// when the answer is `made`.
[[nodiscard]] ShadedTriangleMade make_shaded_triangle(const std::array<ShadedCorner, 3>& corners,
                                                      ShadedTriangle& triangle) noexcept;

// Fills `order`, as long as `triangles` (the caller's storage), with the
// numbers 0 .. triangles.size() - 1 sorted by the top of each triangle's
// bounding box. Writes nothing when the lengths differ.
void order_shaded_triangles(std::span<const ShadedTriangle> triangles, std::span<std::uint32_t> order) noexcept;

// Draws `triangles` (a later triangle covers an earlier one where both own a
// sample) inside `clip` into `target`. `order` is order_shaded_triangles'
// answer for them. Preconditions: `clip` lies inside the target and the
// target is no wider or taller than maximum_shaded_triangle_coordinate.
// Grows `scratch` to the triangles and to one band of samples across the
// clip before writing any pixel; false when it cannot, the target then
// unchanged.
[[nodiscard]] bool draw_shaded_triangles(std::span<const ShadedTriangle> triangles, std::span<const std::uint32_t> order,
                           ShadedPixelBox clip, ShadedSampling sampling, ShadedCompositing compositing,
                           ShadedTriangleTarget target, ShadedBandScratch& scratch) noexcept;

} // namespace gui_forms::raster
