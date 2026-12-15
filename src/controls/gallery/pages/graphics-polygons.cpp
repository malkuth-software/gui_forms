// The graphics-polygons page: regular polygons orbiting and turning on a
// LiveSurface, filled solid or with a radial gradient and outlined. Each
// frame only sets transforms: the engine moves the kept outlines and
// repairs the old and new bounds of each shape.

#include "graphics_exhibit.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include "stxlib/math.hpp"

#include <array>
#include <cstddef>
#include <memory>
#include <vector>

namespace gui_forms::gallery::pages {
namespace {

class PolygonsContent final : public SceneExhibit {
public:
    [[nodiscard]] bool advance(double seconds) override {
        time_ += seconds;
        for (const Shape& shape : shapes_) {
            const double angle = shape.phase + time_ * shape.orbit_speed;
            const Point at{centre_.x + shape.orbit * stxlib::math::cos(angle),
                           centre_.y + shape.orbit * 0.62 * stxlib::math::sin(angle)};
            const graphics::GraphicsTransform pose =
                graphics::GraphicsTransform::rotation(time_ * shape.spin)
                    .then(graphics::GraphicsTransform::translation(at.x, at.y));
            static_cast<void>(scene_.set_transform(shape.fill, pose));
            static_cast<void>(scene_.set_transform(shape.outline, pose));
        }
        return true;
    }

private:
    struct Shape final {
        graphics::GraphicsNodeId fill{};
        graphics::GraphicsNodeId outline{};
        double orbit{};
        double orbit_speed{};
        double phase{};
        double spin{};
    };

    void build_scene(Size logical) override {
        shapes_.clear();
        scene_.set_background(paper);
        centre_ = Point{logical.width * 0.5, logical.height * 0.5};
        const double reach = 0.42 * std::min(logical.width, logical.height / 0.62);
        constexpr std::size_t count = 24U;
        for (std::size_t index = 0U; index < count; ++index) {
            const std::size_t sides = 3U + index % 6U;
            const double radius = 18.0 + static_cast<double>(index % 5U) * 7.0;
            const PaintPath path = regular_polygon(sides, radius);
            const Color colour = exhibit_color(index);
            graphics::GraphicsPaint paint = graphics::GraphicsPaint::solid(colour);
            if (index % 3U == 0U) {
                const std::array<GradientStop, 2> stops{GradientStop{0.0, Color::rgba(255, 255, 255)},
                                                        GradientStop{1.0, colour}};
                paint = graphics::GraphicsPaint::radial(Point{-radius * 0.3, -radius * 0.3}, radius * 1.3, stops,
                                                        GradientSpreadMode::pad);
            }
            graphics::GraphicsStroke stroke{};
            stroke.width = 2.0;
            stroke.join = StrokeJoin::round;
            Shape shape{};
            shape.fill = scene_.add_fill(path.view(), PolygonFillRule::nonzero, paint).id;
            shape.outline = scene_.add_stroke(path.view(), stroke, graphics::GraphicsPaint::solid(ink)).id;
            shape.orbit = reach * (0.25 + 0.75 * static_cast<double>(index) / static_cast<double>(count));
            shape.orbit_speed = (index % 2U == 0U ? 1.0 : -1.0) * (0.25 + 0.05 * static_cast<double>(index % 7U));
            shape.phase = 0.7 * static_cast<double>(index);
            shape.spin = 0.6 + 0.15 * static_cast<double>(index % 4U);
            shapes_.push_back(shape);
        }
        static_cast<void>(advance(0.0));
    }

    std::vector<Shape> shapes_{};
    Point centre_{};
    double time_{};
};

} // namespace

void add_graphics_polygons(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>&) {
    Surface& body = *page;
    add_page_heading(body, "graphics-polygons", "MOVING POLYGONS",
                     "Twenty-four polygons on a LiveSurface: each frame sets only their transforms, and the "
                     "engine repairs the old and new bounds of each one in a recycled buffer.");
    const std::shared_ptr<GraphicsExhibitView> view = make_control<GraphicsExhibitView>(
        StableId("gallery.graphics-polygons.view"), std::make_unique<PolygonsContent>());
    (*view).accessible_name = "Moving polygons";
    body.add_at(view, {24.0, 92.0, 940.0, 520.0});
}

} // namespace gui_forms::gallery::pages
