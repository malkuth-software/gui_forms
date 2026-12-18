// The graphics-curves page: cubic Bezier curves with draggable control
// points. Nothing moves until a handle is dragged; a drag sets the curve's
// and its control polygon's paths (flattened again, only those two) and the
// handle's transform, and the engine repairs their old and new bounds.

#include "graphics_exhibit.hpp"

#include "stxlib/math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <vector>

namespace gui_forms::gallery::pages {
namespace {

constexpr double handle_radius = 6.0;
constexpr double grab_radius = 12.0;

class CurvesContent final {
public:
    void build(std::uint32_t width, std::uint32_t height, double scale) {
        scene2d_.reset(width, height, scale);
        build_scene(scene2d_.logical);
    }

    [[nodiscard]] graphics::GraphicsPresented present(graphics::GraphicsPresenter& presenter) {
        return presenter.present(scene2d_.scene);
    }

    [[nodiscard]] bool advance(double) { return false; }

    [[nodiscard]] bool pointer(PointerAction action, Point device) {
        const Point at = scene2d_.logical_point(device);
        if (action == PointerAction::down) {
            held_curve_ = curves_.size();
            const double tolerance = (grab_radius - handle_radius) * scene2d_.scale;
            const stxlib::Optional<graphics::GraphicsPick> picked = scene2d_.scene.pick(device, tolerance);
            if (picked.absent()) {
                return false;
            }
            for (std::size_t curve = 0U; curve < curves_.size(); ++curve) {
                for (std::size_t point = 0U; point < 4U; ++point) {
                    if (curves_[curve].handles[point] == (*picked.value()).id) {
                        held_curve_ = curve;
                        held_point_ = point;
                        return false;
                    }
                }
            }
            return false;
        }
        if (action == PointerAction::up) {
            held_curve_ = curves_.size();
            return false;
        }
        if (held_curve_ >= curves_.size()) {
            return false;
        }
        Curve& curve = curves_[held_curve_];
        curve.points[held_point_] = Point{std::clamp(at.x, 0.0, scene2d_.logical.width), std::clamp(at.y, 0.0, scene2d_.logical.height)};
        reshape(curve);
        const Point moved = curve.points[held_point_];
        static_cast<void>(scene2d_.scene.set_transform(curve.handles[held_point_],
                                               graphics::GraphicsTransform::translation(moved.x, moved.y)));
        return true;
    }

    void presented(const graphics::GraphicsPresented&, double) {}

private:
    struct Curve final {
        std::array<Point, 4> points{};
        graphics::GraphicsNodeId stroke{};
        graphics::GraphicsNodeId polygon{};
        std::array<graphics::GraphicsNodeId, 4> handles{};
    };

    void reshape(const Curve& curve) {
        PaintPath path;
        path.move_to(curve.points[0]);
        path.cubic_to(curve.points[1], curve.points[2], curve.points[3]);
        static_cast<void>(scene2d_.scene.set_path(curve.stroke, path.view()));
        PaintPath polygon;
        polygon.move_to(curve.points[0]);
        polygon.line_to(curve.points[1]);
        polygon.line_to(curve.points[2]);
        polygon.line_to(curve.points[3]);
        static_cast<void>(scene2d_.scene.set_path(curve.polygon, polygon.view()));
    }

    void build_scene(Size logical) {
        curves_.clear();
        held_curve_ = 0U;
        scene2d_.scene.set_background(paper);
        constexpr std::size_t count = 3U;
        for (std::size_t index = 0U; index < count; ++index) {
            const double band = logical.height / static_cast<double>(count);
            const double top = band * static_cast<double>(index);
            Curve curve{};
            curve.points = {Point{logical.width * 0.08, top + band * 0.75}, Point{logical.width * 0.3, top + band * 0.1},
                            Point{logical.width * 0.65, top + band * 0.95}, Point{logical.width * 0.92, top + band * 0.3}};
            const PaintPath placeholder = circle_path(Point{}, 1.0);
            graphics::GraphicsStroke thin{};
            thin.width = 1.0;
            curve.polygon = scene2d_.scene.add_stroke(placeholder.view(), thin, graphics::GraphicsPaint::solid(rule)).id;
            graphics::PenPattern guide{};
            guide.cosmetic = true;
            guide.dash_count = 2U;
            guide.dashes[0] = 5.0;
            guide.dashes[1] = 4.0;
            static_cast<void>(scene2d_.scene.set_pen_pattern(curve.polygon, guide));
            graphics::GraphicsStroke thick{};
            thick.width = 3.0 + 2.0 * static_cast<double>(index);
            thick.cap = StrokeCap::round;
            thick.join = StrokeJoin::round;
            curve.stroke =
                scene2d_.scene.add_stroke(placeholder.view(), thick, graphics::GraphicsPaint::solid(exhibit_color(index))).id;
            const PaintPath handle = circle_path(Point{}, handle_radius);
            for (std::size_t point = 0U; point < 4U; ++point) {
                const bool end = point == 0U || point == 3U;
                curve.handles[point] =
                    scene2d_.scene.add_fill(handle.view(), PolygonFillRule::nonzero, graphics::GraphicsPaint::solid(end ? ink : muted))
                        .id;
                static_cast<void>(scene2d_.scene.set_transform(
                    curve.handles[point], graphics::GraphicsTransform::translation(curve.points[point].x,
                                                                                   curve.points[point].y)));
            }
            reshape(curve);
            curves_.push_back(curve);
        }
        held_curve_ = curves_.size();
    }

    std::vector<Curve> curves_{};
    std::size_t held_curve_{};
    std::size_t held_point_{};
    ExhibitScene2D scene2d_{};
};

} // namespace

void add_graphics_curves(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    Surface& body = *page;
    add_page_heading(body, "graphics-curves", "BEZIER CURVES",
                     "Drag a control point. Only the dragged curve is flattened again; the surface idles when "
                     "nothing moves.");
    const std::shared_ptr<GraphicsExhibit<CurvesContent>> exhibit =
        add_exhibit<CurvesContent>(body, *context, "gallery.graphics-curves.view",
                                   "Bezier curves with draggable control points", Rect{24.0, 92.0, 940.0, 520.0});
    (*(*exhibit).view()).hit_test_visible = true;
}

} // namespace gui_forms::gallery::pages
