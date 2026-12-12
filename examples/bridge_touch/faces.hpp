#pragma once
#include "gui_forms/types/painter/painter.hpp"
#include "gui_forms/typography/font_families/font_families.hpp"
#include <charconv>
#include <stxlib/math.hpp>
#include <array>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <span>

namespace bridge {
namespace gf = gui_forms;
// The same roles serve both sheets. The order stays amber and a
// measured value stays cyan in every state. Position conveys sign too.
struct Palette final {
    gf::Color ground, panel, track, line, text, quiet, actual, order, port, starboard;
};
constexpr Palette dark{
    {8,19,30}, {16,34,49}, {28,53,69}, {61,87,102}, {238,247,249},
    {163,191,203}, {91,224,233}, {255,192,94}, {255,127,122}, {90,217,157}};
constexpr Palette day{
    {222,232,235}, {250,253,254}, {223,234,239}, {147,171,182}, {12,37,53},
    {63,91,103}, {0,104,135}, {157,75,0}, {175,51,42}, {7,114,75}};

// Angular coordinates use clockwise degrees from the positive screen-up axis.
// The tangent displacement keeps arrow width independent of its radius.
struct Axis final {
    double sine{};
    double cosine{};
    explicit Axis(const double degrees) {
        stxlib::math::sincos(degrees * 0.017453292519943295, sine, cosine);
    }
    [[nodiscard]] gf::Point at(const gf::Point center, const double radius, const double tangent = 0.0) const {
        return {center.x + radius * sine + tangent * cosine, center.y - radius * cosine + tangent * sine};
    }
};

struct Face final {
    gf::Painter& p;
    gf::Point c;
    const Palette& theme;

    void tick(const double angle, const double inner, const double outer, const gf::Color color,
              const double weight = 1.0) const {
        const Axis radial(angle);
        p.draw_line(radial.at(c, inner), radial.at(c, outer), color, weight);
    }

    // Each arc has at most one turn. At a radius of 150 the two-degree
    // chords differ from the circle by less than 0.023 logical pixels.
    void band(const double from, const double to, const double inner, const double outer,
              const gf::Color color) const {
        const double extent = to - from;
        if (!(std::abs(extent) <= 360.0) || extent == 0.0) {
            return;
        }
        const std::size_t n = static_cast<std::size_t>(std::ceil(std::abs(extent) * 0.5));
        std::array<gf::Point, 362> path{};
        for (std::size_t i = 0; i <= n; ++i) {
            const Axis a(from + extent * static_cast<double>(i) / static_cast<double>(n));
            path[i] = a.at(c, outer);
            path[2 * n + 1 - i] = a.at(c, inner);
        }
        p.fill_polygon(std::span<const gf::Point>(path.data(), 2 * n + 2), color, gf::PolygonFillRule::nonzero);
    }

    void dot(const gf::Point center, const double r, const gf::Color color) const {
        p.fill_rounded_rect({center.x - r, center.y - r, 2.0 * r, 2.0 * r}, r, color);
    }

    void text(const std::string_view value, const gf::Point center, const double size, const gf::Color color,
              const std::uint16_t weight = 400) const {
        gf::FontSpec font{};
        font.family = gf::selawik_font_family;
        font.size = size;
        font.weight = weight;
        const gf::Size extent = p.measure_text_utf8(value, font);
        p.draw_text_utf8({center.x - extent.width * 0.5, center.y + size * 0.34}, value, font, color);
    }

    void pointer(const double angle, const double tip, const double length, const double width, const gf::Color color) const {
        const Axis a(angle);
        const std::array<gf::Point, 4> points{a.at(c, tip), a.at(c, tip - length, -width),
                                            a.at(c, tip - length * 0.72), a.at(c, tip - length, width)};
        p.fill_polygon(points, color, gf::PolygonFillRule::nonzero);
    }

};
struct Digits final {
    char data[24]{};
    std::size_t count{};
    Digits(const double reading, const int precision, const std::size_t padding) {
        const std::to_chars_result result = std::to_chars(data, data + sizeof(data), reading,
                                                         std::chars_format::fixed, precision);
        if (result.ec != std::errc{}) {
            return;
        }
        count = static_cast<std::size_t>(result.ptr - data);
        if (count < padding && padding <= sizeof(data)) {
            const std::size_t shift = padding - count;
            std::move_backward(data, data + count, data + padding);
            std::fill_n(data, shift, '0');
            count = padding;
        }
    }
    [[nodiscard]] std::string_view text() const& {
        const std::string_view value(data, count);
        return value;
    }
    std::string_view text() const&& = delete;
};


} // namespace bridge
