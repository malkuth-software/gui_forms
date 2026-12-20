// The Haiku host: GUI.Forms' single-surface window manager
// (src/host/surface) in one window of Haiku's Application Kit. A BWindow
// holds one BView whose pixels are a BBitmap the manager composes into; the
// view's messages are the manager's input records, and the window's close
// is the primary window's close query. Haiku's decorator frames the
// window, so the primary window is unframed inside it, as in a browser;
// owned windows, popups and dialogs are the manager's layers within it.
//
// Threads: the program's initial thread runs the manager
// (run_surface_application), as on every other host. The Application Kit's
// BApplication runs its message loop on a thread of its own, which the host
// starts and ends; the BWindow's loop is the kit's window thread. The host
// paints the first frame into the bitmap before it calls Show(), so the
// window never appears without its content (paint first, then display).
#pragma once

#include "gui_forms/host.hpp"
#include "gui_forms/platform/surface_host.hpp"

#include <cstdint>
#include <vector>

namespace gui_forms::host {

[[nodiscard]] HostCapabilities haiku_capabilities();

std::int32_t run_haiku_application(std::vector<SurfaceApplicationWindow> windows,
                                   SurfaceApplicationOptions application);

} // namespace gui_forms::host
