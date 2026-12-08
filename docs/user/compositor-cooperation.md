(compositor-cooperation)=
# Compositor cooperation

A GUI.Forms window can ask the window system to show what lies behind it. The request
names a purpose, not a platform material, and the host grants what the platform and the
user's settings allow; an unavailable backdrop is never an error. GUI.Forms never reads
or blurs the desktop itself. Windows Forms offers `Opacity` and `TransparencyKey` for a
whole form; GUI.Forms works per pixel and asks the compositor for the system material.
What the window draws over its backdrop, glass and the backdrop chain are in
[GUI.Forms transparency, glass and reflections](transparency.md).

## Backdrops

`WindowBackdrop` names four purposes:

| Backdrop | What the clear pixels show |
|---|---|
| `opaque` | nothing: the window is opaque |
| `transparent` | the desktop, unblurred |
| `window_material` | the system material for a main window |
| `transient_material` | the system material for overlays |

## Declare, ask, follow

- **Declare it.** Set `ApplicationWindowOptions::non_opaque`, or call
  `Window::declare_non_opaque` before a host attaches. A window not declared is always
  opaque, because a host fixes what a native window can show when it creates it.
- **Ask for it.** `Window::request_backdrop(WindowBackdropRequest)` takes the preferred
  backdrop and up to two fallbacks (`WindowBackdropRequest::with_fallback`). `opaque`
  always follows them, and `transparent` is a fallback only when the request lists it.
  The call returns the `WindowBackdropGrant` in force: the backdrop given and, for the
  preferred one, the reason. The reasons are `granted`, `not_declared`,
  `host_unsupported`, `os_version`, `no_compositor`, `high_contrast`,
  `reduced_transparency`, `transparency_disabled` and `backend_failure`. A window whose
  backdrop is refused is opaque, drawn by GUI.Forms, and the grant says why.
- **Follow it.** The request stands. Each host reports its `CompositorState` (whether a
  compositor runs, what each backdrop needs, the user's transparency,
  reduced-transparency and high-contrast settings) after attach and whenever it changes.
  The window resolves its grant again and raises `Window::backdrop_changed` when the
  backdrop or its reason changes. A compositor that stops turns the window opaque at the
  next frame.
- **Accessibility settings win.** High contrast or reduced transparency, reported by the
  host (`presentation_preferences`) or set by the application in
  `PresentationSettings`, withdraws every backdrop.

Clear pixels still receive the pointer on every host: there is no click-through.

## macOS

A window declared non-opaque is made inside a container view that holds an
`NSVisualEffectView` behind the window's own view, so a backdrop can change without
moving that view. `transparent` makes the window non-opaque on a clear background.
`window_material` shows the effect view at `underWindowBackground` and
`transient_material` at `popover`, blending behind the window and following its active
state. The window server always composites. The accessibility option "Reduce
transparency" is reported as reduced transparency and followed as it changes; with it
on, AppKit draws every material as a solid color. "Increase contrast" is not reported as
high contrast.

## Windows

The client's premultiplied alpha is shown through `DwmEnableBlurBehindWindow` with an
empty region, which keeps the native caption. `window_material` is Mica and
`transient_material` is Acrylic, through `DWMWA_SYSTEMBACKDROP_TYPE`, on Windows 11 22H2
and later. On earlier versions both are refused with `os_version`, so a request that
wants transparency there lists `transparent` as a fallback. While a window is inactive,
Windows draws its own solid color in place of Mica or Acrylic. Transparency effects
turned off in Windows settings count as reduced transparency. High contrast is read from
the system, and both settings are followed as they change.

## Linux X11

A window declared non-opaque is made with the screen's 32-bit TrueColor visual, whose
spare byte XRender names as alpha. While `transparent` is granted, its presented pixels
carry the frame's premultiplied alpha; under `opaque` they are presented at alpha 255.

A compositing manager runs when `_NET_WM_CM_S<screen>` has an owner, which the host
follows through XFixes as managers start and stop. Without one, the X server shows clear
pixels as black, so the window is granted `opaque` with the reason `no_compositor`, and
`transparent` again once a manager starts. X11 has no system material
(`window_material` and `transient_material` are `host_unsupported`) and no high-contrast
or reduced-transparency setting to report, so `PresentationSettings` stay the
application's. A server without the 32-bit visual leaves the window opaque
(`host_unsupported`).

## Owned and popup windows

A window owned by another, a floating panel or a native popup, reports what the host
can grant it in its own `CompositorState`, as any window does:

| Owned or popup window | macOS | Windows | X11 |
|---|---|---|---|
| per-pixel alpha (`transparent`) | yes | yes | while a compositing manager runs |
| system material (blur) | `NSVisualEffectView` in the owned window or panel | DWM system backdrop on the owned window, Windows 11 22H2 and later | none; any blur is the compositing manager's own |
| saturation of the material | no | no | no |

Menus, drop-downs and tooltips are painted by their owner with the theme's materials,
whether they are composited into it as overlays or shown in Popup and Splash windows
([GUI.Forms overlays, Popups and Splash](overlays-popups-and-splash.md)).

The headless reference host simulates all of this
(`HeadlessApplication::simulate_compositor_state`).

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| A see-through form | `Opacity`, `TransparencyKey` | `non_opaque` plus `request_backdrop(transparent)`; per-pixel alpha |
| Mica or Acrylic | Not offered; `DwmSetWindowAttribute` through P/Invoke | `window_material`, `transient_material` |
| Knowing why it is opaque | No report | `WindowBackdropGrant` and `Window::backdrop_changed` |

## See also

- [GUI.Forms transparency, glass and reflections](transparency.md)
- [GUI.Forms host capabilities](hosts-and-capabilities.md)
