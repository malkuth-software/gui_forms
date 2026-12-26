(presentation)=
# GUI.Forms presentation

GUI.Forms paints every window on the CPU into its own raster. Presentation is the step
that puts the damaged pixels of that raster on the screen. Every host presents through
one contract, the [GUI.Forms presentation shim](presentation-shim.md), which has a copy
path on every host and a direct path that only GUI.Forms' own window manager implements.
A Windows Forms window paints into the window system's surface in `WM_PAINT`, double
buffered where `DoubleBuffered` is set; a GUI.Forms window always paints into its raster
first, and the host copies what changed.

## The copy path

Every native host presents on the copy path: it copies the frame's damaged rectangles
into the window system's own storage.

| Host | Copy path |
|---|---|
| macOS | a CoreGraphics draw of the raster into AppKit's backing store, clipped to the rectangles being drawn. The window's backing store is sRGB, the raster's space, and the view's images carry the window's own colour space, so the draw copies and never converts; the window server matches the window to the display. |
| Linux X11 | conversion into an `XImage`, sent with `XShmPutImage` where MIT-SHM works and `XPutImage` otherwise |
| Windows | a DIB blit |
| GUI.Forms' own window manager | none: it presents on the direct path, over the surface its host supplies; where one opaque window covers the whole surface with nothing drawn over it, a host that can (the browser's) shows that window's raster instead, so the surface, which would hold a copy of it, is not kept |

GUI.Forms' window manager presents at most `DamageLimits::present_rectangles`
device rectangles at a time, 32 unless the program sets
`ApplicationConfig::damage_limits` (up to 256). Past that the rest are united
into their bounds. The browser's present record has room for 256.

No native host has a direct path. A direct buffer, where one exists, is CPU-writable
memory: the window manager locks or maps it, writes CPU pixels, unlocks it and presents
it.

GUI.Forms has no GPU surfaces. On no path does it obtain or present a buffer through a
graphics API, draw on the GPU, compile a shader, encode or submit GPU work, or create a
rendering context. Presentation needs no graphics API on any host.

## Host scroll

When a scroll only moves a viewport's children by whole device pixels, the GUI.Forms
paint pipeline records a scroll copy instead of damaging the viewport
(`SurfaceRoot::request_scroll_copy`). The host moves the raster's pixels, and only the
exposed band is repainted. Host scroll carries the same saving to the screen: the window
system moves the pixels it already shows, and only the exposed band is copied to it.

Pixels are moved only while the window shows exactly the frame before. Otherwise the
scroll is refused and its area joins the damage. A refusal is always correct, because the
raster holds the whole frame. The arithmetic and the conditions are in
[GUI.Forms presentation shim: host scroll](presentation-shim.md#host-scroll).

| Host | Host scroll |
|---|---|
| Linux X11, copy path | `XCopyArea` within the window, while a compositing manager keeps the window's contents |
| Windows, copy path | `ScrollWindowEx` within the window. A move is refused when its uncovered region reaches past the exposed bands (part of the area clipped, covered or off screen), under a child window, or while the invalidation overlay is drawn. |
| macOS | none. AppKit's backing store is not moved; the view names AppKit's drawn rectangles as the damage, which already include the copies' clips, so it passes no scrolls. |
| GUI.Forms' own window manager | moves its surface's pixels for a window whose layer is opaque and uncovered over the scroll |

The X11 host passes its scroll copies, in device pixels, only while every copy moved the
raster. Its present then names the screen without the copies' clips, and the shim adds
back the area of any scroll it refuses.

On the browser, the page moves the pixels it already shows and uploads only the exposed
band. Haiku moves them with `CopyBits`. A framebuffer has no move: the window manager
moves its surface and copies the moved area to the framebuffer, so there host scroll
saves the window's paint but not the copy. The browser's host turns host scroll on for
itself; the framebuffer and Haiku follow `GUI_FORMS_PRESENT`.

## The first frame and the show

Every host paints a newly shown window's first frame before the window appears, popups
and Splash windows included, so that it appears with its interface drawn
(`FirstFrameShowGate`, `include/gui_forms/host/windowing/first_frame_show.hpp`). The
order for one window is:

1. the init turn: attach, services, the first posted work;
2. the first frame, painted and presented while the window is off screen and the model
   has no activation;
3. the show;
4. activation and keyboard focus as the platform reports them, and the window's
   accessibility publication once it is on screen.

A window hidden or closed before its show never appears. Only the first show waits: a
window shown before is shown again at once. The first frame is the first complete frame
presented, whatever damage is pending after it, so a window that animates is shown with
its first frame.

`ApplicationWindowOptions::first_frame_show_ceiling` bounds the wait, from 300 ms (the
default) to 1000 ms: a shorter value, zero included, is raised to 300 ms, so no window is
shown before its first frame. When the ceiling passes first, the host paints one complete
frame at once and shows the window with it, logging `gui-forms-host=first-frame-slow` on
standard error; only when that paint presents nothing is the window shown without a
frame, logged as `gui-forms-host=first-frame-failed`.

| Host | First show |
|---|---|
| macOS, Linux X11 | `FirstFrameShowGate` holds the window off screen until its first frame is presented. The X11 window stays unmapped while its first frame is painted into the raster, and the first `Expose` copies it. |
| Windows | The first show paints the whole client area into the raster before `ShowWindow` and keeps the window cloaked (`DWMWA_CLOAK`) until the first `WM_PAINT` has put that frame on it. |
| Browser, framebuffer, Haiku (the window manager) | A layer is composed only once its raster holds its first frame. The 300 ms ceiling and the slow-frame log are as on macOS and X11. Until then the surface shows what lies beneath: the page shell, the desk or the framebuffer's backdrop. |

## Capabilities

Three host capability bits describe presentation (`HostCapability`; in the C ABI
`GF_HOST_CAPABILITY_DIRECT_BUFFERS`, `GF_HOST_CAPABILITY_HOST_SCROLL` and
`GF_HOST_CAPABILITY_REFERENCE_PRESENTATION`):

| Bit | Meaning | Reported by |
|---|---|---|
| `direct_buffers` | The host presents through the direct path. | GUI.Forms' own window manager only |
| `host_scroll` | The host moves presented pixels for scroll copies. | Linux X11, Windows and the window manager, with host scroll on; the browser always |
| `reference_presentation` | The host is GUI.Forms' own window manager. | GUI.Forms' own window manager |

A host reports a bit only where it implements it. Host scroll is off by default, except in
the browser, and is turned on per process with the environment variable `GUI_FORMS_PRESENT`:

```sh
GUI_FORMS_PRESENT=scroll ./my_program
```

`GUI_FORMS_PRESENT=direct` turns nothing on. The process prints
`GUI.Forms: GUI_FORMS_PRESENT=direct is retired; the copy path is used` once and presents
on the copy path. A high-integrity build reads no environment variable, so it never
prints the line.

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| Flicker-free painting | `DoubleBuffered`, `ControlStyles.OptimizedDoubleBuffer` | Every window paints into its own raster; the host copies only the damage. |
| Scrolling without repainting | `AutoScroll` moves pixels with Win32 `ScrollWindowEx` | `SurfaceRoot::request_scroll_copy`; on screen, host scroll with `GUI_FORMS_PRESENT=scroll` |
| A window that appears drawn | The form is shown, then painted in `WM_PAINT`; `Shown` follows the first display | The first frame is painted before the show on every host. |
| GPU rendering | Not part of Windows Forms; hosted through a Direct3D or OpenGL control | None: GUI.Forms has no GPU surfaces. |

## Where it lives

- {src}`src/core/host/presentation/presentation_shim.hpp`: the shim, its paths and the
  `GUI_FORMS_PRESENT` policy.
- {src}`include/gui_forms/host/windowing/first_frame_show.hpp`: `FirstFrameShowGate` and
  the ceilings.
- {src}`src/surface/windows/raster/window_scroll.hpp`: the Windows host scroll.
- {src}`src/host/surface/`: GUI.Forms' own window manager, the direct path's reference.

## See also

- [GUI.Forms presentation shim](presentation-shim.md)
- [GUI.Forms painting and damage](painting-and-damage.md)
- [GUI.Forms window time, threads and first frame](time-threads-and-first-frame.md)
- [GUI.Forms host capabilities](hosts-and-capabilities.md)
