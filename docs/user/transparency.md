# GUI.Forms transparency, glass and reflections

A GUI.Forms window can be see-through in three ways, which build on one
another:

1. the window asks the window system for a **backdrop**, and its clear
   pixels then show the desktop or a system material
   ([Compositor cooperation](compositor-cooperation.md));
2. a part drawn as **glass** blurs and tints whatever the window drew
   under it, its backplane;
3. a part's material may carry a **reflection** of its own face or of the
   backplane under it.

GUI.Forms draws all of it on the CPU, into the window's own frame. It
never reads, copies or blurs the desktop: what lies outside the window
reaches the screen only through the compositor, behind the window's clear
pixels. Windows Forms has `Form.Opacity` and `TransparencyKey` for a whole
window, and a control's transparent `BackColor` only paints its parent's
background beneath it; GUI.Forms blurs and reflects what the window drew,
per part. This page is the home of window backdrops.

## The window's backplane over each backdrop

A window draws first its **backplane**: the window's background, and every
control drawn in the backplane plane (`Control::set_paint_plane(
PaintPlane::backplane)`). Glass and backplane reflections sample it.

Over `opaque`, the backplane starts from the window recipe's material, as
always. Over a granted non-opaque backdrop it starts from the theme's base
for that backdrop (`ThemeDefinition::window_backdrop.bases`): for example a
partly clear tint over a material, and clear over `transparent`. A theme
with no base for a backdrop draws the window recipe's material there,
which hides the backdrop wherever that material is opaque. A theme can
also make the window's backdrop request (`window_backdrop.request`); a
request the application makes replaces it.

## Glass

A rule that selects `primitive: glass` for a part draws that part as glass:
it blurs the backplane under the part and tints it. Glass never samples
the desktop. Over a window granted `transparent`, glass over a clear
backplane is its tint alone, partly clear; over a material it is the
material's base, blurred and tinted, over the system's material.

Glass's `recipe` names a recipe role whose material's color filter
(`backdrop-filter` color functions) applies to the blurred backplane.
With `layers: material` glass draws that material's own layers over the
filtered backplane in place of the tint: its fills (gradients included),
inset shadows, over glows, border, single edges and keylines, so a frosted
pane can also carry a gradient and hairlines. The backplane is clipped to
the material's single corner radius (or the part's own); per-corner radii
are not matched. Glass draws nothing past the part's box, so the
material's outer shadows, under glows, drop shadow and reflection are not
drawn. A material with an image or procedural fill
or an image mask, or one too costly to bake, is refused and the part is
drawn by the built-in recipe. Under reduced transparency the backplane is
flattened and opaque, so the recipe is drawn opaque; in high contrast the
part takes the forced high-contrast drawing instead. The default,
`layers: filter`, keeps the tint and applies the color filter only.

## Reflections

`reflection` (theme language: `reflection: below 6px 30%`) mirrors the
part's finished face past one edge, at most 8 units out. With the final
keyword `backplane` it mirrors the backplane under the part instead, so a
part reflects what is drawn behind it, and is drawn again when that
changes. See [Theme filters, masks and shapes](theme-filters-and-masks.md#reflections) for the full syntax.

## Window backdrops

A window, and only a window, may carry a **backdrop chain**
(`BackdropChain`, {src}`include/gui_forms/presentation/backdrop/backdrop_chain.hpp`): an
ordered list of operations in the manner of CSS `backdrop-filter`, for
what lies behind the window, under everything the window draws. The
operations are `blur(radius)` (radius in logical units, at most 32),
`saturate(factor)` (at most 4) and `tint(color)`; a chain holds at most
eight and at most one blur.

GUI.Forms never reads or blurs what lies outside a window's own surface:
it cannot know whether the window beneath is its own or another
application's. The window system supplies the blur.

- `Window::set_backdrop_chain` sets a window's chain. A window whose
  application set none takes its theme's: the winning
  `window { backdrop: ... }` rule, lowered again when the theme, the
  presentation settings or the scale change. A chain with a blur asks for
  the system material (`window_material`, falling back to `transparent`)
  unless the application made its own request: Mica or Acrylic on
  Windows, vibrancy on macOS, and whatever blur the compositor gives
  elsewhere. GUI.Forms paints only the chain's tint, with its alpha, as
  the window's base. No host material takes a saturation, so `saturate`
  is dropped. `Window::backdrop_chain_resolution` reports what the
  material gives, what was dropped and how the tint is drawn.
- Menus, drop-downs and tooltips are their owner's controls, painted by
  the owner with the theme's materials, shadows and glass like any other
  content, whether they are composited into the owner as overlays or shown
  in Popup and Splash windows
  ([Overlays, Popups and Splash](overlays-popups-and-splash)). They take no
  backdrop chain of their own. A floating panel, or a native popup opened
  with `NativePopupOptions::backdrop`, carries a chain like any window.

Under reduced transparency, or without a compositor, the window is
opaque and the tint is painted opaque; under high contrast there is no
backdrop.

## Fallbacks

Every combination renders; nothing is an error. What each setting does:

| Setting or state | Backdrop granted | Glass | Reflections |
|---|---|---|---|
| backdrop granted | as requested | blurred backplane, tinted | drawn |
| backdrop refused (`os_version`, `host_unsupported`, `no_compositor`, `not_declared`) | the request's next entry, else `opaque` | over the opaque backplane | drawn |
| transparency effects off (`transparency_disabled`) | `opaque` | over the opaque backplane | drawn |
| reduced transparency | `opaque` | flattened to its opaque tint | dropped |
| high contrast | `opaque` | dropped | dropped |

Windows reports transparency effects turned off as reduced transparency
too, so there the fourth row applies.

A compositor that stops makes the window opaque at the next frame; the
request stands, and the backdrop returns when the compositor does. Each
change raises `Window::backdrop_changed` with the new grant and its
reason, and only the parts that sampled the backplane are drawn again.

## The compositor lab

`gui_forms_compositor_lab` (`gui_forms_compositor_lab_windows` on Windows,
`gui_forms_compositor_lab_linux` on X11) shows a window declared
non-opaque with scenery in its backplane, a glass region straddling the
scenery and the clear part of the window, a face reflecting itself and
one reflecting the backplane, and a status line naming the grant. Choose
the request with `--backdrop`, preferred first:

```text
gui_forms_compositor_lab_windows --backdrop window_material,transparent
```

Each grant is printed as one JSON line: the host's capabilities, the
compositor state, the request, the grant and its reason.
`tools/t5_gate_record.py`, in `malkuth-software/gui_forms_tests`, runs the lab for each request with `--capture`
and records the grants beside the presented frame's alpha.
