#pragma once

// The AppKit host's start at Application::create (core/application/
// host_start.hpp): NSApplication, the activation policy and the menu bar,
// and a standard titled window made ahead and kept hidden, which the run's
// first plain window takes in place of making one. AppKit's start-up waits
// on cfprefsd, LaunchServices, the Dock and the window server (about 50 ms
// warm, launch study 2.1); made at create, those waits overlap the
// program's data load on its worker. Main thread only: off it, nothing is
// made and the run starts AppKit itself.

#if defined(__OBJC__)
@class NSWindow;
#endif

namespace gui_forms::host {

// Makes what the run will take; idempotent. Never throws.
void connect_macos_host() noexcept;

// Releases the standby window when no run took it; idempotent.
void release_macos_host() noexcept;

// The program's own icon in the dock for a run outside a bundle that names
// one (CFBundleIconFile): the identity its build compiled in
// (gui_forms_application_identity), set once as the application's icon
// image. A bundle's .icns already gives the dock its icon, and a program
// that declares no identity keeps AppKit's. Idempotent; main thread; never
// throws (macos_identity_icon.mm).
void apply_identity_dock_icon() noexcept;

// Whether the menu bar is the one connect installed, unchanged since: the
// run then leaves it.
[[nodiscard]] bool macos_connected_menu_current() noexcept;

#if defined(__OBJC__)
// The standby window, which the caller now owns, or nil when connect made
// none or it was taken. It was never shown. Main thread.
[[nodiscard]] NSWindow* take_macos_standby_window() noexcept;
#endif

} // namespace gui_forms::host
