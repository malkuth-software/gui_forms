#pragma once

// A paint group's vector mask (PaintGroupMask) drawn to a weight a pixel,
// for apply_group_effect: its shapes source-over onto a transparent layer,
// read by its mode, times each clip's union coverage and the region's.
// Coverage is the vector drawings' (vector_raster.cpp): sixteen sub-rows a
// pixel with exact horizontal coverage under each shape's rule.

#include "gui_forms/surface_material/paint_group_effect/paint_group_effect.hpp"
#include "gui_forms/types/geometry/geometry.hpp"
#include "gui_forms/types/paint_path/paint_path.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace gui_forms::detail {

// The most pixels a vector mask is drawn over (its layer then holds at most
// 2^22 × 4 floats): a larger group's mask is refused.
inline constexpr std::size_t maximum_group_mask_pixels = std::size_t{1} << 22U;

// Where the mask's bounds-local logical units land in the image: the point
// (x, y) at (left + x * scale_x, top + y * scale_y) device pixels from the
// image's top-left corner.
struct GroupMaskFrame final {
    double left{};
    double top{};
    double scale_x{1.0};
    double scale_y{1.0};

    friend bool operator==(const GroupMaskFrame& first, const GroupMaskFrame& second) noexcept {
        return first.left == second.left && first.top == second.top && first.scale_x == second.scale_x &&
               first.scale_y == second.scale_y;
    }
};

// The storage a mask is drawn in and its last weights, kept while the same
// mask (by identity), image size and frame return.
struct GroupMaskWork final {
    std::shared_ptr<const PaintGroupMask> mask{};
    std::uint32_t width{};
    std::uint32_t height{};
    GroupMaskFrame frame{};
    // One weight a pixel, 0 to 255, rows `width` apart.
    std::vector<std::uint8_t> weights{};

    std::vector<float> layer{};
    std::vector<float> coverage{};
    std::vector<float> clip{};
    std::vector<float> row{};
    std::vector<Point> points{};
    std::vector<FlattenedContour> contours{};
};

// The weights of `mask` over a `width` × `height` image placed by `frame`,
// into work.weights (reused when unchanged). False, with the weights
// cleared, when the mask is invalid or the image exceeds
// maximum_group_mask_pixels. Throws std::bad_alloc when its storage cannot
// be held.
[[nodiscard]] bool draw_group_mask(const std::shared_ptr<const PaintGroupMask>& mask, std::uint32_t width,
                                   std::uint32_t height, GroupMaskFrame frame, GroupMaskWork& work);

} // namespace gui_forms::detail
