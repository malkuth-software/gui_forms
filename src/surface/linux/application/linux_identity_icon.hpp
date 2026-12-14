#pragma once

// The program's own icon and class on its X11 windows, from the identity
// its build compiled in (gui_forms_application_identity,
// gui_forms/application/application_identity): _NET_WM_ICON at every
// embedded size, written when a window is made and whenever the program
// clears its own icon (Window::icon), and WM_CLASS's class, which the
// installed .desktop file's StartupWMClass names, so the dock and the
// switcher join the window to its launcher. A program that declares no
// identity keeps no icon and the class "GUI.Forms". UI thread.

#include <X11/Xlib.h>

#include <vector>

namespace gui_forms::host {

// The identity's icon as _NET_WM_ICON's CARDINALs (width, height, then
// straight-alpha ARGB pixels, for each size, smallest first), decoded once
// for the process; empty when the program embeds no icon or none decodes.
[[nodiscard]] const std::vector<unsigned long>& identity_wm_icon();

// Writes identity_wm_icon() as `window`'s _NET_WM_ICON (`property`), or
// deletes the property when it is empty.
void write_identity_wm_icon(Display* display, ::Window window, Atom property);

// WM_CLASS's class: the identity's identifier, or "GUI.Forms". Static storage.
[[nodiscard]] const char* identity_wm_class();

} // namespace gui_forms::host
