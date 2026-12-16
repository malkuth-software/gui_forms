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

#include "../../surface_root/band/surface_root_band_shared.hpp"
#include "gui_forms/window.hpp"

#include "gui_forms/control/active_border/active_border.hpp"
#include "gui_forms/host/services/host_services.hpp"
#include "gui_forms/surface_material/material_fill_layer/material_fill_layer.hpp"
#include "gui_forms/surface_material/painting/surface_material_painting.hpp"
#include "gui_forms/surface_material/types/surface_material_types.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "../../display/recording_painter/recording_painter.hpp"
#include "../../failure/fail_fast.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <optional>
#include <stxlib/optional.hpp>
#include <span>
#include <stdexcept>

namespace gui_forms {

namespace {

double widest_edge(const Insets& widths) noexcept {
    const double widest = std::max(std::max(widths.left, widths.top), std::max(widths.right, widths.bottom));
    return widest;
}

bool band_width_valid(double width) noexcept {
    const bool valid = std::isfinite(width) && width >= 0.0 && width <= maximum_band_width;
    return valid;
}

} // namespace

bool window_band_options_valid(const WindowBandOptions& options) noexcept {
    bool width = band_width_valid(options.width);
    if (options.edges.present()) {
        const WindowBandEdges& edges = (*options.edges.value());
        width = band_width_valid(edges.left) && band_width_valid(edges.top) && band_width_valid(edges.right) &&
                band_width_valid(edges.bottom);
    }
    const bool full_screen =
        options.full_screen == WindowBandFullScreen::stays || options.full_screen == WindowBandFullScreen::hides;
    return width && full_screen;
}

bool window_band_texture_valid(const WindowBandTexture& texture) noexcept {
    const bool opacity = std::isfinite(texture.opacity) && texture.opacity >= 0.0 && texture.opacity <= 1.0;
    if (!opacity) {
        return false;
    }
    switch (texture.source) {
    case WindowBandTextureSource::procedural: break;
    case WindowBandTextureSource::finish:
        // The glint's cost is refused over a window's strips.
        if (texture.finish.kind == FinishKind::glint) {
            return false;
        }
        break;
    default: return false;
    }
    // Assembling the material allocates; a failure to allocate is reported
    // and ends the process (STXC A5; MEM52 deviation, fail-fast stop).
    try {
        const SurfaceMaterial material = band_texture_material(texture);
        const bool valid = valid_surface_material(material);
        return valid;
    } catch (const std::exception& error) {
        detail::fail_fast("window_band.texture_valid", error.what());
    }
}

bool window_band_appearance_valid(const WindowBandAppearance& appearance) noexcept {
    const bool known = appearance.state == WindowBandState::rest || appearance.state == WindowBandState::lit ||
                       appearance.state == WindowBandState::flashing || appearance.state == WindowBandState::cycling ||
                       appearance.state == WindowBandState::sweeping;
    bool role = false;
    switch (appearance.lit_role) {
    case WindowBandColourRole::theme:
    case WindowBandColourRole::focus:
    case WindowBandColourRole::accent:
    case WindowBandColourRole::accent_light:
    case WindowBandColourRole::text:
    case WindowBandColourRole::border: role = true; break;
    default: role = false; break;
    }
    const bool frequency = std::isfinite(appearance.frequency) && appearance.frequency >= 0.0;
    const bool texture = appearance.texture.absent() || window_band_texture_valid((*appearance.texture.value()));
    return known && role && frequency && texture;
}

// --- The window's band API --------------------------------------------------

void Window::declare_band(const WindowBandOptions& options) {
    require_root_thread("band declaration");
    if (!window_band_options_valid(options)) {
        throw std::invalid_argument(
            "GUI.Forms band widths must be finite from 0 to 32 with a known full-screen choice");
    }
    owned_band().declared = true;
    owned_band().options = options;
    refresh_band();
}

void Window::undeclare_band() {
    require_root_thread("band removal");
    if (!owned_band().declared) {
        return;
    }
    owned_band().declared = false;
    refresh_band();
}

void Window::set_band_appearance(const WindowBandAppearance& appearance) {
    require_root_thread("band appearance");
    if (!window_band_appearance_valid(appearance)) {
        throw std::invalid_argument(
            "GUI.Forms band appearance needs a known state and role, a finite frequency not below 0 and a valid "
            "texture");
    }
    if (owned_band().appearance == appearance) {
        return;
    }
    owned_band().appearance = appearance;
    refresh_band();
}

WindowBandSnapshot Window::band_snapshot() const noexcept {
    // Reduced motion stills a flash at the settle: a read settles an owed
    // presentation write first.
    static_cast<void>(presentation_settings());
    WindowBandSnapshot snapshot{};
    snapshot.declared = owned_band().declared;
    snapshot.reserved = any_edge(owned_band().reserved);
    snapshot.width = widest_edge(owned_band().reserved);
    snapshot.edges = owned_band().reserved;
    snapshot.options = owned_band().options;
    snapshot.appearance = owned_band().appearance;
    snapshot.drawn = owned_band().drawn;
    snapshot.flashing = owned_band().flashing;
    snapshot.cycling = owned_band().cycling;
    snapshot.frequency = owned_band().frequency;
    snapshot.textured = owned_band().textured;
    snapshot.corners = owned_band().corners;
    snapshot.flash_changes = owned_band().flash_changes;
    snapshot.cycle_frames = owned_band().cycle_frames;
    snapshot.moving = owned_band().moving;
    snapshot.motion_phase = owned_band().motion_phase;
    snapshot.motion_frames = owned_band().motion_frames;
    return snapshot;
}

WindowShapingReport Window::shaping_report() const {
    WindowShapingReport report{};
    report.full_screen = owned_band().full_screen;
    report.preference = owned_band().corner_preference;
    report.corners = owned_band().corners;
    if (owned_host_services() == nullptr) {
        return report;
    }
    const HostServicesSnapshot services = (*owned_host_services()).snapshot();
    const HostCapabilities& capabilities = services.capabilities;
    report.host_attached = true;
    report.corners_reported = capabilities.supports(HostCapability::window_corners);
    report.state_reported = capabilities.supports(HostCapability::window_state_reports);
    if (report.corners_reported) {
        report.square_corners = capabilities.window_corner_shapes.square;
        report.rounded_corners = capabilities.window_corner_shapes.rounded;
    }
    // No host draws the band natively yet (the Windows 11 contract is
    // written for its host: docs/user/window-band.md).
    report.native_border = false;
    return report;
}

void Window::report_native_window_state(NativeWindowState state) {
    require_root_thread("window state report");
    const bool full_screen = state == NativeWindowState::full_screen;
    // Minimised is a model state: the window rests while it holds.
    set_native_window_state(state);
    if (owned_band().full_screen == full_screen) {
        return;
    }
    owned_band().full_screen = full_screen;
    refresh_band();
}

void Window::set_corner_preference(WindowCornerPreference preference) {
    require_root_thread("corner preference");
    const bool known = preference == WindowCornerPreference::system || preference == WindowCornerPreference::square ||
                       preference == WindowCornerPreference::round;
    if (!known) {
        throw std::invalid_argument("GUI.Forms corner preference is not a WindowCornerPreference");
    }
    if (owned_band().corner_preference == preference) {
        return;
    }
    owned_band().corner_preference = preference;
    apply_corner_preference();
}

void Window::set_system_border_colour(stxlib::Optional<Color> colour) {
    require_root_thread("system border color");
    system_border_colour_ = colour;
    if (owned_host_services() != nullptr) {
        static_cast<void>((*owned_host_services()).apply_system_border_colour(colour));
    }
}

void Window::apply_corner_preference() {
    WindowCornerReport report{};
    // A border colour set before the host attached reaches it now.
    if (owned_host_services() != nullptr && system_border_colour_.present()) {
        static_cast<void>((*owned_host_services()).apply_system_border_colour(system_border_colour_));
    }
    if (owned_host_services() != nullptr) {
        const HostWindowCornersResult applied = (*owned_host_services()).apply_window_corners(owned_band().corner_preference);
        report = applied.report;
    }
    if (report == owned_band().corners) {
        return;
    }
    // The old corners' reach and the new: each repaints its strips.
    damage_band_strips(owned_band().reserved);
    owned_band().corners = report;
    damage_band_strips(owned_band().reserved);
}

} // namespace gui_forms
