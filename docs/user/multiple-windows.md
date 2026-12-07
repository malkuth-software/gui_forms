(multiple-windows)=
# GUI.Forms multiple windows

One GUI.Forms host run presents up to 64 windows, each with its own `Window` model. The
windows of one application share images and theme, open and close during the run, are
placed in desktop logical units, and change together in one transaction. Windows Forms
gives each `Form` its own handle and resources and places it in device pixels; GUI.Forms
keeps the portable rules (identities, bounds, ownership, validation, threads and
shutdown) in one base class, `HostWindowing`, so every host applies them alike. Making
the application, running it and modal windows are in
[GUI.Forms application and windows](application-and-windows.md).

## Windows in one run

`application.run(std::vector<ApplicationWindow>)` presents up to 64 windows in one host
run. Each has its own `Window` model, stable ID and options, and a tool window names its
owner's ID. The `ready` callback hands the program an `ApplicationWindowHandle`, a weak,
thread-affine handle with `show`, `hide`, `toggle_full_screen`, `set_title`,
`request_client_size` and `request_close`. A request after close returns
`after_shutdown`.

`request_client_size` asks the native window for a client size; the model follows when
the host's resize event arrives, as for a user resize. `Window::resize` only reports a
size the host already has, so calling it from application code leaves the model and the
screen disagreeing. One window's handlers may change another window's model, which
presents at its next wake.

## Runtime windows

`ApplicationWindowHandle::windows()` returns the run's `ApplicationWindows`.
`open_window` opens an owned or tool window during the run, and `destroy_window`
destroys one without asking its closing handler. At most 64 windows are live at once,
and a window identity (`HostWindowId`) is never reused within a run.

| Request | What it does | Capability |
|---|---|---|
| `ApplicationWindowHandle::frame`, `request_frame` | read and place a window's client rectangle | `window_frames` |
| `frame_changed` | report every move and resize | `window_frames` |
| `pointer_position` | the pointer's desktop position | `screen_pointer` |
| `window_at` | which of the application's windows is under a point | `window_at_point` |
| `bring_to_front` | order a window above the application's other windows, without activating it and never above other applications' windows | `window_ordering` |

A host that cannot do one returns `unsupported`.

## Desktop logical units

The windowing requests use desktop logical units: the origin at the top left of the
primary monitor, y downward. macOS points are such units already. Windows (per-monitor
DPI aware) and X11 address their desktops in device pixels; there each monitor keeps its
device origin, and its extent is divided by its scale
({src}`include/gui_forms/host/windowing/desktop_coordinates.hpp`).
`ApplicationWindows::monitors` returns the monitors in those units, while
`HostServices::query_monitors` reports device units. On X11 a frame is a request to the
window manager, which may adjust it, and under XWayland whether a client position is
honored depends on the compositor.

The headless reference host ({src}`src/host/headless/application/`) implements the same
windowing on a simulated desktop for tests.

## Images and theme across windows

Each `Window` has an image registry and a theme. Windows constructed with the same
`ApplicationResources` share both: an `ImageId` or an `ImageList` from one is valid in
the others, setting the theme on one sets it on all, and a control subtree moved from one
window to another keeps its images.

Every top-level window made while an `Application` is current joins it and shares its
resources. A generated window class constructed with the application
(`SettingsWindow(application, model)`), or on its thread while it is current, shares the
main window's images and theme. A window constructed with no current application makes
its own, which suits a test or windows meant to stay separate; a `Button` refuses an
`ImageList` from a window that does not share its registry. The shared registry lives
until its last window, or other holder, releases it.

## Changing several windows at once

`WorkspaceTransaction` makes one coherent change across windows. `include` holds an
update scope on each window it changes; `open_window` creates windows hidden;
`destroy_window`, `show_window` and `defer_notification` queue their work. `commit`, or
the destructor, lays out each window once, shows the new windows, destroys the emptied
ones, then runs the notifications once, in order. A panel moving between two windows is
never invisible, and observers see only the finished state.

## Dragging a window by a drawn caption

`WindowFrameDrag` is GUI.Forms' own capture drag of a window by a drawn caption. Every
pointer move reads the desktop pointer and requests the window's frame, so other windows
can follow the pointer, and `cancel` puts the window back. `WindowFrameDrag::mode_for`
gives `native_move_loop` on a host without window frames, the desktop pointer or pointer
capture; the caller then starts the platform's move loop from a drag region. The drag's
statistics say whether the host kept up.

## Floating windows

`ApplicationWindow::floating` makes a window a floating tool panel
(`HostWindowFloating::tool`) or a document torn out into its own window
(`HostWindowFloating::document`), owned by the primary window. One rule holds on every
host, decided by `HostWindowing` from `host_window_kind_traits`:

- A floating window has no taskbar button, is minimized and restored with the primary
  window, and stays above the primary window only, never above other applications'
  windows.
- A floating tool hides while the application is inactive and returns when it is
  activated, as a Mac palette does; a floating document stays visible.
- Both move with the primary window, keeping their offset from it, and are clamped to the
  work area of the screen they land on. The offset survives clamping, so moving the
  primary window back restores it; only the user, or a frame request, moving the floating
  window changes it.
- In macOS full screen they join the primary window's space.

`show` and `hide` on a floating window's handle say whether the program wants it; the
rule decides when it is on screen. At most 32 floating windows are live at once.

| Behavior | Windows | macOS | X11 |
|---|---|---|---|
| Native object | owned window (`WS_EX_TOOLWINDOW` for a tool) | child window of the primary (`NSPanel` for a tool, with `hidesOnDeactivate` off: the rule hides it) | transient for the primary, `_NET_WM_WINDOW_TYPE_UTILITY`, `_NET_WM_STATE_SKIP_TASKBAR` |
| Activation | `WM_ACTIVATEAPP` | application did become or resign active | any window holding the focus after a turn of events, reported once a focus has been seen |
| Minimized | `IsIconic` on move and size | did miniaturize and deminiaturize | `_NET_WM_STATE_HIDDEN` |
| Full-screen space | none | `NSWindowCollectionBehaviorFullScreenAuxiliary` | none |

A `tool_window` keeps each host's own behavior: on macOS it is an `NSPanel` that AppKit
hides while the application is inactive, and on Windows and X11 it does not hide. On X11
it is typed as a utility window and kept off the taskbar.

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| A second window | `new Form2().Show()` | `ApplicationWindows::open_window`, or a window in `run(std::vector<ApplicationWindow>)` |
| A tool window | `FormBorderStyle.FixedToolWindow`, `Owner` | `tool_window`, or `floating` with `HostWindowFloating::tool` |
| Shared images | One `ImageList` per form, or a shared static | Windows of one `ApplicationResources` share one registry |
| Placing a form | `Location`, `Bounds` in device pixels | `request_frame` in desktop logical units |
| Several forms changed at once | `SuspendLayout` on each form | `WorkspaceTransaction` |

## See also

- [GUI.Forms application and windows](application-and-windows.md)
- [GUI.Forms host capabilities](hosts-and-capabilities.md)
- [Compositor cooperation](compositor-cooperation.md)
