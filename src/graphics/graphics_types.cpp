// GUI.Forms graphics vocabulary (graphics_types.hpp).

#include "gui_forms/graphics/graphics_types/graphics_types.hpp"

#include <stxlib/math.hpp>

#include <algorithm>
#include <cmath>

namespace gui_forms::graphics {

GraphicsTransform GraphicsTransform::rotation(double radians) noexcept {
    const double cosine = stxlib::math::cos(radians);
    const double sine = stxlib::math::sin(radians);
    const GraphicsTransform turned{cosine, sine, -sine, cosine, 0.0, 0.0};
    return turned;
}

double GraphicsTransform::linear_scale() const noexcept {
    const double determinant = xx * yy - xy * yx;
    return std::sqrt(std::fabs(determinant));
}

bool GraphicsTransform::finite() const noexcept {
    const bool all = std::isfinite(xx) && std::isfinite(yx) && std::isfinite(xy) && std::isfinite(yy) &&
                     std::isfinite(dx) && std::isfinite(dy);
    return all;
}

GraphicsPaint GraphicsPaint::solid(Color color) noexcept {
    GraphicsPaint paint{};
    paint.color = color;
    return paint;
}

namespace {

// The count is a local: a stop's colour bytes stored into `paint` could alias
// its stop_count, which would then be loaded again per stop.
void copy_stops(std::span<const GradientStop> stops, GraphicsPaint& paint) noexcept {
    const std::size_t count = std::min(stops.size(), paint.stops.size());
    paint.stop_count = count;
    for (std::size_t index = 0U; index < count; ++index) {
        paint.stops[index] = stops[index];
    }
}

} // namespace

GraphicsPaint GraphicsPaint::linear(Point start, Point end, std::span<const GradientStop> stops,
                                    GradientSpreadMode spread) noexcept {
    GraphicsPaint paint{};
    paint.kind = GraphicsPaintKind::linear_gradient;
    paint.start = start;
    paint.end = end;
    paint.spread = spread;
    copy_stops(stops, paint);
    return paint;
}

GraphicsPaint GraphicsPaint::radial(Point centre, double radius, std::span<const GradientStop> stops,
                                    GradientSpreadMode spread) noexcept {
    GraphicsPaint paint{};
    paint.kind = GraphicsPaintKind::radial_gradient;
    paint.start = centre;
    paint.radius = radius;
    paint.spread = spread;
    copy_stops(stops, paint);
    return paint;
}

bool valid_graphics_target(const GraphicsTarget& target) noexcept {
    const std::size_t row = static_cast<std::size_t>(target.width) * 4U;
    if (target.row_bytes % 4U != 0U || target.row_bytes < row) {
        return false;
    }
    if (target.height == 0U || target.width == 0U) {
        return true;
    }
    const std::size_t needed = target.row_bytes * (static_cast<std::size_t>(target.height) - 1U) + row;
    return target.pixels.size() >= needed;
}

} // namespace gui_forms::graphics
