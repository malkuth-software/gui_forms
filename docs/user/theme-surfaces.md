(theme-surfaces)=
# Theme rules for windows and popups

A `window` or `popup` rule in a GUI.Forms theme styles a surface, not a control: its
backdrop chain, and for a window its outer band. The selector takes the surface root's
classes and stable ID (`window#settings`, `popup.alert`) and no control type, part, role
or state ([GUI.Forms theme language: surfaces](theme-language.md#surfaces)). Blurring is
the operating system's work: a theme asks for the compositor's material and GUI.Forms
never samples other windows' pixels.

## Backdrop

`backdrop` is the chain of operations over what lies beneath the surface, applied in
order. It is `none`, or a list of at most 8 operations:

| Operation | Values |
|---|---|
| `blur(<length>)` | a radius, 0 to 32px; at most one per chain |
| `saturate(<number> \| <percentage>)` | 0 to 4; 1 is unchanged |
| `tint(<color> [/ <alpha>])` | the alpha, 0 to 1 or a percentage, scales the color's own |

Windows and popups are native, partially transparent windows. `blur()` asks the
compositor for its blurred backing, the system material. A role color in `tint()`
(`tint(role(ink-on-paper) / 0.6)`) follows the color scheme and forced high contrast.
In any rule but a surface rule, `backdrop` is warning W110 (`backdrop_not_on_window`)
and is dropped; a second blur, an amount out of range or a ninth operation is an error.
A surface rule holds the backdrop and, for a window, the band properties; any other
property is a warning. For example:

```css
window { backdrop: blur(12px) saturate(140%) tint(role(ink-on-paper) / 0.6) }
```

`backdrop-filter` is CSS's spelling of the same chain, with the same functions, rules and
warning; the two set one chain, so the later of them in a rule wins. CSS's other filter
functions (`brightness()`, `contrast()`, `drop-shadow()`, `grayscale()`, `hue-rotate()`,
`invert()`, `opacity()`, `sepia()`) and `url()` are errors (`E405`), because no system
material takes them. `tint()` is a GUI.Forms addition in either spelling. For example,
`popup { backdrop-filter: blur(8px) saturate(120%) }`.

## How a window takes its backdrop

The winning `window` rule's backdrop, matched against the window's media and its root
control's classes and stable ID, becomes the window's backdrop chain
(`Window::set_backdrop_chain`). It is lowered again when the window shows another theme,
when its presentation settings (scheme, contrast, motion) change and when its scale
changes; a change to the root's classes takes effect at the next of these. An
application that sets its own chain keeps it. What the chain asks of the compositor and
what each host grants are in
[GUI.Forms transparency, glass and reflections](transparency.md#window-backdrops) and
[Compositor cooperation](compositor-cooperation.md).

`popup` rules are compiled and held, but a native popup window takes its backdrop chain
from `NativePopupOptions::backdrop`, not from the theme.

## The window band

The window outer band is a thin strip along the edges of a top-level window's client
area, which the program declares with `Window::declare_band`. It takes its look from
`window` rules:

| Property | Values | Default |
|---|---|---|
| `band-width` | one length, 0 to 32px; the window's own width wins, and the band is snapped to whole device pixels | |
| `band-color` | the rest color, a color literal or a `role()`; a named color keyword (`red`, `transparent`) is refused (E402) | transparent, so a resting band shows the window's base |
| `band-lit-color` | the lit color, in the same forms as `band-color` | the window's focus-ring color |
| `band-effect` | `none`, or `flash`: a lit band flashes, at most twice a second | |

Each property comes from the last matching rule that sets it. A CSS-wide keyword is an
error. In any other rule, `popup` rules included, a band property is warning W111
(`band_not_on_window`) and is dropped. Under forced high contrast the band draws the
high-contrast palette's focus color, solid and steady; reduced motion and turned-off
ambient motion hold a flash at its lit color. For example:

```css
window { band-width: 2px; band-lit-color: #c0392b; band-effect: flash }
```

A theme gives the band a steady color or the built-in flash; the program's
`Window::set_band_appearance` adds cycling, color roles, a frequency and textures
([GUI.Forms window band](window-band.md)). The band never takes a resize-edge role: a
frameless window stays frameless.

## See also

- [GUI.Forms window band](window-band.md)
- [GUI.Forms transparency, glass and reflections](transparency.md)
- [Theme properties](theme-properties.md)
