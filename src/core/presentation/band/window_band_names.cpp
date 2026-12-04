// The window outer band (owner, 2026-11-08; the active border study,
// section 2.2, and the owner's answers of 2026-11-07). See
// gui_forms/presentation/band/window_band.hpp for the contract.
//
// The main sequence: Window::declare_band, set_band_appearance and
// report_native_window_state record what the application and host ask; every
// change, and every change of what the band depends on (theme, scale,
// presentation, occlusion), goes through SurfaceRoot::refresh_band, which
// resolves the reserved width and the drawn colour and applies the one
// consequence each needs: a layout for a new reserved width, damage of the
// four strips for a new colour. paint_band draws the strips last in each
// paint; band_flash_due drives a flash or a cycle.

#include "gui_forms/presentation/band/window_band.hpp"

namespace gui_forms {

const char* window_corner_preference_name(WindowCornerPreference preference) noexcept {
    switch (preference) {
    case WindowCornerPreference::system: return "system";
    case WindowCornerPreference::square: return "square";
    case WindowCornerPreference::round: return "round";
    }
    return "unknown";
}

const char* window_corner_shape_name(WindowCornerShape shape) noexcept {
    switch (shape) {
    case WindowCornerShape::unknown: return "unknown";
    case WindowCornerShape::square: return "square";
    case WindowCornerShape::rounded: return "rounded";
    }
    return "unknown";
}

const char* window_corner_source_name(WindowCornerSource source) noexcept {
    switch (source) {
    case WindowCornerSource::unknown: return "unknown";
    case WindowCornerSource::platform: return "platform";
    case WindowCornerSource::layout_region: return "layout_region";
    case WindowCornerSource::private_getter: return "private_getter";
    }
    return "unknown";
}

} // namespace gui_forms
