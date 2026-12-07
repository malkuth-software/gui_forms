#include "gui_forms/surface_root/sub_surface/sub_surface.hpp"

// A sub-surface's frame entry points, beside the window's (layer order,
// ruling D): each forwards to the frame sequence the presenting surfaces
// share (frame_sequence.hpp). A sub-surface has no framebuffer painter of
// its own and offers no captures; what its frames draw is the window's.

#include "frame_sequence.hpp"

#include <span>

#include <stxlib/optional.hpp>

namespace gui_forms {

stxlib::Optional<PaintReceipt> SubSurface::paint(Painter& painter, const Rect requested_damage) {
    return detail::FrameSequence(*this).paint(painter, requested_damage);
}

stxlib::Optional<PaintReceipt> SubSurface::paint(Painter& painter, const std::span<const Rect> requested_damage) {
    return detail::FrameSequence(*this).paint(painter, requested_damage);
}

DamageRegion SubSurface::take_damage() {
    return detail::FrameSequence(*this).take_damage();
}

DamageRegion SubSurface::take_damage(const PaintPlane plane) {
    return detail::FrameSequence(*this).take_damage(plane);
}

} // namespace gui_forms
