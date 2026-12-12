#include "../../collections/array.hpp"
#include "gui_forms/types/part_raster/part_raster.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace gui_forms {

PartRaster::PartRaster(const DeviceExtent extent, const DeviceScale scale)
    : extent_(extent), row_bytes_(static_cast<std::size_t>(extent.width) * part_raster_bytes_per_pixel),
      scale_(scale) {
    // Both sides are at most maximum_part_raster_side, so the product stays
    // far inside std::size_t (engine_types.hpp).
    const std::size_t size = row_bytes_ * static_cast<std::size_t>(extent.height);
    pixels_.assign(size, std::uint8_t{0});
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

PartRasterView PartRaster::view() noexcept {
    opaque_ = false;
    content_digest_known_ = false;
    opaque_interior_ = PartRasterInterior{};
    const PartRasterView borrowed{std::span<std::uint8_t>(pixels_.data(), pixels_.size()), extent_, row_bytes_};
    return borrowed;
}

void PartRaster::record_opacity() noexcept {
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
    const std::size_t size = pixels_.size();
    const std::size_t words = size / sizeof(std::uint64_t);
    for (std::size_t word = 0U; word < words; ++word) {
        std::uint64_t value = 0U;
        std::memcpy(&value, pixels_.data() + word * sizeof(std::uint64_t), sizeof value);
        digest = (digest ^ value) * prime;
    }
    for (std::size_t offset = words * sizeof(std::uint64_t); offset < size; ++offset) {
        digest = (digest ^ pixels_[offset]) * prime;
    }
    content_digest_ = digest;
    content_digest_known_ = true;
    return digest;
}

void PartRaster::record_opaque_interior(const PartRasterInterior interior) noexcept {
    opaque_interior_ = PartRasterInterior{};
    const bool inside = interior.left < interior.right && interior.top < interior.bottom &&
                        interior.right <= extent_.width && interior.bottom <= extent_.height;
    if (!inside) {
        return;
    }
    const std::size_t first = static_cast<std::size_t>(interior.left) * part_raster_bytes_per_pixel + 3U;
    const std::size_t end = static_cast<std::size_t>(interior.right) * part_raster_bytes_per_pixel;
    for (std::uint32_t y = interior.top; y < interior.bottom; ++y) {
        const std::size_t row = static_cast<std::size_t>(y) * row_bytes_;
        // The AND of the row's alpha bytes: no exit inside the row.
        std::uint8_t every = 255U;
        for (std::size_t offset = first; offset < end; offset += part_raster_bytes_per_pixel) {
            every = static_cast<std::uint8_t>(every & pixels_[row + offset]);
        }
        if (every != 255U) {
            return;
        }
    }
    opaque_interior_ = interior;
}

} // namespace gui_forms
