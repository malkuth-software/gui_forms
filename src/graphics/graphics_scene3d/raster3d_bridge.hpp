#pragma once

// What GUI.Forms' two users of stx_raster3d share: the 3D plot scene
// (Plot3DScene) and the graphics engine's 3D scene (GraphicsScene3D). One
// colour conversion and one picture copy, so both put the renderer's
// premultiplied BGRA8 picture into a GUI.Forms target the same way. Private.

#include "gui_forms/types/paint_types/paint_types.hpp"
#include "gui_forms/graphics/graphics_types/graphics_types.hpp"

#include <stx_raster3d/geometry.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace gui_forms::graphics::detail {

// GUI.Forms' straight sRGB bytes as the renderer's straight sRGB floats.
[[nodiscard]] inline stx_raster3d::Color raster3d_color(Color color) noexcept {
    const stx_raster3d::Color converted{static_cast<float>(color.red) / 255.0f,
                                        static_cast<float>(color.green) / 255.0f,
                                        static_cast<float>(color.blue) / 255.0f,
                                        static_cast<float>(color.alpha) / 255.0f};
    return converted;
}

// Copies the renderer's packed picture (`width` * 4 bytes a row) into rows
// `row_bytes` apart, which may be padded. The caller checked both sizes.
inline void copy_raster3d_picture(std::span<const std::uint8_t> picture, std::size_t width, std::size_t height,
                                  void* destination, std::size_t row_bytes) noexcept {
    const std::size_t row_length = width * 4U;
    std::byte* const rows = static_cast<std::byte*>(destination);
    for (std::size_t row = 0U; row < height; ++row) {
        // index: row < height; the caller checked both sizes (height rows each).
        std::memcpy(rows + row * row_bytes, picture.data() + row * row_length, row_length);
    }
}

// Visibility selects the nearest fragment. Its alpha exposes the scene
// ground, not a second, hidden triangle. The source is premultiplied.
inline void flatten_raster3d_picture(std::span<const std::uint8_t> picture, const GraphicsTarget& target,
                                     Color ground) noexcept {
    const std::size_t width = target.width;
    for (std::size_t y = 0U; y < target.height; ++y) {
        // index: picture is the target's size, height rows of width * 4 bytes; y < height.
        const std::uint8_t* const row = picture.data() + y * width * 4U;
        // index: target.pixels holds height rows of row_bytes; y < height.
        std::byte* const destination = target.pixels.data() + y * target.row_bytes;
        for (std::size_t x = 0U; x < width; ++x) {
            const std::uint8_t* const p = row + 4U * x;
            std::byte* const q = destination + 4U * x;
            const std::uint32_t keep = 255U - p[3];
            q[0] = static_cast<std::byte>(p[0] + (keep * ground.blue + 127U) / 255U);
            q[1] = static_cast<std::byte>(p[1] + (keep * ground.green + 127U) / 255U);
            q[2] = static_cast<std::byte>(p[2] + (keep * ground.red + 127U) / 255U);
            q[3] = std::byte{255};
        }
    }
}

} // namespace gui_forms::graphics::detail
