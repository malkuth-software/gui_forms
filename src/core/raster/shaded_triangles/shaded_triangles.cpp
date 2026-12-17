// The shaded-triangle raster (shaded_triangles.hpp). The main sequence is
// draw_shaded_triangles at the end: band by band, the owner of every sample
// and each pixel's colour from its samples.
//
// Samples. A pixel has n by n samples (n is 1 or 4, chosen from the
// sampling before any loop), at (2i + 1) / 2n of a pixel across and down,
// which are whole 1/16 pixel units for both n. Corners are rounded to 1/16
// pixel too, so every edge function is an exact integer: the two triangles
// on a shared edge compute it with opposite signs exactly, and the top-left
// rule gives each sample on it to one of them (Pineda 1988; the rule of
// Direct3D and OpenGL).
//
// Shading. A pixel's samples are grouped by owning triangle. Edge functions
// are affine, so a group's summed edge functions over its count and the
// triangle's doubled area are the barycentric weights at the group's mean
// sample position; that mean colour is exact in linear light, where the
// colour is affine too. The weights are rounded to 1/65536
// (gui_forms::linear_light_weight) and the corners' premultiplied linear
// light is summed with them in integers, as interpolate_linear_light does
// for two colours.

#include "shaded_triangles.hpp"

#include "gui_forms/types/linear_light/linear_light.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace gui_forms::raster {
namespace {

constexpr std::int64_t units_per_pixel = shaded_units_per_pixel;
// Pixel rows per band: a band's owners hold rows * n * n samples per pixel
// column.
constexpr std::int64_t band_pixel_rows = 4;
// The most samples a pixel has (4 by 4).
constexpr std::size_t maximum_pixel_samples = 16U;
// The full interpolation weight, 1 in 1/65536.
constexpr std::uint64_t weight_one = linear_light_weight_one;

struct DeviceCorner final {
    std::int64_t x{};
    std::int64_t y{};
};

// (x, y) device pixels rounded to 1/16 pixel. The caller checked the range
// (shaded_corner_in_range); scaling by 16 is exact; halves round up.
[[nodiscard]] DeviceCorner device_corner(double device_x, double device_y) noexcept {
    const double scaled_x = device_x * static_cast<double>(units_per_pixel);
    const double scaled_y = device_y * static_cast<double>(units_per_pixel);
    const double rounded_x = std::floor(scaled_x + 0.5);
    const double rounded_y = std::floor(scaled_y + 0.5);
    const DeviceCorner corner{static_cast<std::int64_t>(rounded_x), static_cast<std::int64_t>(rounded_y)};
    return corner;
}

// The edge function of the edge from (from_x, from_y) to (to_x, to_y) at
// (x, y): twice the signed area of the edge and the point, positive on the
// side of a positively oriented triangle's interior.
[[nodiscard]] constexpr std::int64_t edge_value(std::int64_t from_x, std::int64_t from_y, std::int64_t to_x,
                                                std::int64_t to_y, std::int64_t x, std::int64_t y) noexcept {
    const std::int64_t across = (to_x - from_x) * (y - from_y);
    const std::int64_t down = (to_y - from_y) * (x - from_x);
    const std::int64_t value = across - down;
    return value;
}

// Edge i of `triangle` (opposite corner i) at (x, y).
[[nodiscard]] std::int64_t triangle_edge(const ShadedTriangle& triangle, std::size_t edge, std::int64_t x,
                                         std::int64_t y) noexcept {
    const std::size_t from = (edge + 1U) % 3U;
    const std::size_t to = (edge + 2U) % 3U;
    const std::int64_t value = edge_value(triangle.x[from], triangle.y[from], triangle.x[to], triangle.y[to], x, y);
    return value;
}

// The top-left rule: a sample exactly on the edge from `from` to `to` of a
// positively oriented triangle belongs to it when the edge is a left edge
// (it runs up the surface) or a top edge (horizontal, running right, the
// interior below). The same edge run the other way is neither, so of two
// triangles sharing it exactly one owns its samples. 0 owns, 1 does not.
[[nodiscard]] constexpr std::int64_t edge_bias(DeviceCorner from, DeviceCorner to) noexcept {
    const std::int64_t rise = to.y - from.y;
    const std::int64_t run = to.x - from.x;
    const bool owned = rise < 0 || (rise == 0 && run > 0);
    return owned ? 0 : 1;
}

[[nodiscard]] constexpr std::int64_t floor_divide(std::int64_t value, std::int64_t divisor) noexcept {
    const std::int64_t quotient = value / divisor;
    const bool inexact_negative = (value % divisor != 0) && (value < 0);
    return inexact_negative ? quotient - 1 : quotient;
}

[[nodiscard]] constexpr std::int64_t ceil_divide(std::int64_t value, std::int64_t divisor) noexcept {
    const std::int64_t quotient = value / divisor;
    const bool inexact_positive = (value % divisor != 0) && (value > 0);
    return inexact_positive ? quotient + 1 : quotient;
}

[[nodiscard]] std::uint8_t premultiplied(std::uint8_t channel, std::uint8_t alpha) noexcept {
    const std::uint32_t product = static_cast<std::uint32_t>(channel) * alpha;
    return static_cast<std::uint8_t>((product + 127U) / 255U);
}

// Corner `corner`'s colour terms; alpha 0 is transparent.
void assign_corner_colour(ShadedTriangle& triangle, std::size_t corner, Color color) noexcept {
    const std::uint64_t alpha = color.alpha;
    triangle.alpha[corner] = alpha;
    triangle.red[corner] = linear_light_of_srgb(color.red).value * alpha;
    triangle.green[corner] = linear_light_of_srgb(color.green).value * alpha;
    triangle.blue[corner] = linear_light_of_srgb(color.blue).value * alpha;
}

// Orders triangle numbers by the top of their bounding boxes.
struct TopsFirst final {
    std::span<const ShadedTriangle> triangles{};
    [[nodiscard]] bool operator()(std::uint32_t left, std::uint32_t right) const noexcept {
        return triangles[left].top < triangles[right].top;
    }
};

// True for a triangle wholly above `first_sample_y`, the band's first
// sample row: no later band reaches it.
struct EndsAbove final {
    std::span<const ShadedTriangle> triangles{};
    std::int64_t first_sample_y{};
    [[nodiscard]] bool operator()(std::uint32_t index) const noexcept {
        return triangles[index].bottom < first_sample_y;
    }
};

// The sample grid of one draw: samples per pixel axis, their spacing and
// offset in device units, and the clipped pixel rectangle they cover.
struct SampleGrid final {
    std::int64_t per_axis{};
    std::int64_t spacing{};
    std::int64_t offset{};
    std::int64_t left{};
    std::int64_t top{};
    std::int64_t right{};
    std::int64_t bottom{};
    // Sample columns across the clipped rectangle.
    std::int64_t columns{};
};

// One band of pixel rows of the grid: [top, bottom), and its first sample
// row's y in device units.
struct SampleBand final {
    std::int64_t top{};
    std::int64_t bottom{};
    std::int64_t rows{};
    std::int64_t first_y{};
};

// Marks the samples of `band` inside `triangle` as owned by `number`
// unless a later triangle (a larger number) owns them.
void cover_triangle(const ShadedTriangle& triangle, std::uint32_t number, const SampleGrid& grid,
                    const SampleBand& band, std::span<std::uint32_t> owners) noexcept {
    const std::int64_t first_x = grid.left * units_per_pixel + grid.offset;
    const std::int64_t first_row = std::max<std::int64_t>(0, ceil_divide(triangle.top - band.first_y, grid.spacing));
    const std::int64_t last_row = std::min(band.rows - 1, floor_divide(triangle.bottom - band.first_y, grid.spacing));
    const std::int64_t first_column = std::max<std::int64_t>(0, ceil_divide(triangle.left - first_x, grid.spacing));
    const std::int64_t last_column = std::min(grid.columns - 1, floor_divide(triangle.right - first_x, grid.spacing));
    if (first_row > last_row || first_column > last_column) {
        return;
    }
    // Each edge function falls by its rise per unit across: one sample
    // column steps it by -rise * spacing, exactly.
    std::array<std::int64_t, 3> steps{};
    for (std::size_t edge = 0U; edge < 3U; ++edge) {
        const std::size_t from = (edge + 1U) % 3U;
        const std::size_t to = (edge + 2U) % 3U;
        steps[edge] = -(triangle.y[to] - triangle.y[from]) * grid.spacing;
    }
    const std::int64_t start_x = first_x + first_column * grid.spacing;
    // The biases as locals: an owner stored in the sample loop could alias
    // the triangle, so its fields would be loaded again per sample.
    const std::int64_t bias0 = triangle.bias[0];
    const std::int64_t bias1 = triangle.bias[1];
    const std::int64_t bias2 = triangle.bias[2];
    for (std::int64_t row = first_row; row <= last_row; ++row) {
        const std::int64_t sample_y = band.first_y + row * grid.spacing;
        std::int64_t edge0 = triangle_edge(triangle, 0U, start_x, sample_y);
        std::int64_t edge1 = triangle_edge(triangle, 1U, start_x, sample_y);
        std::int64_t edge2 = triangle_edge(triangle, 2U, start_x, sample_y);
        const std::size_t row_start = static_cast<std::size_t>(row * grid.columns);
        for (std::int64_t column = first_column; column <= last_column; ++column) {
            const bool inside = edge0 >= bias0 && edge1 >= bias1 && edge2 >= bias2;
            if (inside) {
                // row and column are clipped to the band's rows and the grid's columns above.
                // index: owners holds rows * columns, and row and column are clipped to them.
                std::uint32_t& owner = owners[row_start + static_cast<std::size_t>(column)];
                owner = std::max(owner, number);
            }
            edge0 += steps[0];
            edge1 += steps[1];
            edge2 += steps[2];
        }
    }
}

// A pixel's samples owned by one triangle: their count and the sums of
// edges 1 and 2 over them (edge 0's sum is count * area minus both).
struct OwnerGroup final {
    std::uint32_t number{};
    std::uint64_t count{};
    std::int64_t edge1_sum{};
    std::int64_t edge2_sum{};
};

// A pixel's premultiplied linear light summed over its samples: alpha in
// 1/65536 of a byte step per sample, and each channel as linear light
// times that alpha.
struct PixelSums final {
    std::uint64_t covered{};
    std::uint64_t alpha{};
    std::uint64_t red{};
    std::uint64_t green{};
    std::uint64_t blue{};
};

// Adds `group`'s samples, shaded at their mean position, to `sums`.
void add_group(const ShadedTriangle& triangle, const OwnerGroup& group, PixelSums& sums) noexcept {
    const double scale = static_cast<double>(group.count) * static_cast<double>(triangle.area);
    const double fraction1 = static_cast<double>(group.edge1_sum) / scale;
    const double fraction2 = static_cast<double>(group.edge2_sum) / scale;
    const std::uint64_t weight1 = linear_light_weight(fraction1);
    std::uint64_t weight2 = linear_light_weight(fraction2);
    // Rounding may take the two past one; corner 0 then weighs nothing.
    if (weight1 + weight2 > weight_one) {
        weight2 = weight_one - weight1;
    }
    const std::uint64_t weight0 = weight_one - weight1 - weight2;
    const std::uint64_t alpha =
        triangle.alpha[0] * weight0 + triangle.alpha[1] * weight1 + triangle.alpha[2] * weight2;
    const std::uint64_t red = triangle.red[0] * weight0 + triangle.red[1] * weight1 + triangle.red[2] * weight2;
    const std::uint64_t green =
        triangle.green[0] * weight0 + triangle.green[1] * weight1 + triangle.green[2] * weight2;
    const std::uint64_t blue = triangle.blue[0] * weight0 + triangle.blue[1] * weight1 + triangle.blue[2] * weight2;
    sums.covered += group.count;
    sums.alpha += alpha * group.count;
    sums.red += red * group.count;
    sums.green += green * group.count;
    sums.blue += blue * group.count;
}

// The sRGB byte of a channel's premultiplied linear sum over `alpha_sum`.
[[nodiscard]] std::uint8_t encoded_channel(std::uint64_t channel_sum, std::uint64_t alpha_sum) noexcept {
    const std::uint64_t level = (channel_sum + alpha_sum / 2U) / alpha_sum;
    const std::uint16_t bounded = static_cast<std::uint16_t>(std::min<std::uint64_t>(level, 65535U));
    const std::uint8_t encoded = srgb_of_linear_light(LinearLightLevel{bounded});
    return encoded;
}

// Composites one pixel's sums into `pixel` (B, G, R, A, premultiplied),
// `samples` being the samples a pixel has.
void composite_pixel(const PixelSums& sums, std::uint64_t samples, ShadedCompositing mode, std::byte* pixel) noexcept {
    std::uint8_t red = 0U;
    std::uint8_t green = 0U;
    std::uint8_t blue = 0U;
    if (sums.alpha != 0U) {
        red = encoded_channel(sums.red, sums.alpha);
        green = encoded_channel(sums.green, sums.alpha);
        blue = encoded_channel(sums.blue, sums.alpha);
    }
    const std::array<std::uint8_t, 4> straight{blue, green, red, 0U};
    if (mode == ShadedCompositing::source_copy) {
        // The colour at full alpha over the covered samples, replacing the
        // target in proportion to the coverage.
        const std::uint64_t full_scale = sums.covered * weight_one;
        const std::uint8_t alpha = static_cast<std::uint8_t>((sums.alpha + full_scale / 2U) / full_scale);
        for (std::size_t channel = 0U; channel < 4U; ++channel) {
            const std::uint8_t source = channel == 3U ? alpha : premultiplied(straight[channel], alpha);
            const std::uint64_t target = std::to_integer<std::uint8_t>(pixel[channel]);
            const std::uint64_t mixed = (source * sums.covered + target * (samples - sums.covered) + samples / 2U) / samples;
            pixel[channel] = static_cast<std::byte>(mixed);
        }
        return;
    }
    if (sums.alpha == 0U) {
        return;
    }
    // Source over: the alpha is the coverage-weighted mean alpha.
    const std::uint64_t scale = samples * weight_one;
    const std::uint8_t alpha = static_cast<std::uint8_t>((sums.alpha + scale / 2U) / scale);
    const std::uint32_t remaining = 255U - alpha;
    for (std::size_t channel = 0U; channel < 4U; ++channel) {
        const std::uint32_t source = channel == 3U ? alpha : premultiplied(straight[channel], alpha);
        const std::uint32_t target = std::to_integer<std::uint8_t>(pixel[channel]);
        const std::uint32_t kept = (target * remaining + 127U) / 255U;
        const std::uint32_t blended = std::min(255U, source + kept);
        pixel[channel] = static_cast<std::byte>(blended);
    }
}

// Shades and composites every pixel of `band` from its samples' owners.
void resolve_band(std::span<const ShadedTriangle> triangles, const SampleGrid& grid, const SampleBand& band,
                  std::span<const std::uint32_t> owners, ShadedCompositing mode, ShadedTriangleTarget target) noexcept {
    const std::uint64_t samples = static_cast<std::uint64_t>(grid.per_axis * grid.per_axis);
    std::array<OwnerGroup, maximum_pixel_samples> groups{};
    for (std::int64_t pixel_y = band.top; pixel_y < band.bottom; ++pixel_y) {
        const std::int64_t first_row = (pixel_y - band.top) * grid.per_axis;
        std::byte* const row = target.pixels + static_cast<std::size_t>(pixel_y) * target.row_bytes;
        for (std::int64_t pixel_x = grid.left; pixel_x < grid.right; ++pixel_x) {
            const std::int64_t first_column = (pixel_x - grid.left) * grid.per_axis;
            std::size_t group_count = 0U;
            for (std::int64_t sample_row = 0; sample_row < grid.per_axis; ++sample_row) {
                const std::int64_t row_index = first_row + sample_row;
                const std::int64_t sample_y = band.first_y + row_index * grid.spacing;
                for (std::int64_t sample_column = 0; sample_column < grid.per_axis; ++sample_column) {
                    const std::int64_t column_index = first_column + sample_column;
                    const std::size_t at = static_cast<std::size_t>(row_index * grid.columns + column_index);
                    const std::uint32_t number = owners[at];
                    if (number == 0U) {
                        continue;
                    }
                    std::size_t group = 0U;
                    while (group < group_count && groups[group].number != number) {
                        ++group;
                    }
                    if (group == group_count) {
                        groups[group] = OwnerGroup{number, 0U, 0, 0};
                        ++group_count;
                    }
                    // index: an owner number is a triangle's position plus one, 0 meaning none (cover_triangle).
                    const ShadedTriangle& triangle = triangles[number - 1U];
                    const std::int64_t sample_x = grid.left * units_per_pixel + grid.offset + column_index * grid.spacing;
                    groups[group].count += 1U;
                    groups[group].edge1_sum += triangle_edge(triangle, 1U, sample_x, sample_y);
                    groups[group].edge2_sum += triangle_edge(triangle, 2U, sample_x, sample_y);
                }
            }
            if (group_count == 0U) {
                continue;
            }
            PixelSums sums{};
            for (std::size_t group = 0U; group < group_count; ++group) {
                // index: an owner number is a triangle's position plus one, 0 meaning none (cover_triangle).
                add_group(triangles[groups[group].number - 1U], groups[group], sums);
            }
            std::byte* const pixel = row + static_cast<std::size_t>(pixel_x) * 4U;
            composite_pixel(sums, samples, mode, pixel);
        }
    }
}

} // namespace

bool shaded_corner_in_range(double x, double y) noexcept {
    // !(|v| <= limit) refuses NaN as well.
    const bool within = std::abs(x) <= maximum_shaded_triangle_coordinate &&
                        std::abs(y) <= maximum_shaded_triangle_coordinate;
    return within;
}

ShadedTriangleMade make_shaded_triangle(const std::array<ShadedCorner, 3>& corners, ShadedTriangle& triangle) noexcept {
    std::array<DeviceCorner, 3> device{};
    std::array<std::size_t, 3> sources{0U, 1U, 2U};
    for (std::size_t corner = 0U; corner < 3U; ++corner) {
        if (!shaded_corner_in_range(corners[corner].x, corners[corner].y)) {
            return ShadedTriangleMade::out_of_range;
        }
        device[corner] = device_corner(corners[corner].x, corners[corner].y);
    }
    std::int64_t area = edge_value(device[0].x, device[0].y, device[1].x, device[1].y, device[2].x, device[2].y);
    if (area == 0) {
        return ShadedTriangleMade::degenerate;
    }
    if (area < 0) {
        // The other orientation: corners 1 and 2 (and their colours) trade
        // places, which makes the area positive.
        std::swap(device[1], device[2]);
        std::swap(sources[1], sources[2]);
        area = -area;
    }
    // The corner first in reading order (top, then left) becomes corner 0,
    // keeping the orientation (the weights' rounding depends on which
    // corner takes the rest).
    std::size_t lead = 0U;
    for (std::size_t corner = 1U; corner < 3U; ++corner) {
        const bool higher = device[corner].y < device[lead].y;
        const bool level_and_left = device[corner].y == device[lead].y && device[corner].x < device[lead].x;
        if (higher || level_and_left) {
            lead = corner;
        }
    }
    // index: lead < 3, a corner of the triangle's three.
    std::rotate(device.begin(), device.begin() + static_cast<std::ptrdiff_t>(lead), device.end());
    // index: as the line above.
    std::rotate(sources.begin(), sources.begin() + static_cast<std::ptrdiff_t>(lead), sources.end());
    ShadedTriangle made;
    made.area = area;
    for (std::size_t corner = 0U; corner < 3U; ++corner) {
        made.x[corner] = device[corner].x;
        made.y[corner] = device[corner].y;
        const DeviceCorner from = device[(corner + 1U) % 3U];
        const DeviceCorner to = device[(corner + 2U) % 3U];
        made.bias[corner] = edge_bias(from, to);
        assign_corner_colour(made, corner, corners[sources[corner]].color);
    }
    made.left = std::min({device[0].x, device[1].x, device[2].x});
    made.right = std::max({device[0].x, device[1].x, device[2].x});
    made.top = std::min({device[0].y, device[1].y, device[2].y});
    made.bottom = std::max({device[0].y, device[1].y, device[2].y});
    triangle = made;
    return ShadedTriangleMade::made;
}

void order_shaded_triangles(std::span<const ShadedTriangle> triangles, std::span<std::uint32_t> order) noexcept {
    if (order.size() != triangles.size()) {
        return;
    }
    for (std::size_t index = 0U; index < order.size(); ++index) {
        order[index] = static_cast<std::uint32_t>(index);
    }
    const TopsFirst tops_first{triangles};
    std::sort(order.begin(), order.end(), tops_first);
}

bool draw_shaded_triangles(std::span<const ShadedTriangle> triangles, std::span<const std::uint32_t> order,
                           ShadedPixelBox clip, ShadedSampling sampling, ShadedCompositing compositing,
                           ShadedTriangleTarget target, ShadedBandScratch& scratch) noexcept {
    if (triangles.empty() || clip.right <= clip.left || clip.bottom <= clip.top) {
        return true;
    }
    SampleGrid grid{};
    grid.per_axis = sampling == ShadedSampling::one ? 1 : 4;
    grid.spacing = units_per_pixel / grid.per_axis;
    grid.offset = grid.spacing / 2;
    grid.left = clip.left;
    grid.top = clip.top;
    grid.right = clip.right;
    grid.bottom = clip.bottom;
    grid.columns = (grid.right - grid.left) * grid.per_axis;

    // The band storage, made before any pixel is written, so that a failed
    // allocation leaves the target as it was.
    scratch.active.clear();
    if (scratch.active.reserve(triangles.size()).failed()) {
        return false;
    }
    const std::size_t band_samples =
        static_cast<std::size_t>(grid.columns) * static_cast<std::size_t>(band_pixel_rows * grid.per_axis);
    if (scratch.owners.count() < band_samples && scratch.owners.resize(band_samples).failed()) {
        return false;
    }

    std::size_t next = 0U;
    for (std::int64_t band_top = grid.top; band_top < grid.bottom; band_top += band_pixel_rows) {
        SampleBand band{};
        band.top = band_top;
        band.bottom = std::min(band_top + band_pixel_rows, grid.bottom);
        band.rows = (band.bottom - band.top) * grid.per_axis;
        band.first_y = band.top * units_per_pixel + grid.offset;
        const std::int64_t last_y = band.first_y + (band.rows - 1) * grid.spacing;
        while (next < order.size() && triangles[order[next]].top <= last_y) {
            // Within the capacity reserved above: cannot fail.
            static_cast<void>(scratch.active.push_copy(order[next]));
            ++next;
        }
        const EndsAbove ends_above{triangles, band.first_y};
        std::size_t kept = 0U;
        for (std::size_t at = 0U; at < scratch.active.count(); ++at) {
            if (!ends_above(scratch.active[at])) {
                scratch.active[kept] = scratch.active[at];
                ++kept;
            }
        }
        scratch.active.truncate(kept);
        if (scratch.active.empty()) {
            continue;
        }
        const std::size_t used = static_cast<std::size_t>(grid.columns * band.rows);
        const std::span<std::uint32_t> owners(scratch.owners.begin(), used);
        std::fill(owners.begin(), owners.end(), 0U);
        for (const std::uint32_t index : scratch.active) {
            cover_triangle(triangles[index], index + 1U, grid, band, owners);
        }
        resolve_band(triangles, grid, band, owners, compositing, target);
    }
    return true;
}

} // namespace gui_forms::raster
