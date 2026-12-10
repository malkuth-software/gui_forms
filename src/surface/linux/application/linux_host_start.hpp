#pragma once

// The X11 host's start at Application::create (core/application/
// host_start.hpp): the display connection, which the run's Runtime takes in
// place of opening one. XOpenDisplay's connect and handshake (and on a
// Wayland session the on-demand start of Xwayland) overlap the program's
// data load on its worker. UI thread; neither throws.

// Xlib's display type, declared as Xlib does (typedef struct _XDisplay
// Display), so this header brings in none of Xlib's macros.
struct _XDisplay;

namespace gui_forms::host {

// Opens the display connection the run will take; idempotent.
void connect_linux_host() noexcept;

// Closes the connection when no run took it; idempotent.
void release_linux_host() noexcept;

// The connection connect opened, which the caller now owns, or null.
[[nodiscard]] _XDisplay* take_linux_connected_display() noexcept;

} // namespace gui_forms::host
