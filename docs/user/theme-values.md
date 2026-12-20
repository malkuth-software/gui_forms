(theme-values)=
# Theme values

A value in a GUI.Forms theme is a unit, a color, an expression, an image or a keyword.
Colors start from the theme's color roles, so forced high contrast can replace each by
what it means; a literal color in a text or edge position is a warning. Every value is
folded when the sheet is compiled, except one that reads a per-frame input of the
GUI.Forms theme engine. The language around the values is in
[GUI.Forms theme language](theme-language.md).

## Units

Plain numbers; `px` (logical units); `%` where CSS defines percentages; `em`, relative
to the part's text size; `dpx`, device pixels; `ms` and `s`; `deg`, `rad` and `turn`;
`dppx` and `x` in `@media (resolution)`. Every other unit is an error.

### Scaled and physical lengths

Every length is scaled unless it says otherwise: `px` and `em` follow the display
scale and the text scale. A physical length, `dpx`, stays a whole number of device
pixels at every scale: at 150% a `1dpx` hairline is one device pixel, where `1px` is
one and a half and blurs. Use it for hairlines, seams and a focus ring's offset, never
for a size or a gap.

- A `dpx` length is a whole number from 1 to 64 and stands alone: never in `calc()`,
  `min()`, `max()`, `clamp()` or an expression, never mixed with another unit.
- It is admitted in a material length (`border-width`, a keyline, a shadow's offset), a
  primitive's number parameter and a registered length property; never in a font
  size, letter spacing, a text shadow, `@keyframes` or a control's content effect.
- Equal physical lengths render equal everywhere: `n dpx` is `n / scale` logical units.
- The compiler lists every physical length (`ThemeRuleSheet::physical_lengths`): each is
  an audited exception to lengths following the scale.

## Colors

Color roles come first. `role(ink-on-paper)` gives the pair's foreground in `color` and
its background in `background`, and `role(<pair> foreground)` or
`role(<pair> background)` picks one side. A theme's palette is a `:root` block of role
declarations (`:root { ink-on-paper: #1b2733 on #ffffff }`); a role the palette does not
define is an error.

The literals are `#rgb`, `#rgba`, `#rrggbb`, `#rrggbbaa`, `rgb()`, `rgba()`, `hsl()`,
`hsla()` (comma and space forms), `transparent`, `color-mix(in srgb, ...)`,
`color-mix(in oklab, ...)` (perceptual), `oklch(<l> <c> <h> [/ <alpha>])` and every CSS
named color.

A literal color in a text or edge position (`color`, borders, outlines) is a warning
(W201), because forced high contrast can replace it only by its position. The themes in
{src}`assets/themes` declare a `:root` palette and draw their text and edges in its
roles.

## Computed colors

A color can be derived from another, so a theme follows its accent by itself:

- `oklch(from <color> <l> <c> <h> [/ <alpha>])` keeps or replaces each OKLCH channel of
  `<color>`. A channel is a number (lightness and alpha 0 to 1, chroma; a percentage
  reads lightness and alpha from 0% to 100% and chroma to 0.4), `calc()` of numbers, or
  the source's own `l`, `c`, `h` or `alpha`. `oklch(from var(--dye) calc(1 - 0.058) 0.022 h)`
  is the dye's hue at a set lightness and chroma.
- `contrast-hold(<color>, <ratio>, <ground>, ...)`, with up to six grounds, moves
  `<color>` in lightness, away from the grounds (darker where it is darker than the
  first, lighter where lighter), until it holds `<ratio>` (1 to 21) against every one.
  A color that already holds is unchanged.
- `text-on(<ground> [, <ratio>])` is the text color a ground takes by the polarity rule:
  dark text on a ground brighter than the polarity luminance (0.179, where dark and light
  text reach the same contrast), light text on a darker one, in the ground's hue at a
  third of its chroma, at `<ratio>` against it (4.5 when none is written). A theme that
  draws text over a ground of its own, such as a key's cap, derives the text from that
  ground with it.

All fold when the sheet is compiled, as every color function does, after custom
properties are substituted and `env()` is read, so a theme compiled again with a new
accent derives again. A color derived from a role keeps the role, as a mix of roles does
(`oklch(from role(ordinary-line) l c h / 0.5)`, `contrast-hold(role(ink-on-paper), 7, ...)`),
so a theme can shade its roles and forced high contrast still replaces each by what it
means. A derivation of a literal is a literal.

## Application color roles

A theme package may declare roles of its own beside the built-in ones, for colors its
program means, in an unconditional `:root` block:

```css
:root { color-roles: syntax-keyword from ink-on-paper, find-mark from signal-on-paper }
```

Each names the built-in role it falls back to, which gives its shape (a pair or a single
color) and the color forced high contrast shows for it. Its colors are declared like a
built-in role's, in `:root` and under `@media (prefers-color-scheme: dark)` or
`(forced-colors: active)` (`syntax-keyword: #0000c0 on #fffff0`); without an
unconditional declaration of its own it starts from its fallback's. Rules read it with
`role(syntax-keyword)`. Program code reads it with
`Control::theme_role_colours("syntax-keyword")` or `Theme::application_role(name, facts)`,
so the program's colors follow the light, dark and high-contrast variants.

Names are lowercase letters, digits and `-`, a letter first, at most 64 characters, and
none a built-in role's; a theme holds at most 32. These are errors: a built-in role name,
a repeated name, a fallback that is not a built-in role (E406), a missing `from` (E401)
and `color-roles` under `@media`. Reading a role that has no colors is E415.

## System colors

`env(system-accent, <color>)` and `env(system-highlight, <color>)` read the host's accent
and text-selection colors as hints, in any color position. The fallback color is
required; it is read where the host reports none or the theme is compiled without hints.
A hint is read when the theme is compiled (`ThemeCompileOptions::system_colours`;
`ApplicationResources::compile_theme_package` passes the hints its windows last
reported). GUI.Theme reads the accent in Color and neither hint in Depth.

`env(palette-accent, <color>)` uses the same accent hint as
`env(system-accent, <color>)`. It measures the hint in OKLCH and returns
one calibrated sRGB sample. An input with chroma below 0.025 uses the
fallback. The two standard blues `#007AFF` and `#0078D4` both give
`#326CB4`. Use the sample's hue in relative OKLCH colors to choose
lightness independently for each surface.

| Hue in degrees | Family | Sample |
|---|---|---|
| 327 to 360 or 0 to 12 | Rose | `#B14569` |
| 12 to 41 | Coral | `#B74B41` |
| 41 to 72 | Copper | `#B4632D` |
| 72 to 106 | Ochre | `#AB7F22` |
| 106 to 135 | Olive | `#738936` |
| 135 to 164 | Fern | `#318554` |
| 164 to 201 | Lagoon | `#177F7A` |
| 201 to 235 | Sky | `#1C7C9D` |
| 235 to 270 | Cobalt | `#326CB4` |
| 270 to 294 | Iris | `#5060B1` |
| 294 to 327 | Plum | `#8553A6` |

Each range includes its lower bound and excludes its upper bound.

```css
* { --frame: env(palette-accent, #326cb4); }
.title-band::part(face) {
  background: linear-gradient(to bottom,
    oklch(from var(--frame) 0.401 0.117 h),
    oklch(from var(--frame) 0.520 0.129 h));
}
```

## Expressions

`calc()`, `clamp()`, `min()` and `max()`, and the GUI.Forms additions `mix()`,
`smoothstep()`, `choose()`, `less()`, `less-equal()`, `greater()`, `greater-equal()`,
`equal()`, `not-equal()`, `state()` and `param()`. A value that reads an engine input
(`--pointer-x`, `--pointer-y`, `--time-in-state`, `--display-scale`, `--text-scale`) or
an application's published value is evaluated per frame; any other is folded when the
theme is compiled. An expression has at most 64 instructions and a stack of 16. A
gradient positioned at the pointer is refused (E405).

## Images

- `url("resource:<name>")` is a resource the manifest lists. It is drawn at one pixel per
  logical pixel.
- `url("bundle:<name>")` is an image that ships with GUI.Forms. It needs no manifest
  entry and is open to every theme: the built-in themes, packaged themes, user themes
  and inline styles alike.

The bundled images are the PNG files of {src}`assets/theme_bundles`, compiled into the
library, so nothing is looked up on disk at run time. A file named `<name>@<n>x.png` is
drawn at n pixels per logical pixel, so its natural size, `cover`, `contain` and
positions work in logical units. A bundle shipped as numbered variants
(`window-light-0@2x.png` to `window-light-5@2x.png`) is named by its stem
(`bundle:window-light`), and the GUI.Forms theme engine draws one variant per part, so
neighboring parts do not repeat one image. A name of either kind that names no image is
an error (`E413`, `resource_unknown`; for a bundle the detail is `bundle:<name>`).

| Bundle | Variants | Natural size | Image |
|---|---|---|---|
| `window-light` | 6 | 520 by 327 logical pixels | a baked window light: white light whose alpha is its strength, perceptually encoded |
| `colour-splash` | 6 | 600 by 360 logical pixels | a splash of color for a panel's empty space |

An image is used as a fill layer
(`background: url("bundle:window-light") right bottom / 520px no-repeat`) or over the
face (`overlay-image`, [Theme fills and gradients](theme-fills.md#overlay-images)). An
image drawn once (`no-repeat`) at a corner or an edge, at a fixed size, lets a large
material part be baked from a short slice reference; `cover`, a repeated image or a
position between the edges makes the part bake whole.

## Keywords

A keyword the running GUI.Forms theme engine does not have is an error, unless the sheet
declares a newer engine, when it is a warning. A function the language does not have is
warning W103 (`unknown_function`) and drops the declaration: a procedural background is
written `pattern(felt, ...)`, and a bare `felt()` is unknown.

`inherit` is admitted on `color` and `font` only; `initial` means the built-in recipe's
value.

## See also

- [GUI.Forms theme language](theme-language.md)
- [Theme color schemes and media queries](theme-color-schemes.md)
- [Theme properties](theme-properties.md)
