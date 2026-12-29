#include "gui_forms/window.hpp"

// The window's frame entry points: each forwards to the frame sequence the
// presenting surfaces share (frame_sequence.hpp). The framebuffer painter
// is the window's alone (its live surfaces hear of it).

#include "frame_sequence.hpp"
#include "gui_forms/paint_framebuffer.hpp"
#include "../../surface_root/access/surface_frame_access.hpp"

#include <memory>
#include <optional>
#include <span>

#include <stxlib/optional.hpp>

namespace gui_forms {

void Window::set_framebuffer_painter(Painter* const painter) {
    using Access = detail::SurfaceFrameAccess;
    require_root_thread("set_framebuffer_painter");
    const bool composed_before = Access::band_composed_at_present(*this);
    Access::framebuffer_painter(*this) = painter;
    // The band's rendered strips belong to the previous renderer; a band
    // that moves into or out of present time is painted again.
    for (std::unique_ptr<PaintFramebuffer>& strip : Access::band_strip_framebuffers(*this)) {
        strip.reset();
    }
    Access::band_strips_generation(*this) = 0U;
    Access::release_focus_ring_splash(*this);
    if (composed_before != Access::band_composed_at_present(*this)) {
        Access::repaint_band_strips(*this);
    }
    // The backplane replay's framebuffer belongs to the previous renderer.
    Access::backplane_framebuffer(*this).reset();
    Access::backplane_framebuffer_scale(*this) = 0.0;
    // Chunks prepared for the previous painter are stale for this one, even
    // one made again at the freed one's address (audit 2026-12-20 Q17-005 a):
    // the next preparation takes a new epoch.
    Access::frame(*this).preparation.painter_replaced();
    // A sub-surface configured before the painter came (a macOS view attaches
    // and its fonts load after the tree is laid out) got no framebuffer;
    // its host sends the configuration again on this notice, not on a resize.
    if (painter != nullptr && Access::presenting_window(*this) == this) {
        notice_framebuffer_available();
    }
}

stxlib::Optional<ControlSnapshot> Window::snapshot_control(const Control::Ptr& control, const double scale) {
    return detail::FrameSequence(*this).snapshot_control(control, scale);
}

std::optional<WindowCapture> Window::capture_window(const WindowCaptureOptions& options) {
    return detail::FrameSequence(*this).capture_window(options);
}

std::optional<WindowCapture> Window::capture_control(const Control::Ptr& control,
                                                     const ControlCaptureOptions& options) {
    return detail::FrameSequence(*this).capture_control(control, options);
}

stxlib::Optional<PaintReceipt> Window::paint(Painter& painter, const Rect requested_damage) {
    return detail::FrameSequence(*this).paint(painter, requested_damage);
}

stxlib::Optional<PaintReceipt> Window::paint(Painter& painter, const std::span<const Rect> requested_damage) {
    return detail::FrameSequence(*this).paint(painter, requested_damage);
}

DamageRegion Window::take_damage() {
    return detail::FrameSequence(*this).take_damage();
}

DamageRegion Window::take_damage(const PaintPlane plane) {
    return detail::FrameSequence(*this).take_damage(plane);
}

} // namespace gui_forms
