#pragma once
// The Wayland host's entry for the Linux run (../application/linux_host.cpp):
// the choice between Wayland and X11, the early connection
// Application::create makes, and the run itself. Names no libwayland type
// but the opaque wl_display, so linux_host.cpp needs no Wayland header.
#include "gui_forms/platform/linux_host.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

struct wl_display;

namespace gui_forms::detail {
class BundledFontSet;
} // namespace gui_forms::detail

namespace gui_forms::host {

// Whether this run takes the Wayland host (docs/user/native-hosts.md,
// "Choosing the Linux host"): GUI_FORMS_LINUX_HOST=x11 forces X11 and
// =wayland asks for Wayland; otherwise Wayland when WAYLAND_DISPLAY is set.
// False in a high-integrity build, which reads no environment variable.
[[nodiscard]] bool wayland_host_chosen() noexcept;

// Connects to the compositor ahead of the run (as connect_linux_host opens
// the X display): a failed connect leaves the run to try again, then to
// fall back to X11.
void connect_wayland_host() noexcept;
// The connection connect_wayland_host made and no run took, handed over
// once (null after that or without one).
[[nodiscard]] wl_display *take_wayland_connected_display() noexcept;
// Disconnects a connection no run took.
void release_wayland_host() noexcept;

// Runs `windows` on the Wayland host: run_linux_application's own run,
// with the run's bundled fonts. nullopt, with `windows` and `application`
// untouched, when no compositor answers or it lacks a required global
// (the caller runs X11 instead); otherwise the run's exit code, as
// run_linux_application returns it.
[[nodiscard]] std::optional<std::int32_t>
run_wayland_application(std::vector<LinuxApplicationWindow> &windows, LinuxApplicationOptions &application,
                        const std::shared_ptr<gui_forms::detail::BundledFontSet> &fonts);

} // namespace gui_forms::host
