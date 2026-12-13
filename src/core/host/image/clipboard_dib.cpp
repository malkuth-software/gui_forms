#include "clipboard_dib.hpp"
#include "host_image_pixels.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace gui_forms::detail {
namespace {
std::uint32_t u32(std::span<const std::byte> bytes, std::size_t offset) noexcept {
    std::uint32_t value = 0;
    for (std::uint32_t index = 0; index < 4; ++index) {
        value |= std::to_integer<std::uint32_t>(bytes[offset + index]) << (8U * index);
    }
    return value;
}
std::uint16_t u16(std::span<const std::byte> bytes, std::size_t offset) noexcept {
    return static_cast<std::uint16_t>(std::to_integer<std::uint32_t>(bytes[offset]) |
        (std::to_integer<std::uint32_t>(bytes[offset + 1]) << 8U));
}
void put32(std::span<std::byte> bytes, std::size_t offset, std::uint32_t value) noexcept {
    for (std::uint32_t index = 0; index < 4; ++index) {
        bytes[offset + index] = static_cast<std::byte>(value >> (8U * index));
    }
}
bool byte_mask(std::uint32_t mask) noexcept {
    return mask == 0x000000ffU || mask == 0x0000ff00U || mask == 0x00ff0000U || mask == 0xff000000U;
}
std::uint32_t shift_for(std::uint32_t mask) noexcept {
    std::uint32_t shift = 0;
    while ((mask & 255U) == 0U && shift < 24U) { mask >>= 8U; shift += 8U; }
    return shift;
}
}
std::vector<std::byte> encode_clipboard_dib(HostImageView image) {
    if (validate_host_image(image) != HostImageError::none) {
        throw std::invalid_argument("invalid clipboard image");
    }
    const std::size_t stride = static_cast<std::size_t>(image.width) * 4U;
    std::vector<std::byte> bytes(124U + stride * image.height);
    put32(bytes, 0, 124U); // BITMAPV5HEADER
    put32(bytes, 4, image.width);
    put32(bytes, 8, 0U - image.height); // top-down signed height
    bytes[12] = std::byte{1};
    bytes[14] = std::byte{32};
    put32(bytes, 16, 3U); // BI_BITFIELDS
    put32(bytes, 20, static_cast<std::uint32_t>(stride * image.height));
    put32(bytes, 40, 0x00ff0000U);
    put32(bytes, 44, 0x0000ff00U);
    put32(bytes, 48, 0x000000ffU);
    put32(bytes, 52, 0xff000000U);
    put32(bytes, 56, 0x73524742U); // LCS_sRGB
    put32(bytes, 108, 4U); // LCS_GM_IMAGES
    // The masks above give BGRA memory order; a DIB's alpha is straight.
    for (std::uint32_t y = 0; y < image.height; ++y) {
        const std::span<const std::byte> source =
            image.pixels.subspan(static_cast<std::size_t>(image.row_bytes) * y, stride);
        premultiplied_bgra_to_straight_bgra(source, std::span<std::byte>(bytes).subspan(124U + stride * y, stride),
                                            image.width);
    }
    return bytes;
}
HostClipboardImageResult decode_clipboard_dib(std::span<const std::byte> bytes, std::uint64_t generation) {
    // Malformed bytes are a backend failure; an image this decoder cannot
    // represent is unsupported, and one over the pixel bound too large.
    const HostClipboardImageResult malformed = HostClipboardImageResult::failed(HostServiceError::backend_failure);
    const HostClipboardImageResult unsupported = HostClipboardImageResult::failed(HostServiceError::unsupported);
    if (bytes.size() < 40U) {
        return malformed;
    }
    const std::uint32_t header = u32(bytes, 0);
    if ((header != 40U && header != 108U && header != 124U) || bytes.size() < header) {
        return malformed;
    }
    const std::uint32_t width = u32(bytes, 4);
    const std::uint32_t signed_height = u32(bytes, 8);
    const bool top_down = (signed_height & 0x80000000U) != 0U;
    const std::uint32_t height = top_down ? 0U - signed_height : signed_height;
    if (width == 0U || width > 0x7fffffffU || height == 0U || height > 0x7fffffffU || u16(bytes, 12) != 1U) {
        return malformed;
    }
    const std::uint64_t pixel_count = static_cast<std::uint64_t>(width) * height;
    if (pixel_count > HostImage::maximum_pixels) {
        return HostClipboardImageResult::failed(HostServiceError::too_large);
    }
    const std::uint16_t bits = u16(bytes, 14);
    const std::uint32_t compression = u32(bytes, 16);
    std::size_t start = header;
    std::uint32_t masks[4]{0x00ff0000U, 0x0000ff00U, 0x000000ffU, 0U};
    if ((bits != 24U && bits != 32U) || (compression != 0U && compression != 3U) ||
        (bits == 24U && compression != 0U)) {
        return unsupported;
    }
    if (header >= 108U) {
        const std::uint32_t color_space = u32(bytes, 56);
        if (color_space != 0x73524742U && color_space != 0x57696e20U) {
            return unsupported;
        }
    }
    if (compression == 3U) {
        if (header == 40U) {
            if (bytes.size() < 52U) {
                return malformed;
            }
            start += 12U;
        }
        for (std::size_t index = 0; index < 3U; ++index) {
            masks[index] = u32(bytes, 40U + index * 4U);
        }
        if (header >= 108U) {
            masks[3] = u32(bytes, 52);
        }
        std::uint32_t occupied = 0U;
        for (std::size_t index = 0; index < 4U; ++index) {
            if (index == 3U && masks[index] == 0U) {
                continue;
            }
            if (!byte_mask(masks[index]) || (occupied & masks[index]) != 0U) {
                return unsupported;
            }
            occupied |= masks[index];
        }
    }
    const std::uint32_t palette = u32(bytes, 32);
    if (palette > 256U || palette * 4U > bytes.size() - start) {
        return malformed;
    }
    start += palette * 4U;
    const std::uint64_t stride = ((static_cast<std::uint64_t>(width) * bits + 31U) / 32U) * 4U;
    if (stride * height > bytes.size() - start) {
        return malformed;
    }
    HostImage image{};
    image.width = width;
    image.height = height;
    image.row_bytes = static_cast<std::uint64_t>(width) * 4U;
    image.pixels.resize(static_cast<std::size_t>(pixel_count * 4U));
    // A bottom-up DIB stores the image's last row first: its rows are walked
    // from the end of the pixel data backwards. stride * height fits the
    // bytes (checked above), so both walks stay inside them.
    const std::ptrdiff_t row_step = static_cast<std::ptrdiff_t>(stride);
    const std::ptrdiff_t source_step = top_down ? row_step : -row_step;
    const std::byte* const first_source_row =
        bytes.data() + start + (top_down ? 0U : static_cast<std::size_t>(stride) * (height - 1U));
    if (bits == 24U) {
        for (std::uint32_t y = 0; y < height; ++y) {
            const std::byte* source = first_source_row + source_step * static_cast<std::ptrdiff_t>(y);
            std::byte* target = image.pixels.data() + static_cast<std::size_t>(image.row_bytes) * y;
            for (std::uint32_t x = 0; x < width; ++x) {
                const std::size_t dest = static_cast<std::size_t>(x) * 4U;
                const std::size_t offset = static_cast<std::size_t>(x) * 3U;
                target[dest] = source[offset]; target[dest + 1U] = source[offset + 1U];
                target[dest + 2U] = source[offset + 2U]; target[dest + 3U] = std::byte{255};
            }
        }
        return HostClipboardImageResult::image_read(std::move(image), generation);
    }
    // 32 bits: every mask is one whole byte of the pixel (checked above), read
    // at its shift. Without an alpha mask the alpha reads as zero and the
    // fill makes it opaque. The DIB's straight red, green and blue are
    // premultiplied into the host image's blue, green, red order.
    std::uint32_t shifts[4]{};
    for (std::size_t channel = 0; channel < 4U; ++channel) {
        shifts[channel] = shift_for(masks[channel]);
    }
    const std::byte alpha_fill = masks[3] == 0U ? std::byte{255} : std::byte{0};
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::byte* source = first_source_row + source_step * static_cast<std::ptrdiff_t>(y);
        std::byte* target = image.pixels.data() + static_cast<std::size_t>(image.row_bytes) * y;
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::size_t dest = static_cast<std::size_t>(x) * 4U;
            const std::uint32_t pixel = u32({source + dest, 4U}, 0);
            const std::uint8_t alpha =
                static_cast<std::uint8_t>(((pixel & masks[3]) >> shifts[3]) | std::to_integer<std::uint32_t>(alpha_fill));
            for (std::size_t channel = 0; channel < 3U; ++channel) {
                const std::uint8_t straight = static_cast<std::uint8_t>((pixel & masks[channel]) >> shifts[channel]);
                target[dest + 2U - channel] = std::byte{premultiplied_channel(straight, alpha)};
            }
            target[dest + 3U] = std::byte{alpha};
        }
    }
    return HostClipboardImageResult::image_read(std::move(image), generation);
}
} // namespace gui_forms::detail
