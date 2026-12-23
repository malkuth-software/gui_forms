# GUI.Forms window band

A window band is a thin strip that a top-level window reserves along the edges of its client area. The window draws it above every paint plane, overlays included, and the band hits nothing. Its use is to show the user something about the whole window: focus, attention, or a status that an outside shim draws into the reserved space. It is part of the application's own drawing, so it cannot vouch for sandboxing. Only a frame drawn from outside the process can do that.

## Declaring it

```cpp
WindowBandOptions options{};
options.width = 2.0;                                  // every side, logical units
options.full_screen = WindowBandFullScreen::hides;    // or stays (the default)
window.declare_band(options);

// One width per edge instead; an edge of 0 reserves nothing there.
options.edges = WindowBandEdges{0.0, 6.0, 0.0, 2.0};  // left, top, right, bottom
window.declare_band(options);
```

The reservation is static while the band is declared:

- The root is measured against the client area less the band, and arranged inside it.
- Every coordinate derived from arranged bounds follows the inset. That includes absolute bounds, `point_to_window`, accessibility frames and hit tests.
- `Window::content_rect()` is the client area less the band.
- Only these changes lay the window out again:
  - declaring or undeclaring the band;
  - a theme or high-contrast change of its width;
  - a scale change that snaps it to another width;
  - entering or leaving full screen with `WindowBandFullScreen::hides`.

Each width is snapped to whole device pixels at the window's scale (at least one), so content inside the band stays on the device grid. A 1-unit band is one device pixel at 1.25 (0.8 units) and two at 1.5 (1.33 units). Widths run from 0 to `maximum_band_width` (32 px).

## What it shows

`Window::set_band_appearance` changes only paint: the four strips repaint, and nothing is laid out.

| Field | Meaning |
|---|---|
| `state` | `rest` (the rest color, transparent by default), `lit`, `flashing` (alternates lit and rest), `cycling` (blends between them along a cosine, starting lit) |
| `rest_colour`, `lit_colour` | the application's colors. Each one that is set replaces the theme's. |
| `lit_role` | the theme color the band lights in when no lit color is given: `theme` (the theme's `band-lit-color`, else the focus ring's), `focus`, `accent`, `accent_light`, `text`, `border` |
| `frequency` | cycles a second of a flash or a cycle. 0 holds the band lit. |
| `texture` | a procedural pattern or a surface finish drawn under the color, one surface per strip. A finish may not be the glint. |

The GUI.Forms theme engine's limiter is the one the control border uses:

- At most one cycle a second (two luminance transitions).
- A saturated red never flashes.
- The band rests lit under reduced motion, with ambient motion off, and in an occluded window.
- High contrast draws the palette's focus color, solid and untextured, at least its focus width wide on each edge that has a width.

`Window::band_snapshot()` reports the band's current state: the reserved edges, the drawn color, whether a flash or cycle runs and at what frequency, whether a texture is drawn, and the corners it follows.

### Composed at present time

The macOS, Windows and Linux hosts compose the band when they present, the way they draw the invalidation overlay (`Window::set_band_presented`). The window's paint leaves the band out of the raster. A change of the band alone (a flash's phase, a frame of a cycle, a march or a sweep, a new color) paints nothing:

- The window keeps the strips it changed in and wakes the host.
- The host takes them (`take_band_presentation`) and presents them again from its raster, with the band composed over a copy (`compose_band`).
- Every other present that reaches the strips composes the band the same way.

The [focus ring](input-and-focus.md#the-focus-ring) is composed in the same step, after the band, wherever it lies in the window: `present_areas` gives the band's strips and the pieces of the ring's outline, and `compose_band` draws both.

A sweep's step keeps only the parts of the strips its glint left and reached, not the whole band.

A flash, a cycle, a march or a sweep steps at 30 frames a second, on its own grid from its start. It runs on the window's motion clock: a frame poll runs every ambient step due before the display's next refresh, so steps that fall in one refresh share a frame, and the window never asks its host for more frames than the display shows. The focus ring's pulse is no part of that schedule. The host arms a timer of its own at `next_focus_ring_step` and, when it fires, presents what `step_focus_ring` returns.

On macOS the band's four strips and the focus ring's pieces are layers of their own above the view, each holding its area's pixels: the raster beneath, with the band and the focus ring composed over it. They are opaque in an opaque window. A change of the band sets those layers' contents and asks AppKit to draw nothing. AppKit merges the rectangles a view asks it to draw into one, so without the layers a band change would draw the whole window. A draw of content that reaches a strip composes that strip's layer again. Each strip's image reads a buffer the host lends it and takes back when Core Animation releases the image, so a step allocates and copies nothing beyond the strip's own rows.

The strips are rendered through the window's framebuffer painter once per change and kept. With no framebuffer painter, the band is painted into the raster. `Window::capture_window` and the hosts' frame captures show the band either way.

## Corners and the host

`Window::set_corner_preference` asks the host for `system`, `square` or `round` corners. The band follows what the host reports (`band_snapshot().corners`), not the preference. `Window::shaping_report()` says what the attached host lets the band rely on:

- whether it reports corners;
- which shapes it may report;
- whether it reports full screen;
- whether it can draw a native border;
- the current corners, and whether they are as asked.

| Host | Corners | Full screen | Native border |
|---|---|---|---|
| Windows 11 | shaped and reported: round (8 px) or square on request; square when maximized, snapped or full screen | reported | only for the MCP in-use sign (below) |
| Windows 10 | square, reported as not complied for `round` | reported | no |
| macOS | reported only (read, never set). Square in full screen and for a borderless window; otherwise rounded with the radius one of the sources below reads, or unknown when none does. `round` is never complied; `square` only where the corners are square. | reported | no |
| Linux (X11) | not reported. The window manager or compositor decides, and the band draws square. | reported | no |

The report says where it came from (`WindowCornerReport::source`, named by `window_corner_source_name`):

- `platform`: the platform shapes the window and its state says how (Windows 11's corner preference and window state; a macOS window in full screen or without a frame, which is square).
- `layout_region`: macOS 26's public layout regions. The content view's safe area with vertical corner adaptation keeps clear of the bottom corners by exactly their radius beyond the plain safe area. Measured on macOS 26.7: 16 px for a plain titled window and 26 px for one with a toolbar.
- `private_getter`: before macOS 26, AppKit's private `-[NSWindow _effectiveCornerRadius]`, looked up at run time with `respondsToSelector:` and never linked. The build option `GUI_FORMS_MACOS_PRIVATE_CORNER_RADIUS` (on by default, and off in a high-integrity build) includes it; turn it off for a sandboxed or App Store build.
- `unknown`: no source reports the corners. The band draws square.

The macOS host only reads the corners: it never sets the corner mask or subclasses the window's frame view. It reads them again on each window state change (full screen) and each safe-area change (a title bar or toolbar change).

A rounded band is one stroke along the window's outline. It is drawn only when every edge has the same width and there is no texture; otherwise the band draws square strips.

## The C ABI

The windows table (C ABI 1.5 and later) has these slots:

- `declare_band` (`gf_window_band_options`)
- `undeclare_band`
- `set_band_appearance` (`gf_window_band_appearance`)
- `band_report` (`gf_window_band_report`)
- `set_corner_preference`
- `content_rect`
- `shaping` (`gf_window_shaping`)

Each takes a window from `windows.create`, or any control in a window. Records are checked whole before anything changes. The host's corner shapes are in `gf_host_capabilities.window_corner_shapes`.

## Windows 11: corners and the native border

The Windows host sets `DWMWA_WINDOW_CORNER_PREFERENCE` (33) from the
window's preference: `system` gives `DWMWCP_DEFAULT`, `square` gives
`DWMWCP_DONOTROUND`, `round` gives `DWMWCP_ROUND`. It applies the preference
at attach, on each `HostWindowStateEvent` and on each preference change. The
report is rounded with radius 8 (logical) for default and round, and square
for do-not-round; a maximized, snapped or full-screen window reports square.
Before build 22000 the attribute is refused: square, with `complied` false
for `round`.

The host sets the native border color (`DWMWA_BORDER_COLOR`) only for the
MCP in-use sign: while a model is connected, the border is the sign's
accent, and it is restored to `DWMWA_COLOR_DEFAULT` when the model
disconnects (`Window::set_system_border_colour`). A band's color is not
mirrored to the native border. The native border never replaces the
reserved band, and it is not a trust signal: the application sets the
attribute itself.
