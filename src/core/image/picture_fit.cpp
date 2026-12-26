#include "picture_fit.hpp"
#include "png_pixels.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <new>
#include <span>
#include <stxlib/conv.hpp>
#include <utility>
#include <vector>

namespace gui_forms {

PictureFitExtent fitted_picture_extent(const std::uint32_t source_width, const std::uint32_t source_height,
                                       const PictureFitTarget& target) noexcept {
    const detail::PictureFitPlan plan = detail::plan_picture_fit(source_width, source_height, target);
    const PictureFitExtent extent{plan.width, plan.height};
    return extent;
}

} // namespace gui_forms

namespace gui_forms::detail {
namespace {

// Four bytes a pixel, in both the straight decode and the fitted result.
constexpr std::size_t pixel_bytes = 4U;

// `length` scaled by `scale`, rounded, within [1, limit].
std::uint32_t scaled_side(const std::uint32_t length, const double scale, const std::uint32_t limit) noexcept {
    const double scaled = std::round(static_cast<double>(length) * scale);
    const double kept = std::clamp(scaled, 1.0, static_cast<double>(limit));
    const std::uint32_t side = static_cast<std::uint32_t>(kept);
    return side;
}

// Straight RGBA rows (`row_bytes` apart, from `first`) to packed
// premultiplied BGRA: each colour c of alpha a becomes round(c a / 255),
// exact in integers (255 is odd, so no half occurs). The rows fill
// `width` x `height` pixels of `out`.
void premultiply_rows(const std::byte* const first, const std::size_t row_bytes, const std::uint32_t width,
                      const std::uint32_t height, std::span<std::byte> out) noexcept {
    const std::size_t out_row = static_cast<std::size_t>(width) * pixel_bytes;
    for (std::uint32_t y = 0U; y < height; ++y) {
        const std::byte* const row = first + static_cast<std::size_t>(y) * row_bytes;
        std::byte* const written = out.data() + static_cast<std::size_t>(y) * out_row;
        for (std::uint32_t x = 0U; x < width; ++x) {
            const std::size_t at = static_cast<std::size_t>(x) * pixel_bytes;
            const std::uint32_t red = std::to_integer<std::uint32_t>(row[at]);
            const std::uint32_t green = std::to_integer<std::uint32_t>(row[at + 1U]);
            const std::uint32_t blue = std::to_integer<std::uint32_t>(row[at + 2U]);
            const std::uint32_t alpha = std::to_integer<std::uint32_t>(row[at + 3U]);
            written[at] = static_cast<std::byte>((blue * alpha + 127U) / 255U);
            written[at + 1U] = static_cast<std::byte>((green * alpha + 127U) / 255U);
            written[at + 2U] = static_cast<std::byte>((red * alpha + 127U) / 255U);
            written[at + 3U] = static_cast<std::byte>(alpha);
        }
    }
}

// The source column (or row) each of `count` target pixels reads when a
// side of `length` source pixels, `length` under 2, is spread or a side
// is sampled at the nearest pixel: target k reads floor((k + 1/2) length /
// count). Fills `index` (reset to `count`).
void nearest_indices(const std::uint32_t length, const std::uint32_t count, std::vector<std::uint32_t>& index) {
    index.assign(count, 0U);
    const double step = static_cast<double>(length) / static_cast<double>(count);
    const double last = static_cast<double>(length - 1U);
    for (std::uint32_t target = 0U; target < count; ++target) {
        const double centre = std::floor((static_cast<double>(target) + 0.5) * step);
        index[target] = static_cast<std::uint32_t>(std::min(centre, last));
    }
}

// The crop of `straight` (rows `row_bytes` apart) sampled at the nearest
// pixel into `fitted`'s plan size, still straight: for a crop with a side
// of one pixel, which a CONV field does not take.
void sample_nearest(const std::byte* const crop, const std::size_t row_bytes, const PictureFitPlan& plan,
                    std::span<std::byte> sampled) {
    std::vector<std::uint32_t> columns{};
    std::vector<std::uint32_t> rows{};
    nearest_indices(plan.crop_width, plan.width, columns);
    nearest_indices(plan.crop_height, plan.height, rows);
    const std::size_t out_row = static_cast<std::size_t>(plan.width) * pixel_bytes;
    for (std::uint32_t y = 0U; y < plan.height; ++y) {
        const std::byte* const row = crop + static_cast<std::size_t>(rows[y]) * row_bytes;
        std::byte* const written = sampled.data() + static_cast<std::size_t>(y) * out_row;
        for (std::uint32_t x = 0U; x < plan.width; ++x) {
            const std::byte* const pixel = row + static_cast<std::size_t>(columns[x]) * pixel_bytes;
            std::copy(pixel, pixel + pixel_bytes, written + static_cast<std::size_t>(x) * pixel_bytes);
        }
    }
}

// The crop resampled through a CONV field (canon) into `sampled`, straight
// RGBA of the plan's size. False when the engine refuses (no storage).
bool sample_through_conv(std::span<const std::byte> straight, const std::size_t crop_offset,
                         const std::size_t row_bytes, const PictureFitPlan& plan, std::span<std::byte> sampled) noexcept {
    stxlib::OperationResult<stxlib::conv::Field> made =
        stxlib::conv::Field::make(plan.crop_width, plan.crop_height, stxlib::conv::FieldOptions{});
    if (made.failed()) {
        return false;
    }
    stxlib::conv::Field field = std::move(made).take_value();
    // Raw addresses at the engine's boundary: its views take its byte type.
    const stxlib::u8* const crop = reinterpret_cast<const stxlib::u8*>(straight.data() + crop_offset);
    const stxlib::conv::Rgba8Image source{stxlib::View<stxlib::u8>(crop, straight.size() - crop_offset),
                                          plan.crop_width, plan.crop_height, row_bytes};
    if (field.compile(source).failed()) {
        return false;
    }
    stxlib::OperationResult<stxlib::conv::Workspace> workspace_made = stxlib::conv::Workspace::make();
    if (workspace_made.failed()) {
        return false;
    }
    stxlib::conv::Workspace workspace = std::move(workspace_made).take_value();
    stxlib::u8* const out = reinterpret_cast<stxlib::u8*>(sampled.data());
    const std::size_t out_row = static_cast<std::size_t>(plan.width) * pixel_bytes;
    const stxlib::conv::MutableRgba8Image destination{stxlib::MutableView<stxlib::u8>(out, sampled.size()), plan.width,
                                                      plan.height, out_row};
    const stxlib::conv::AxisMap map{plan.width, plan.height};
    const stxlib::conv::Region whole{0U, 0U, plan.width, plan.height};
    const stxlib::OperationStatus transferred =
        stxlib::conv::transfer(field, map, stxlib::conv::Mode::canon, destination, whole, workspace);
    return !transferred.failed();
}

// The decode straight into premultiplied BGRA at the source's own size:
// the fit asks for no resample.
ImageResourceError decode_unscaled(std::span<const std::byte> encoded, const std::uint32_t width,
                                   const std::uint32_t height, DecodedPicture& result) {
    image::PngPixelRequest request{};
    request.limits = image::png_limits_for_image(width, height, encoded.size());
    request.target = {image::PixelOrder::bgra, image::PixelAlpha::premultiplied};
    request.purpose = image::PngPixelPurpose::resource;
    const std::size_t row_bytes = static_cast<std::size_t>(width) * pixel_bytes;
    result.pixels.resize(row_bytes * static_cast<std::size_t>(height));
    image::PngPixelDecoder decoder{};
    const image::PngPixelResult decoded = decoder.decode(encoded, request, result.pixels, row_bytes);
    ImageResourceError error = picture_decode_error(decoded.error);
    if (error == ImageResourceError::none && (decoded.width != width || decoded.height != height)) {
        error = ImageResourceError::truncated_chunk;
    }
    return error;
}

// The decode to straight RGBA at the source's size, then the plan's crop
// resampled (or copied, where its size is the plan's) and premultiplied
// into `result`.
ImageResourceError decode_resampled(std::span<const std::byte> encoded, const std::uint32_t width,
                                    const std::uint32_t height, const PictureFitPlan& plan, DecodedPicture& result) {
    image::PngPixelRequest request{};
    request.limits = image::png_limits_for_image(width, height, encoded.size());
    request.target = {image::PixelOrder::rgba, image::PixelAlpha::straight};
    request.purpose = image::PngPixelPurpose::resource;
    const std::size_t row_bytes = static_cast<std::size_t>(width) * pixel_bytes;
    std::vector<std::byte> straight(row_bytes * static_cast<std::size_t>(height));
    {
        image::PngPixelDecoder decoder{};
        const image::PngPixelResult decoded = decoder.decode(encoded, request, straight, row_bytes);
        const ImageResourceError error = picture_decode_error(decoded.error);
        if (error != ImageResourceError::none) {
            return error;
        }
        if (decoded.width != width || decoded.height != height) {
            return ImageResourceError::truncated_chunk;
        }
        // The decoder's sample storage goes before the field is made.
    }
    const std::size_t crop_offset =
        static_cast<std::size_t>(plan.crop_y) * row_bytes + static_cast<std::size_t>(plan.crop_x) * pixel_bytes;
    const std::size_t out_bytes =
        static_cast<std::size_t>(plan.width) * static_cast<std::size_t>(plan.height) * pixel_bytes;
    result.pixels.resize(out_bytes);
    if (plan.crop_width == plan.width && plan.crop_height == plan.height) {
        premultiply_rows(straight.data() + crop_offset, row_bytes, plan.width, plan.height, result.pixels);
        return ImageResourceError::none;
    }
    std::vector<std::byte> sampled(out_bytes);
    if (plan.crop_width < 2U || plan.crop_height < 2U) {
        sample_nearest(straight.data() + crop_offset, row_bytes, plan, sampled);
    } else if (!sample_through_conv(straight, crop_offset, row_bytes, plan, sampled)) {
        return ImageResourceError::allocation_failed;
    }
    straight = {};
    const std::size_t sampled_row = static_cast<std::size_t>(plan.width) * pixel_bytes;
    premultiply_rows(sampled.data(), sampled_row, plan.width, plan.height, result.pixels);
    return ImageResourceError::none;
}

} // namespace

PictureFitPlan plan_picture_fit(const std::uint32_t source_width, const std::uint32_t source_height,
                                const PictureFitTarget& target) noexcept {
    PictureFitPlan plan{};
    if (source_width == 0U || source_height == 0U || target.width == 0U || target.height == 0U) {
        return plan;
    }
    const double across = static_cast<double>(target.width) / static_cast<double>(source_width);
    const double down = static_cast<double>(target.height) / static_cast<double>(source_height);
    plan.crop_width = source_width;
    plan.crop_height = source_height;
    switch (target.fit) {
    case PictureFit::contain: {
        const double scale = std::min(across, down);
        plan.width = scaled_side(source_width, scale, target.width);
        plan.height = scaled_side(source_height, scale, target.height);
        return plan;
    }
    case PictureFit::cover: {
        // The source rectangle at the box's aspect, as large as the source
        // allows, centred.
        const double scale = std::max(across, down);
        plan.width = target.width;
        plan.height = target.height;
        plan.crop_width = scaled_side(target.width, 1.0 / scale, source_width);
        plan.crop_height = scaled_side(target.height, 1.0 / scale, source_height);
        plan.crop_x = (source_width - plan.crop_width) / 2U;
        plan.crop_y = (source_height - plan.crop_height) / 2U;
        return plan;
    }
    case PictureFit::stretch:
        break;
    }
    // stretch, and the fallback for a value outside the enumeration.
    plan.width = target.width;
    plan.height = target.height;
    return plan;
}

bool usable_fit_target(const PictureFitTarget& target, const ImageRegistryLimits& limits) noexcept {
    const std::uint64_t pixels = static_cast<std::uint64_t>(target.width) * static_cast<std::uint64_t>(target.height);
    const bool usable = target.width >= 1U && target.height >= 1U && target.width <= stxlib::conv::max_side &&
                        target.height <= stxlib::conv::max_side && target.width <= limits.maximum_width &&
                        target.height <= limits.maximum_height && pixels <= limits.maximum_pixels &&
                        pixels * pixel_bytes <= limits.maximum_decoded_bytes_per_image;
    return usable;
}

DecodedPicture decode_fitted_picture(const std::span<const std::byte> encoded, const ImageRegistryLimits& limits,
                                     const PictureFitTarget& target) noexcept {
    DecodedPicture result{};
    if (!usable_fit_target(target, limits)) {
        result.error = ImageResourceError::dimension_limit_exceeded;
        return result;
    }
    const PngValidationResult valid = validate_png(encoded, limits);
    if (!valid) {
        result.error = valid.error;
        return result;
    }
    const std::uint32_t width = valid.metadata.width;
    const std::uint32_t height = valid.metadata.height;
    const PictureFitPlan plan = plan_picture_fit(width, height, target);
    const bool unscaled = plan.width == width && plan.height == height && plan.crop_width == width &&
                          plan.crop_height == height;
    try {
        result.error = unscaled ? decode_unscaled(encoded, width, height, result)
                                : decode_resampled(encoded, width, height, plan, result);
    } catch (const std::bad_alloc&) {
        result.error = ImageResourceError::allocation_failed;
    }
    if (result.error != ImageResourceError::none) {
        result.pixels = {};
        return result;
    }
    result.width = plan.width;
    result.height = plan.height;
    return result;
}

} // namespace gui_forms::detail
