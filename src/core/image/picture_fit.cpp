#include "picture_fit.hpp"
#include "png_pixels.hpp"

#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <new>
#include <stdexcept>
#include <span>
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

// Four bytes a pixel: premultiplied BGRA8 throughout.
constexpr std::size_t pixel_bytes = 4U;
// The largest side a fitted decode makes (registry limits bound it further).
constexpr std::uint32_t maximum_fit_side = 32768U;
// The bilinear weights' resolution: 8 bits a weight, so a weight product
// fits 16 bits and the four-tap sum of a byte channel fits 32.
constexpr std::uint32_t weight_one = 256U;

// `length` scaled by `scale`, rounded, within [1, limit].
std::uint32_t scaled_side(const std::uint32_t length, const double scale, const std::uint32_t limit) noexcept {
    const double scaled = std::round(static_cast<double>(length) * scale);
    const double kept = std::clamp(scaled, 1.0, static_cast<double>(limit));
    const std::uint32_t side = static_cast<std::uint32_t>(kept);
    return side;
}

// A premultiplied BGRA8 image: `width` x `height`, rows `row_bytes` apart
// from the first byte of `bytes`. Borrowed views of the decode and of the
// halved copies; the vectors outlive every view of them.
struct PixelRows final {
    std::span<const std::byte> bytes{};
    std::uint32_t width{};
    std::uint32_t height{};
    std::size_t row_bytes{};
};

// The one place this file computes a position: row `y` of an image whose
// rows are `row_bytes` apart in `bytes`, `width` pixels long, and pixel `x`
// of such a row, its four channel bytes. Every read and write below goes
// through these two.
template <class Byte>
[[nodiscard]] std::span<Byte> pixel_row(const std::span<Byte> bytes GUI_FORMS_LIFETIMEBOUND,
                                        const std::size_t row_bytes, const std::uint32_t width,
                                        const std::uint32_t y) noexcept {
    const std::span<Byte> row =
        bytes.subspan(static_cast<std::size_t>(y) * row_bytes, static_cast<std::size_t>(width) * pixel_bytes);
    return row;
}

template <class Byte>
[[nodiscard]] std::span<Byte, pixel_bytes> pixel_at(const std::span<Byte> row GUI_FORMS_LIFETIMEBOUND,
                                                    const std::uint32_t x) noexcept {
    const std::span<Byte, pixel_bytes> pixel =
        row.subspan(static_cast<std::size_t>(x) * pixel_bytes).template first<pixel_bytes>();
    return pixel;
}

// lifetimebound: none, the row borrows the image source.bytes views, not source itself
[[nodiscard]] std::span<const std::byte> source_row(const PixelRows& source, const std::uint32_t y) noexcept {
    return pixel_row(source.bytes, source.row_bytes, source.width, y);
}

// Halves `source` along x when `across` and along y when `down`, each
// output pixel the rounded mean of the two (or four) it covers; an odd
// last column or row is left out (at most one source pixel in two or more
// a target pixel). Fills `halved` (reset to the result's size) and
// returns its view.
PixelRows halve(const PixelRows& source, const bool across, const bool down, std::vector<std::byte>& halved) {
    const std::uint32_t width = across ? source.width / 2U : source.width;
    const std::uint32_t height = down ? source.height / 2U : source.height;
    const std::size_t row_bytes = static_cast<std::size_t>(width) * pixel_bytes;
    halved.resize(row_bytes * static_cast<std::size_t>(height));
    const std::span<std::byte> out(halved);
    for (std::uint32_t y = 0U; y < height; ++y) {
        // The two rows (or one row twice, along a kept axis) averaged.
        const std::uint32_t top_y = down ? 2U * y : y;
        const std::span<const std::byte> top = source_row(source, top_y);
        const std::span<const std::byte> bottom = source_row(source, down ? top_y + 1U : top_y);
        const std::span<std::byte> written = pixel_row(out, row_bytes, width, y);
        for (std::uint32_t x = 0U; x < width; ++x) {
            const std::uint32_t left_x = across ? 2U * x : x;
            const std::uint32_t right_x = across ? left_x + 1U : left_x;
            const std::span<const std::byte, pixel_bytes> top_left = pixel_at(top, left_x);
            const std::span<const std::byte, pixel_bytes> top_right = pixel_at(top, right_x);
            const std::span<const std::byte, pixel_bytes> bottom_left = pixel_at(bottom, left_x);
            const std::span<const std::byte, pixel_bytes> bottom_right = pixel_at(bottom, right_x);
            const std::span<std::byte, pixel_bytes> target = pixel_at(written, x);
            for (std::size_t channel = 0U; channel < pixel_bytes; ++channel) {
                const std::uint32_t sum = std::to_integer<std::uint32_t>(top_left[channel]) +
                                          std::to_integer<std::uint32_t>(top_right[channel]) +
                                          std::to_integer<std::uint32_t>(bottom_left[channel]) +
                                          std::to_integer<std::uint32_t>(bottom_right[channel]);
                // Along a kept axis each pixel was counted twice: the mean
                // of four is still right.
                target[channel] = static_cast<std::byte>((sum + 2U) / 4U);
            }
        }
    }
    const PixelRows result{std::span<const std::byte>(halved), width, height, row_bytes};
    return result;
}

// One axis of the bilinear pass: for each of `count` target pixels, the
// two source indices its centre lies between and the second one's 8-bit
// weight. Target k's centre reads source position (k + 1/2) length / count
// - 1/2, clamped to [0, length - 1].
struct AxisTaps final {
    std::vector<std::uint32_t> near{};
    std::vector<std::uint32_t> far{};
    std::vector<std::uint32_t> weight{};
};

void fill_taps(const std::uint32_t length, const std::uint32_t count, AxisTaps& taps) {
    taps.near.assign(count, 0U);
    taps.far.assign(count, 0U);
    taps.weight.assign(count, 0U);
    const double step = static_cast<double>(length) / static_cast<double>(count);
    const double last = static_cast<double>(length - 1U);
    for (std::uint32_t target = 0U; target < count; ++target) {
        const double centre = std::clamp((static_cast<double>(target) + 0.5) * step - 0.5, 0.0, last);
        const double floor = std::floor(centre);
        const std::uint32_t near = static_cast<std::uint32_t>(floor);
        taps.near[target] = near;
        taps.far[target] = std::min(near + 1U, length - 1U);
        taps.weight[target] =
            static_cast<std::uint32_t>(std::round((centre - floor) * static_cast<double>(weight_one)));
    }
}

// `source` resampled bilinearly into `out` (`width` x `height`, packed).
// The weights are convex, so a premultiplied colour stays at most its
// alpha. Rounded once: (sum + 2^15) >> 16.
void bilinear(const PixelRows& source, const std::uint32_t width, const std::uint32_t height,
              std::span<std::byte> out) {
    AxisTaps columns{};
    AxisTaps rows{};
    fill_taps(source.width, width, columns);
    fill_taps(source.height, height, rows);
    const std::size_t out_row = static_cast<std::size_t>(width) * pixel_bytes;
    for (std::uint32_t y = 0U; y < height; ++y) {
        const std::span<const std::byte> top = source_row(source, rows.near[y]);
        const std::span<const std::byte> bottom = source_row(source, rows.far[y]);
        const std::uint32_t down = rows.weight[y];
        const std::uint32_t up = weight_one - down;
        const std::span<std::byte> written = pixel_row(out, out_row, width, y);
        for (std::uint32_t x = 0U; x < width; ++x) {
            const std::span<const std::byte, pixel_bytes> near_top = pixel_at(top, columns.near[x]);
            const std::span<const std::byte, pixel_bytes> far_top = pixel_at(top, columns.far[x]);
            const std::span<const std::byte, pixel_bytes> near_bottom = pixel_at(bottom, columns.near[x]);
            const std::span<const std::byte, pixel_bytes> far_bottom = pixel_at(bottom, columns.far[x]);
            const std::span<std::byte, pixel_bytes> target = pixel_at(written, x);
            const std::uint32_t across = columns.weight[x];
            const std::uint32_t back = weight_one - across;
            const std::uint32_t top_left = back * up;
            const std::uint32_t top_right = across * up;
            const std::uint32_t bottom_left = back * down;
            const std::uint32_t bottom_right = across * down;
            for (std::size_t channel = 0U; channel < pixel_bytes; ++channel) {
                const std::uint32_t sum = std::to_integer<std::uint32_t>(near_top[channel]) * top_left +
                                          std::to_integer<std::uint32_t>(far_top[channel]) * top_right +
                                          std::to_integer<std::uint32_t>(near_bottom[channel]) * bottom_left +
                                          std::to_integer<std::uint32_t>(far_bottom[channel]) * bottom_right;
                target[channel] = static_cast<std::byte>((sum + 32768U) >> 16U);
            }
        }
    }
}

// `crop` taken to the plan's size: halved while an axis still reduces by
// 2:1 or more, then one bilinear pass (or a copy, where the size already
// matches). Fills `out` (the plan's packed pixels).
void resample(const PixelRows& crop, const PictureFitPlan& plan, std::span<std::byte> out) {
    std::vector<std::byte> first{};
    std::vector<std::byte> second{};
    PixelRows level = crop;
    bool into_first = true;
    for (;;) {
        const bool across = level.width >= 2U * plan.width;
        const bool down = level.height >= 2U * plan.height;
        if (!across && !down) {
            break;
        }
        // Two buffers in turn: the level read is never the one written.
        level = halve(level, across, down, into_first ? first : second);
        into_first = !into_first;
    }
    if (level.width == plan.width && level.height == plan.height) {
        const std::size_t out_row = static_cast<std::size_t>(plan.width) * pixel_bytes;
        for (std::uint32_t y = 0U; y < plan.height; ++y) {
            const std::span<const std::byte> row = source_row(level, y);
            const std::span<std::byte> written = pixel_row(out, out_row, plan.width, y);
            std::copy(row.begin(), row.end(), written.begin());
        }
        return;
    }
    bilinear(level, plan.width, plan.height, out);
}

// The decode into premultiplied BGRA at the source's own size, into
// `pixels` (reset to it).
ImageResourceError decode_whole(std::span<const std::byte> encoded, const std::uint32_t width,
                                const std::uint32_t height, std::vector<std::byte>& pixels) {
    image::PngPixelRequest request{};
    request.limits = image::png_limits_for_image(width, height, encoded.size());
    request.target = {image::PixelOrder::bgra, image::PixelAlpha::premultiplied};
    request.purpose = image::PngPixelPurpose::resource;
    const std::size_t row_bytes = static_cast<std::size_t>(width) * pixel_bytes;
    pixels.resize(row_bytes * static_cast<std::size_t>(height));
    image::PngPixelDecoder decoder{};
    const image::PngPixelResult decoded = decoder.decode(encoded, request, pixels, row_bytes);
    ImageResourceError error = picture_decode_error(decoded.error);
    if (error == ImageResourceError::none && (decoded.width != width || decoded.height != height)) {
        error = ImageResourceError::truncated_chunk;
    }
    return error;
}

// `plan` (the whole source, uncropped) drawn to the box's own size.
PictureFitPlan stretched(PictureFitPlan plan, const PictureFitTarget& target) noexcept {
    plan.width = target.width;
    plan.height = target.height;
    return plan;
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
        return stretched(plan, target);
    }
    // A value outside the enumeration: stretched, as stretch is.
    return stretched(plan, target);
}

bool usable_fit_target(const PictureFitTarget& target, const ImageRegistryLimits& limits) noexcept {
    const std::uint64_t pixels = static_cast<std::uint64_t>(target.width) * static_cast<std::uint64_t>(target.height);
    const bool usable = target.width >= 1U && target.height >= 1U && target.width <= maximum_fit_side &&
                        target.height <= maximum_fit_side && target.width <= limits.maximum_width &&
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
        if (unscaled) {
            result.error = decode_whole(encoded, width, height, result.pixels);
        } else {
            std::vector<std::byte> decoded{};
            result.error = decode_whole(encoded, width, height, decoded);
            if (result.error == ImageResourceError::none) {
                const std::size_t row_bytes = static_cast<std::size_t>(width) * pixel_bytes;
                const std::size_t crop_offset = static_cast<std::size_t>(plan.crop_y) * row_bytes +
                                                static_cast<std::size_t>(plan.crop_x) * pixel_bytes;
                const PixelRows crop{std::span<const std::byte>(decoded).subspan(crop_offset), plan.crop_width,
                                     plan.crop_height, row_bytes};
                result.pixels.resize(static_cast<std::size_t>(plan.width) * static_cast<std::size_t>(plan.height) *
                                     pixel_bytes);
                resample(crop, plan, result.pixels);
            }
        }
    } catch (const std::bad_alloc&) {
        result.error = ImageResourceError::allocation_failed;
    } catch (const std::length_error&) {
        // Rows past what a vector can hold: no limit admits them.
        result.error = ImageResourceError::dimension_limit_exceeded;
    }
    if (result.error != ImageResourceError::none) {
        result.pixels = std::vector<std::byte>();
        return result;
    }
    result.width = plan.width;
    result.height = plan.height;
    return result;
}

} // namespace gui_forms::detail
