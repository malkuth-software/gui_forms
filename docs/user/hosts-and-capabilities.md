(hosts-and-capabilities)=
# GUI.Forms host capabilities

The GUI.Forms core knows nothing about AppKit, Win32 or X11. A host adapter translates
one platform's windows, events and services into the portable host protocol, and the
core asks the adapter what it can do instead of assuming. A Windows Forms program
assumes Win32 and reaches past the toolkit with `Handle` and P/Invoke; a GUI.Forms
program asks `Application::capabilities()` and gets `HostServiceStatus::unsupported`
from a service its host lacks.

## The host protocol

`HostCapabilities` carries:

- `protocol_version`, {{ gf_host_protocol }} for this build, with one row per version in
  `host_protocol_revisions`;
- a `platform` string;
- a bit set of `HostCapability` flags;
- the host's keyboard-command defaults (`key_map`,
  [Host input settings and keyboard commands](host-input-settings.md#keyboard-command-defaults)).

`Application::capabilities()` returns the set for the host the program was linked
against, before any window exists. `supports(flag)` answers one question, and
`to_json()` writes the whole record for logs. A host service request reports a
`HostServiceStatus`, which is `unsupported` where the host lacks the service.

## Capabilities by host

Read `Application::capabilities()` in code; the table states what each native host
reports. The C ABI names each bit `GF_HOST_CAPABILITY_<NAME>`.

| Capability | Meaning | macOS | Windows | Linux X11 |
|---|---|:-:|:-:|:-:|
| `lifecycle` | attach, activation, close and shutdown events | yes | yes | yes |
| `scale_notifications` | logical scale changes at run time | yes | yes | yes |
| `monitor_geometry` | monitor and work-area records and change events | yes | yes | yes |
| `occlusion` | hidden and exposed notifications that gate painting | yes | no | yes |
| `scheduled_wake` | a timed wake for frames and timers | yes | yes | yes |
| `pointer_input`, `keyboard_input` | translated pointer and key events | yes | yes | yes |
| `text_composition` | input-method composition bridged to the window | yes | yes | no |
| `pointer_capture` | synchronous capture routed to one control | yes | yes | yes |
| `cursor` | portable cursor kinds applied natively | yes | yes | yes |
| `clipboard`, `clipboard_images` | bounded UTF-8 text and premultiplied BGRA8 images | yes | yes | yes |
| `typed_drag_destination` | inbound text, file-list and media-typed drops | yes | yes | yes |
| `typed_drag_source` | drags to other programs (`HostServices::start_drag`) | yes | yes | yes |
| `dialogs` | the five portable common-dialog request and result families ([Host dialogs](host-dialogs.md)) | yes | yes | yes |
| `sound_cues` | system alert sounds | yes | yes | yes |
| `frame_capture` | the presented framebuffer encoded as PNG | yes | yes | yes |
| `notification_area` | tray icons with click, double-click and context events (`NotifyIcon`) | yes (status item) | yes | when a system tray owns `_NET_SYSTEM_TRAY_Sn` at startup |
| `notification_area_messages` | notification text from a tray icon | no | yes | no |
| `notification_area_menus` | a native menu shown from a tray icon | yes | yes | no |
| `menus` | native menu-bar publication | no | no | no |
| `font_discovery` | host font enumeration | no | no | no |
| `accessibility` | the semantic tree published natively and read back by client tests | yes | yes | yes |
| `runtime_windows` | owned windows opened and destroyed during the run | yes | yes | yes |
| `window_frames` | window frames read and requested in desktop logical units, with a report for every move and resize | yes | yes | yes (the window manager decides) |
| `screen_pointer` | the pointer's desktop position | yes | yes | yes |
| `window_at_point` | the application's topmost window at a desktop point | yes | yes | yes |
| `window_ordering` | a window brought to the front of the application's own windows | yes | yes | yes (the window manager may decline) |
| `transparent_windows` | per-pixel alpha where the compositor allows it ([Compositor cooperation](compositor-cooperation.md)) | yes | yes | while a compositing manager runs |
| `window_backdrops` | a system material behind a transparent window | yes | Windows 11 22H2 and later | no |
| `compositor_notifications` | compositor and preference changes reported at run time | yes | yes | yes |
| `presentation_preferences` | the host's high contrast and reduced transparency fed to each window, and its light or dark preference and accent and highlight colors reported; Windows also reports the contrast theme's palette while high contrast is on (`SystemColourHints::high_contrast`) | yes | yes, with the palette | with `stxlib::dbus`: the desktop portal's `contrast` and `color-scheme` (`org.freedesktop.appearance`), followed |
| `accessibility_preferences` | the host's reduced motion and text size fed to each window (`PresentationSettings::reduced_motion`, `text_scale`), and contrast short of high contrast reported (`CompositorState::increased_contrast`); not in the C ABI | Reduce Motion; Increase Contrast reported, never high contrast; no text size | Animation effects (`SPI_GETCLIENTAREAANIMATION`); Text size (`TextScaleFactor`); changes on `WM_SETTINGCHANGE` | reduced motion (the portal's `reduced-motion`, else `Gtk/EnableAnimations`); text size is the `Xft.dpi` scale |
| `printing` | a program's sheets printed through the platform's print facility (`HostServices::print_sheets`; programs use `PrintDialog`); not in the C ABI | `NSPrintOperation` | the common print dialog (`PrintDlgW`), then GDI (`StartDocW`, `StretchDIBits`) | `lp` (PostScript), when `lp` is on `PATH` at startup; FreeBSD too |
| `print_dialog` | the facility asks for the printer, copies and paper in its own dialog, and has its own page setup (`HostServices::show_page_setup`); without it `PrintDialog` asks in the GUI.Forms print settings panel | yes (`NSPageLayout` for page setup) | yes (`PageSetupDlgW` for page setup) | no |
| `transient_surfaces` | tooltips and the splash screen in Splash windows; menus, drop-downs and pickers in Popup windows, each a host window beside its owner, translucent with the library's shadow and fade (kinds in `gf_host_capabilities.transient_surfaces`) | yes | yes | yes; opaque, with no shadow or fade, without a compositing manager (`opaque_transient_surfaces`) |
| `window_corners` | the window's corners shaped on request and reported (`Window::set_corner_preference`), followed by the [window band](window-band.md); square for a maximized, snapped or full-screen window | reported only: square in full screen and for a borderless window, otherwise rounded with the radius macOS 26's layout regions report (before macOS 26, AppKit's private getter under the build option `GUI_FORMS_MACOS_PRIVATE_CORNER_RADIUS`), or unknown, when the band draws square | Windows 11; square before | no (square) |
| `window_state_reports` | full screen, maximize, snap and restore reported (`HostWindowStateEvent`) | yes | yes (full screen: a captionless window covering its monitor) | yes (`_NET_WM_STATE_FULLSCREEN`, or the host's own fallback) |
| `locale` | the platform's date, time and number conventions, preferred languages, region and text direction (`HostCapabilities::locale`, protocol version 14), which seed the DateTimePicker, MonthCalendar and NumericUpDown and pick a program's language ([Locale and languages](locale-and-languages.md)); changes reported while the program runs | yes (`CFLocale`, `CFLocaleCopyPreferredLanguages`; changes on `NSCurrentLocaleDidChangeNotification`) | yes (`GetLocaleInfoEx`, with the user's Region overrides, `GetUserPreferredUILanguages`; changes on `WM_SETTINGCHANGE` "intl") | yes (the POSIX locale and `LANGUAGE` the environment names; no changes while running) |
| `hosted_content` | a sub-surface program in its own process ([GUI.Forms content surfaces](content-surfaces.md); C ABI 1.4 and later) | yes | yes | yes |
| `relative_pointer` | motion deltas per native sample (`HostRelativeMotionEvent`, protocol version 15; [GUI.Forms relative pointer mode](relative-pointer.md)) | yes | no | yes, with XI 2 |
| `raw_pointer_motion` | unaccelerated deltas where asked | no (AppKit's deltas are accelerated) | no | yes, with XI 2 |
| `pointer_confinement` | the pointer kept inside a rectangle, or held still and hidden | yes (warped back) | no | yes (a confined grab) |
| `pointer_warp` | the pointer moved by request (`HostServices::warp_pointer`) | yes | no | yes |
| `direct_buffers` | frames presented on the direct path ([GUI.Forms presentation](presentation.md)) | no | no | no |
| `host_scroll` | presented pixels moved for a scroll copy | no | with `GUI_FORMS_PRESENT=scroll` | with `GUI_FORMS_PRESENT=scroll`, while a compositing manager runs |
| `reference_presentation` | the host is GUI.Forms' own window manager | no | no | no |
| `open_url` | an `https://`, `http://` or `mailto:` address opened in the user's browser or mail program (`HostServices::open_url`) | yes (`NSWorkspace`) | yes (`ShellExecuteW`) | yes (`xdg-open`, found when the address is opened) |
| `desktop_notifications` | a notification from the platform's notification service, with activation, dismissal and refusal reported (`ToastNotification`); not in high-integrity builds | in a signed application bundle, after the user's permission | for a packaged process or one with an explicit AppUserModelID | where the session bus has `org.freedesktop.Notifications` |
| `safe_insets` | the client-area edges the host or device hides (`HostSafeInsetsEvent`, protocol version 16; `SurfaceRoot::safe_insets`; C ABI 1.7 and later); the browser host reports the canvas outside the visual viewport | yes (the screen's safe area in full screen, macOS 12 and later) | no | no |

GUI.Forms' own window manager reports `direct_buffers` and `reference_presentation`.
Host fonts are never enumerated: interface text uses the bundled families only.

## What stays portable

The core defines once, and no adapter changes:

- event order, focus and capture semantics;
- the close sequence;
- dialog request and result shapes;
- clipboard payload limits;
- the scheduler's wake rules;
- coordinate conversion up to window client space.

Platform facts that differ, such as whether scale changes at run time, whether
composition exists and which dialogs are native, are capability bits and
`HostServiceStatus` results, not hidden differences in behavior. Inside a window,
coordinates are the window's client coordinates; across windows, the windowing
requests use desktop logical units ([GUI.Forms multiple windows](multiple-windows.md)).
A request a host cannot honor returns `unsupported` at once.

## Choosing a host at build time

A build enables exactly one native host: `GUI_FORMS_ENABLE_MACOS_HOST`,
`GUI_FORMS_ENABLE_WINDOWS_HOST` or `GUI_FORMS_ENABLE_LINUX_HOST`. The installed
`GUIForms::Application` target is that host; a program for another platform installs
the SDK built there. A consumer without a renderer links `GUIForms::Controls` and is
host independent. How each host is built is in [GUI.Forms native hosts](native-hosts.md).

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| Know what the platform offers | Assume Win32; check `Environment.OSVersion` | `Application::capabilities()`, `supports(flag)` |
| A platform service that may be missing | Throws or fails inside P/Invoke | `HostServiceStatus::unsupported`, returned at once |
| Native window access | `Handle`, `WndProc` | None; host services and capability bits |
| A tray icon | `NotifyIcon` | `NotifyIcon`, refused where `notification_area` is absent |

## Where it lives

- {src}`include/gui_forms/host/types/host_capability/host_capability.hpp`: `HostCapability`
  and `HostCapabilities`.
- {src}`src/surface/`: the platform adapters, one folder per platform.
- {src}`src/host/headless/`: the headless reference host.

## See also

- [GUI.Forms native hosts](native-hosts.md)
- [Host input settings and keyboard commands](host-input-settings.md)
- [Host dialogs](host-dialogs.md)
- [Compositor cooperation](compositor-cooperation.md)
- [GUI.Forms multiple windows](multiple-windows.md)
- [GUI.Forms AI mode](ai-mode.md)
