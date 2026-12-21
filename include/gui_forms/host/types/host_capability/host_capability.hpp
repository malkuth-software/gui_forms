#pragma once

#include <cstdint>

namespace gui_forms {

enum class HostCapability : std::uint64_t {
    none = 0,
    lifecycle = 1ULL << 0U,
    scale_notifications = 1ULL << 1U,
    monitor_geometry = 1ULL << 2U,
    occlusion = 1ULL << 3U,
    scheduled_wake = 1ULL << 4U,
    pointer_input = 1ULL << 5U,
    keyboard_input = 1ULL << 6U,
    text_composition = 1ULL << 7U,
    pointer_capture = 1ULL << 8U,
    cursor = 1ULL << 9U,
    clipboard = 1ULL << 10U,
    typed_drag_destination = 1ULL << 11U,
    dialogs = 1ULL << 12U,
    menus = 1ULL << 13U,
    font_discovery = 1ULL << 14U,
    accessibility = 1ULL << 15U,
    typed_drag_source = 1ULL << 16U,
    sound_cues = 1ULL << 17U,
    clipboard_images = 1ULL << 18U,
    // The adapter can encode its presented framebuffer to a PNG file on
    // request (see the capture_path host option). Additive flag; no protocol
    // version change.
    frame_capture = 1ULL << 19U,
    // Notification-area (system tray) icons with click, double-click and
    // context events. Reported only where a tray is present (on X11, where a
    // system tray owns the _NET_SYSTEM_TRAY_Sn selection at startup).
    // Additive flags; no protocol version change.
    notification_area = 1ULL << 20U,
    // Notification text (a balloon or banner) shown from a tray icon.
    notification_area_messages = 1ULL << 21U,
    // A native menu shown from a tray icon (show_tray_menu).
    notification_area_menus = 1ULL << 22U,
    // Application-scope windowing.
    // Each is reported separately so a host that can do one and not another
    // says so. Additive flags; no protocol version change.
    // Owned windows opened and destroyed while the application runs.
    runtime_windows = 1ULL << 23U,
    // Window frames read and requested in desktop logical units, with a
    // frame-changed report for every native move or resize.
    window_frames = 1ULL << 24U,
    // The pointer's position in desktop logical units, outside any window.
    screen_pointer = 1ULL << 25U,
    // Which of the application's windows is topmost at a desktop point.
    window_at_point = 1ULL << 26U,
    // Bringing one window to the front of the application's own windows.
    window_ordering = 1ULL << 27U,
    // Compositor cooperation (stage T5, notes:planning/stages/T5-compositor/
    // PLAN.md §2.1). Each is true only where the adapter implements it; what
    // the compositor allows now is the live CompositorState.
    // A window presented with per-pixel premultiplied alpha, whenever the
    // compositor state allows it (WindowBackdrop::transparent).
    transparent_windows = 1ULL << 28U,
    // A system material behind a transparent window (window_material,
    // transient_material).
    window_backdrops = 1ULL << 29U,
    // Compositor and preference changes reported at run time
    // (HostCompositorEvent after the first report).
    compositor_notifications = 1ULL << 30U,
    // The host's high-contrast and reduced-transparency settings reported
    // and fed to each window's PresentationSettings.
    presentation_preferences = 1ULL << 31U,
    // Transient surfaces (owner, 2026-11-08: APP_WINDOW_RULES_DESIGN Part
    // S): Splash windows (tooltips, the splashscreen) and Popup windows
    // (menus, drop-downs, pickers) opened during the run, translucent with
    // the core's shadow and fade where the compositor allows it
    // (HostWindowing::supports_popup_windows, supports_splash_windows,
    // transient_windows_translucent). Additive flags; no protocol version
    // change.
    transient_surfaces = 1ULL << 32U,
    // Transient surfaces may be opaque, with no shadow or fade, as the
    // compositor decides at run time (X11 without a compositing manager;
    // owner, 2026-11-08: Q-S2 (b)). Reported with transient_surfaces.
    opaque_transient_surfaces = 1ULL << 33U,
    // The window's corner shape requested and reported
    // (HostServices::apply_window_corners; owner, 2026-11-08: the window
    // outer band follows the host's corners only where the host reports
    // them). Windows 11 shapes them (DWM corner preference); macOS only
    // reports them (square in full screen and borderless, unknown in a
    // titled window); X11 reports nothing and the band draws square. The
    // shapes a host may report are HostCapabilities::window_corner_shapes.
    // Additive flag; no protocol version change.
    window_corners = 1ULL << 34U,
    // The host reports the native window's state (HostWindowStateEvent:
    // full screen, and the changes that can reshape its corners, such as
    // maximize, snap and restore) after attach and whenever it changes
    // (owner, 2026-11-08: the window outer band hides in full screen when
    // declared so). Windows, macOS and X11. Host protocol version 12.
    window_state_reports = 1ULL << 35U,
    // The host read the platform's locale into HostCapabilities::locale
    // (HostLocale: the date and time patterns, names, number separators
    // and first day of the week; exhibit gap E11). Without it the record
    // holds the portable default. macOS, Linux and Windows (the user's
    // locale through GetLocaleInfoEx). Host protocol version 14.
    locale = 1ULL << 36U,
    // Bit 37 is retired: it was hosted_content (a sub-surface program in a
    // process of its own), removed before the 1.0.9 promise. Never reused.
    // Relative pointer mode (cp34; host protocol version 15;
    // events/relative_pointer). relative_pointer: the host sends motion
    // deltas (HostRelativeMotionEvent) and hides and locks the pointer;
    // raw_pointer_motion: unaccelerated deltas where asked;
    // pointer_confinement: the pointer kept inside a rectangle;
    // pointer_warp: the pointer moved by request (HostServices::
    // warp_pointer). Each is reported only where the adapter implements it.
    relative_pointer = 1ULL << 38U,
    raw_pointer_motion = 1ULL << 39U,
    pointer_confinement = 1ULL << 40U,
    pointer_warp = 1ULL << 41U,
    // The host opens a web or mail address in the user's own browser or
    // mail program (HostServices::open_url; the business card's website).
    // Each host reports it where it has the platform's handler: Windows
    // (ShellExecuteW), macOS (NSWorkspace) and X11 (xdg-open, found when
    // the address is opened). Additive flag; no protocol version change.
    open_url = 1ULL << 42U,
    // The presentation shim,
    // reserved in fold order before the C ABI seal. Each is reported only
    // where the adapter implements it. Additive flags; no protocol version
    // change.
    // direct_buffers: frames are written blind, with CPU pixels, into a
    // buffer the presenter owns, never through a GPU API of the program's
    // own. Reported only by GUI.Forms' own window manager (src/host/surface/),
    // whose surface is its direct path. The native hosts never report it:
    // their direct paths (macOS IOSurface, X11 Present, Wayland wl_shm) were
    // retired unverified, and GUI_FORMS_PRESENT=direct now only warns. The
    // bit stays because the C ABI is sealed.
    direct_buffers = 1ULL << 43U,
    // host_scroll: a scroll copy (SurfaceRoot::request_scroll_copy) moves
    // the pixels already presented in the window system's storage, and only
    // the band it exposed is copied.
    host_scroll = 1ULL << 44U,
    // reference_presentation: the host is GUI.Forms' own window manager
    // (src/host/surface/), whose presentation is the reference behavior
    // the platform paths' traces are compared against.
    reference_presentation = 1ULL << 45U,
    // Bits 46 to 48 are reserved, never reported and never reassigned: they
    // held the GPU-backed buffer routes (CAMetalLayer drawables, X11 DRI3
    // pixmaps, Wayland linux-dmabuf), withdrawn before the C ABI seal
    // because GUI.Forms has no GPU surfaces.
    // Desktop notifications through the platform's notification service
    // (HostServices::show_desktop_notification): UNUserNotificationCenter
    // in a macOS application bundle, toast notifications on Windows for a
    // packaged process or one with an explicit AppUserModelID, and the
    // freedesktop notification service where the session bus has one. C ABI:
    // GF_HOST_CAPABILITY_DESKTOP_NOTIFICATIONS (1.7). Additive flag; no
    // protocol version change.
    desktop_notifications = 1ULL << 49U,
    // safe_insets: the host reports the edges of the client area it or the
    // device hides: a notch or rounded
    // corners in full screen on macOS, the part of the canvas the browser
    // does not show on the web. Host protocol version 16.
    safe_insets = 1ULL << 50U,
    // accessibility_preferences: the host reads the user's reduced-motion
    // and text-size settings, and contrast short of high contrast, into
    // CompositorState (reduced_motion, text_scale, increased_contrast) and
    // reports their changes; a window takes reduced motion and text scale
    // into its PresentationSettings. Not in the C ABI yet. Additive flag;
    // no protocol version change.
    accessibility_preferences = 1ULL << 51U,
    // printing: the host prints a program's sheets through the platform's
    // print facility (HostServices::print_sheets; PrintDialog is the
    // program's entry): NSPrintOperation on macOS, the common print dialog
    // and GDI on Windows, and `lp` on Linux and FreeBSD, reported there when
    // `lp` is on PATH at startup. print_dialog: the facility asks its own
    // questions (printer, copies, paper) in a native dialog inside
    // print_sheets, and has its own page setup (show_page_setup): macOS and
    // Windows. Without it the program's PrintDialog asks them in GUI.Forms'
    // print settings panel and passes the answers in the request. Not in
    // the C ABI yet. Additive flags; no protocol version change. The next
    // flag is 1ULL << 54U.
    printing = 1ULL << 52U,
    print_dialog = 1ULL << 53U,
};

[[nodiscard]] constexpr HostCapability operator|(HostCapability left,
                                                  HostCapability right) noexcept {
    return static_cast<HostCapability>(static_cast<std::uint64_t>(left) |
                                       static_cast<std::uint64_t>(right));
}

// `available` without the flags of `removed`.
[[nodiscard]] constexpr HostCapability without_capability(HostCapability available,
                                                          HostCapability removed) noexcept {
    return static_cast<HostCapability>(static_cast<std::uint64_t>(available) &
                                       ~static_cast<std::uint64_t>(removed));
}

#if defined(GUI_FORMS_HIGH_INTEGRITY)
// The host services a high-integrity build does not compile
// (cmake/HighIntegrity.cmake): opening addresses, clipboard images and
// clipboard file references, frame capture to a file, drag and drop with
// other programs, desktop notifications, printing, and clipboard text unless
// the build keeps its allowance. Every host removes them from its report and HostServices from
// its own, so their requests are refused as unsupported.
inline constexpr HostCapability high_integrity_compiled_out_capabilities =
#if defined(GUI_FORMS_HIGH_INTEGRITY_ALLOW_CLIPBOARD_TEXT)
    HostCapability::open_url | HostCapability::clipboard_images | HostCapability::frame_capture |
    HostCapability::typed_drag_source | HostCapability::typed_drag_destination |
    HostCapability::desktop_notifications | HostCapability::printing | HostCapability::print_dialog;
#else
    HostCapability::open_url | HostCapability::clipboard_images | HostCapability::frame_capture |
    HostCapability::typed_drag_source | HostCapability::typed_drag_destination | HostCapability::clipboard |
    HostCapability::desktop_notifications | HostCapability::printing | HostCapability::print_dialog;
#endif
#endif

#if defined(GUI_FORMS_GUEST_BUILD)
// What a guest never offers (GUIForms::Guest, docs/user/guest-ui.md): it
// lives inside a native view another program owns and makes nothing
// outside that view's rectangle (owner ruling C, 2026-12-21: in-surface
// overlays only, the native file-open chooser excepted). No other native
// window (runtime windows, popups, splashes, native menus), no frame,
// ordering, backdrop or corner of a top-level window, no notification-area
// icon, desktop notification or print dialog, no frame capture to a file.
// Every host removes them from its report and HostServices from its own,
// so a request is refused as unsupported and the model draws popups and
// menus inside the surface, as on the browser host.
inline constexpr HostCapability guest_withheld_capabilities =
    HostCapability::notification_area | HostCapability::notification_area_messages |
    HostCapability::notification_area_menus | HostCapability::runtime_windows | HostCapability::window_frames |
    HostCapability::window_ordering | HostCapability::transient_surfaces |
    HostCapability::opaque_transient_surfaces | HostCapability::window_backdrops | HostCapability::window_corners |
    HostCapability::menus | HostCapability::desktop_notifications | HostCapability::printing |
    HostCapability::print_dialog | HostCapability::frame_capture;
#endif

[[nodiscard]] constexpr bool has_capability(HostCapability available,
                                            HostCapability requested) noexcept {
    return (static_cast<std::uint64_t>(available) &
            static_cast<std::uint64_t>(requested)) ==
           static_cast<std::uint64_t>(requested);
}

} // namespace gui_forms
