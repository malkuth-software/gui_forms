// The graphics-polygons page: regular polygons orbiting and turning on a
// LiveSurface, filled with a linear gradient and outlined. Each
// frame only sets transforms: the engine moves the kept outlines and
// repairs the old and new bounds of each shape.

#include "graphics_exhibit.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include "stxlib/math.hpp"
#include "gui_forms/diagnostics/fail_fast/fail_fast.hpp"

#include <array>
#include <cstddef>
#include <memory>
#include <vector>

namespace gui_forms::gallery::pages {
namespace {

class PolygonsContent final {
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
        for (const Shape& shape : shapes_) {
            const double angle = shape.phase + time_ * shape.orbit_speed;
            const Point at{centre_.x + shape.orbit * stxlib::math::cos(angle),
                           centre_.y + shape.orbit * stxlib::math::sin(angle)};
            const graphics::GraphicsTransform pose =
                graphics::GraphicsTransform::rotation(shape.phase + time_ * shape.spin)
                    .then(graphics::GraphicsTransform::translation(at.x, at.y));
            static_cast<void>(scene2d_.scene.set_transform(shape.fill, pose));
            static_cast<void>(scene2d_.scene.set_transform(shape.outline, pose));
        }
        return true;
    }

    void presented(const graphics::GraphicsPresented&, double) {}

    [[nodiscard]] bool pointer(PointerAction, Point) { return false; }

private:
    struct Shape final {
        graphics::GraphicsNodeId fill{};
        graphics::GraphicsNodeId outline{};
        double orbit{};
        double orbit_speed{};
        double phase{};
        double spin{};
    };

    void build_scene(Size logical) {
        shapes_.clear();
        scene2d_.scene.set_background(Color::rgba(18, 29, 45));
        centre_ = Point{logical.width * 0.5, logical.height * 0.5};
        const double unit = std::min(logical.width / 940.0, logical.height / 520.0);
        constexpr std::size_t count = 24U;
        shapes_.reserve(count);
        // Eightfold rotational symmetry. Moving the three rings in opposite
        // directions opens and closes the spaces between their facets.
        constexpr std::array<double, 3> speeds{0.065, -0.13, 0.29};
        constexpr std::array<double, 3> radii{174.0, 114.0, 56.0};
        constexpr std::array<double, 3> sizes{67.0, 51.0, 36.0};
        constexpr std::array<Color, 3> highlights{Color::rgba(85, 217, 220, 245), Color::rgba(154, 180, 255, 240),
                                                  Color::rgba(255, 212, 126, 250)};
        constexpr std::array<Color, 3> shadows{Color::rgba(14, 84, 110, 181), Color::rgba(49, 62, 134, 190),
                                               Color::rgba(206, 78, 33, 215)};
        for (std::size_t index = 0U; index < count; ++index) {
            const std::size_t ring = index / 8U;
            const double radius = sizes[ring] * unit;
            const PaintPath path = regular_polygon(5U - ring, radius);
            const std::array<GradientStop, 2> stops{GradientStop{0.0, highlights[ring]},
                                                    GradientStop{1.0, shadows[ring]}};
            const graphics::GraphicsPaint paint = graphics::GraphicsPaint::linear(
                Point{0.0, -radius}, Point{0.0, radius}, stops, GradientSpreadMode::pad);
            graphics::GraphicsStroke stroke{};
            stroke.width = 1.2 * unit;
            stroke.join = StrokeJoin::round;
            Shape shape{};
            const graphics::GraphicsAdded fill = scene2d_.scene.add_fill(path.view(), PolygonFillRule::nonzero, paint);
            const graphics::GraphicsAdded edge =
                scene2d_.scene.add_stroke(path.view(), stroke, graphics::GraphicsPaint::solid(highlights[ring]));
            if (fill.check != graphics::GraphicsCheck::ok || edge.check != graphics::GraphicsCheck::ok) {
                gui_forms::fail_fast("gallery.graphics.polygons", "polygon creation failed");
            }
            shape.fill = fill.id;
            shape.outline = edge.id;
            shape.orbit = radii[ring] * unit;
            shape.orbit_speed = speeds[ring];
            shape.phase = 0.7853981633974483 * static_cast<double>(index % 8U);
            shape.spin = 3.0 * speeds[ring];
            shapes_.push_back(shape);
        }
        static_cast<void>(advance(0.0));
    }

    std::vector<Shape> shapes_{};
    Point centre_{};
    double time_{};
    ExhibitScene2D scene2d_{};
};

} // namespace

void add_graphics_polygons(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    Surface& body = *page;
    add_page_heading(body, "graphics-polygons", "MOVING POLYGONS",
                     "Twenty-four polygons on a LiveSurface: each frame sets only their transforms, and the "
                     "engine repairs the old and new bounds of each one in a recycled buffer.");
    static_cast<void>(add_exhibit<PolygonsContent>(body, *context, "gallery.graphics-polygons.view", "Moving polygons",
                                                 Rect{24.0, 92.0, 940.0, 520.0}));
}

} // namespace gui_forms::gallery::pages
