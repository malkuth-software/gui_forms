(native-hosts)=
# GUI.Forms native hosts

GUI.Forms has three native hosts, for macOS, Windows and Linux X11, and a headless host
for tests. Each confines its platform's API to one folder under `src/surface/`, presents
the CPU raster that GUI.Forms paints, and reports what it can do as
[host capabilities](hosts-and-capabilities.md). This page states what each host uses and
its present limits.

## macOS (AppKit)

{src}`src/surface/macos/` is the only place AppKit is used.

- One `NSWindow` owns a custom view that presents the CPU raster.
- A display link drives scheduled frames.
- `NSTextInputClient` bridges input-method composition.
- Retina scale arrives as a scale notification.
- Pointer capture maps onto AppKit's implicit drag sequence, not a global event tap.
- Fonts come from the font pack compiled into the library.

## Windows (Win32)

{src}`src/surface/windows/` is the only place Win32 and COM types are used.

- An ordinary resizable top-level window presents a top-down 32-bit DIB with software
  alpha blending.
- The process asks for per-monitor DPI awareness (`SetProcessDpiAwarenessContext`,
  resolved at run time, falling back to `SetProcessDPIAware`). The scale is the window's
  DPI divided by 96, never below 1. `WM_DPICHANGED` delivers a scale notification and
  applies the suggested window rectangle.
- PNG resources are decoded by GUI.Forms' own PNG decoder, as on every host; WIC is not
  used.
- Text comes from the GUI.Forms text engine, not GDI, with the faces of the font pack
  compiled into the library. Only a development build
  (`GUI_FORMS_DEVELOPMENT_FONT_DIRECTORY`) reads face files, from the directory
  `GUI_FORMS_FONT_DIR` names or the checkout's {src}`assets/fonts`. If the pack does not
  open, the renderer name says so and no text metrics provider is installed.
- MSAA is published through `IAccessible`, and UI Automation through providers for
  `UiaRootObjectId`. The AutomationId is the stable ID. The providers implement the
  Invoke, Toggle, Value, RangeValue, ExpandCollapse, SelectionItem and Selection
  patterns, and TextPattern and TextPattern2 for a text box's text, units, selection,
  caret and bounds.
- A scheduled wake nearer than 50 ms (a theme animation, a fast caret) rides a
  high-resolution waitable timer, because `WM_TIMER`'s floor and granularity make such
  frames uneven. Farther wakes use `SetTimer`.
- The live clock is phased to the primary display's vertical blank. For a window on
  another display with a different refresh rate, it runs at that display's period.
- Input methods compose inline through IMM32 (`text_composition`).
  `WM_IME_COMPOSITION`'s composition string reaches the focused control as composing
  text, which the control shows and each update replaces; its result string arrives as
  committed input. The system's composition window is turned off, and its candidate
  window is placed below the caret. TSF is not used.
- Drag and drop with other programs is OLE's: the window is a drop target
  (`RegisterDragDrop`, with the shell's drag image helper), and `start_drag` runs
  `DoDragDrop`.
- Native menu-bar publication is not implemented.

## Linux (X11)

{src}`src/surface/linux/` is built with `-DGUI_FORMS_ENABLE_LINUX_HOST=ON`. It uses Xlib
for windows and events, Xcursor for cursors, X11 selections for the clipboard, XDND for
drag and drop both ways, and ATK and AT-SPI for accessibility. A Wayland session runs
the Wayland host below where the build has it, else the X11 host through XWayland.

- **Scale.** The density is the XSETTINGS manager's `Xft/DPI`, else the resource
  database's `Xft.dpi` (the root window's `RESOURCE_MANAGER`, as `xrdb` writes it), else
  96. The scale is the density divided by 96, from 1 to 4: `Xft.dpi: 192` is scale 2, and
  144 is 1.5. X11 states one density for the whole desktop, so every monitor has the same
  scale, and a window takes the scale of the monitor holding its center. The raster, the
  native size, the frame and the accessibility extents are in device pixels; pointer,
  expose and drop positions are converted to logical units where they arrive.
- **A changed density.** A new `Xft/DPI` from the manager, or `xrdb -merge`, reports the
  monitors again and sends each window a scale notification. The native window is resized
  to keep its logical size, and the whole window is rasterized again, as for a move onto
  a monitor of another scale. The splash screen shown before the run reads the scale once
  when it opens.
- **Monitors.** Monitors come from RandR 1.5 (`XRRGetMonitors`) where the build found
  libXrandr and the server offers it: one record per monitor, named by its output
  (`DP-1`), with its work area clipped to `_NET_WORKAREA`. Otherwise the default screen
  is one monitor.
- **The loop.** One turn takes at most 32 X events or 4 ms before the windows update, as
  the Windows host's turn does. A pointer motion that a later queued motion for the same
  window replaces is dropped.
- **Presentation.** The frame is written into a MIT-SHM segment the server reads
  (`XShmPutImage`) where the build found libXext and the display is local; otherwise,
  and on a remote display, the pixels go with `XPutImage`. The common 32-bit BGRX visual
  takes the raster's rows as they are, with no per-pixel conversion.
- **Accessibility tests.** The tests repository's CI checks the publication from an
  AT-SPI client: `gui_forms_linux_accessibility_tests` drives a small fixture, and
  `gui_forms_linux_accessibility_gallery_tests` compares every Gallery page with the
  semantic tree (role, name, states, actions, values, children) and performs one default
  action per control type.

X11 limits:

- The wheel is core buttons 4 to 7, at a fixed 40 units a notch, so touchpads do not
  scroll smoothly. XInput 2 serves relative pointer motion, the touchpad pinch and touch
  screens.
- Touch screens are read as XInput 2.2 touch events where the server offers them, and
  otherwise through the server's pointer emulation. A pen is the server's pointer
  emulation.
- The live clock is a 16 ms poll, not phased to the display.

## Linux (Wayland)

{src}`src/surface/linux/wayland/` is built into the Linux host when CMake finds
`wayland-client`, `wayland-cursor`, `xkbcommon`, `wayland-protocols` 1.32 or later and
`wayland-scanner` (`GUI_FORMS_ENABLE_WAYLAND_HOST`, on by default; off in a
high-integrity build). On Ubuntu 24.04 the packages are `libwayland-dev`,
`wayland-protocols` and `libxkbcommon-dev`. The X11 host stays in the same build.

**Choosing the Linux host.** A run takes the Wayland host when `WAYLAND_DISPLAY` is set,
and the X11 host otherwise. `GUI_FORMS_LINUX_HOST=x11` forces X11 (through XWayland on a
Wayland session); `GUI_FORMS_LINUX_HOST=wayland` asks for Wayland without
`WAYLAND_DISPLAY` (libwayland then tries `wayland-0`). When no compositor answers, or it
lacks `wl_compositor` 4, `wl_shm` or `xdg_wm_base`, the run says so on standard error and
runs the X11 host.

- **Windows.** A window is an `xdg_toplevel`; an owned window or dialog names its owner's
  toplevel as parent. Menus, drop-downs and context menus are `xdg_popup`s placed by an
  `xdg_positioner` at the point the core asked for (the compositor may slide them to keep
  them on the output) and grab the seat with the press that opened them, so a press
  outside dismisses them. Tool tips and other Splash windows are popups with no input
  region. A focus-taking popup, or one with no owner, is refused, and the core shows it
  as an overlay in its owner. Buffers go out opaque (`XRGB8888`): transient windows have
  no shadow or fade.
- **Decorations.** Where the compositor offers `zxdg_decoration_manager_v1` it draws the
  frame. Elsewhere (Weston) the host draws a GUI.Forms title strip above the content, as
  the surface window manager's: the title and the window capsule, styled by the
  program's theme. A press on the title moves the window, a double click maximizes or
  restores it, and its top and side edges resize it. The strip is hidden in full screen
  and for `FormBorderStyle::None`.
- **Paint first, then display.** A shown window commits its role with no buffer, paints
  its first frame at the size the compositor's configure gives, and is mapped by that
  frame's commit.
- **Pacing.** A window draws only when its last frame callback came (a configure that
  resizes it is answered at once). Where the compositor has `wp_presentation`, each
  frame's feedback gives the window the display's timing; otherwise the callbacks are
  the estimator's stamps. Without either the output's mode gives a nominal rate.
- **Scale.** `wp_fractional_scale_v1` with `wp_viewporter` gives a fractional scale where
  the compositor sends one; otherwise the largest integer scale of the outputs the
  window is on (`wl_surface.set_buffer_scale`). Coordinates from the compositor are
  logical units already.
- **Input.** The keyboard is `xkbcommon` with the compositor's keymap, modifiers and
  repeat rate; the host repeats keys on its own loop. Wheels report detents
  (`axis_value120`) as lines, touchpads and other continuous sources as precise pixels
  with began, changed and ended phases. Touch screens go through the same touch rules as
  the other hosts (tap, drag, hold for a context request, double tap, two-finger pan and
  pinch) at GUI.Forms' default measures. Touchpad swipes and pinches
  (`zwp_pointer_gestures_v1`) are gestures. Cursors are `wp_cursor_shape_v1` shapes where
  offered, otherwise the cursor theme's images (`XCURSOR_THEME`, `XCURSOR_SIZE`).
- **Clipboard.** Text through `wl_data_device`, as `text/plain;charset=utf-8` and the
  older names; a read waits at most a second for the other client.
- **Monitors.** One record per `wl_output`: its mode over its scale, at the position the
  compositor gives. Wayland publishes no work area, so the work area is the monitor.

Wayland limits:

- Wayland gives a client no global position: every toplevel's frame is reported at the
  desktop origin, and a request to move one changes only its size. The pointer's
  position and the window at a point are known only over the program's own windows.
- No stacking requests: bringing a window to the front is unsupported.
- Not yet: accessibility (AT-SPI), drag and drop, clipboard images, sound cues, input
  methods (`text-input-v3`; keys give xkbcommon's text, without compose sequences),
  pointer confinement and warps, relative motion, and the splash screen before the run.
  The touchpad hold gesture has no portable gesture kind and is dropped.

## Headless

{src}`src/host/headless/` is built everywhere and linked by the tests. It emits attach,
drains one initialization turn, then delivers configured synthetic activation and input,
and produces a byte-stable trace. It is the reference order every native host matches.
It is a private build target, not an installed SDK component; an SDK consumer links
`GUIForms::Controls` to test retained models without a native host. It publishes no
accessibility tree and does not report `accessibility`.

## Accessibility on every native host

Every native host publishes the semantic tree, including editable text ranges, through
the platform's API: NSAccessibility on macOS, MSAA and UI Automation on Windows, ATK and
AT-SPI on X11. A client test on each host reads it back through that API.

## Idle windows schedule no frames

A window whose live surfaces publish nothing schedules no frames. Each native host runs
its live clock only while frames arrive. When a drain finds no new publication, the host
stops the clock and arms the window's idle handshake
(`Window::set_live_surface_idle_waiting`). The producer's next publication wakes the
host from the producer's thread: on macOS through the display link, on Windows through a
posted message that rearms the waitable timer, on X11 through the run's wake pipe, which
ends the 16 ms poll's rest. Retained damage also ends a rest, for one drain. The Windows
host counts the rests in its diagnostics (`live_presentations.idle_entries`).

## Monitor changes

Monitor changes reach the window as `HostDisplayEvent`: on Windows from
`WM_DISPLAYCHANGE`, on macOS from `NSApplicationDidChangeScreenParametersNotification`,
on X11 from RandR's screen change notification where the build has libXrandr.

## Rendering

A host presents pixels; it does not paint them. Painting goes through the `Painter`,
implemented by a private renderer:

- a CPU-only Skia build (no GPU backend, no font backend, PNG as the only codec) on every
  host, confined to {src}`src/render/skia/`;
- PNG decoding and encoding through GUI.Forms' own codec in {src}`src/core/image/`, on
  every host;
- on Windows, frames presented from DIB sections ({src}`src/surface/windows/raster/`);
  the host draws nothing itself.

`MetricsSnapshot::renderer_name` names the active renderer, and `cpu_only` is always
true. No Skia type crosses into a public header, a control or a test of the
renderer-neutral core; a boundary test enforces it. How frames reach the screen is in
[GUI.Forms presentation](presentation.md).

## Automation

Automation is the library's MCP integration, the same on every host:
[Talk to a running program](talk-to-a-program.md) covers the doors and the control
model, and [GUI.Forms AI mode](ai-mode.md) what a window shows while a model is
connected.

## See also

- [GUI.Forms host capabilities](hosts-and-capabilities.md)
- [Host input settings and keyboard commands](host-input-settings.md)
- [Compositor cooperation](compositor-cooperation.md)
