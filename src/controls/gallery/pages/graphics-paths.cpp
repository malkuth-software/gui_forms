// The graphics-paths page: fill rules, joins and caps, and gradients. A
// star under even-odd and nonzero, a ring cut by a reversed inner contour,
// strokes with each join and cap, and linear and radial gradients under
// each spread mode. One gradient wheel turns: a pose change, so its kept
// outline is transformed and its gradient's device map rebuilt, never its
// table.

#include "graphics_exhibit.hpp"

#include "stxlib/math.hpp"

#include <array>
#include <cstddef>
#include <memory>

namespace gui_forms::gallery::pages {
namespace {

constexpr double pi = 3.14159265358979323846;

[[nodiscard]] PaintPath star(double outer, double inner, std::size_t points) {
    PaintPath path;
    for (std::size_t corner = 0U; corner < points * 2U; ++corner) {
        const double radius = corner % 2U == 0U ? outer : inner;
        const double angle = -0.5 * pi + pi * static_cast<double>(corner) / static_cast<double>(points);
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

// A pentagram drawn as one self-crossing contour: even-odd leaves its
// centre empty, nonzero fills it.
[[nodiscard]] PaintPath pentagram(double radius) {
    PaintPath path;
    for (std::size_t corner = 0U; corner < 5U; ++corner) {
        const double angle = -0.5 * pi + 4.0 * pi * static_cast<double>(corner) / 5.0;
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

class PathsContent final {
public:
    void build(std::uint32_t width, std::uint32_t height, double scale) {
        scene2d_.reset(width, height, scale);
        build_scene(scene2d_.logical);
    }

    [[nodiscard]] graphics::GraphicsPresented present(graphics::GraphicsPresenter& presenter) {
        return presenter.present(scene2d_.scene);
    }

    [[nodiscard]] bool advance(double seconds) {
        time_ += seconds;
        const graphics::GraphicsTransform pose = graphics::GraphicsTransform::rotation(time_ * 0.5)
                                                     .then(graphics::GraphicsTransform::translation(wheel_at_.x, wheel_at_.y));
        static_cast<void>(scene2d_.scene.set_transform(wheel_, pose));
        return true;
    }

    void presented(const graphics::GraphicsPresented&, double) {}

    [[nodiscard]] bool pointer(PointerAction, Point) { return false; }

private:
    void place(graphics::GraphicsNodeId node, double x, double y) {
        static_cast<void>(scene2d_.scene.set_transform(node, graphics::GraphicsTransform::translation(x, y)));
    }

    void build_scene(Size logical) {
        scene2d_.scene.set_background(paper);
        const double column = logical.width / 4.0;
        const double row = logical.height / 3.0;
        // Row 1: fill rules.
        const PaintPath crossed = pentagram(row * 0.38);
        place(scene2d_.scene.add_fill(crossed.view(), PolygonFillRule::even_odd, graphics::GraphicsPaint::solid(accent)).id,
              column * 0.5, row * 0.5);
        place(scene2d_.scene.add_fill(crossed.view(), PolygonFillRule::nonzero, graphics::GraphicsPaint::solid(green)).id,
              column * 1.5, row * 0.5);
        PaintPath ring;
        ring.arc_to(Point{}, Size{row * 0.38, row * 0.38}, 0.0, 360.0);
        ring.close();
        ring.move_to(Point{row * 0.2, 0.0});
        ring.arc_to(Point{}, Size{row * 0.2, row * 0.2}, 0.0, -360.0);
        ring.close();
        const graphics::GraphicsAdded raised =
            scene2d_.scene.add_fill(ring.view(), PolygonFillRule::nonzero, graphics::GraphicsPaint::solid(orange));
        if (raised.check == graphics::GraphicsCheck::ok) {
            place(raised.id, column * 2.5, row * 0.5);
            static_cast<void>(scene2d_.scene.set_edge_profile(
                raised.id, {11.0 * scene2d_.scale, 3.5 * scene2d_.scale, {-0.55, -0.9}}));
        }
        const PaintPath sharp = star(row * 0.4, row * 0.17, 7U);
        place(scene2d_.scene.add_fill(sharp.view(), PolygonFillRule::nonzero, graphics::GraphicsPaint::solid(violet)).id,
              column * 3.5, row * 0.5);
        // Row 2: joins, then caps.
        PaintPath zigzag;
        zigzag.move_to(Point{-column * 0.35, row * 0.2});
        zigzag.line_to(Point{-column * 0.1, -row * 0.25});
        zigzag.line_to(Point{column * 0.1, row * 0.2});
        zigzag.line_to(Point{column * 0.35, -row * 0.25});
        constexpr std::array<StrokeJoin, 3> joins{StrokeJoin::miter, StrokeJoin::round, StrokeJoin::bevel};
        for (std::size_t index = 0U; index < joins.size(); ++index) {
            graphics::GraphicsStroke stroke{};
            stroke.width = 14.0;
            stroke.join = joins[index];
            const graphics::GraphicsAdded zig =
                scene2d_.scene.add_stroke(zigzag.view(), stroke, graphics::GraphicsPaint::solid(exhibit_color(index)));
            if (zig.check != graphics::GraphicsCheck::ok) {
                continue;
            }
            place(zig.id, column * (0.5 + static_cast<double>(index)), row * 1.5);
            if (index == 1U) {
                graphics::PenPattern pair{};
                pair.band_count = 2U;
                pair.bands[0] = {0.0, 0.36, green};
                pair.bands[1] = {0.58, 1.0, Color::rgba(27, 99, 78)};
                static_cast<void>(scene2d_.scene.set_pen_pattern(zig.id, pair));
            }
            if (index == 2U) {
                constexpr std::array<graphics::InkSample, 4> stripes{{{0, 255}, {0, 255}, {1, 255}, {1, 255}}};
                constexpr std::array<Color, 2> colors{orange, Color::rgba(244, 181, 95)};
                static_cast<void>(scene2d_.scene.set_texture(
                    zig.id, 4U, 1U, stxlib::View<graphics::InkSample>(stripes.data(), stripes.size()),
                    stxlib::View<Color>(colors.data(), colors.size())));
                static_cast<void>(scene2d_.scene.set_brush_placement(
                    zig.id, {graphics::BrushSpace::stroke, graphics::GraphicsTransform::scaling(2.5, 1.0)}));
            }
        }
        constexpr std::array<StrokeCap, 3> caps{StrokeCap::butt, StrokeCap::round, StrokeCap::square};
        for (std::size_t index = 0U; index < caps.size(); ++index) {
            PaintPath line;
            const double y = row * (1.25 + 0.25 * static_cast<double>(index));
            line.move_to(Point{column * 3.2, y});
            line.line_to(Point{column * 3.8, y});
            graphics::GraphicsStroke stroke{};
            stroke.width = 12.0;
            stroke.cap = caps[index];
            static_cast<void>(scene2d_.scene.add_stroke(line.view(), stroke, graphics::GraphicsPaint::solid(ink)));
        }
        // Row 3: gradients under each spread, and the turning wheel.
        const std::array<GradientStop, 3> stops{GradientStop{0.0, accent}, GradientStop{0.5, Color::rgba(250, 240, 180)},
                                                GradientStop{1.0, Color::rgba(200, 64, 96)}};
        constexpr std::array<GradientSpreadMode, 3> spreads{GradientSpreadMode::pad, GradientSpreadMode::repeat,
                                                            GradientSpreadMode::reflect};
        PaintPath panel;
        panel.move_to(Point{-column * 0.42, -row * 0.38});
        panel.line_to(Point{column * 0.42, -row * 0.38});
        panel.line_to(Point{column * 0.42, row * 0.38});
        panel.line_to(Point{-column * 0.42, row * 0.38});
        panel.close();
        for (std::size_t index = 0U; index < spreads.size(); ++index) {
            const graphics::GraphicsPaint paint =
                index == 0U ? graphics::GraphicsPaint::linear(Point{-column * 0.2, 0.0}, Point{column * 0.2, 0.0}, stops,
                                                              spreads[index])
                            : graphics::GraphicsPaint::radial(Point{}, row * 0.14, stops, spreads[index]);
            place(scene2d_.scene.add_fill(panel.view(), PolygonFillRule::nonzero, paint).id,
                  column * (0.5 + static_cast<double>(index)), row * 2.5);
        }
        const PaintPath wheel = regular_polygon(12U, row * 0.4);
        const graphics::GraphicsPaint sweep =
            graphics::GraphicsPaint::linear(Point{-row * 0.4, 0.0}, Point{row * 0.4, 0.0}, stops, GradientSpreadMode::pad);
        wheel_ = scene2d_.scene.add_fill(wheel.view(), PolygonFillRule::nonzero, sweep).id;
        wheel_at_ = Point{column * 3.5, row * 2.5};
        static_cast<void>(advance(0.0));
    }

    graphics::GraphicsNodeId wheel_{};
    Point wheel_at_{};
    double time_{};
    ExhibitScene2D scene2d_{};
};

} // namespace

void add_graphics_paths(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    Surface& body = *page;
    add_page_heading(
        body, "graphics-paths", "PATHS AND GRADIENTS",
        "Compare the raised rim, double rule and striped stroke. The stripes follow the path through each turn.");
    static_cast<void>(add_exhibit<PathsContent>(body, *context, "gallery.graphics-paths.view", "Paths and gradients",
                                                 Rect{24.0, 92.0, 940.0, 520.0}));
}

} // namespace gui_forms::gallery::pages
