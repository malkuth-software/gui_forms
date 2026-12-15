#pragma once

// The Gallery's graphics exhibits: one control that shows a graphics-engine
// scene on a LiveSurface and paces it with a LiveSurfacePacer on the UI
// thread (docs/user/live-surfaces.md, "A producer on the window's UI
// thread"). The exhibit's content owns its scene; the view sizes the
// surface on arrange, steps the content by the pacer's frame times while it
// moves, idles the pacer when nothing moves or the page is hidden, and arms
// it again on input or when it is painted again. No timer, no per-frame
// layout: a frame is the content's pose change and the presenter's repair.

#include "demo_parts.hpp"

#include "gui_forms/graphics/graphics_presenter/graphics_presenter.hpp"
#include "gui_forms/graphics/graphics_scene/graphics_scene.hpp"
#include "gui_forms/graphics/graphics_scene3d/graphics_scene3d.hpp"
#include "gui_forms/types/paint_path/paint_path.hpp"
#include "gui_forms/live_surface.hpp"

#include <cstdint>
#include <memory>

namespace gui_forms::gallery::pages {

// What one exhibit shows.
class GraphicsExhibitContent {
public:
    virtual ~GraphicsExhibitContent() = default;
    // The surface is `width` by `height` device pixels at `scale` device
    // pixels per logical unit: build or re-place the scene.
    virtual void build(std::uint32_t width, std::uint32_t height, double scale) = 0;
    // Moves the scene `seconds` on (at most a tenth of a second per step);
    // false when nothing moves any more.
    [[nodiscard]] virtual bool advance(double seconds) = 0;
    // Draws one frame through `presenter`.
    [[nodiscard]] virtual graphics::GraphicsPresented present(graphics::GraphicsPresenter& presenter) = 0;
    // A presented frame's report, with the frame time in seconds.
    virtual void presented(const graphics::GraphicsPresented& frame, double now_seconds);
    // A pointer event at `device` (surface pixels); true when it moved
    // something.
    [[nodiscard]] virtual bool pointer(PointerAction action, Point device);

protected:
    GraphicsExhibitContent() = default;
    GraphicsExhibitContent(const GraphicsExhibitContent&) = default;
    GraphicsExhibitContent& operator=(const GraphicsExhibitContent&) = default;
};

// A 2D exhibit: one GraphicsScene in logical units (the view transform
// scales it to device pixels).
class SceneExhibit : public GraphicsExhibitContent {
public:
    void build(std::uint32_t width, std::uint32_t height, double scale) override;
    [[nodiscard]] graphics::GraphicsPresented present(graphics::GraphicsPresenter& presenter) override;

protected:
    // Builds the scene for a logical size; the scene is cleared first.
    virtual void build_scene(Size logical) = 0;
    [[nodiscard]] Point logical(Point device) const noexcept;

    graphics::GraphicsScene scene_{};
    double scale_{1.0};
    Size logical_{};
};

// A 3D exhibit: one GraphicsScene3D, built once, turned by its content.
class Scene3DExhibit : public GraphicsExhibitContent {
public:
    [[nodiscard]] graphics::GraphicsPresented present(graphics::GraphicsPresenter& presenter) override;

protected:
    graphics::GraphicsScene3D scene_{};
    graphics::GraphicsCamera3D camera_{};
};

// A regular polygon of `sides` corners `radius` from the origin, the first
// straight up.
[[nodiscard]] PaintPath regular_polygon(std::size_t sides, double radius);
// A full circle.
[[nodiscard]] PaintPath circle_path(Point centre, double radius);
// The scene's gallery palette entry `index` (cycled).
[[nodiscard]] Color exhibit_color(std::size_t index) noexcept;

class GraphicsExhibitView final : public Control {
public:
    GraphicsExhibitView(StableId stable_id, std::unique_ptr<GraphicsExhibitContent> content);

    [[nodiscard]] GraphicsExhibitContent& content() noexcept { return *content_; }
    // Starts frames again (the content changed from outside, a control
    // moved).
    void wake() noexcept;

    void arrange(Rect final_bounds) override;

protected:
    void on_paint(Painter& painter, Rect local_damage) override;
    void on_attached_to_window() override;
    void on_detached_from_window() noexcept override;
    void on_mouse_down(MouseEventArgs& arguments) override;
    void on_mouse_move(MouseEventArgs& arguments) override;
    void on_mouse_up(MouseEventArgs& arguments) override;

private:
    // The pacer's ready callback: posted to the UI thread after each shown
    // frame and each arm().
    struct Step final {
        std::weak_ptr<GraphicsExhibitView> view{};
        void operator()() const;
    };

    void step();
    void connect();
    void pointer(PointerAction action, Point location);

    std::unique_ptr<GraphicsExhibitContent> content_;
    graphics::GraphicsPresenter presenter_{};
    std::unique_ptr<LiveSurfacePacer> pacer_{};
    std::uint32_t width_{};
    std::uint32_t height_{};
    bool presenting_{};
    bool idle_{};
    bool has_last_{};
    FrameTime last_{};
    FrameTime started_{};
    bool dragging_{};
};

} // namespace gui_forms::gallery::pages
