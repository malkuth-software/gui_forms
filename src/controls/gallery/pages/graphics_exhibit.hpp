#pragma once

// The Gallery's graphics exhibits: a public DrawingSurface showing a
// graphics-engine scene on a LiveSurface, paced by a LiveSurfacePacer on the
// UI thread (docs/user/live-surfaces.md, "A producer on the window's UI
// thread"). GraphicsExhibit<Content> sizes the surface when the view's
// arranged bounds change, steps the content by the pacer's frame times while
// it moves, idles the pacer when nothing moves or the page is hidden, and
// arms it again on input or when the view is painted again. No timer, no
// per-frame layout: a frame is the content's pose change and the
// presenter's repair.
//
// Content is a plain class (Gallery pages subclass no control) with:
//   void build(std::uint32_t width, std::uint32_t height, double scale);
//   bool advance(double seconds);          // false: nothing moves any more
//   graphics::GraphicsPresented present(graphics::GraphicsPresenter&);
//   void presented(const graphics::GraphicsPresented&, double now_seconds);
//   bool pointer(PointerAction, Point device);  // true: something moved

#include "demo_parts.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/controls/drawing_surface.hpp"
#include "gui_forms/graphics/graphics_presenter/graphics_presenter.hpp"
#include "gui_forms/graphics/graphics_scene/graphics_scene.hpp"
#include "gui_forms/graphics/graphics_scene3d/graphics_scene3d.hpp"
#include "gui_forms/live_surface.hpp"
#include "gui_forms/types/paint_path/paint_path.hpp"
#include "gui_forms/window/window.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

namespace gui_forms::gallery::pages {

// A 2D exhibit's scene in logical units: the view transform scales it to
// device pixels.
struct ExhibitScene2D final {
    graphics::GraphicsScene scene{};
    double scale{1.0};
    Size logical{};

    // Clears the scene for a surface of `width` by `height` device pixels.
    void reset(std::uint32_t width, std::uint32_t height, double device_scale);
    [[nodiscard]] Point logical_point(Point device) const noexcept;
};

// A regular polygon of `sides` corners `radius` from the origin, the first
// straight up.
[[nodiscard]] PaintPath regular_polygon(std::size_t sides, double radius);
// A full circle.
[[nodiscard]] PaintPath circle_path(Point centre, double radius);
// The exhibits' palette entry `index` (cycled).
[[nodiscard]] Color exhibit_color(std::size_t index) noexcept;

// The exhibit's state, shared by the page's handler owner and the callbacks
// (paint, pacer) that hold it weakly.
template <typename Content>
struct ExhibitState final {
    Content content{};
    std::shared_ptr<DrawingSurface> view{};
    graphics::GraphicsPresenter presenter{};
    std::unique_ptr<LiveSurfacePacer> pacer{};
    std::uint32_t width{};
    std::uint32_t height{};
    bool presenting{};
    bool idle{};
    bool has_last{};
    bool dragging{};
    FrameTime last{};
    FrameTime started{};
    bool started_set{};


    void wake() noexcept {
        if (pacer && idle) {
            idle = false;
            has_last = false;
            (*pacer).arm();
        }
    }

    // A frame: the pacer's ready callback.
    void step() {
        if (!pacer) {
            return;
        }
        if (!(*view).effectively_visible()) {
            (*pacer).idle();
            idle = true;
            return;
        }
        const LivePacingResult plan = (*pacer).plan(FrameClock::now());
        if (plan.outcome != LivePacingOutcome::frame && plan.outcome != LivePacingOutcome::deadline) {
            return;
        }
        if (!started_set) {
            started = plan.frame_time;
            started_set = true;
        }
        if (!has_last) {
            last = plan.frame_time;
            has_last = true;
        }
        const double seconds = std::clamp(std::chrono::duration<double>(plan.frame_time - last).count(), 0.0, 0.1);
        last = plan.frame_time;
        const bool moving = content.advance(seconds);
        const graphics::GraphicsPresented frame = content.present(presenter);
        content.presented(frame, std::chrono::duration<double>(plan.frame_time - started).count());
        const bool retry = frame.outcome == graphics::GraphicsPresentOutcome::no_buffer;
        if (!moving && !retry && !dragging) {
            (*pacer).idle();
            idle = true;
            has_last = false;
        }
    }
};

template <typename Content>
struct ExhibitStep final {
    std::weak_ptr<ExhibitState<Content>> state{};
    void operator()() const {
        const std::shared_ptr<ExhibitState<Content>> live = state.lock();
        if (live) {
            (*live).step();
        }
    }
};

// The view's paint: the newest frame of the surface, and frames resume when
// the view is painted again after being hidden.
template <typename Content>
struct ExhibitPaint final {
    std::weak_ptr<ExhibitState<Content>> state{};
    void operator()(Painter& painter, Rect bounds, Rect) const {
        const std::shared_ptr<ExhibitState<Content>> live = state.lock();
        if (!live) {
            return;
        }
        const std::shared_ptr<LiveSurface>& surface = (*live).presenter.surface();
        if (surface) {
            painter.draw_live_surface(surface, bounds, 1.0);
        }
        (*live).wake();
    }
};

// The page's handler owner for one exhibit.
template <typename Content>
class GraphicsExhibit final : public gui_forms::Component {
public:
    GraphicsExhibit(std::string stable_id, std::string accessible_name)
        : state_(gui_forms::detail::make_library_shared<ExhibitState<Content>>()) {
        (*state_).view = make_control<DrawingSurface>(StableId(std::move(stable_id)));
        (*(*state_).view).accessible_name = std::move(accessible_name);
        (*(*state_).view).set_paint_callback(ExhibitPaint<Content>{state_});
        on((*(*state_).view).arranged_bounds_changed(), *this, &GraphicsExhibit::on_arranged);
        on((*(*state_).view).mouse_down(), *this, &GraphicsExhibit::on_down);
        on((*(*state_).view).mouse_move(), *this, &GraphicsExhibit::on_move);
        on((*(*state_).view).mouse_up(), *this, &GraphicsExhibit::on_up);
    }

    [[nodiscard]] const std::shared_ptr<DrawingSurface>& view() const noexcept { return (*state_).view; }
    [[nodiscard]] Content& content() noexcept { return (*state_).content; }
    // Starts frames again after the content changed from outside. Connects
    // first, which may throw (an event handler calls it).
    void wake() {
        connect();
        (*state_).wake();
    }

private:
    [[nodiscard]] double scale() const noexcept {
        Window* const window = (*(*state_).view).attached_window();
        return window == nullptr ? 1.0 : (*window).scale();
    }

    // Registers the surface with the window and the pacer with its
    // dispatcher, once both exist.
    void connect() {
        ExhibitState<Content>& state = *state_;
        const std::shared_ptr<LiveSurface>& surface = state.presenter.surface();
        Window* const window = (*state.view).attached_window();
        if (!surface || window == nullptr || state.pacer) {
            return;
        }
        state.presenting = (*window).queue_live_surface_presentation(state.view, surface);
        state.pacer = std::make_unique<LiveSurfacePacer>(surface);
        (*state.pacer).connect_ready((*window).dispatcher(), ExhibitStep<Content>{state_});
        state.idle = false;
        (*state.pacer).arm();
    }

    void on_arranged(Rect bounds) {
        ExhibitState<Content>& state = *state_;
        const double device_scale = scale();
        const std::uint32_t width = static_cast<std::uint32_t>(std::max(1.0, std::round(bounds.width * device_scale)));
        const std::uint32_t height = static_cast<std::uint32_t>(std::max(1.0, std::round(bounds.height * device_scale)));
        if (width != state.width || height != state.height) {
            if (!state.presenter.resize(width, height)) {
                return;
            }
            state.width = width;
            state.height = height;
            state.content.build(width, height, device_scale);
        }
        wake();
    }

    void pointer(PointerAction action, Point location) {
        const double device_scale = scale();
        const Point device{location.x * device_scale, location.y * device_scale};
        if ((*state_).content.pointer(action, device)) {
            wake();
        }
    }

    void on_down(const MouseEventArgs& arguments) {
        (*state_).dragging = true;
        pointer(PointerAction::down, arguments.location);
    }
    void on_move(const MouseEventArgs& arguments) { pointer(PointerAction::move, arguments.location); }
    void on_up(const MouseEventArgs& arguments) {
        (*state_).dragging = false;
        pointer(PointerAction::up, arguments.location);
    }

    std::shared_ptr<ExhibitState<Content>> state_;
};

// Builds an exhibit of default-made Content, keeps it with the page and
// places its view.
template <typename Content>
[[nodiscard]] std::shared_ptr<GraphicsExhibit<Content>> add_exhibit(Surface& body, PageContext& context,
                                                                    std::string stable_id, std::string name,
                                                                    Rect bounds) {
    const std::shared_ptr<GraphicsExhibit<Content>> exhibit =
        gui_forms::detail::make_library_shared<GraphicsExhibit<Content>>(std::move(stable_id), std::move(name));
    context.components.add(exhibit);
    body.add_at((*exhibit).view(), bounds);
    return exhibit;
}

} // namespace gui_forms::gallery::pages
