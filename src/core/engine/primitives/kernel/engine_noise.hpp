#pragma once

#include <cmath>
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include <cstdint>

// The texture generators' noise (part_generator.hpp; owner, 2026-11-30:
// "perceptual sabotage" from a grain's size and from periodicity is what
// to avoid). Every value is a hash of an integer position, so nothing
// repeats: no table, no tile, no period short of 2^32 cells. A grain is set
// in logical units and evaluated at the exact device scale, as a lattice of
// cells `cell` device pixels on a side, box filtered over each device pixel,
// so it keeps its physical size on every display: at scale 2 a half-unit
// grain is the plain per-pixel hash, at scale 3 its cells are a pixel and a
// half (a pixel straddling two cells takes each by its share), and at scale
// 1 each pixel averages four cells, which is the per-pixel hash at half the
// deviation (a finer grain is fainter, as the eye sees it).
//
// Header-only and allocation-free; any thread.

namespace gui_forms::engine_noise {

// A 32-bit integer mix (a finaliser of the murmur family): every input bit
// reaches every output bit, so neighbouring positions are unrelated.
[[nodiscard]] inline std::uint32_t mix_bits(std::uint32_t value) noexcept {
    value ^= value >> 16U;
    value *= 0x7feb352dU;
    value ^= value >> 15U;
    value *= 0x846ca68bU;
    value ^= value >> 16U;
    return value;
}

// A uniform value in [0, 1) for the position (x, y) of the stream `seed`.
[[nodiscard]] inline double unit_noise(std::uint32_t x, std::uint32_t y, std::uint32_t seed) noexcept {
    const std::uint32_t row = mix_bits(y * 0x85ebca77U + seed * 0x9e3779b1U);
    const std::uint32_t bits = mix_bits(x * 0xc2b2ae3dU ^ row);
    const double value = static_cast<double>(bits >> 8U) * (1.0 / 16777216.0);
    return value;
}

// The cells of a lattice of pitch `cell` (> 1 device pixel) the device
// pixel [pixel, pixel + 1) covers along one axis: the first and the share
// of the pixel it covers; the next cell covers the rest.
struct CellSpan final {
    std::uint32_t first{};
    double first_share{};
};

[[nodiscard]] inline CellSpan cell_span(std::uint32_t pixel, double cell) noexcept {
    const double start = static_cast<double>(pixel);
    const double index = std::floor(start / cell);
    const double boundary = (index + 1.0) * cell;
    CellSpan span{};
    span.first = gui_forms::detail::saturating_cast<std::uint32_t>(index);
    span.first_share = std::fmin(1.0, boundary - start);
    return span;
}

// The grain at device pixel (x, y) of the stream `seed`: uniform noise
// centred on 0 (within ±0.5) on a lattice of cells `cell` device pixels on
// a side, box filtered over the pixel. A cell of a pixel or less reads the
// pixel's own hash scaled by the cell's side, the deviation the pixel's
// average of 1 / cell² cells has. A non-positive or non-finite cell reads
// as one pixel.
[[nodiscard]] inline double lattice_grain(std::uint32_t x, std::uint32_t y, double cell, std::uint32_t seed) noexcept {
    const double side = std::isfinite(cell) && cell > 0.0 ? cell : 1.0;
    if (!(side > 1.0)) {
        const double fine = (unit_noise(x, y, seed) - 0.5) * side;
        return fine;
    }
    const CellSpan across = cell_span(x, side);
    const CellSpan down = cell_span(y, side);
    const double left = across.first_share;
    const double top = down.first_share;
    const double upper = unit_noise(across.first, down.first, seed) * left +
                         unit_noise(across.first + 1U, down.first, seed) * (1.0 - left);
    const double lower = unit_noise(across.first, down.first + 1U, seed) * left +
                         unit_noise(across.first + 1U, down.first + 1U, seed) * (1.0 - left);
    const double value = upper * top + lower * (1.0 - top) - 0.5;
    return value;
}

} // namespace gui_forms::engine_noise
