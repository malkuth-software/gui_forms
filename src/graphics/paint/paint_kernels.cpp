// The paint kernels (paint_kernels.hpp).

#include "paint_kernels.hpp"

#include "gui_forms/types/linear_light/linear_light.hpp"

#include <stxlib/math.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace gui_forms::graphics::detail {
namespace {

[[nodiscard]] std::uint8_t scaled(std::uint32_t channel, std::uint32_t weight) noexcept {
    const std::uint32_t product = channel * weight;
    return static_cast<std::uint8_t>((product + 127U) / 255U);
}

[[nodiscard]] double spread_parameter(double t, GradientSpreadMode spread) noexcept {
    if (spread == GradientSpreadMode::repeat) {
        return t - std::floor(t);
    }
    if (spread == GradientSpreadMode::reflect) {
        const double folded = t - 2.0 * std::floor(t * 0.5);
        return folded > 1.0 ? 2.0 - folded : folded;
    }
    return std::clamp(t, 0.0, 1.0);
}

[[nodiscard]] bool finite_point(Point point) noexcept { return std::isfinite(point.x) && std::isfinite(point.y); }

} // namespace

PremultipliedPixel premultiply(Color color) noexcept {
    const PremultipliedPixel pixel{scaled(color.blue, color.alpha), scaled(color.green, color.alpha),
                                   scaled(color.red, color.alpha), color.alpha};
    return pixel;
}

bool paint_drawable(const GraphicsPaint& paint) noexcept {
    if (paint.kind == GraphicsPaintKind::solid) {
        return true;
    }
    if (paint.stop_count < 1U || paint.stop_count > maximum_gradient_stops) {
        return false;
    }
    const std::span<const GradientStop> stops(paint.stops.data(), paint.stop_count);
    if (!valid_gradient_stops(stops) || !finite_point(paint.start)) {
        return false;
    }
    if (paint.kind == GraphicsPaintKind::linear_gradient) {
        const bool distinct = finite_point(paint.end) && (paint.end.x != paint.start.x || paint.end.y != paint.start.y);
        return distinct;
    }
    return std::isfinite(paint.radius) && paint.radius > 0.0;
}

void build_paint_table(const GraphicsPaint& paint, DevicePaint& device) noexcept {
    device.kind = paint.kind;
    device.spread = paint.spread;
    device.solid = premultiply(paint.color);
    if (paint.kind == GraphicsPaintKind::solid) {
        device.opaque = paint.color.alpha == 255U;
        return;
    }
    bool opaque = true;
    const std::size_t count = paint.stop_count;
    for (std::size_t entry = 0U; entry < device.table.size(); ++entry) {
        const double t = static_cast<double>(entry) / 255.0;
        std::size_t after = 0U;
        while (after < count && paint.stops[after].offset < t) {
            ++after;
        }
        Color colour{};
        if (after == 0U) {
            colour = paint.stops[0].color;
        } else if (after == count) {
            // index: count > 0 (valid_gradient_stops) and after == count here.
            colour = paint.stops[count - 1U].color;
        } else {
            // index: 0 < after < count here.
            const GradientStop& from = paint.stops[after - 1U];
            const GradientStop& to = paint.stops[after];
            const double span = to.offset - from.offset;
            const double fraction = span > 0.0 ? (t - from.offset) / span : 1.0;
            colour = interpolate_gradient(from.color, to.color, linear_light_weight(fraction), paint.interpolation);
        }
        opaque = opaque && colour.alpha == 255U;
        device.table[entry] = premultiply(colour);
    }
    device.opaque = opaque;
}

bool build_paint_map(const GraphicsPaint& paint, const GraphicsTransform& local_to_device, DevicePaint& device) noexcept {
    if (paint.kind == GraphicsPaintKind::solid) {
        return true;
    }
    // The device-to-local map, the inverse of local_to_device.
    const GraphicsTransform& m = local_to_device;
    const double determinant = m.xx * m.yy - m.xy * m.yx;
    if (!std::isfinite(determinant) || std::fabs(determinant) < 1e-18) {
        return false;
    }
    const double ixx = m.yy / determinant;
    const double ixy = -m.xy / determinant;
    const double iyx = -m.yx / determinant;
    const double iyy = m.xx / determinant;
    const double idx = -(ixx * m.dx + ixy * m.dy);
    const double idy = -(iyx * m.dx + iyy * m.dy);
    // local = (ixx x + ixy y + idx, iyx x + iyy y + idy).
    if (paint.kind == GraphicsPaintKind::linear_gradient) {
        const double ax = paint.end.x - paint.start.x;
        const double ay = paint.end.y - paint.start.y;
        const double length_squared = ax * ax + ay * ay;
        const double kx = ax / length_squared;
        const double ky = ay / length_squared;
        // t = ((local - start) . a) / |a|^2
        device.ux = ixx * kx + iyx * ky;
        device.uy = ixy * kx + iyy * ky;
        device.u0 = (idx - paint.start.x) * kx + (idy - paint.start.y) * ky;
        return true;
    }
    const double inverse_radius = 1.0 / paint.radius;
    device.ux = ixx * inverse_radius;
    device.uy = ixy * inverse_radius;
    device.u0 = (idx - paint.start.x) * inverse_radius;
    device.vx = iyx * inverse_radius;
    device.vy = iyy * inverse_radius;
    device.v0 = (idy - paint.start.y) * inverse_radius;
    return true;
}

PremultipliedPixel PaintSink::colour_at(double x, double y) const noexcept {
    const double u = paint_.ux * x + paint_.uy * y + paint_.u0;
    double t = u;
    if (paint_.kind == GraphicsPaintKind::radial_gradient) {
        const double v = paint_.vx * x + paint_.vy * y + paint_.v0;
        t = stxlib::math::hypot(u, v);
    }
    if (!std::isfinite(t)) {
        t = 0.0;
    }
    const double spread = spread_parameter(t, paint_.spread);
    const std::size_t entry = static_cast<std::size_t>(spread * 255.0 + 0.5);
    return paint_.table[std::min<std::size_t>(entry, 255U)];
}

void PaintSink::row(std::int32_t y, std::int32_t x, std::span<const float> coverage) noexcept {
    // index: y is a row of the band the raster covers, inside the clip box, which lies inside the target.
    std::byte* const line = target_.pixels.data() + static_cast<std::size_t>(y) * target_.row_bytes;
    const double centre_y = static_cast<double>(y) + 0.5;
    const bool solid = paint_.kind == GraphicsPaintKind::solid;
    for (std::size_t index = 0U; index < coverage.size(); ++index) {
        const float covered = coverage[index];
        if (covered < 1.0F / 512.0F) {
            continue;
        }
        const std::int32_t column = x + static_cast<std::int32_t>(index);
        const PremultipliedPixel source =
            solid ? paint_.solid : colour_at(static_cast<double>(column) + 0.5, centre_y);
        std::byte* const pixel = line + static_cast<std::size_t>(column) * 4U;
        const std::uint32_t weight = static_cast<std::uint32_t>(covered * 255.0F + 0.5F);
        if (weight >= 255U && source[3] == 255U) {
            for (std::size_t channel = 0U; channel < 4U; ++channel) {
                pixel[channel] = static_cast<std::byte>(source[channel]);
            }
            continue;
        }
        const std::uint32_t alpha = scaled(source[3], weight);
        const std::uint32_t remaining = 255U - alpha;
        for (std::size_t channel = 0U; channel < 4U; ++channel) {
            const std::uint32_t added = channel == 3U ? alpha : scaled(source[channel], weight);
            const std::uint32_t kept = scaled(std::to_integer<std::uint32_t>(pixel[channel]), remaining);
            pixel[channel] = static_cast<std::byte>(std::min(255U, added + kept));
        }
    }
}

void fill_opaque(const GraphicsTarget& target, PixelBox box, Color colour) noexcept {
    const Color ground{colour.red, colour.green, colour.blue, 255U};
    const PremultipliedPixel pixel = premultiply(ground);
    for (std::int32_t y = box.top; y < box.bottom; ++y) {
        // index: box lies inside the target (fill_opaque's contract), and y runs over it.
        std::byte* const line = target.pixels.data() + static_cast<std::size_t>(y) * target.row_bytes;
        for (std::int32_t x = box.left; x < box.right; ++x) {
            std::byte* const at = line + static_cast<std::size_t>(x) * 4U;
            at[0] = static_cast<std::byte>(pixel[0]);
            at[1] = static_cast<std::byte>(pixel[1]);
            at[2] = static_cast<std::byte>(pixel[2]);
            at[3] = static_cast<std::byte>(pixel[3]);
        }
    }
}

} // namespace gui_forms::graphics::detail
