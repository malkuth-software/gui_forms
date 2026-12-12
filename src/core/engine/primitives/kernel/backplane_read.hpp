#pragma once

#include "gui_forms/types/part_raster/part_raster.hpp"
#include "gui_forms/engine/primitive_registry/primitive_registry.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

// Reading the backplane a primitive is lent (PrimitiveTarget::backplane).
// The window lends every reader its one image (SurfaceRoot::
// engine_backplane), each at its own place in it: the destination grown by
// the margin starts at (backplane_column, backplane_row) of the image.
// That rectangle may reach past the image's edges (a part beyond the
// window); a reader then takes the nearest edge pixel. No shown pixel reads
// one: the image reaches the widest margin past the client area.

namespace gui_forms::engine_primitives {

// Where the rectangle lent at (start_column, start_row) lies in an image,
// as values: what backplane_offset reads from the image, taken once before
// a loop. The copies below store bytes or lanes, which may alias the
// raster's extent and the target, so read through them every pixel would
// load the extent, the row bytes and the start again.
struct BackplaneWindow final {
    std::int64_t start_column{};
    std::int64_t start_row{};
    std::int64_t last_column{};
    std::int64_t last_row{};
    std::size_t row_bytes{};

    // The byte offset of pixel (column, row) of the rectangle, clamped to
    // the image's edges.
    [[nodiscard]] std::size_t offset(const std::size_t column, const std::size_t row) const noexcept {
        const std::int64_t x = std::clamp(start_column + static_cast<std::int64_t>(column), std::int64_t{0}, last_column);
        const std::int64_t y = std::clamp(start_row + static_cast<std::int64_t>(row), std::int64_t{0}, last_row);
        const std::size_t at = static_cast<std::size_t>(y) * row_bytes + static_cast<std::size_t>(x) * 4U;
        return at;
    }
};

// The window of the rectangle lent at (start_column, start_row) in
// `image`, which holds at least one pixel.
[[nodiscard]] inline BackplaneWindow backplane_window(const PartRaster& image, const std::int64_t start_column,
                                                      const std::int64_t start_row) noexcept {
    const DeviceExtent extent = image.extent();
    const BackplaneWindow window{start_column, start_row, static_cast<std::int64_t>(extent.width) - 1,
                                 static_cast<std::int64_t>(extent.height) - 1, image.row_bytes()};
    return window;
}

// The byte offset in `image` of pixel (column, row) of the rectangle lent
// at (start_column, start_row), clamped to the image's edges. The image
// holds at least one pixel.
[[nodiscard]] inline std::size_t backplane_offset(const PartRaster& image, const std::int64_t start_column,
                                                  const std::int64_t start_row, const std::size_t column,
                                                  const std::size_t row) noexcept {
    const std::size_t offset = backplane_window(image, start_column, start_row).offset(column, row);
    return offset;
}

// Whether `target` lends a backplane image with at least one pixel.
[[nodiscard]] inline bool backplane_lent(const PrimitiveTarget& target) noexcept {
    if (target.backplane == nullptr) {
        return false;
    }
    const DeviceExtent extent = (*target.backplane).extent();
    return extent.width > 0U && extent.height > 0U;
}

// Whether the rectangle of `columns` × `rows` pixels lent to `target` lies
// inside its image, so that it can be read in place.
[[nodiscard]] inline bool backplane_inside(const PrimitiveTarget& target, const std::size_t columns,
                                           const std::size_t rows) noexcept {
    if (!backplane_lent(target)) {
        return false;
    }
    if (target.backplane_column < 0 || target.backplane_row < 0) {
        return false;
    }
    const DeviceExtent extent = (*target.backplane).extent();
    const std::uint64_t right = static_cast<std::uint64_t>(target.backplane_column) + columns;
    const std::uint64_t bottom = static_cast<std::uint64_t>(target.backplane_row) + rows;
    return right <= extent.width && bottom <= extent.height;
}

// Copies the `columns` × `rows` pixels lent to `target`, one element per
// byte lane (four per pixel), into `out`, rows `stride` elements apart.
// `target` lends an image (backplane_lent) and `out` holds rows × stride
// elements, stride at least columns × 4.
inline void copy_backplane_lanes(const PrimitiveTarget& target, const std::size_t columns, const std::size_t rows,
                                 const std::span<std::uint32_t> out, const std::size_t stride) noexcept {
    const PartRaster& image = *target.backplane;
    const std::span<const std::uint8_t> bytes = image.pixels();
    const BackplaneWindow window = backplane_window(image, target.backplane_column, target.backplane_row);
    for (std::size_t row = 0U; row < rows; ++row) {
        const std::size_t write = row * stride;
        for (std::size_t column = 0U; column < columns; ++column) {
            const std::size_t read = window.offset(column, row);
            const std::size_t at = write + column * 4U;
            out[at] = bytes[read];
            out[at + 1U] = bytes[read + 1U];
            out[at + 2U] = bytes[read + 2U];
            out[at + 3U] = bytes[read + 3U];
        }
    }
}

// As copy_backplane_lanes, into bytes.
inline void copy_backplane_bytes(const PrimitiveTarget& target, const std::size_t columns, const std::size_t rows,
                                 const std::span<std::uint8_t> out, const std::size_t stride) noexcept {
    const PartRaster& image = *target.backplane;
    const std::span<const std::uint8_t> bytes = image.pixels();
    const BackplaneWindow window = backplane_window(image, target.backplane_column, target.backplane_row);
    for (std::size_t row = 0U; row < rows; ++row) {
        const std::size_t write = row * stride;
        for (std::size_t column = 0U; column < columns; ++column) {
            const std::size_t read = window.offset(column, row);
            const std::size_t at = write + column * 4U;
            out[at] = bytes[read];
            out[at + 1U] = bytes[read + 1U];
            out[at + 2U] = bytes[read + 2U];
            out[at + 3U] = bytes[read + 3U];
        }
    }
}

} // namespace gui_forms::engine_primitives
