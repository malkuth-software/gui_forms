#pragma once

// GUI.Forms graphics: a scene's frames on a LiveSurface. The presenter
// owns an opaque surface (LiveSurfaceDescription::opaque, the native pixel
// format) and, per frame, settles the scene, takes a free buffer and
// repairs in it only what differs from the newest frame: the scene's new
// damage plus whatever the frames published since that buffer's own frame
// changed (buffer age, as EGL_EXT_buffer_age and DXGI's dirty rects). It
// publishes the new damage's bounds, so the window presents only those
// pixels.
//
// A control places the surface (Painter::draw_live_surface) and paces
// frames with a LiveSurfacePacer; the Gallery's graphics exhibits are the
// pattern. UI thread (one thread at a time).

#include "gui_forms/graphics/graphics_scene/graphics_scene.hpp"
#include "gui_forms/graphics/graphics_scene3d/graphics_scene3d.hpp"
#include "gui_forms/graphics/graphics_types/graphics_types.hpp"
#include "gui_forms/live_surface/surface/live_surface.hpp"

#include <stxlib/vector.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace gui_forms::graphics {

enum class GraphicsPresentOutcome : std::uint8_t {
    published, // a frame went out
    unchanged, // nothing to draw
    no_buffer, // every buffer is ahead of the screen: try on the next presented wake
    failed,    // see check; the damage stays for the next try
};

struct GUI_FORMS_API GraphicsPresented final {
    GraphicsPresentOutcome outcome{GraphicsPresentOutcome::unchanged};
    GraphicsCheck check{GraphicsCheck::ok};
    GraphicsStatistics statistics{};
    // Microseconds spent settling and drawing the frame (not presenting it).
    std::uint64_t draw_microseconds{};
    std::uint64_t generation{};
};

// Anything else that draws whole frames into a graphics target (a 3D plot
// through Plot3DScene::render, a producer of its own).
class GUI_FORMS_API GraphicsFrameSource {
public:
    virtual ~GraphicsFrameSource() = default;
    // Whether the next frame differs from the last one drawn.
    [[nodiscard]] virtual bool changed() const = 0;
    // Draws a whole opaque frame; a failure leaves the target unread.
    [[nodiscard]] virtual GraphicsCheck draw(const GraphicsTarget& target, GraphicsStatistics& statistics) = 0;

protected:
    GraphicsFrameSource() = default;
    GraphicsFrameSource(const GraphicsFrameSource&) = default;
    GraphicsFrameSource& operator=(const GraphicsFrameSource&) = default;
    GraphicsFrameSource(GraphicsFrameSource&&) = default;
    GraphicsFrameSource& operator=(GraphicsFrameSource&&) = default;
};

class GUI_FORMS_API GraphicsPresenter final {
public:
    // The frames whose damage is kept for buffer-age repair; a buffer older
    // than that is repaired whole.
    static constexpr std::size_t kept_frames = 8U;

    // A presenter with no surface until the first resize.
    GraphicsPresenter() noexcept = default;

    // Gives the surface `width` by `height` device pixels (made on the first
    // call). False when the surface refuses (a write lease is held); throws
    // what LiveSurface::create and reconfigure throw.
    [[nodiscard]] bool resize(std::uint32_t width, std::uint32_t height);
    [[nodiscard]] const std::shared_ptr<LiveSurface>& surface() const noexcept { return surface_; }

    // One frame of `scene` (its extent set to the surface's first).
    [[nodiscard]] GraphicsPresented present(GraphicsScene& scene);
    // One frame of `scene`, drawn whole when it changed.
    [[nodiscard]] GraphicsPresented present(GraphicsScene3D& scene);
    // One whole frame of `source` when it changed.
    [[nodiscard]] GraphicsPresented present(GraphicsFrameSource& source);

private:
    struct KeptFrame final {
        std::uint64_t generation{};
        bool whole{};
        std::size_t count{};
        std::array<Rect, GraphicsScene::maximum_damage_rectangles> rectangles{};
    };

    void keep(std::uint64_t generation, bool whole, std::span<const Rect> damage) noexcept;

    std::shared_ptr<LiveSurface> surface_{};
    std::uint32_t width_{};
    std::uint32_t height_{};
    std::array<KeptFrame, kept_frames> kept_{};
    std::size_t next_kept_{};
    // The region one frame repairs, kept so frames do not allocate.
    stxlib::Vector<Rect> repair_{};
};

} // namespace gui_forms::graphics
