#include "gui_forms/surface_root/sub_surface/sub_surface_host.hpp"

#include "gui_forms/window.hpp"

// SubSurfaceHost's calls into the window's live-surface path, in the window
// area (the layer order: the surface root area names no Window behaviour).

namespace gui_forms {

void SubSurfaceHost::pair_with_window(Window& window) {
    const Control::Ptr self = shared_from_this();
    // Called once configure_region has a running sub-surface.
    static_cast<void>(window.queue_live_surface_presentation(self, (*running_).surface));
    static_cast<void>(window.require_live_surface_content(self, content_epoch_));
    static_cast<void>(window.set_live_surface_pairing_listener(self, pairing_listener()));
}

void SubSurfaceHost::withdraw_from_window(const std::shared_ptr<LiveSurface>& surface) noexcept {
    // Inside the destructor there is no owner left to name: the window
    // drops the registration with the control.
    const Control::Ptr self = weak_from_this().lock();
    Window* const window = attached_window();
    if (!self || window == nullptr || !surface) {
        return;
    }
    static_cast<void>((*window).withdraw_live_surface_presentation(self, surface));
}

} // namespace gui_forms
