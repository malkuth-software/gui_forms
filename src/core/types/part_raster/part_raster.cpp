#include "../../collections/array.hpp"
#include "gui_forms/types/part_raster/part_raster.hpp"
#include "part_raster_assembly.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <span>
#include <stdexcept>
#include <utility>

namespace gui_forms {
namespace detail {
namespace {

// Which reference pixel shows at destination `index` along an axis of
// `length` pixels assembled from a reference of `reference_length`: within
// the repeated span, the run of `period` pixels from `start` repeats (a
// period of 0 is read as 1).
std::uint32_t reference_index(std::uint32_t index, const PartRasterSliceAxis& axis, std::uint32_t length,
                              std::uint32_t reference_length) noexcept {
    if (!axis.sliced || index < axis.start) {
        return index;
    }
    if (index >= length - axis.end) {
        return index - (length - reference_length);
    }
    const std::uint32_t period = axis.period > 1U ? axis.period : 1U;
    const std::uint32_t repeated = axis.start + (index - axis.start) % period;
    return repeated;
}

// Whether `axis` fits a reference of `reference_length` assembled to
// `length`: a kept axis is the reference's length; a sliced one keeps its
// start and end within both and the repeated run within the reference.
bool axis_fits(const PartRasterSliceAxis& axis, std::uint32_t reference_length, std::uint32_t length) noexcept {
    if (!axis.sliced) {
        return length == reference_length;
    }
    const std::uint64_t period = axis.period > 1U ? axis.period : 1U;
    const std::uint64_t kept = static_cast<std::uint64_t>(axis.start) + axis.end;
    const bool fits = kept <= length && kept + period <= reference_length;
    return fits;
}

// [low, high) of the reference along `axis`, as the destination pixels
// assembled from it along an axis of `length` from a reference of
// `reference_length`: covering (every destination pixel read from inside
// it is inside the answer) or contained (every destination pixel of the
// answer is read from inside it).
struct AxisSpan final {
    std::uint32_t low{};
    std::uint32_t high{};
};

AxisSpan covering_span(AxisSpan span, const PartRasterSliceAxis& axis, std::uint32_t length,
                       std::uint32_t reference_length) noexcept {
    if (!axis.sliced || span.low >= span.high) {
        return span;
    }
    const std::uint32_t grown = length - reference_length;
    const std::uint32_t centre_end = reference_length - axis.end;
    AxisSpan mapped{};
    mapped.low = span.low < axis.start ? span.low : span.low < centre_end ? axis.start : span.low + grown;
    mapped.high = span.high <= axis.start ? span.high : span.high <= centre_end ? length - axis.end : span.high + grown;
    return mapped;
}

AxisSpan contained_span(AxisSpan span, const PartRasterSliceAxis& axis, std::uint32_t length,
                        std::uint32_t reference_length) noexcept {
    if (!axis.sliced || span.low >= span.high) {
        return span;
    }
    const std::uint32_t grown = length - reference_length;
    const std::uint32_t centre_end = reference_length - axis.end;
    // Wholly in the first run, or wholly in the last: moved as it is.
    if (span.high <= axis.start) {
        return span;
    }
    if (span.low >= centre_end) {
        return AxisSpan{span.low + grown, span.high + grown};
    }
    // Across the repeated run: the whole repeated span is read from it.
    const std::uint32_t period = axis.period > 1U ? axis.period : 1U;
    if (span.low <= axis.start && span.high >= axis.start + period) {
        const std::uint32_t high = span.high >= centre_end ? span.high + grown : length - axis.end;
        return AxisSpan{span.low, high};
    }
    return AxisSpan{};
}

} // namespace

void assemble_part_raster(const PartRaster& reference, const PartRasterSlices& slices,
                          const PartRasterView& destination) noexcept {
    const DeviceExtent from = reference.extent();
    const DeviceExtent to = destination.extent;
    const BorrowedSpan<std::uint8_t> source = reference.pixels();
    const std::size_t pixel = part_raster_bytes_per_pixel;
    const std::size_t row_length = static_cast<std::size_t>(to.width) * pixel;
    const PartRasterSliceAxis across = slices.across;
    const std::size_t start_bytes = static_cast<std::size_t>(across.start) * pixel;
    const std::size_t end_bytes = static_cast<std::size_t>(across.end) * pixel;
    const std::size_t run_bytes = static_cast<std::size_t>(across.period > 1U ? across.period : 1U) * pixel;
    for (std::uint32_t row = 0U; row < to.height; ++row) {
        const std::uint32_t source_row = reference_index(row, slices.down, to.height, from.height);
        const std::uint8_t* const from_row = source.data() + static_cast<std::size_t>(source_row) * reference.row_bytes();
        std::uint8_t* const to_row = destination.pixels.data() + static_cast<std::size_t>(row) * destination.row_bytes;
        if (!across.sliced) {
            std::memcpy(to_row, from_row, row_length);
            continue;
        }
        std::memcpy(to_row, from_row, start_bytes);
        // The run from `start`, one pixel or a dither period, repeated.
        const std::uint8_t* const centre = from_row + start_bytes;
        std::size_t phase = 0U;
        for (std::size_t offset = start_bytes; offset < row_length - end_bytes; offset += pixel) {
            std::memcpy(to_row + offset, centre + phase, pixel);
            phase = phase + pixel;
            if (phase == run_bytes) {
                phase = 0U;
            }
        }
        const std::size_t from_end = static_cast<std::size_t>(from.width) * pixel - end_bytes;
        std::memcpy(to_row + (row_length - end_bytes), from_row + from_end, end_bytes);
    }
}

} // namespace detail

PartRaster::PartRaster(const DeviceExtent extent, const DeviceScale scale)
    : extent_(extent), row_bytes_(static_cast<std::size_t>(extent.width) * part_raster_bytes_per_pixel),
      scale_(scale) {
    // Both sides are at most maximum_part_raster_side, so the product stays
    // far inside std::size_t (engine_types.hpp).
    const std::size_t size = row_bytes_ * static_cast<std::size_t>(extent.height);
    pixels_.assign(size, std::uint8_t{0});
    held_bytes_ = size;
}

PartRaster::PartRaster(std::shared_ptr<const PartRaster> reference, const PartRasterSlices slices,
                       const DeviceExtent extent)
    : reference_(std::move(reference)), slices_(slices), extent_(extent),
      row_bytes_(static_cast<std::size_t>(extent.width) * part_raster_bytes_per_pixel) {
    const PartRaster& source = *reference_;
    scale_ = source.scale();
    // Every pixel is one of the reference's: opaque when the reference is.
    opaque_ = source.opaque();
    opaque_interior_ = PartRasterInterior{};
    const PartRasterInterior held = source.opaque_interior();
    const DeviceExtent from = source.extent();
    const detail::AxisSpan across = detail::contained_span(detail::AxisSpan{held.left, held.right}, slices.across,
                                                           extent.width, from.width);
    const detail::AxisSpan down = detail::contained_span(detail::AxisSpan{held.top, held.bottom}, slices.down,
                                                         extent.height, from.height);
    if (across.low < across.high && down.low < down.high) {
        opaque_interior_ = PartRasterInterior{across.low, down.low, across.high, down.high};
    }
}

std::shared_ptr<PartRaster> PartRaster::create(const DeviceExtent extent, const DeviceScale scale) {
    if (extent.width > maximum_part_raster_side || extent.height > maximum_part_raster_side) {
        return nullptr;
    }
    if (!std::isfinite(scale.value) || scale.value < minimum_device_scale || scale.value > maximum_device_scale) {
        return nullptr;
    }
    // The constructor is private, so make_shared cannot reach it.
    std::shared_ptr<PartRaster> raster(new PartRaster(extent, scale));
    return raster;
}

std::shared_ptr<PartRaster> PartRaster::create_sliced(std::shared_ptr<const PartRaster> reference,
                                                     const PartRasterSlices slices, const DeviceExtent extent) {
    if (!reference || (*reference).sliced()) {
        return nullptr;
    }
    if (extent.width > maximum_part_raster_side || extent.height > maximum_part_raster_side) {
        return nullptr;
    }
    const DeviceExtent from = (*reference).extent();
    if (!detail::axis_fits(slices.across, from.width, extent.width) ||
        !detail::axis_fits(slices.down, from.height, extent.height)) {
        return nullptr;
    }
    // The constructor is private, so make_shared cannot reach it.
    std::shared_ptr<PartRaster> raster(new PartRaster(std::move(reference), slices, extent));
    return raster;
}

PartRasterPixels PartRaster::lease() const noexcept {
    PartRasterPixels leased{};
    if (!sliced()) {
        leased.raster = this;
        return leased;
    }
    // The assembly's one allocation: its failure is the null lease.
    std::shared_ptr<PartRaster> assembled{};
    try {
        assembled = create(extent_, scale_);
    } catch (const std::bad_alloc&) {
        return leased;
    } catch (const std::length_error&) {
        return leased;
    }
    if (!assembled) {
        return leased;
    }
    detail::assemble_part_raster(*reference_, slices_, (*assembled).view());
    (*assembled).opaque_ = opaque_;
    (*assembled).opaque_interior_ = opaque_interior_;
    leased.raster = assembled.get();
    leased.assembled = std::move(assembled);
    return leased;
}

BorrowedSpan<std::uint8_t> PartRaster::pixels() const& noexcept {
    if (sliced()) {
        // Assembled once for a reader that keeps no lease; kept from then.
        const stxlib::ScopedLock lock(assembly_mutex_);
        if (!assembled_) {
            const std::size_t size = row_bytes_ * static_cast<std::size_t>(extent_.height);
            // The assembly's one allocation: its failure lends nothing.
            try {
                pixels_.assign(size, std::uint8_t{0});
            } catch (const std::bad_alloc&) {
                pixels_.clear();
                return BorrowedSpan<std::uint8_t>{};
            } catch (const std::length_error&) {
                pixels_.clear();
                return BorrowedSpan<std::uint8_t>{};
            }
            const PartRasterView destination{std::span<std::uint8_t>(pixels_.data(), pixels_.size()), extent_,
                                             row_bytes_};
            detail::assemble_part_raster(*reference_, slices_, destination);
            assembled_ = true;
        }
    }
    return detail::lend_view(pixels_);
}

PartRasterInterior PartRaster::covering(const PartRasterInterior reference_rect) const noexcept {
    if (!sliced()) {
        return reference_rect;
    }
    const DeviceExtent from = (*reference_).extent();
    const detail::AxisSpan across = detail::covering_span(detail::AxisSpan{reference_rect.left, reference_rect.right},
                                                          slices_.across, extent_.width, from.width);
    const detail::AxisSpan down = detail::covering_span(detail::AxisSpan{reference_rect.top, reference_rect.bottom},
                                                        slices_.down, extent_.height, from.height);
    const PartRasterInterior mapped{across.low, down.low, across.high, down.high};
    return mapped;
}

PartRasterView PartRaster::view() noexcept {
    if (sliced()) {
        return PartRasterView{};
    }
    opaque_ = false;
    content_digest_known_ = false;
    opaque_interior_ = PartRasterInterior{};
    const PartRasterView borrowed{std::span<std::uint8_t>(pixels_.data(), pixels_.size()), extent_, row_bytes_};
    return borrowed;
}

void PartRaster::record_opacity() noexcept {
    // A sliced raster's opacity is its reference's, kept at creation.
    if (sliced()) {
        return;
    }
    // The AND of every alpha byte (the fourth of each BGRA pixel); an empty
    // raster has no pixel that is not opaque, but nothing to copy either.
    std::uint8_t every = 255U;
    for (std::size_t offset = 3U; offset < pixels_.size(); offset += part_raster_bytes_per_pixel) {
        every = static_cast<std::uint8_t>(every & pixels_[offset]);
    }
    opaque_ = !pixels_.empty() && every == 255U;
}

std::uint64_t PartRaster::content_digest() const noexcept {
    if (content_digest_known_) {
        return content_digest_;
    }
    // FNV-1a over 64-bit words (a tail of fewer than eight bytes taken
    // byte by byte), seeded with the extent and the scale's bits.
    constexpr std::uint64_t prime = 1099511628211ULL;
    std::uint64_t digest = 14695981039346656037ULL;
    std::uint64_t scale_bits = 0U;
    std::memcpy(&scale_bits, &scale_.value, sizeof scale_bits);
    const stx::Array<std::uint64_t, 3> seeds{{extent_.width, extent_.height, scale_bits}};
    for (const std::uint64_t seed : seeds.view()) {
        digest = (digest ^ seed) * prime;
    }
    // A sliced raster: its reference's digest and its slices, no pixels.
    if (sliced()) {
        const stx::Array<std::uint64_t, 9> parts{{(*reference_).content_digest(),
                                                  static_cast<std::uint64_t>(slices_.across.sliced),
                                                  slices_.across.start, slices_.across.end, slices_.across.period,
                                                  static_cast<std::uint64_t>(slices_.down.sliced), slices_.down.start,
                                                  slices_.down.end, slices_.down.period}};
        for (const std::uint64_t part : parts.view()) {
            digest = (digest ^ part) * prime;
        }
        content_digest_ = digest;
        content_digest_known_ = true;
        return digest;
    }
    std::span<const std::uint8_t> rest(pixels_.data(), pixels_.size());
    while (rest.size() >= sizeof(std::uint64_t)) {
        std::uint64_t value = 0U;
        std::memcpy(&value, rest.data(), sizeof value);
        digest = (digest ^ value) * prime;
        rest = rest.subspan(sizeof value);
    }
    for (const std::uint8_t byte : rest) {
        digest = (digest ^ byte) * prime;
    }
    content_digest_ = digest;
    content_digest_known_ = true;
    return digest;
}

void PartRaster::record_opaque_interior(const PartRasterInterior interior) noexcept {
    // A sliced raster's interior is its reference's, mapped at creation.
    if (sliced()) {
        return;
    }
    opaque_interior_ = PartRasterInterior{};
    const bool inside = interior.left < interior.right && interior.top < interior.bottom &&
                        interior.right <= extent_.width && interior.bottom <= extent_.height;
    if (!inside) {
        return;
    }
    const std::size_t first = static_cast<std::size_t>(interior.left) * part_raster_bytes_per_pixel + 3U;
    const std::size_t end = static_cast<std::size_t>(interior.right) * part_raster_bytes_per_pixel;
    const std::span<const std::uint8_t> pixels(pixels_.data(), pixels_.size());
    for (std::uint32_t y = interior.top; y < interior.bottom; ++y) {
        // The row's bytes from its first alpha to the interior's right edge.
        const std::span<const std::uint8_t> alphas =
            pixels.subspan(static_cast<std::size_t>(y) * row_bytes_ + first, end - first);
        // The AND of the row's alpha bytes: no exit inside the row.
        std::uint8_t every = 255U;
        for (std::size_t offset = 0U; offset < alphas.size(); offset += part_raster_bytes_per_pixel) {
            every = static_cast<std::uint8_t>(every & alphas[offset]);
        }
        if (every != 255U) {
            return;
        }
    }
    opaque_interior_ = interior;
}

} // namespace gui_forms
