#pragma once

// The authority of the MCP automation over a root's input modality (B10):
// a model's focus act says whether it came as the keyboard's or the
// pointer's, and the root's focus cue follows as it does for the user's
// own Tab or click (SurfaceRoot::route_key, route_pointer); and the read of
// the focus ring the tests compare.
//
// Holders: the automation core's act (src/controls/automation/core) and its
// tests.
//
// Stale use: the act runs on the root's thread at its own dispatcher turn,
// with the window it was posted to still joined to the core; nothing is
// kept. The functions are static.

#include "gui_forms/surface_root/surface_root.hpp"

namespace gui_forms::detail {

class SurfaceAutomationAccess final {
public:
    SurfaceAutomationAccess() = delete;

    // The modality of the focus the act just moved: the keyboard's shows
    // the focus cue (and the window's focus ring), the pointer's hides it
    // without losing focus.
    static void set_focus_modality(SurfaceRoot& root, bool keyboard) { root.set_focus_cue_visible(keyboard); }
    // The focus ring's centre line as the last settle left it (client
    // coordinates); empty when no ring shows. A read: it refreshes nothing.
    [[nodiscard]] static Rect shown_focus_ring(const SurfaceRoot& root) noexcept {
        const Rect line = root.focus_ring_.shown ? root.focus_ring_.line : Rect{};
        return line;
    }
    // Whether the shown ring pulses (motion runs and the theme's colours are
    // not high contrast's one solid colour), as the last settle left it.
    [[nodiscard]] static bool focus_ring_pulsing(const SurfaceRoot& root) noexcept {
        const bool pulsing = root.focus_ring_.shown && root.focus_ring_.pulsing;
        return pulsing;
    }
};

} // namespace gui_forms::detail
