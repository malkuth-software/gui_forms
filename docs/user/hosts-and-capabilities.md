# Hosts and capabilities

The retained engine knows nothing about AppKit, Win32 or X11. A host adapter
translates one platform's windows, events and services into the portable host
protocol, and the engine asks the adapter what it can do rather than
assuming. Host service requests report `HostServiceStatus`, including
`unsupported` where a service is unavailable. Capability flags describe the
advertised protocol surface; some native integrations are not advertised yet.

## The host protocol

`HostCapabilities` carries `protocol_version` (currently {{ gf_host_protocol }}; one row per version in
`host_protocol_revisions`), a `platform`
string, a bit set of `HostCapability` flags and the host's keyboard-command
defaults (`key_map`, below). `Application::capabilities()`
returns the set for the host your program was linked against, before any
window exists. `supports(flag)` answers one question; `to_json()` dumps the
whole record for logs.

| Capability | Meaning | macOS | Windows | Linux X11 |
|---|---|:-:|:-:|:-:|
| `lifecycle` | attach, activation, close, shutdown events | yes | yes | yes |
| `scale_notifications` | logical scale changes at run time | yes | yes | yes |
| `monitor_geometry` | monitor and work-area records and change events | yes | yes | yes |
| `occlusion` | window hidden/exposed notifications that gate painting | yes | no | yes |
| `scheduled_wake` | timed wake for frames and timers | yes | yes | yes |
| `pointer_input`, `keyboard_input` | translated pointer and key events | yes | yes | yes |
| `text_composition` | input-method composition bridged to the window | yes | yes | no |
| `pointer_capture` | synchronous capture routed to one control | yes | yes | yes |
| `cursor` | portable cursor kinds applied natively | yes | yes | yes |
| `clipboard`, `clipboard_images` | bounded UTF-8 text and premultiplied BGRA8 images | yes | yes | yes |
| `typed_drag_destination` | inbound text, file-list and media-typed drops | yes | yes | yes |
| `dialogs` | the five portable common-dialog request/result families | yes | yes | yes |
| `sound_cues` | system alert sounds | yes | yes | yes |
| `frame_capture` | encode the presented framebuffer as PNG | yes | yes | yes |
| `notification_area` | notification-area (tray) icons with click, double-click and context events (`NotifyIcon`) | yes (status item) | yes | when a system tray owns `_NET_SYSTEM_TRAY_Sn` at startup |
| `notification_area_messages` | notification text from a tray icon | no | yes | no |
| `notification_area_menus` | a native menu shown from a tray icon | yes | yes | no |
| `menus` | native menu-bar publication | no | no | no |
| `font_discovery` | host font enumeration | no, by design | no, by design | no, by design |
| `accessibility` | native accessibility publication of the semantic tree, verified by client tests | yes | yes | yes |
| `typed_drag_source` | drags to other programs (`HostServices::start_drag`) | yes | yes | yes |
| `runtime_windows` | owned windows opened and destroyed while the application runs | yes | yes | yes |
| `window_frames` | window frames read and requested in desktop logical units, with a report for every move and resize | yes | yes | yes (the window manager decides) |
| `screen_pointer` | the pointer's desktop position | yes | yes | yes |
| `window_at_point` | the application's topmost window at a desktop point | yes | yes | yes |
| `window_ordering` | bring a window to the front of the application's own windows | yes | yes | yes (the window manager may decline) |
| `transparent_windows` | a window presented with per-pixel alpha when the compositor allows it | yes | yes | yes (while a compositing manager runs) |
| `window_backdrops` | a system material behind a transparent window | yes | yes (Windows 11 22H2 and later) | no |
| `compositor_notifications` | compositor and preference changes reported at run time | yes | yes | yes |
| `presentation_preferences` | the host's high contrast and reduced transparency fed to each window; its light or dark preference and accent and highlight colours reported (Windows only so far) | yes | yes | no |
| `transient_surfaces` | tooltips and the splashscreen in Splash windows, menus, drop-downs and pickers in Popup windows, each the host's own window beside its owner; translucent with the library's shadow and fade (C: `GF_HOST_CAPABILITY_TRANSIENT_SURFACES`, kinds in `gf_host_capabilities.transient_surfaces`) | yes | yes | yes (opaque, with no shadow or fade, without a compositing manager: `opaque_transient_surfaces`, `GF_TRANSIENT_SURFACE_OPAQUE`) |
| `window_corners` | the window's corners shaped on request and reported (`Window::set_corner_preference`), which the window outer band follows; the host squares a maximized, snapped or full-screen window's; the shapes it may report are `HostCapabilities::window_corner_shapes` (C: `GF_HOST_CAPABILITY_WINDOW_CORNERS`, shapes in `gf_host_capabilities.window_corner_shapes`; see [the window band](window-band.md)) | reported only (read, never set): square in full screen and for a borderless window; otherwise rounded with the radius macOS 26's layout regions report, or before 26 AppKit's private getter (build option `GUI_FORMS_MACOS_PRIVATE_CORNER_RADIUS`), or unknown (the band draws square); the report names its source | yes (Windows 11; square before) | no (square) |
| `window_state_reports` | the native window's state reported (`HostWindowStateEvent`): full screen, which hides a band declared `WindowBandFullScreen::hides`, and the maximize, snap and restore changes that can reshape its corners (C: `GF_HOST_CAPABILITY_WINDOW_STATE_REPORTS`) | yes | yes (full screen: a captionless window covering its monitor) | yes (`_NET_WM_STATE_FULLSCREEN`, or the host's own fallback) |
| `locale` | the platform's locale (`HostCapabilities::locale`: date and time patterns, month and weekday names, AM and PM, number separators, first day of the week, preferred languages, region, text direction), which seeds the application's locale for the DateTimePicker, MonthCalendar and NumericUpDown (host protocol version 14) and picks a program's language ([Locale and languages](locale-and-languages.md)); changes reported while the program runs | yes (CFLocale, `CFLocaleCopyPreferredLanguages`; changes on `NSCurrentLocaleDidChangeNotification`) | yes (`GetLocaleInfoEx` with the user's Region overrides, `GetUserPreferredUILanguages`; changes on `WM_SETTINGCHANGE` "intl") | yes (the POSIX locale and `LANGUAGE` the environment names; no changes while running) |
| `hosted_content` | a sub-surface program in its own process (`make_hosted_content`, [Content surfaces](content-surfaces.md)): frames through shared memory, input through a channel, its crash leaving the application running (C ABI `GF_HOST_CAPABILITY_HOSTED_CONTENT`, since 1.4) | yes | yes | yes |
| `relative_pointer` | motion deltas sent per native sample (`HostRelativeMotionEvent`, protocol version 15) for relative pointer mode ([Relative pointer mode](relative-pointer.md); C: `GF_HOST_CAPABILITY_RELATIVE_POINTER`) | yes | no (contract in [Relative pointer mode](relative-pointer.md)) | yes, with XI 2 |
| `raw_pointer_motion` | unaccelerated deltas where asked (C: `GF_HOST_CAPABILITY_RAW_POINTER_MOTION`) | no (AppKit's deltas are accelerated) | no (contract in [Relative pointer mode](relative-pointer.md)) | yes, with XI 2 |
| `pointer_confinement` | the pointer kept inside a rectangle, or held still and hidden (C: `GF_HOST_CAPABILITY_POINTER_CONFINEMENT`) | yes (warped back; locked disassociates) | no (contract in [Relative pointer mode](relative-pointer.md)) | yes (a confined grab) |
| `pointer_warp` | the pointer moved by request (`HostServices::warp_pointer`; C: `GF_HOST_CAPABILITY_POINTER_WARP`) | yes | no (contract in [Relative pointer mode](relative-pointer.md)) | yes |
| `direct_buffers` | frames written with CPU pixels into a buffer the presenter owns, with the copy path as the fallback on any refusal or loss. Reported only by GUI.Forms' own window manager; the native hosts' direct paths were retired, and `GUI_FORMS_PRESENT=direct` only warns ([Presentation](presentation.md); C: `GF_HOST_CAPABILITY_DIRECT_BUFFERS`, kept in the sealed ABI) | no (retired) | no (never had one) | no (retired) |
| `host_scroll` | a scroll copy moves the pixels already presented and only the exposed band is copied (C: `GF_HOST_CAPABILITY_HOST_SCROLL`) | no | with `GUI_FORMS_PRESENT=scroll` (`ScrollWindowEx`; refused under a child window or the invalidation overlay) | with `GUI_FORMS_PRESENT=scroll` (`XCopyArea`, while a compositing manager runs) |
| `open_url` | a web or mail address (`https://`, `http://`, `mailto:`) opened in the user's own browser or mail program (`HostServices::open_url`; the business card's website; C: `GF_HOST_CAPABILITY_OPEN_URL`) | yes (NSWorkspace) | yes (`ShellExecuteW`) | yes (`xdg-open`, found when the address is opened) |
| `reference_presentation` | the host is GUI.Forms' own window manager, the reference behaviour for the others (C: `GF_HOST_CAPABILITY_REFERENCE_PRESENTATION`) | no | no | no |
| `desktop_notifications` | a notification shown by the platform's notification service outside the application's windows, with activation, dismissal and refusal reported (`ToastNotification`, `HostServices::show_desktop_notification`; C: `GF_HOST_CAPABILITY_DESKTOP_NOTIFICATIONS`; compiled out of high-integrity builds) | in a signed application bundle (`UNUserNotificationCenter`, after the user's permission) | for a packaged process or one with an explicit AppUserModelID (toasts) | where the session bus has `org.freedesktop.Notifications` |
| `safe_insets` | the edges of the client area the host or the device hides (`HostSafeInsetsEvent`, protocol version 16; `SurfaceRoot::safe_insets`, the root slot keeps clear of them; C: `GF_HOST_CAPABILITY_SAFE_INSETS`, since 1.7). The browser host reports the part of the canvas outside the visual viewport | yes (the screen's safe area in full screen, macOS 12 and later) | no | no |

The table reflects the bits each adapter currently advertises; read
`Application::capabilities()` rather than this page in code.

## Compositor cooperation

A window can ask the window system to show what lies behind it (stage T5,
[`planning/stages/T5-compositor/PLAN.md`](https://github.com/malkuth-software/notes/blob/gui_forms/planning/stages/T5-compositor/PLAN.md)). The request names a purpose, not
a platform material: `WindowBackdrop::opaque` (every window today),
`transparent` (clear pixels show the desktop, unblurred),
`window_material` and `transient_material` (the system's materials for a
main window and for overlays). GUI.Forms never reads or blurs the desktop
itself.

- **Declare it.** Set `ApplicationWindowOptions::non_opaque` (or call
  `Window::declare_non_opaque` before a host attaches). A window not
  declared is always opaque, because a host fixes what a native window can
  show when it creates it.
- **Ask for it.** `Window::request_backdrop(WindowBackdropRequest)` takes
  the preferred backdrop and up to two fallbacks
  (`WindowBackdropRequest::with_fallback`); `opaque` always follows them,
  and `transparent` is a fallback only when you list it. It returns the
  `WindowBackdropGrant` in force: the backdrop given and, for the
  preferred one, the reason (`granted`, `not_declared`, `host_unsupported`,
  `os_version`, `no_compositor`, `high_contrast`, `reduced_transparency`,
  `transparency_disabled`, `backend_failure`). An unavailable backdrop is
  never an error: the window is opaque, drawn by GUI.Forms, and the grant
  says why.
- **Follow it.** The request stands. Each host reports its
  `CompositorState` (whether a compositor runs, what each backdrop needs,
  the user's transparency, reduced-transparency and high-contrast
  settings) after attach and whenever it changes; the window resolves its
  grant again and raises `Window::backdrop_changed` when the backdrop or
  its reason changes. A compositor stopping turns the window opaque at the
  next frame.
- **Accessibility settings win.** High contrast or reduced transparency,
  the host's (`presentation_preferences`) or set by the application in
  `PresentationSettings`, withdraw every backdrop.

**macOS.** A window declared non-opaque is made inside a container view
holding an `NSVisualEffectView` behind the window's own view, so that a
backdrop can change without moving that view. `transparent` makes the
window non-opaque on a clear background; `window_material` shows the
effect view at `underWindowBackground` and `transient_material` at
`popover`, blending behind the window and following its active state.
The window server always composites. The accessibility option "Reduce
transparency" is reduced transparency and is followed as it changes;
with it on, AppKit draws every material as a solid colour. "Increase
contrast" is not reported as high contrast. Clear pixels still receive
the pointer: there is no click-through. The measurements behind this are
in [`planning/stages/T5-compositor/MEASUREMENTS.md`](https://github.com/malkuth-software/notes/blob/gui_forms/planning/stages/T5-compositor/MEASUREMENTS.md).

**Windows.** The client's premultiplied alpha is shown through
`DwmEnableBlurBehindWindow` with an empty region, which keeps the native
caption. `window_material` is Mica and `transient_material` is Acrylic,
through `DWMWA_SYSTEMBACKDROP_TYPE`, where Windows offers it (Windows 11
22H2 and later); elsewhere they are refused with `os_version`, so list
`transparent` as a fallback if you want it. While a window is inactive,
Windows draws its own solid colour in place of Mica or Acrylic. Turning
transparency effects off in Windows settings counts as reduced
transparency. High contrast is read from the system. Both are followed
as they change. Clear pixels still receive the pointer: there is no
click-through. The measurements behind this are in
[`planning/stages/T5-compositor/MEASUREMENTS.md`](https://github.com/malkuth-software/notes/blob/gui_forms/planning/stages/T5-compositor/MEASUREMENTS.md).

**X11.** A window declared non-opaque is made with the screen's 32-bit
TrueColor visual, whose spare byte XRender names as alpha; while
`transparent` is granted its presented pixels carry the frame's
premultiplied alpha, and under `opaque` they are presented at alpha
255. Whether a compositing manager runs is the owner of
`_NET_WM_CM_S<screen>`, followed
through XFixes as managers start and stop: without one the X server shows
clear pixels as black, so the window is granted `opaque` with the reason
`no_compositor`, and `transparent` again once a manager starts. X11 has
no system material (`window_material` and `transient_material` are
`host_unsupported`) and no high-contrast or reduced-transparency setting
to report, so `PresentationSettings` stay the application's. Clear pixels
still receive the pointer. A server without the 32-bit visual leaves the
window opaque (`host_unsupported`). The measurements behind this are in
[`planning/stages/T5-compositor/MEASUREMENTS.md`](https://github.com/malkuth-software/notes/blob/gui_forms/planning/stages/T5-compositor/MEASUREMENTS.md).

**Owned and popup windows.** What a host can grant a window owned by
another (a floating panel or a native popup) is reported in that window's
own `CompositorState`, as for any window:

| Owned or popup window | macOS | Windows | X11 |
|---|---|---|---|
| per-pixel alpha (`transparent`) | yes | yes | while a compositing manager runs |
| system material (blur) | `NSVisualEffectView` in the owned window or panel | DWM system backdrop on the owned window (Windows 11 22H2 and later) | none; any blur is the compositing manager's own |
| saturation of the material | no | no | no |

Menus, drop-downs and tooltips are painted by their owner with the theme's
materials, whether they are composited into it as overlays or shown in Popup
and Splash windows ([Overlays, Popups and Splash](overlays-popups-and-splash);
[Transparency, glass and reflections](transparency.md), "Window
backdrops").

The headless reference host simulates these capabilities
(`HeadlessApplication::simulate_compositor_state`).

## Idle windows schedule no frames

A window whose live surfaces publish nothing schedules no frames (audit E4).
Each native host keeps its live clock running only while frames arrive:
when a drain finds no new publication it stops the clock and arms the
window's idle handshake (`Window::set_live_surface_idle_waiting`), and the
producer's next publication wakes the host from its own thread (macOS: the
display link; Windows: a posted message that re-arms the waitable timer;
X11: the run's wake pipe, which ends the 16 ms poll's rest). Retained
damage also ends a rest, for one drain. The Windows host counts the rests
in its diagnostics (`live_presentations.idle_entries`).

## Input settings

Every host reports the platform's double-click interval after a window
attaches, and again when the system setting changes (`HostInputSettingsEvent`,
protocol version 10). The window keeps it in its `PresentationSettings`, the
record controls already read, as `double_click_milliseconds`. A control that
must tell a slow second click from a double-click, such as a list starting a
label edit, compares against it. `double_click_origin` says where the value
came from: `SettingOrigin::host` for the platform's own setting, or
`SettingOrigin::default_value` for GUI.Forms' stated default of 400 ms
(`default_double_click_milliseconds`). The interval is a perceptual duration,
between 1 and 5000 ms. A report changes only these two fields, so the
application's own presentation settings stay as they are.

| Host | Source | Refreshed |
|---|---|---|
| Windows | `GetDoubleClickTime` | on `WM_SETTINGCHANGE`, when the value moved |
| macOS | `NSEvent.doubleClickInterval` | on each activation, when the value moved (AppKit posts no change notification, and the setting is changed in System Settings) |
| Linux X11 | the XSETTINGS manager's `Net/DoubleClickTime` | on the manager's property change, a new manager, or the manager's exit; without a manager, the 400 ms default, reported as a default |
| Headless | a fixed test value, 500 ms (`host::headless_double_click_milliseconds`) | never |

The record also carries `pointer` (`PointerSettings`, protocol version 11):
the drag size a control compares a press's movement against before it starts
drag-and-drop, and the hover time and rectangle for `MouseHover`, each with
its origin. `native_hover` says the host reports hover itself
(`HostHoverEvent`), which turns the window's own hover timer off.

| Host | Drag size | Hover |
|---|---|---|
| Windows | `SM_CXDRAG`, `SM_CYDRAG` | `WM_MOUSEHOVER` (`TrackMouseEvent`), with `SPI_GETMOUSEHOVERTIME` and the hover rectangle reported |
| macOS | none offered: the 4 by 4 default | the window's timer, 400 ms default |
| Linux X11 | `Net/DndDragThreshold` (a rectangle twice the threshold) | the window's timer, 400 ms default |
| Headless | the defaults | the window's timer |

`PointerSettings::menu_show_milliseconds` is the time the pointer rests on a
menu row before its submenu opens, or before the open submenu of another row
closes. It is GUI.Forms' own: 300 ms on every host, Windows included
(`default_menu_show_milliseconds`). No host reads a platform setting for it
(Windows' `SPI_GETMENUSHOWDELAY` is not read), and a host's report leaves the
value as it is, so a program that sets another delay through
`Application::set_presentation_settings` keeps it.

The record also carries `caret` (`CaretSettings`, protocol version 13): how
long a text caret stays shown or hidden before it toggles, 530 ms by default
(`default_caret_blink_milliseconds`, Windows' own default), at most 10000 ms;
0 means the user turned blinking off, and the caret then stays shown with no
timer. `TextBox` and `RichTextBox` read it whenever they start a blink (on
focus and after each caret movement); a caret already blinking keeps its
phase until then, except that a change to "never" stops it at the next
toggle with the caret shown.

| Host | Source | Refreshed |
|---|---|---|
| Windows | `GetCaretBlinkTime` (`INFINITE` is 0; a failed read keeps the default) | on `WM_SETTINGCHANGE`, with the other input settings |
| macOS | the `NSTextInsertionPointBlinkPeriodOn` user default where set; a period above 10000 ms (the usual way to stop blinking) reports 0; otherwise the default | on each activation |
| Linux X11 | `Net/CursorBlink` (0 is off) and `Net/CursorBlinkTime` (a whole cycle, halved into the phase) | with the other XSETTINGS values |
| Headless | the default | never |

## Mouse events and context requests

The core counts no clicks: every pointer press carries the host's click
count. Windows reports it from `WM_*BUTTONDBLCLK` (`CS_DBLCLKS`), macOS
from `NSEvent.clickCount`, and the X11 host computes it from each press's
time and position against `Net/DoubleClickTime` and `Net/DoubleClickDistance`
(2 pixels when the desktop offers none). Controls raise the WinForms event
set (`MouseDown`, `Click`, `MouseClick`, `DoubleClick`, `MouseDoubleClick`,
`MouseUp`, `MouseEnter`, `MouseHover`, `MouseLeave`, `MouseMove`,
`MouseWheel`, `MouseCaptureChanged`, `ContextMenuRequested`) in the
owner's input order, which raises `MouseUp` before `Click`, under `ControlStyles::standard_click` and `standard_double_click`; a
button raises no double-click.

The first click on an inactive window both activates it and acts on the
control under the pointer, as on Windows, where `WM_MOUSEACTIVATE` answers
`MA_ACTIVATE`. On macOS the view accepts the first mouse
(`acceptsFirstMouse:`), so AppKit makes the window key, which is GUI.Forms'
activation, and then delivers the press. The press, release and click follow
in the usual order. (This is not the clear-pixel pass-through that the
compositor section calls click-through, which no host does.)

A context request comes from the host only (`HostContextRequestEvent`, with a
pointer or keyboard origin); the core has no key route of its own. The
events' order and use are in [Mouse events and context requests](mouse-events.md).

| Host | Pointer | Keyboard |
|---|---|---|
| Windows | `WM_CONTEXTMENU` after the right button's release | `WM_CONTEXTMENU` (Shift+F10, the Menu key) |
| macOS | `menuForEvent:` (right press, Control-click) | the accessibility show-menu action only (VoiceOver VO+Shift+M) |
| Linux X11 | the right button's press, emulated by the host | the Menu key or Shift+F10, emulated by the host when no control handled the key |
| Headless | `SurfaceRoot::dispatch_context_request` | the same |

What the native hosts do not yet deliver, so a WinForms port should not
expect it (audit N62): the extra mouse buttons (X1 and X2, Windows
`WM_XBUTTON*`, macOS buttons 3 and up, X11 buttons 8 and 9) are dropped,
since `PointerButton` names only the primary, secondary and middle buttons
and adding back and forward is an ABI change not yet made; touch and
pen input on Windows (`WM_POINTER*`) and touch on X11 (XInput 2.2 touch
events) are the hosts' own, through the touch rules in
[Mouse events](mouse-events.md#touch-and-pen); a pen on X11 is still the
server's pointer emulation; horizontal wheel scrolling
is delivered by every native host (Windows `WM_MOUSEHWHEEL`, macOS
`scrollingDeltaX`, X11 buttons 6 and 7). Monitor changes reach the window as
`HostDisplayEvent`: Windows on `WM_DISPLAYCHANGE`, macOS on
`NSApplicationDidChangeScreenParametersNotification`, X11 on RandR's screen
change notification where the build has libXrandr.

## Drag and drop with other programs

A drop from another program reaches the window as `DragEvent`s
(`typed_drag_destination`): enter, over, then drop or leave, each carrying
the drag's items as `DragFileListData`, `DragTextData` and `DragBinaryData`,
and the effects the source allows. The window answers with one effect
(copy, move or link) or none, and the platform shows it.

| Host | Destination | Formats read | Source |
|---|---|---|---|
| macOS | the window's view (`NSDraggingDestination`) | file URLs, string, `public.data` | `NSDraggingSource`, items written as file URLs, strings and pasteboard types |
| Windows | `RegisterDragDrop` (`IDropTarget`) | `CF_HDROP`, `CF_UNICODETEXT`, `PNG` | `DoDragDrop` (`IDropSource`, `IDataObject` offering `CF_HDROP`, `CF_UNICODETEXT` and media types) |
| Linux X11 | XDND (versions up to 5) | `text/uri-list` (local files) | XDND versions 3 to 5: `XdndSelection` offering `text/uri-list`, `UTF8_STRING`, `text/plain;charset=utf-8` and media types; `XdndStatus` and `XdndFinished` honoured |

`HostServices::start_drag` starts a drag from the program
(`typed_drag_source`), called while a pointer press or a move with a button
held is being handled. Its end arrives once through `drag_source_ended`, with
the effect the destination took (none when cancelled); the program removes
its own copy only on `move`. On Windows and X11 the drag runs a modal loop and
ends before `start_drag` returns; on macOS it ends later, from the run loop.
The platform takes the button's release; on macOS and X11 the window receives
it right after the end is reported. The
program's own windows are destinations too, so a drag can be dropped back
into the window it started from. A high-integrity build compiles none of this
and reports neither capability.

## Keyboard-command defaults

Some keys differ by platform convention: closing a document is Ctrl+F4 on
Windows and X11 desktops and Cmd+W on macOS. The core names such keys as
keyboard commands (`KeyCommand`: `close_document`, `next_tab`,
`previous_tab`, `move_tab_later`, `move_tab_earlier`, `cycle_forward`,
`cycle_backward`, and docking's `next_document`,
`previous_document`, `next_tool_panel`, `previous_tool_panel`,
`position_menu`, `return_to_document`, `hide_tool_panel`,
`maximize_document_area`, `move_panel`), and each host reports the keys its convention
gives them in `HostCapabilities::key_map`; `to_json` lists them as HID usage
and modifier bits. An application has one set of keys for all its windows
(`KeyBindings`, `Application::key_bindings`, owner decision DK-44): the
first host session seeds it with its host's map, and controls ask their
window (`Control::effective_key_map`) rather than naming keys themselves.
An application rebinds a command with `Window::rebind_key_command` from any
of its windows, and the rebinding holds in all of them, over whatever host
attaches.

| Command | Windows, X11, headless (`pc_key_map`) | macOS |
|---|---|---|
| `close_document` | Ctrl+F4 | Cmd+W |
| `next_tab`, `previous_tab` | Ctrl+PageDown, Ctrl+PageUp | the same |
| `move_tab_later`, `move_tab_earlier` | Ctrl+Shift+PageDown, Ctrl+Shift+PageUp | the same |
| `cycle_forward`, `cycle_backward` | Ctrl+Tab, Ctrl+Shift+Tab | the same |
| docking's commands | Ctrl+F6, Ctrl+Shift+F6, Alt+F7, Alt+Shift+F7, Alt+Hyphen, Escape, Shift+Escape, Ctrl+Shift+F12, Ctrl+Alt+Shift+M (move) | the same |

`PageStrip` and `PageView` use the tab commands and close, and answer a
keyboard context request with the tab menu; `TabControl` uses the tab and
cycle commands and leaves close to the controls around it; `DockSite` uses
docking's commands, the cycle commands (its navigator), and answers a
keyboard context request with a panel's position menu.

## The three native hosts and the headless one

macOS (AppKit)
: `src/surface/macos/`, the only place AppKit is used. One `NSWindow`
  owns a custom view that presents the CPU raster; a display link drives
  scheduled frames; NSTextInputClient bridges IME composition; Retina scale
  arrives as a scale notification. Pointer capture maps onto the native
  implicit drag sequence rather than a global event tap. Fonts come from the
  font pack compiled into the library.

Windows (Win32)
: `src/surface/windows/`, the only place Win32 and COM types are allowed. An
  ordinary resizable top-level window presents a top-down 32-bit DIB with
  software alpha blending. The process asks for per-monitor DPI awareness
  (`SetProcessDpiAwarenessContext`, resolved at run time, falling back to
  `SetProcessDPIAware`); the scale is the window DPI divided by 96, never
  below 1, and `WM_DPICHANGED` delivers a scale notification and applies the
  suggested window rectangle. The PNG resources the core has already
  validated are decoded by the shared owned PNG decoder, as on every host
  (no WIC). Text comes from the shared engine, not GDI, using the
  faces of the font pack compiled into the library; only a development build
  (`GUI_FORMS_DEVELOPMENT_FONT_DIRECTORY`) reads face files, from the
  directory `GUI_FORMS_FONT_DIR` names or the checkout's `assets/fonts`. If
  the pack does not open, the renderer name says so and no text metrics
  provider is installed. Automation is the library's MCP integration, the
  same on every host. A program launched with `--mcp-shared` or `--mcp-fcfs`
  (or with `GUI_FORMS_MCP=shared|fcfs` in its environment) serves MCP on
  its standard input and output, its command folder and its socket at
  once, each a backup for the others (1.0.6): a door that cannot be made
  is named in the start-up text, and the end of standard input ends only
  the stdio session, never the program. A program launched with neither
  has no MCP at all: no folder, no socket, no discovery entry. `--mcp`
  prints the MCP help and exits, and `--mcp-script <file.jsonl>` runs a
  script of the same tool calls. The socket is the way a model reaches a
  program the user already has open: a Unix domain
  socket (on Windows a named pipe, `\\.\pipe\gui-forms-<SID>-<pid>`,
  named in the discovery entry) that only the same user can reach, in
  the user's run directory (`~/Library/Caches/gui-forms/run` on macOS,
  `$XDG_RUNTIME_DIR/gui-forms` on Linux, `%LOCALAPPDATA%\gui-forms\run`
  on Windows; 0700, or a DACL granting only the user's SID), each peer's
  user checked again. The socket speaks MCP itself (newline-delimited
  JSON-RPC), and a first line that is not JSON opens a plain-text console
  (`help [path]`, `tools`, `call <tool> ...`, `transcript`, `quit`), so `nc -U`, socat or a few lines of Python are a complete
  client: [Talk to a running program](talk-to-a-program.md). Beside each
  socket `<pid>.info` says what listens on it; the program prints its
  socket on standard error, and `program --mcp-socket` prints it.
  With no client at all, a shell uses the program's command folder:
  `echo '<command>' > /tmp/<id>/in; cat /tmp/<id>/out` (FIFOs 0600 in a
  folder 0700; on Windows `\\.\pipe\<id>\in` and `\out`), with the exact
  line printed at start.
  The socket is the only permission: nothing asks per connection or per
  command, and there are no sessions or tokens. Control, the console
  record and anything pending are the program's, so a command on a fresh
  connection acts as if it came on the previous one; commands from several
  connections run one at a time on the UI thread. `gui-forms-attach` remains as a stdio bridge for a client that
  must start one from `.mcp.json`. `GUI_FORMS_MCP_ATTACH=0` turns the
  socket off.
  Reads never need control; acts do (the control model):
  - `--mcp-fcfs` is first come, first served: the model's first act takes
    control at once, with no question, and the model keeps it (idle never
    returns it) until it calls `release_control` or the user takes it back.
  - `--mcp-shared` leaves the user in control until the model's first act.
    That act asks in the program whether the model may take control, with a
    10 s countdown that allows when it ends; the act waits for the answer.
    Don't Allow refuses the act and says so; the next act asks again. Once
    allowed, the act runs and its reply carries the window's snapshot, and
    later acts run at once, from any connection. Control returns after
    30 s without a call, on `release_control`, or when the user takes it
    back.
  - One question for the program: an allowed take holds after an idle
    return (the next act takes control again without the countdown); only
    `release_control` or the user's take-back asks again.
  - The last connection closing hands the program's own questions back to
    the user; standard input's end gives control back at once and leaves
    the program up for its command folder and socket.
  - The model's next reply says when control came back, and why.

  While the model holds control (AI mode), each window shows it:
  - grey barber-pole stripes over the window's control surfaces (buttons,
    fields, lists, toolbars; not content such as a canvas, an image or a
    document), still (they ask for no frames), and none in high contrast;
  - an X cursor over the window;
  - no tooltips: one showing closes, and none opens until control returns
    (the model reads their text in snapshot and inspect);
  - the user's input is held back: a click or key aimed at the window's
    content shows "Do you want to take back control of this program?" with "<model> has not yet released
    the application." Taking back ends control and interrupts the model's
    call; Keep Waiting leaves the model in control. Activating the window
    (Alt-Tab, Cmd-Tab, the title bar, the Dock) and modifier keys offer
    nothing.
  - a "thinking..." button with a turning spinner in the window's upper
    right; a click opens the console, a terminal-style record of every MCP
    call and reply in Portsmouth Mono over a slightly transparent dark
    panel (the instruction orange, values green), and another click closes
    it. Hidden by default; a press on the console offers take-back. The
    button and the console are popup windows of their own: never in a
    capture, and a new line repaints nothing of the program.

  While a model is connected, in or out of control:
  - a 5 px accent band on the window's border, with a glint running round
    it while the model reads or acts (with reduced motion, a tint change
    instead);
  - the model's name in its title ("is connected", or "is in control");
  - on Windows 11, the system border in the accent, restored on disconnect.

  Captures leave the sign out unless the capture asks for it
  (`include_sign`). None of it costs anything while no model is connected.
  A debug or test build also takes `--mcp-appearance-review`, which serves
  MCP with none of this, so the windows look exactly as they do to a user without a
  model (for reviewing the interface's appearance from captures); a release
  build refuses it, says so on standard error and serves no MCP.
  `inspect`'s diagnostics sections (`versions`; `frame`, the frame meter
  and the last frame's route; `parts`, a control's painted parts and the
  rule each field came from) serve in a debug build; a release build
  serves them after `--mcp-diagnostics` or `GUI_FORMS_MCP_DIAGNOSTICS=1`
  and otherwise answers that they are off. They only read: inspecting a
  window repaints nothing.
  This holds for a program run by `Application::run` and for one that calls
  its host's single-window entry (`host::run_macos`, `run_windows`,
  `run_linux`) directly; that window joins as `main`.
  While the model's call runs, a question the program raises (save
  changes, a file or colour dialog) is the model's: it is never shown, the
  call's reply carries it with its choices, and the program stays as it was.
  `on_unsaved` (`save` or `discard`) answers a save question; without it the
  question is cancelled. Save first, then close, needs no question at all.
  The model ends its session with `disconnect`: soft (the default) closes
  nothing over unsaved work and names it (save, then disconnect again);
  hard returns control and shows the program's save question to the user,
  or discards with `discard_unsaved`. A client that drops without
  disconnecting counts as hard.
  After the user takes control back, questions are shown as usual. The
  take-back and countdown dialogs stay usable over any modal dialog
  (`ApplicationWindow::outside_modality`).
  The built-in tools and their arguments are listed in [MCP tools](mcp-tools.md),
  generated from a built program.
  A program declares its own model tools and inspect sections beside the
  built-in ones with `register_model_tool` and
  `register_model_inspect_section` (`gui_forms/automation/tools/model_tools.hpp`;
  in C, `GF_TABLE_AUTOMATION`; in C#, `GuiForms.Interop.ModelTools`).
  The Windows `WM_COPYDATA` channel that came before is retired.
  MSAA publication is implemented through `IAccessible`, and UI Automation
  through providers for `UiaRootObjectId` (AutomationId is the stable ID;
  Invoke, Toggle, Value, RangeValue, ExpandCollapse, SelectionItem and
  Selection patterns, and TextPattern and TextPattern2 for a text box's
  text, units, selection, caret and bounds). Scheduled wakes nearer than
  50 ms (theme animations, a fast caret) ride a high-resolution waitable
  timer instead of `WM_TIMER`, whose floor and granularity made such frames
  uneven; farther ones keep `SetTimer` (audit N63). The live clock is phased
  to the primary display's vertical blank, or, for a window on another
  display with a different refresh rate, runs at that display's period
  (audit N64). The open, save and folder dialogs are the shell's common item
  dialog (`IFileOpenDialog`, `IFileSaveDialog`): no fixed path buffer and no
  `MAX_PATH` limit, and a chosen path that cannot be converted to UTF-8 is a
  failure (audit N65). Input methods compose inline
  (`text_composition`, IMM32): `WM_IME_COMPOSITION`'s composition string
  reaches the focused control as composing text, which the control shows
  and each update replaces, and its result string as committed input; the
  system's own composition window is turned off and its candidate window is
  placed below the caret. TSF is not used. Drag and drop with other programs is
  OLE's: the window is a drop target (`RegisterDragDrop`, with the shell's
  drag image helper), and `start_drag` runs `DoDragDrop`. Native menu
  publication is not implemented.

Linux (X11)
: `src/surface/linux/`, built with `-DGUI_FORMS_ENABLE_LINUX_HOST=ON`. Xlib
  window and event handling, Xcursor cursors, X11 clipboard selections,
  XDND drag and drop both ways, and native ATK/AT-SPI accessibility publication.
  The publication is checked from an AT-SPI client's side in the CI of
  `malkuth-software/gui_forms_tests`:
  `gui_forms_linux_accessibility_tests` drives a small fixture, and
  `gui_forms_linux_accessibility_gallery_tests` compares every Gallery page
  with the semantic tree (role, name, states, actions, values, children)
  and performs one default action per control type
  ([`results/2026-10-20-a-l2-linux-gallery`](https://github.com/malkuth-software/notes/tree/gui_forms/results/2026-10-20-a-l2-linux-gallery)).
  The CPU raster is presented through X11 images. There is no Wayland adapter;
  Wayland sessions run the X11 host through XWayland.
  The device scale comes from `Xft.dpi` (audit N66, option a): the
  XSETTINGS manager's `Xft/DPI` first, then the resource database's
  `Xft.dpi` (the root window's `RESOURCE_MANAGER`, as `xrdb` writes it),
  else 96. The scale is that density divided by 96, never below 1 and at
  most 4, as on Windows; `Xft.dpi: 192` is scale 2, 144 is 1.5. X11 states
  one density for the whole desktop, so every monitor carries the same
  scale; a window takes the scale of the monitor holding its centre. The
  window's raster, native size, frame and accessibility extents are in
  device pixels at that scale, and pointer, expose and drop positions are
  converted to logical units where they arrive. A changed density (a new
  `Xft/DPI` from the manager, or `xrdb -merge`) reports the monitors again
  and sends each window a scale notification: the native window is resized
  to keep its logical size and the whole window re-rasters, the path a move
  onto a monitor of another scale takes. The splashscreen shown before the
  run reads the same scale once when it opens and presents at the logical
  size times it. Monitors come from RandR 1.5
  (`XRRGetMonitors`) where the build found libXrandr and the server offers
  it, one record per monitor named by its output (`DP-1`), each with the
  desktop's scale and its work area clipped to `_NET_WORKAREA`; otherwise
  the default screen is one monitor.
  One loop turn takes at most 32 X events or 4 ms before the windows update,
  as the Windows host's turn does, and drops a pointer motion that a later
  queued motion for the same window replaces (audit N68).
  Presentation writes the frame into a MIT-SHM segment the server reads
  (`XShmPutImage`) where the build found libXext and the display is local;
  otherwise, and on a remote display, it sends the pixels with `XPutImage`.
  The common 32-bit BGRX visual takes the raster's rows as they are, with no
  per-pixel conversion (audit G4/N67).
  Honest X11 limits (audit N69): the wheel is core buttons 4 to 7 at a fixed
  40 units a notch (XInput 2 is used for relative pointer motion, the touchpad pinch and touch screens), so
  touchpads do not scroll smoothly; touch screens are read as XInput 2.2
  touch events where the server offers them (otherwise the server's pointer
  emulation); the live clock is a
  16 ms poll, not phased to the display, and rests while no live surface
  publishes.

Headless
: `src/host/headless/`, built everywhere and linked by the tests. It emits
  attach, drains one initialization turn, then delivers configured synthetic
  activation and input, producing a byte-stable trace. It is the reference
  ordering every native adapter must match. This adapter is a private build
  target, not an installed SDK component. SDK consumers can link
  `GUIForms::Controls` to test retained models without a native host.

Every native adapter advertises `accessibility`: it publishes the semantic
tree, including editable text ranges, through the platform's own API
(NSAccessibility, MSAA and UI Automation, ATK/AT-SPI), and a client test on
each host reads it back through that API (stage A). The headless adapter
publishes nothing and does not advertise it.

## File dialog settings

`OpenFileDialog` and `SaveFileDialog` hold Windows Forms' settings and send
them in their host requests (`HostOpenFileDialogRequest`,
`HostSaveFileDialogRequest`); each host applies them to its own dialog.

| Setting | Request field | macOS | Linux (X11) | Windows |
| --- | --- | --- | --- | --- |
| `initial_directory` | `initial_directory` | the panel's folder | the listing's folder | the dialog's folder |
| `filter`, `filter_index` | `filters`, `initial_filter` | a filter menu | a filter box | file types |
| `multiselect` | `allow_multiple` | yes | yes | yes |
| `default_ext`, `add_extension` | `default_extension` | yes | yes | yes |
| `overwrite_prompt` | `confirm_overwrite` | always asks (NSSavePanel) | asks | asks |
| `check_file_exists` | `check_file_exists` | open: always on; save: told, shown again | refused, the dialog stays open | `FOS_FILEMUSTEXIST`, the dialog stays open |
| `check_path_exists` | `check_path_exists` | always on | refused, the dialog stays open | `FOS_PATHMUSTEXIST`, the dialog stays open |
| `create_prompt` (save) | `create_prompt` | asked, No shows the panel again | asked, No keeps the dialog open | `FOS_CREATEPROMPT`, asked by the shell |

The defaults are Windows Forms': opening checks that the file and its
folder exist; saving checks the folder only and asks before replacing a
file, not before creating one.

Through the C ABI, `gf_dialog_request.flags` carries the checks so that no
flag keeps those defaults: `GF_DIALOG_FLAGS_ALLOW_MISSING_FILE` (open) turns
`check_file_exists` off, `GF_DIALOG_FLAGS_REQUIRE_EXISTING_FILE` (save) turns
it on, `GF_DIALOG_FLAGS_ALLOW_MISSING_FOLDER` (open and save) turns
`check_path_exists` off, and `GF_DIALOG_FLAGS_CREATE_PROMPT` (save) turns
`create_prompt` on. A flag the kind does not read is refused, as before.

On Windows the common item dialog's options follow the request instead of
fixed flags (`open_dialog_options` and `save_dialog_options` in the Windows
host), starting from the shell's own defaults, some of which set these
flags; each flag is set when its setting holds and cleared otherwise. For `IFileOpenDialog`, `FOS_FILEMUSTEXIST` is set exactly when
`check_file_exists` holds and `FOS_PATHMUSTEXIST` exactly when
`check_path_exists` holds; with `check_file_exists` false a typed name of a
missing file is returned as chosen. For `IFileSaveDialog`,
`FOS_FILEMUSTEXIST` follows `check_file_exists`, `FOS_PATHMUSTEXIST`
follows `check_path_exists`, and `FOS_CREATEPROMPT` is set exactly when
`create_prompt` holds; `FOS_OVERWRITEPROMPT` keeps following
`confirm_overwrite`. A name the dialog refuses never reaches the result:
the shell keeps its dialog open, as the other hosts do. Options the shell
refuses fail the request (`backend_failure`) rather than show a dialog with
its own checks. The existing `open_file_dialog_tests` and
`save_file_dialog_tests` show what the component sends;
`gui_forms_windows_live_idle_tests` checks each flag on the computed
options and on real dialog objects, which are created but not shown.

## Message boxes

`MessageBox` sends `HostMessageDialogRequest`, whose `icon_image` carries the
stock icon GUI.Forms bakes for its `icon` (`stock_alert_icon_image`), so the
icon matches the theme on every platform. The macOS host puts it in its
alert. The Windows host shows it in the native message box in place of the
system icon: for the length of the `MessageBoxW` call a thread-local CBT
hook meets the box as it is activated and gives its icon control (the
static `SS_ICON` child an `MB_ICON*` style creates) the picture, fitted to
the control's size. Presentation only: without a picture, with no icon, or
when a step fails, the box keeps the system icon and the result is the
same. The X11 host keeps its own icon. `gui_forms_windows_message_box_tests`
shows real boxes and reads the icon control's pixels.

## What stays portable

Event order, focus and capture semantics, the close sequence, dialog request
and result shapes, clipboard payload limits, the scheduler's wake rules and
coordinate conversion up to window client space are defined once in the core.
No adapter may change them. Platform truths that differ (whether scale can
change at run time, whether composition exists, which dialogs are native) are
exposed as capability bits and `HostServiceStatus` results, not as hidden
behaviour differences.

Two consequences are worth knowing. Inside a window, coordinates are the
window's client coordinates; across windows, the windowing seam (below) uses
desktop logical units. And the core never encodes one
platform's assumption about dialogs, paths or menus; a request a host cannot
honour comes back `unsupported` immediately.

## Rendering adapters

The host presents pixels; it does not paint them. Painting goes through the
`Painter` implemented by a private renderer:

- A CPU-only Skia build (no GPU backend, no font backend, PNG as the only
  codec) on every host, confined to `src/render/skia/`. PNG decoding
  and encoding on every host use the shared owned codec in
  `src/core/image/` (on stx_zlib), not Skia's or the platform's.
- On Windows, the host presents the renderer's frames from DIB sections
  (`src/surface/windows/raster/`); it draws nothing itself.

`MetricsSnapshot::renderer_name` names the active one and `cpu_only` is
always true. No Skia type crosses into a public header, a control or a test
of the renderer-neutral core; a boundary test enforces that.

## Multiple windows

`application.run(std::vector<ApplicationWindow>)` presents up to 64 windows
in one host run, each with its own `Window` model, stable ID, options and an
optional owner ID for tool windows. The `ready` callback hands you an
`ApplicationWindowHandle`, a weak, thread-affine handle for `show`, `hide`,
`toggle_full_screen`, `set_title`, `request_client_size` and `request_close`;
requests after close return `after_shutdown`. `request_client_size` asks the
native window for a client size; the model follows when the host's resize
event arrives, as for a user resize. `Window::resize` only reports a size the
host already has, so calling it from application code leaves the model and
the screen disagreeing. One window's handlers may mutate another window's
model and have it present on the next wake.

### Runtime windows and the desktop

`ApplicationWindowHandle::windows()` returns the run's `ApplicationWindows`
(stage DK decisions 6 and 7). `open_window` opens an owned or tool window
while the application runs and `destroy_window` destroys one without asking
its closing handler; at most 64 windows are live at once, and identities
(`HostWindowId`) are never reused within a run. `ApplicationWindowHandle::
frame` and `request_frame` read and place a window's client rectangle,
`frame_changed` reports every move and resize, `pointer_position` and
`window_at` answer where the pointer is and which of the application's
windows is under a point, and `bring_to_front` orders a window above the
application's other windows without activating it and never above other
applications' windows. Each is a capability bit above; a host that cannot
do one reports `unsupported`.

These requests use desktop logical units: origin at the top left of the
primary monitor, y downwards. macOS points are such units already. Windows
(per-monitor DPI aware) and X11 address their desktops in device pixels;
there each monitor keeps its device origin and its extent is divided by its
scale (`gui_forms/host/windowing/desktop_coordinates.hpp`), and
`ApplicationWindows::monitors` returns the monitors in those units, while
`HostServices::query_monitors` keeps reporting device units. On X11 a frame
is a request to the window manager, which may adjust it; whether XWayland
honours client positions is measured per compositor, not assumed.

The portable rules (identities, bounds, ownership, validation, thread and
shutdown checks) live in the `HostWindowing` base class, so every adapter
applies them the same way; the headless reference host
(`src/host/headless/application/`) implements the same seam on a simulated
desktop for tests.

### Images and theme across windows

Each `Window` has an image registry and a theme. Windows constructed with
the same `ApplicationResources` (stage DK decision 8) share both: an
`ImageId` or an `ImageList` from one is valid in the others, setting the
theme on one sets it on all, and a control subtree moved from one window to
another keeps its images. Every top-level window made while an
`Application` is current joins it and shares its resources, so a generated
window class constructed with the application
(`SettingsWindow(application, model)`), or on its thread while it is
current, shares the main window's images and theme. A window
constructed with no current application makes its own, so a test, or
windows meant to stay separate, behave as before (a `Button` still refuses
an `ImageList` from a window that does not share its registry). The shared
registry lives until its last window, or other holder, releases it.

### Changing several windows at once, and dragging a window

`WorkspaceTransaction` makes one coherent change across windows (stage DK
decision 9): `include` holds an update scope on each window it changes,
`open_window` creates windows hidden, `destroy_window`, `show_window` and
`defer_notification` queue their work, and `commit` (or the destructor)
lays out each window once, shows the new windows, then destroys the emptied
ones, then runs the notifications once, in order. A panel moving between
two windows is never invisible and observers see only the finished state.

`WindowFrameDrag` is the framework's own capture drag of a window by a drawn
caption (decision 12): every pointer move reads the desktop pointer and
requests the window's frame, so other windows can follow the pointer, and
`cancel` puts the window back. `WindowFrameDrag::mode_for` gives
`native_move_loop` on a host without window frames, the desktop pointer or
pointer capture; the caller then starts the platform's move loop from a
drag region. The drag's statistics say whether the host kept up; per-host
measurements belong in [`results/2026-10-18-dk-w0-capture-drag/`](https://github.com/malkuth-software/notes/tree/gui_forms/results/2026-10-18-dk-w0-capture-drag).

### Floating windows

`ApplicationWindow::floating` makes a window a floating tool panel
(`HostWindowFloating::tool`) or a document torn out into its own window
(`HostWindowFloating::document`), owned by the primary window (stage DK
decisions 1, 10 and 11). One rule on every host, decided by the
`HostWindowing` base class from `host_window_kind_traits`:

- no taskbar button, minimized and restored with the primary window, above
  the primary window only and never above other applications' windows;
- a floating tool hides while the application is inactive and returns when
  it is activated (the Mac palette convention); a floating document stays
  visible;
- both move with the primary window, keeping their offset from it, and are
  clamped to the work area of the screen they land on; the offset is
  remembered through clamping, so moving the primary window back restores
  it, and only the user (or a frame request) moving the floating window
  changes it;
- in macOS full screen they join the primary window's space.

`show` and `hide` on a floating window's handle say whether the program
wants it; the policy decides when it is on screen. At most 32 floating
windows are live at once.

| Behaviour | Windows | macOS | X11 |
|---|---|---|---|
| Native object | owned window (`WS_EX_TOOLWINDOW` for a tool) | child window of the primary (`NSPanel` for a tool, with `hidesOnDeactivate` off: the policy hides it) | transient for the primary, `_NET_WM_WINDOW_TYPE_UTILITY`, `_NET_WM_STATE_SKIP_TASKBAR` |
| Activation | `WM_ACTIVATEAPP` | application did become or resign active | any window holding the focus after a turn of events (reported once a focus has been seen) |
| Minimized | `IsIconic` on move and size | did miniaturize and deminiaturize | `_NET_WM_STATE_HIDDEN` |
| Full-screen space | none | `NSWindowCollectionBehaviorFullScreenAuxiliary` | none |

An existing `tool_window` keeps each host's behaviour: on macOS it is still
an `NSPanel` that AppKit hides while the application is inactive, and on
Windows and X11 it does not hide. Decision 11 does apply to it on X11: it is
now typed as a utility window and kept off the taskbar.

## Choosing a host at build time

Enable exactly one native host per build (`GUI_FORMS_ENABLE_MACOS_HOST`,
`GUI_FORMS_ENABLE_WINDOWS_HOST`, `GUI_FORMS_ENABLE_LINUX_HOST`). The installed
`GUIForms::Application` target is that host; a consumer that needs another
platform installs the SDK built there. Renderer-free consumers link
`GUIForms::Controls` and are host independent.
