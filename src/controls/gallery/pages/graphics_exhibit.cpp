// The Gallery's graphics exhibits' shared parts (graphics_exhibit.hpp).

#include "graphics_exhibit.hpp"

#include "stxlib/math.hpp"

#include <algorithm>
#include <cmath>
#include <array>
#include <cstddef>

namespace gui_forms::gallery::pages {

void ExhibitScene2D::reset(std::uint32_t width, std::uint32_t height, double device_scale) {
    scale = device_scale > 0.0 ? device_scale : 1.0;
    logical = Size{static_cast<double>(width) / scale, static_cast<double>(height) / scale};
    scene.clear();
    static_cast<void>(scene.set_view_transform(graphics::GraphicsTransform::scaling(scale, scale)));
}

Point ExhibitScene2D::logical_point(Point device) const noexcept {
    const Point point{device.x / scale, device.y / scale};
    return point;
}

double exhibit_distance(double radius, std::uint32_t width, std::uint32_t height) {
    const double span = 0.86 * static_cast<double>(std::min(width, height)) / static_cast<double>(height);
    const double distance = radius * std::sqrt(1.0 + 1.0 / (span * span));
    return distance;
}

PaintPath regular_polygon(std::size_t sides, double radius) {
    constexpr double pi = 3.14159265358979323846;
    PaintPath path;
    const std::size_t corners = std::max<std::size_t>(sides, 3U);
    for (std::size_t corner = 0U; corner < corners; ++corner) {
        const double angle = -0.5 * pi + 2.0 * pi * static_cast<double>(corner) / static_cast<double>(corners);
        const Point point{radius * stxlib::math::cos(angle), radius * stxlib::math::sin(angle)};
        if (corner == 0U) {
            path.move_to(point);
        } else {
            path.line_to(point);
        }
    }
    path.close();
    return path;
}

PaintPath circle_path(Point centre, double radius) {
    PaintPath path;
    path.arc_to(centre, Size{radius, radius}, 0.0, 360.0);
    path.close();
    return path;
}

Color exhibit_color(std::size_t index) noexcept {
    const std::array<Color, 6> colors{accent, green, orange, violet, Color::rgba(200, 64, 96), Color::rgba(32, 150, 160)};
    return colors[index % colors.size()];
}

} // namespace gui_forms::gallery::pages
