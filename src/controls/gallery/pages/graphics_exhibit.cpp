// The Gallery's graphics exhibit view (graphics_exhibit.hpp).

#include "graphics_exhibit.hpp"

#include "gui_forms/window/window.hpp"

#include "stxlib/math.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>

namespace gui_forms::gallery::pages {
namespace {

constexpr double longest_step = 0.1;

} // namespace

void SceneExhibit::build(std::uint32_t width, std::uint32_t height, double scale) {
    scale_ = scale > 0.0 ? scale : 1.0;
    logical_ = Size{static_cast<double>(width) / scale_, static_cast<double>(height) / scale_};
    scene_.clear();
    static_cast<void>(scene_.set_view_transform(graphics::GraphicsTransform::scaling(scale_, scale_)));
    build_scene(logical_);
}

graphics::GraphicsPresented SceneExhibit::present(graphics::GraphicsPresenter& presenter) {
    return presenter.present(scene_);
}

Point SceneExhibit::logical(Point device) const noexcept {
    const Point point{device.x / scale_, device.y / scale_};
    return point;
}

graphics::GraphicsPresented Scene3DExhibit::present(graphics::GraphicsPresenter& presenter) {
    return presenter.present(scene_);
}

PaintPath regular_polygon(std::size_t sides, double radius) {
    PaintPath path;
    const std::size_t corners = std::max<std::size_t>(sides, 3U);
    for (std::size_t corner = 0U; corner < corners; ++corner) {
        const double angle = -0.5 * 3.14159265358979323846 +
                             2.0 * 3.14159265358979323846 * static_cast<double>(corner) / static_cast<double>(corners);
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
    constexpr std::array<Color, 6> colors{accent, green, orange, violet, Color::rgba(200, 64, 96),
                                          Color::rgba(32, 150, 160)};
    return colors[index % colors.size()];
}

void GraphicsExhibitContent::presented(const graphics::GraphicsPresented&, double) {}

bool GraphicsExhibitContent::pointer(PointerAction, Point) { return false; }

GraphicsExhibitView::GraphicsExhibitView(StableId stable_id, std::unique_ptr<GraphicsExhibitContent> content)
    : Control(std::move(stable_id)), content_(std::move(content)) {}

void GraphicsExhibitView::Step::operator()() const {
    const std::shared_ptr<GraphicsExhibitView> live = view.lock();
    if (live) {
        (*live).step();
    }
}

void GraphicsExhibitView::wake() noexcept {
    if (pacer_ && idle_) {
        idle_ = false;
        has_last_ = false;
        (*pacer_).arm();
    }
}

void GraphicsExhibitView::arrange(Rect final_bounds) {
    Control::arrange(final_bounds);
    const double scale = surface_scale();
    const std::uint32_t width = static_cast<std::uint32_t>(std::max(1.0, std::round(final_bounds.width * scale)));
    const std::uint32_t height = static_cast<std::uint32_t>(std::max(1.0, std::round(final_bounds.height * scale)));
    if (width == width_ && height == height_) {
        return;
    }
    // A size change only: the scene is built for the new size, once.
    if (!presenter_.resize(width, height)) {
        return;
    }
    width_ = width;
    height_ = height;
    (*content_).build(width, height, scale);
    connect();
    wake();
}

void GraphicsExhibitView::connect() {
    const std::shared_ptr<LiveSurface>& surface = presenter_.surface();
    Window* const window = attached_window();
    if (!surface || window == nullptr || presenting_) {
        return;
    }
    const std::shared_ptr<GraphicsExhibitView> self = std::static_pointer_cast<GraphicsExhibitView>(shared_from_this());
    presenting_ = (*window).queue_live_surface_presentation(self, surface);
    pacer_ = std::make_unique<LiveSurfacePacer>(surface);
    (*pacer_).connect_ready((*window).dispatcher(), Step{self});
    idle_ = false;
    (*pacer_).arm();
}

void GraphicsExhibitView::on_attached_to_window() {
    Control::on_attached_to_window();
    connect();
}

void GraphicsExhibitView::on_detached_from_window() noexcept {
    Control::on_detached_from_window();
    pacer_.reset();
    presenting_ = false;
    has_last_ = false;
}

void GraphicsExhibitView::on_paint(Painter& painter, Rect) {
    const std::shared_ptr<LiveSurface>& surface = presenter_.surface();
    if (surface) {
        painter.draw_live_surface(surface, client_rectangle(), 1.0);
    }
    // Painted again after being hidden: frames resume.
    wake();
}

void GraphicsExhibitView::step() {
    if (!pacer_) {
        return;
    }
    if (!effectively_visible()) {
        (*pacer_).idle();
        idle_ = true;
        return;
    }
    const LivePacingResult plan = (*pacer_).plan(FrameClock::now());
    if (plan.outcome != LivePacingOutcome::frame && plan.outcome != LivePacingOutcome::deadline) {
        return;
    }
    if (!has_last_) {
        last_ = plan.frame_time;
        has_last_ = true;
        if (started_ == FrameTime{}) {
            started_ = plan.frame_time;
        }
    }
    const double seconds = std::clamp(std::chrono::duration<double>(plan.frame_time - last_).count(), 0.0, longest_step);
    last_ = plan.frame_time;
    const bool moving = (*content_).advance(seconds);
    const graphics::GraphicsPresented frame = (*content_).present(presenter_);
    const double now_seconds = std::chrono::duration<double>(plan.frame_time - started_).count();
    (*content_).presented(frame, now_seconds);
    const bool retry = frame.outcome == graphics::GraphicsPresentOutcome::no_buffer;
    if (!moving && !retry && !dragging_) {
        (*pacer_).idle();
        idle_ = true;
        has_last_ = false;
    }
}

void GraphicsExhibitView::pointer(PointerAction action, Point location) {
    const double scale = surface_scale();
    const Point device{location.x * scale, location.y * scale};
    if ((*content_).pointer(action, device)) {
        wake();
    }
}

void GraphicsExhibitView::on_mouse_down(MouseEventArgs& arguments) {
    Control::on_mouse_down(arguments);
    dragging_ = true;
    pointer(PointerAction::down, arguments.location);
}

void GraphicsExhibitView::on_mouse_move(MouseEventArgs& arguments) {
    Control::on_mouse_move(arguments);
    pointer(PointerAction::move, arguments.location);
}

void GraphicsExhibitView::on_mouse_up(MouseEventArgs& arguments) {
    Control::on_mouse_up(arguments);
    dragging_ = false;
    pointer(PointerAction::up, arguments.location);
}

} // namespace gui_forms::gallery::pages
