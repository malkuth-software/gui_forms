#pragma once

#include "gui_forms/export/application_export.hpp"

#include <cstdint>

namespace gui_forms {

// Told that a live surface's frame was presented unpaired: older than the
// content tag its control required (Window::require_live_surface_content),
// once per required tag. Called on the window's thread only, through the
// window's dispatcher, never inside the present path that found it; a
// listener the control released first receives nothing.
class GUI_FORMS_API LiveSurfacePairingListener {
public:
    virtual ~LiveSurfacePairingListener() = default;
    virtual void live_surface_pairing_missed(std::uint64_t content_tag) = 0;
    // The window can make framebuffers: a painter was attached
    // (SurfaceRoot::set_framebuffer_painter) while the control's surface was
    // registered. A control that configured its producer before then, when
    // create_framebuffer answered null, sends the configuration again. Told
    // through the window's dispatcher, like the pairing notice, once per
    // attach. Does nothing unless overridden.
    virtual void live_surface_framebuffer_available() {}
};

} // namespace gui_forms
