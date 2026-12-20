#pragma once

// The framebuffer host (docs/user/running-on-a-framebuffer.md): a GUI.Forms
// program straight on a Linux or FreeBSD framebuffer, with no display
// server. GUI.Forms' own window manager (src/host/surface) composes the
// windows into one surface, STXlib's display surface (stxlib/surface.hpp):
// /dev/fb0 mapped, the virtual terminal on the screen taken for graphics,
// and evdev input (keyboard, mouse, multitouch). STXlib holds every system
// call, in one shared file and a thin one per system; this host is the
// same C++ on both.
//
// Frames. The manager composes into the surface's shadow pixels (BGRA8,
// opaque) and presents the damaged rectangles; STXlib copies only the
// damaged rows into the framebuffer, through a second page where the
// device pans. The first present takes the terminal and writes the whole
// first frame, so the screen goes from the terminal's text straight to
// the painted windows, never to an empty frame.
//
// Threads. The windows stay on the run's thread (the manager's). One input
// thread reads the surface's events and posts them as the manager's input
// records; one pacer thread posts a frame record about every 16 ms while
// the manager wants frames (a live surface whose clock runs), and sleeps
// otherwise. Neither waits for the manager.
//
// Touch. A touch screen's contacts arrive as touch records: the manager
// runs the touch rules (src/host/touch) on the window a contact went down
// on, and the window's touch targeting grows small targets by the fixed
// finger size (docs/user/touch-and-control-size.md). The panel's contact
// size is never read.
//
// The terminal. A switch to another terminal (another process asking,
// or Ctrl+Alt+Fn where GUI_FORMS_FRAMEBUFFER_SWITCH_KEYS allows it) stops
// presenting; the switch back composes everything again. SIGTERM, SIGINT or
// SIGHUP closes the windows; the terminal is put back on exit and on a
// crash (STXlib's surface).

#include "gui_forms/host.hpp"
#include "gui_forms/platform/surface_host.hpp"

#include <cstdint>
#include <vector>

namespace gui_forms::host {

// Whether this run asked for the framebuffer where another host is built
// beside it: GUI_FORMS_HOST is "framebuffer". A high-integrity build reads
// no environment: false there.
[[nodiscard]] bool framebuffer_requested() noexcept;

// What the framebuffer offers: pointer, keyboard and touch input, the
// manager's windows and frames, a drawn cursor; no system dialogs,
// clipboard beyond the process, accessibility publication, tray or locale.
[[nodiscard]] HostCapabilities framebuffer_capabilities();

// Runs the windows on the framebuffer until the primary window closes.
// Returns 0 when it closed, 1 when the window manager failed, 2 when a
// window was refused, and 5 when the framebuffer, the terminal or input
// could not be opened (the reason, with STXlib's operation name, is
// written to the standard error first).
std::int32_t run_framebuffer_application(std::vector<SurfaceApplicationWindow> windows,
                                         SurfaceApplicationOptions application);

} // namespace gui_forms::host
