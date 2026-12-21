// Applying a paint group's effect: see group_effect.hpp.

#include "group_effect.hpp"

#include "../../engine/primitives/kernel/pixel_kernel.hpp"
#include "../../engine/primitives/material/material_raster.hpp"
#include "../../engine/primitives/material/material_primitive.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace gui_forms::detail {
namespace {

// The widest or tallest image the blur accepts, margins included: the
// blur's two images then stay within 4 × 2^14 × 2^14 elements of 32 bits.
constexpr std::size_t maximum_blur_side = std::size_t{1} << 14U;

// Whether `image` is whole: some pixels, rows at least a row wide, and
// every row within the span.
bool whole_image(const GroupEffectImage& image) noexcept {
    if (image.width == 0U || image.height == 0U) {
        return false;
    }
    const std::size_t row = static_cast<std::size_t>(image.width) * 4U;
    if (image.row_bytes < row) {
        return false;
    }
    if (image.pixels.size() < row) {
        return false;
    }
    // The rows before the last each take row_bytes; the last takes `row`.
    const std::size_t rows_before_last = static_cast<std::size_t>(image.height) - 1U;
    const bool fits = rows_before_last <= (image.pixels.size() - row) / image.row_bytes;
    return fits;
}

// Each pixel through the colour stages (pixel_kernel's colour_staged).
void filter_colours(const MaterialColourFilter& filter, const GroupEffectImage& image) noexcept {
    const MaterialColourMatrix& matrix = *filter;
    const MaterialColourTable* const table = filter.table();
    for (std::uint32_t y = 0U; y < image.height; ++y) {
        std::uint8_t* const row = image.pixels.data() + static_cast<std::size_t>(y) * image.row_bytes;
        for (std::uint32_t x = 0U; x < image.width; ++x) {
            std::uint8_t* const pixel = row + static_cast<std::size_t>(x) * 4U;
            const engine_primitives::Unit unit{static_cast<double>(pixel[2]) / 255.0,
                                               static_cast<double>(pixel[1]) / 255.0,
                                               static_cast<double>(pixel[0]) / 255.0,
                                               static_cast<double>(pixel[3]) / 255.0};
            const engine_primitives::Unit filtered = engine_primitives::colour_staged(matrix, table, unit);
            pixel[0] = engine_primitives::to_byte(filtered.blue);
            pixel[1] = engine_primitives::to_byte(filtered.green);
            pixel[2] = engine_primitives::to_byte(filtered.red);
            pixel[3] = engine_primitives::to_byte(filtered.alpha);
        }
    }
}

// The image blurred in place by three boxes of half width `half`: loaded
// into the work's first image inside a transparent margin of 3h on every
// side, so that the result has the image's own size.
void blur_image(engine_primitives::BoxBlurWork& work, const GroupEffectImage& image, const std::uint32_t half) {
    const std::size_t margin = static_cast<std::size_t>(half) * 3U;
    const std::size_t columns = static_cast<std::size_t>(image.width) + 2U * margin;
    const std::size_t rows = static_cast<std::size_t>(image.height) + 2U * margin;
    engine_primitives::prepare_box_blur(work, columns, rows, engine_primitives::box_blur_lanes);
    const std::size_t stride = columns * engine_primitives::box_blur_lanes;
    const std::size_t row_elements = static_cast<std::size_t>(image.width) * 4U;
    for (std::uint32_t y = 0U; y < image.height; ++y) {
        const std::uint8_t* const source = image.pixels.data() + static_cast<std::size_t>(y) * image.row_bytes;
        std::uint32_t* const loaded = work.first.data() + (static_cast<std::size_t>(y) + margin) * stride + margin * 4U;
        std::copy(source, source + row_elements, loaded);
    }
    engine_primitives::blur_three_boxes(work, columns, rows, engine_primitives::box_blur_lanes, half);
    for (std::uint32_t y = 0U; y < image.height; ++y) {
        std::uint8_t* const target = image.pixels.data() + static_cast<std::size_t>(y) * image.row_bytes;
        const std::uint32_t* const blurred = work.first.data() + static_cast<std::size_t>(y) * stride;
        for (std::size_t element = 0U; element < row_elements; ++element) {
            target[element] = static_cast<std::uint8_t>(std::min<std::uint32_t>(blurred[element], 255U));
        }
    }
}

// The mask for `effect` over the bounds, from the work's last bake when the
// effect, size and scale are the same; null when the bake is refused.
std::shared_ptr<const PartRaster> group_mask(const std::shared_ptr<const PaintGroupEffect>& effect,
                                             const GroupEffectPlacement& placement, GroupEffectWork& work) {
    const bool reusable = work.mask && work.mask_effect == effect && work.mask_size.width == placement.bounds_size.width &&
                          work.mask_size.height == placement.bounds_size.height &&
                          work.mask_scale == placement.scale.value;
    if (reusable) {
        return work.mask;
    }
    const SurfaceMaterial material = paint_group_effect_mask_material(*effect);
    std::shared_ptr<const PartRaster> baked = bake_material_raster(material, placement.bounds_size, placement.scale, 0.0);
    work.mask_effect = effect;
    work.mask_size = placement.bounds_size;
    work.mask_scale = placement.scale.value;
    work.mask = baked;
    return baked;
}

// Each pixel's channels weighted by the mask's alpha at its place: the mask
// raster's (0, 0) at the bounds' top-left, 0 beyond it.
void apply_mask(const PartRaster& mask, const GroupEffectImage& image, const GroupEffectPlacement& placement) noexcept {
    const BorrowedSpan<std::uint8_t> mask_pixels = mask.pixels();
    const DeviceExtent extent = mask.extent();
    const std::size_t mask_row_bytes = mask.row_bytes();
    // The image and the placement as values: the byte stores may alias
    // them, so read through the references every pixel would load the
    // width and the bounds again.
    std::uint8_t* const pixels = image.pixels.data();
    const std::uint32_t width = image.width;
    const std::uint32_t height = image.height;
    const std::size_t row_bytes = image.row_bytes;
    const std::int64_t bounds_left = placement.bounds_left;
    const std::int64_t bounds_top = placement.bounds_top;
    for (std::uint32_t y = 0U; y < height; ++y) {
        std::uint8_t* const row = pixels + static_cast<std::size_t>(y) * row_bytes;
        const std::int64_t mask_y = static_cast<std::int64_t>(y) - bounds_top;
        const bool row_inside = mask_y >= 0 && mask_y < static_cast<std::int64_t>(extent.height);
        for (std::uint32_t x = 0U; x < width; ++x) {
            std::uint8_t* const pixel = row + static_cast<std::size_t>(x) * 4U;
            const std::int64_t mask_x = static_cast<std::int64_t>(x) - bounds_left;
            const bool inside = row_inside && mask_x >= 0 && mask_x < static_cast<std::int64_t>(extent.width);
            std::uint32_t weight = 0U;
            if (inside) {
                const std::size_t offset =
                    static_cast<std::size_t>(mask_y) * mask_row_bytes + static_cast<std::size_t>(mask_x) * 4U + 3U;
                weight = mask_pixels[offset];
            }
            for (std::size_t lane = 0U; lane < 4U; ++lane) {
                pixel[lane] = static_cast<std::uint8_t>((pixel[lane] * weight + 127U) / 255U);
            }
        }
    }
}

// The vector mask's frame: the bounds' device rectangle where the painter
// gave one, else their whole-pixel corner at `scale`.
GroupMaskFrame vector_mask_frame(const GroupEffectPlacement& placement) noexcept {
    GroupMaskFrame frame{};
    const Rect& device = placement.device_bounds;
    const bool exact = device.width > 0.0 && device.height > 0.0 && placement.bounds_size.width > 0.0 &&
                       placement.bounds_size.height > 0.0;
    if (exact) {
        frame.left = device.x;
        frame.top = device.y;
        frame.scale_x = device.width / placement.bounds_size.width;
        frame.scale_y = device.height / placement.bounds_size.height;
        return frame;
    }
    frame.left = static_cast<double>(placement.bounds_left);
    frame.top = static_cast<double>(placement.bounds_top);
    frame.scale_x = placement.scale.value;
    frame.scale_y = placement.scale.value;
    return frame;
}

// Each pixel's channels times its vector mask weight.
void apply_weights(const std::vector<std::uint8_t>& weights, const GroupEffectImage& image) noexcept {
    // The weights' storage and the image as values: the byte stores may
    // alias the vector and the image, so read through them every pixel would
    // load the storage pointer and the width again.
    const std::uint8_t* const weight_at = weights.data();
    std::uint8_t* const pixels = image.pixels.data();
    const std::uint32_t width = image.width;
    const std::uint32_t height = image.height;
    const std::size_t row_bytes = image.row_bytes;
    for (std::uint32_t y = 0U; y < height; ++y) {
        std::uint8_t* const row = pixels + static_cast<std::size_t>(y) * row_bytes;
        const std::size_t base = static_cast<std::size_t>(y) * width;
        for (std::uint32_t x = 0U; x < width; ++x) {
            std::uint8_t* const pixel = row + static_cast<std::size_t>(x) * 4U;
            const std::uint32_t weight = weight_at[base + x];
            for (std::size_t lane = 0U; lane < 4U; ++lane) {
                pixel[lane] = static_cast<std::uint8_t>((pixel[lane] * weight + 127U) / 255U);
            }
        }
    }
}

} // namespace

GroupEffectStatus apply_group_effect(const std::shared_ptr<const PaintGroupEffect>& effect, const GroupEffectImage image,
                                     const GroupEffectPlacement placement, GroupEffectWork& work) {
    if (!effect || !valid_paint_group_effect(*effect) || !whole_image(image)) {
        return GroupEffectStatus::refused;
    }
    const PaintGroupEffect& stages = *effect;
    const MaterialDropShadow* const shadow = stages.drop_shadow.value();
    const double scale = placement.scale.value;
    if (shadow != nullptr && !(scale >= minimum_device_scale && scale <= maximum_device_scale)) {
        return GroupEffectStatus::refused;
    }
    const std::uint32_t half = engine_primitives::box_blur_half(stages.blur, scale);
    const double shadow_blur = shadow != nullptr ? (*shadow).blur_radius : 0.0;
    const std::uint32_t shadow_half = engine_primitives::box_blur_half(shadow_blur, scale);
    const std::size_t margin = static_cast<std::size_t>(std::max(half, shadow_half)) * 3U;
    const bool blur_fits = static_cast<std::size_t>(image.width) + 2U * margin <= maximum_blur_side &&
                           static_cast<std::size_t>(image.height) + 2U * margin <= maximum_blur_side;
    if ((half != 0U || shadow != nullptr) && !blur_fits) {
        return GroupEffectStatus::refused;
    }
    // The mask first, so that a refused bake leaves the image untouched.
    std::shared_ptr<const PartRaster> mask{};
    if (!stages.masks.empty()) {
        mask = group_mask(effect, placement, work);
        if (!mask) {
            return GroupEffectStatus::refused;
        }
    }
    if (stages.vector_mask) {
        const bool drawn =
            draw_group_mask(stages.vector_mask, image.width, image.height, vector_mask_frame(placement), work.vector_mask);
        if (!drawn) {
            return GroupEffectStatus::refused;
        }
    }
    if (shadow != nullptr) {
        const DeviceExtent extent{image.width, image.height};
        const PartRasterView view{image.pixels, extent, image.row_bytes};
        const std::size_t spread = static_cast<std::size_t>(std::floor(stages.shadow_spread * scale + 0.5));
        if (!engine_primitives::apply_alpha_shadow(*shadow, scale, spread, view, work.blur)) {
            return GroupEffectStatus::refused;
        }
    }
    if (stages.colour_filter) {
        filter_colours(stages.colour_filter, image);
    }
    if (half != 0U) {
        blur_image(work.blur, image, half);
    }
    if (mask) {
        apply_mask(*mask, image, placement);
    }
    if (stages.vector_mask) {
        apply_weights(work.vector_mask.weights, image);
    }
    return GroupEffectStatus::applied;
}

} // namespace gui_forms::detail
