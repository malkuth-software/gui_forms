#pragma once

#include <cstdint>

namespace gui_forms {

// The native window's state, one value at a time (owner, 2026-12-04: a
// host derives a valid model state from each OS report and never mirrors OS
// state; THROW_INVENTORY W1, W2, I.3). A host reads it whole from the OS on
// each report, whatever order the reports came in:
// - minimized: iconic (Windows IsIconic, macOS isMiniaturized, X11
//   _NET_WM_STATE_HIDDEN). A state of its own, so minimised from full
//   screen is minimized, not "not full screen";
// - full_screen: the window fills its monitor with no frame (Windows: a
//   captionless window covering its monitor; macOS: the style mask's
//   full-screen bit; X11: _NET_WM_STATE_FULLSCREEN, or the host's own
//   override-redirect fallback);
// - maximized, snapped: the platform's zoomed and snapped placements;
// - normal: none of these.
enum class NativeWindowState : std::uint8_t {
    normal,
    minimized,
    maximized,
    snapped,
    full_screen,
};

} // namespace gui_forms
