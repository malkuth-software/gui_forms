#include "../collections/array.hpp"
#include "png_scale.hpp"

#include "stx_zlib/checksum.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace gui_forms::image {

namespace {

constexpr stx::Array<std::uint8_t, 8> png_signature{0x89U, 0x50U, 0x4EU, 0x47U, 0x0DU, 0x0AU, 0x1AU, 0x0AU};
constexpr double metres_per_inch = 0.0254;
// The signature, then IHDR: length, type, 13 bytes, CRC.
constexpr std::size_t ihdr_end = 8U + 4U + 4U + 13U + 4U;
constexpr std::size_t phys_data_length = 9U;
constexpr std::size_t phys_chunk_length = 4U + 4U + phys_data_length + 4U;

void put_u32(std::array<std::byte, phys_chunk_length>& chunk, std::size_t at, std::uint32_t value) noexcept {
    chunk[at] = static_cast<std::byte>((value >> 24U) & 0xFFU);
    chunk[at + 1U] = static_cast<std::byte>((value >> 16U) & 0xFFU);
    chunk[at + 2U] = static_cast<std::byte>((value >> 8U) & 0xFFU);
    chunk[at + 3U] = static_cast<std::byte>(value & 0xFFU);
}

bool starts_with_ihdr(const std::vector<std::byte>& png) noexcept {
    if (png.size() < ihdr_end) {
        return false;
    }
    std::size_t next_png_signature_position = 0;
    for (const std::uint8_t& png_signature_item : png_signature.view()) {
        const std::size_t index = next_png_signature_position;
        ++next_png_signature_position;
        if (std::to_integer<std::uint8_t>(png[index]) != png_signature_item) {
            return false;
        }
    }
    const bool ihdr = png[12] == std::byte{'I'} && png[13] == std::byte{'H'} && png[14] == std::byte{'D'} &&
                      png[15] == std::byte{'R'};
    return ihdr;
}

// Whether a chunk of type pHYs follows IHDR anywhere before IDAT.
bool declares_density(const std::vector<std::byte>& png) noexcept {
    std::size_t offset = ihdr_end;
    while (offset + 8U <= png.size()) {
        const std::uint32_t length = (std::to_integer<std::uint32_t>(png[offset]) << 24U) |
                                     (std::to_integer<std::uint32_t>(png[offset + 1U]) << 16U) |
                                     (std::to_integer<std::uint32_t>(png[offset + 2U]) << 8U) |
                                     std::to_integer<std::uint32_t>(png[offset + 3U]);
        const bool phys = png[offset + 4U] == std::byte{'p'} && png[offset + 5U] == std::byte{'H'} &&
                          png[offset + 6U] == std::byte{'Y'} && png[offset + 7U] == std::byte{'s'};
        if (phys) {
            return true;
        }
        const bool idat = png[offset + 4U] == std::byte{'I'} && png[offset + 5U] == std::byte{'D'} &&
                          png[offset + 6U] == std::byte{'A'} && png[offset + 7U] == std::byte{'T'};
        if (idat) {
            return false;
        }
        offset = offset + 12U + static_cast<std::size_t>(length);
    }
    return false;
}

} // namespace

bool mark_png_scale(std::vector<std::byte>& png, double scale) {
    if (!std::isfinite(scale) || !(scale > 0.0)) {
        return false;
    }
    if (!starts_with_ihdr(png) || declares_density(png)) {
        return false;
    }
    const double per_metre = std::round(png_points_per_inch * scale / metres_per_inch);
    if (!(per_metre >= 1.0) || per_metre > 4294967295.0) {
        return false;
    }
    const std::uint32_t density = static_cast<std::uint32_t>(per_metre);
    std::array<std::byte, phys_chunk_length> chunk{};
    put_u32(chunk, 0U, static_cast<std::uint32_t>(phys_data_length));
    chunk[4] = std::byte{'p'};
    chunk[5] = std::byte{'H'};
    chunk[6] = std::byte{'Y'};
    chunk[7] = std::byte{'s'};
    put_u32(chunk, 8U, density);
    put_u32(chunk, 12U, density);
    // Unit 1: the metre.
    chunk[16] = std::byte{1};
    // The CRC covers the type and the data.
    const std::span<const std::byte> covered(chunk.data() + 4U, 4U + phys_data_length);
    put_u32(chunk, 17U, stx_zlib::crc32(covered));
    png.insert(png.begin() + static_cast<std::ptrdiff_t>(ihdr_end), chunk.begin(), chunk.end());
    return true;
}

} // namespace gui_forms::image
