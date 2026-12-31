(theme-reference-properties)=
# GUI.Forms theme properties reference

This page lists every property the GUI.Forms theme compiler admits, with its exact
grammar, where it applies and what it refuses. The compiler is
{src}`src/core/theme_language/compiler/theme_compiler.cpp`; the material and recipe
properties are lowered by
{src}`src/core/theme_language/material/theme_material_lowering.cpp`, and the motion
properties by {src}`src/core/theme_language/motion/theme_motion_lowering.cpp`. The
parameters of each drawing primitive are on
[the primitives reference](primitives.md); value types are on
[the values reference](values.md); the codes are on
[the diagnostics reference](diagnostics.md).

## Index

| Property | Group | Meaning |
|---|---|---|
| [`animation`](#animation) | presentation and motion | plays `@keyframes` once or as a loop |
| [`animation-delay`](#animation-duration-animation-delay) | presentation and motion | the wait before an animation runs once |
| [`animation-direction`](#animation-direction-animation-fill-mode-animation-play-state) | presentation and motion | `normal` only |
| [`animation-duration`](#animation-duration-animation-delay) | presentation and motion | an animation's length or a loop's period |
| [`animation-fill-mode`](#animation-direction-animation-fill-mode-animation-play-state) | presentation and motion | `none` only |
| [`animation-frame-rate`](#animation-frame-rate) | presentation and motion | a loop's frames per second |
| [`animation-iteration-count`](#animation-iteration-count) | presentation and motion | `1` or `infinite` |
| [`animation-name`](#animation-name) | presentation and motion | the `@keyframes` an animation plays |
| [`animation-play-state`](#animation-direction-animation-fill-mode-animation-play-state) | presentation and motion | `running` only |
| [`animation-rest-pose`](#animation-rest-pose) | presentation and motion | where a loop rests when motion is reduced |
| [`animation-timing-function`](#animation-timing-function) | presentation and motion | an animation's easing |
| [`backdrop`](#backdrop-backdrop-filter) | surfaces | a window's or popup's backdrop chain |
| [`backdrop-filter`](#backdrop-backdrop-filter) | surfaces | CSS's spelling of `backdrop` |
| [`background`](#background) | fills | the fill shorthand |
| [`background-blend-mode`](#background-blend-mode) | fills | how fill layers blend |
| [`background-color`](#background-color) | fills | the bottom fill color |
| [`background-image`](#background-image) | fills | the fill layers |
| [`background-position`](#background-position) | fills | where each image layer sits |
| [`background-repeat`](#background-repeat) | fills | how each image layer repeats |
| [`background-size`](#background-size) | fills | each image layer's size |
| [`background-texture`](#background-texture) | node canvas | the canvas's baked textures |
| [`band-color`](#band-color-band-lit-color) | surfaces | the window band's rest color |
| [`band-effect`](#band-effect) | surfaces | the window band's lit effect |
| [`band-lit-color`](#band-color-band-lit-color) | surfaces | the window band's lit color |
| [`band-width`](#band-width) | surfaces | the window band's width |
| [`border`](#border-and-the-edge-shorthands) | borders and outlines | width, style and color of every edge |
| [`border-bottom`](#border-and-the-edge-shorthands) | borders and outlines | one edge's width, style and color |
| [`border-bottom-color`](#edge-longhands) | borders and outlines | one edge's color |
| [`border-bottom-left-radius`](#corner-radii) | borders and outlines | one corner's radius |
| [`border-bottom-right-radius`](#corner-radii) | borders and outlines | one corner's radius |
| [`border-bottom-style`](#edge-longhands) | borders and outlines | one edge's style |
| [`border-bottom-width`](#edge-longhands) | borders and outlines | one edge's width |
| [`border-color`](#border-style-border-width-border-color) | borders and outlines | the four edges' colors |
| [`border-image`](#border-image) | borders and outlines | a nine-patch image in place of the border |
| [`border-left`](#border-and-the-edge-shorthands) | borders and outlines | one edge's width, style and color |
| [`border-left-color`](#edge-longhands) | borders and outlines | one edge's color |
| [`border-left-style`](#edge-longhands) | borders and outlines | one edge's style |
| [`border-left-width`](#edge-longhands) | borders and outlines | one edge's width |
| [`border-radius`](#border-radius) | borders and outlines | the four corners' radii |
| [`border-right`](#border-and-the-edge-shorthands) | borders and outlines | one edge's width, style and color |
| [`border-right-color`](#edge-longhands) | borders and outlines | one edge's color |
| [`border-right-style`](#edge-longhands) | borders and outlines | one edge's style |
| [`border-right-width`](#edge-longhands) | borders and outlines | one edge's width |
| [`border-style`](#border-style-border-width-border-color) | borders and outlines | the four edges' styles |
| [`border-top`](#border-and-the-edge-shorthands) | borders and outlines | one edge's width, style and color |
| [`border-top-color`](#edge-longhands) | borders and outlines | one edge's color |
| [`border-top-left-radius`](#corner-radii) | borders and outlines | one corner's radius |
| [`border-top-right-radius`](#corner-radii) | borders and outlines | one corner's radius |
| [`border-top-style`](#edge-longhands) | borders and outlines | one edge's style |
| [`border-top-width`](#edge-longhands) | borders and outlines | one edge's width |
| [`border-width`](#border-style-border-width-border-color) | borders and outlines | the four edges' widths |
| [`box-shadow`](#box-shadow) | shadows, light and finish | outer and inset shadows |
| [`clip-path`](#clip-path) | shape and transform | an outline the material is clipped to |
| [`color`](#color) | text and fonts | the text color |
| [`corner-radius`](#corner-radius) | node canvas | a canvas part's corner radius |
| [`default-outline`](#default-outline) | borders and outlines | the default button's second perimeter |
| [`edge-shadow`](#edge-shadow) | shadows, light and finish | a shadow along a part's edge |
| [`effect`](#effect) | primitives and effects | the effect program a part draws |
| [`effect-primary`](#effect-primary-effect-secondary) | primitives and effects | the effect's first color role |
| [`effect-secondary`](#effect-primary-effect-secondary) | primitives and effects | the effect's second color role |
| [`fill-color`](#fill-color-stroke-color) | node canvas | a canvas part's area color |
| [`fill-text-color`](#muted-color-glyph-color-fill-text-color) | text and fonts | text color over a fill |
| [`filter`](#filter) | filters, masks and blending | color stages, a drop shadow and a blur |
| [`flare`](#flare) | shape and transform | a part's flared foot |
| [`flow`](#flow) | node canvas | marks moving along a link |
| [`flow-spacing`](#flow-speed-flow-spacing) | node canvas | the distance between flow marks |
| [`flow-speed`](#flow-speed-flow-spacing) | node canvas | the speed of flow marks |
| [`focus-mark`](#focus-mark) | borders and outlines | an inner focus cue's bar |
| [`font`](#font) | text and fonts | the part's text role |
| [`font-family`](#font-family) | text and fonts | bundled families and a font role |
| [`font-size`](#font-size) | text and fonts | the text size |
| [`font-style`](#font-style) | text and fonts | `normal` or `italic` |
| [`font-weight`](#font-weight) | text and fonts | the weight |
| [`gap`](#gap) | recipe sizes | the space inside a part between its pieces |
| [`glow`](#glow) | shadows, light and finish | glows under or over the face |
| [`glow-placement`](#glow-placement) | shadows, light and finish | under or over, per glow |
| [`glyph-color`](#muted-color-glyph-color-fill-text-color) | text and fonts | the glyph color |
| [`gradient-dither`](#gradient-dither) | fills | how finished pixels are quantized |
| [`gradient-stucco`](#gradient-stucco) | fills | gradient transitions as a coarse dither |
| [`grid-band`](#grid-spacing-grid-band) | node canvas | the grid's on-screen band |
| [`grid-spacing`](#grid-spacing-grid-band) | node canvas | the minor grid's spacing |
| [`halo`](#halo) | node canvas | a wider stroke under a link |
| [`height`](#height-min-width-min-height-padding-inline) | recipe sizes | a part's height |
| [`isolation`](#isolation) | filters, masks and blending | admitted, no effect |
| [`keylines`](#keylines) | borders and outlines | one-unit rings inside the border |
| [`layer`](#layer) | primitives and effects | a family's layer of depth |
| [`letter-spacing`](#letter-spacing) | text and fonts | extra space between letters |
| [`margin-bottom`](#margin-top-margin-bottom) | recipe sizes | a part's space below |
| [`margin-top`](#margin-top-margin-bottom) | recipe sizes | a part's space above |
| [`mask-composite`](#mask-composite) | filters, masks and blending | how mask layers join |
| [`mask-image`](#mask-image) | filters, masks and blending | the mask layers |
| [`mask-mode`](#mask-mode) | filters, masks and blending | how each mask layer is read |
| [`mask-position`](#mask-position-mask-size-mask-repeat) | filters, masks and blending | where an image mask layer sits |
| [`mask-repeat`](#mask-position-mask-size-mask-repeat) | filters, masks and blending | how an image mask layer repeats |
| [`mask-size`](#mask-position-mask-size-mask-repeat) | filters, masks and blending | an image mask layer's size |
| [`min-height`](#height-min-width-min-height-padding-inline) | recipe sizes | a part's least height |
| [`min-width`](#height-min-width-min-height-padding-inline) | recipe sizes | a part's least width |
| [`mix-blend-mode`](#mix-blend-mode) | filters, masks and blending | how the part blends with what lies under it |
| [`muted-color`](#muted-color-glyph-color-fill-text-color) | text and fonts | the secondary text color |
| [`needle-shape`](#needle-shape) | dials | a needle's shape |
| [`opacity`](#opacity) | presentation and motion | the part's whole composite, 0 to 1 |
| [`outline`](#outline) | borders and outlines | the focus ring shorthand |
| [`outline-color`](#outline-color) | borders and outlines | the focus ring's color |
| [`outline-offset`](#outline-offset) | borders and outlines | the focus ring's offset |
| [`outline-style`](#outline-style) | borders and outlines | the focus ring's style |
| [`outline-width`](#outline-width) | borders and outlines | the focus ring's width |
| [`overlay-image`](#overlay-image) | fills | one image over the finished face |
| [`padding-inline`](#height-min-width-min-height-padding-inline) | recipe sizes | a part's inline padding |
| [`primitive`](#primitive) | primitives and effects | the drawing primitive of a rule |
| [`reflection`](#reflection) | shadows, light and finish | a mirrored copy past one edge |
| [`rim-light`](#rim-light-rim-shade) | shadows, light and finish | the rim relief's lit color |
| [`rim-relief`](#rim-relief) | shadows, light and finish | a sunk or raised rim |
| [`rim-shade`](#rim-light-rim-shade) | shadows, light and finish | the rim relief's shaded color |
| [`ring-style`](#ring-style) | dials | a progress ring's `dots` or `arc` |
| [`scale`](#scale) | presentation and motion | the part drawn larger or smaller |
| [`scrim-color`](#scrim-color) | dials | a scrim's dimming color |
| [`seat`](#seat) | shadows, light and finish | a part's height above its panel |
| [`stripe-angle`](#stripe-angle) | progress stripes | the bands' angle |
| [`stripe-color`](#stripe-color-stripe-ground) | progress stripes | the pale band's color |
| [`stripe-direction`](#stripe-lean-stripe-direction) | progress stripes | which way the bands travel |
| [`stripe-gloss`](#stripe-gloss) | progress stripes | a gloss over a painted ground |
| [`stripe-ground`](#stripe-color-stripe-ground) | progress stripes | a color under the bands |
| [`stripe-lean`](#stripe-lean-stripe-direction) | progress stripes | which way the bands lean |
| [`stripe-pitch`](#stripe-pitch) | progress stripes | the bands' repeat |
| [`stripe-ratio`](#stripe-ratio) | progress stripes | the pale band's share of the pitch |
| [`stripe-reduced-motion`](#stripe-reduced-motion) | progress stripes | the bands under reduced motion |
| [`stripe-speed`](#stripe-speed) | progress stripes | pitches a second |
| [`stroke-color`](#fill-color-stroke-color) | node canvas | a canvas part's line color |
| [`stroke-dash`](#stroke-dash) | node canvas | a canvas line's dash and gap |
| [`stroke-width`](#stroke-width) | dials, node canvas | an arc's, needle's or canvas line's width |
| [`surface-finish`](#surface-finish) | shadows, light and finish | a gloss over the material |
| [`taper`](#taper) | shape and transform | a part's tapered sides |
| [`text-shadow`](#text-shadow) | text and fonts | one shadow under the text |
| [`transform`](#transform) | shape and transform | a material turned and scaled |
| [`transition`](#transition) | presentation and motion | the transition shorthand |
| [`transition-delay`](#transition-duration-transition-delay) | presentation and motion | the wait before a transition |
| [`transition-duration`](#transition-duration-transition-delay) | presentation and motion | a transition's length |
| [`transition-property`](#transition-property) | presentation and motion | what a transition moves |
| [`transition-timing-function`](#transition-timing-function) | presentation and motion | a transition's easing |
| [`translate`](#translate) | presentation and motion | the part drawn moved |

`color-scheme`, `color-roles` and `reserved` are palette declarations, written only in
`:root`: see [the palette reference](palette.md). A custom property (`--name`) is
defined in any rule and read with `var()`: see [the syntax reference](syntax.md) and
[the values reference](values.md). A primitive's parameters (`amplitude`, `bake`,
`shape` and the rest) are declarations of the rule that selects the primitive: see
[the primitives reference](primitives.md).

## Reading an entry

The grammar lines use CSS's value-definition notation:

| Notation | Meaning |
|---|---|
| `a b` | `a` then `b` |
| `a \| b` | exactly one of them |
| `a \|\| b` | one or both, in any order, each at most once |
| `[ ... ]` | a group |
| `?` | the group or term is optional |
| `{m,n}` | between `m` and `n` times |
| `#` | one or more, separated by commas |
| `<type>` | a value type of [the values reference](values.md): `<color>`, `<length>`, `<percentage>`, `<number>`, `<angle>`, `<time>`, `<image>`, `<gradient>` |

A `<length>` is `px`, a unitless `0`, `em` (the part's text size) or `dpx` (a whole
number of device pixels from 1 to 64) unless the entry narrows it. Where an entry gives
a range in px, the range is checked on the written px value; an `em` length is checked
when the part resolves it.

### The fields

- **Initial.** What `initial` sets, and what a part no rule sets draws. For the material
  and recipe properties it is the built-in recipe's value: the floor the control's
  family draws with.
- **Applies to.** Which rules may hold the property. A *control rule* names no part or
  role (`button`, `button.default-action`). A *named part* is `::part(<name>)`, and every
  selector of the rule names one. A *role* is `::role(<role>)`. A *family rule* is
  `:family(<name>)`. A *surface rule* selects `window` or `popup`. A property written
  where it does not apply is warning W107 (`property_not_admitted`) and the declaration
  is dropped, unless the entry names another code.
- **Inherited.** No property inherits by default. `inherit` is admitted on `color` and
  `font` alone. On `backdrop`, `backdrop-filter` and the `band-` properties it is E405
  (`value_form_not_admitted`), on `layer` E406, and on any other property E402
  (`value_wrong_kind`). `unset`, `revert` and `revert-layer` are E405 everywhere.
- **Animatable.** A transition moves `opacity`, `scale`, `translate`, the part's face
  (`face`), a primitive's animated number parameters and a control's registered
  animatable custom properties. `@keyframes` run once move `opacity`, `scale`,
  `translate` and a primitive's animated number parameters; looped, they move any number
  parameter of the rule's primitive. Every other property is neither.
- **Per-frame expressions.** An expression that reads an engine input
  (`--pointer-x`, `--pointer-y`, `--time-in-state`, `--display-scale`, `--text-scale`),
  a published value, `state()` or `param()` is evaluated per frame. Only a primitive's
  number parameters take one ([the primitives reference](primitives.md)). Every
  property on this page refuses it with E405 (`an expression that reads inputs`). An
  expression of constants is folded when the sheet compiles and is admitted wherever its
  result is.
- **Forced colors.** Each color a property sets lies at a position: a *fill*, an *edge*,
  *text*, or *none*. Under forced high contrast a role color is replaced by the
  high-contrast palette's color for that role. A literal color at an edge or text
  position is warning W201 (`literal_colour_unremappable`), because forced high contrast
  can replace it only by its position; the declaration still applies. A color at
  position *none* (a shadow, a glow, an image) is one the high-contrast pass drops.
- **Dark.** Any property can be set under `@media (prefers-color-scheme: dark)`, and a
  role color follows the color scheme ([the palette reference](palette.md)). An entry
  states dark behavior only where the code has its own.

### Failure classes

![The order in which the theme compiler classifies a declaration name: custom property, engine, text role or effect, surface, material, motion, then E999, W107 (unless the rule's primitive has a parameter of that name), primitive parameter or W101.](../diagrams/theme-declaration-classes.svg)

- An **error** (E) refuses the whole theme.
- A **warning** (W) drops the declaration and the rest of the rule applies. W201, W112
  (`part_not_themed`) and W113 (`font_family_unavailable`, for one entry of several)
  keep the declaration.
- A `background-*`, `border-*`, `mask-*`, `outline-*` or `transition-*` property this
  page does not list (`background-clip`, `border-inline`, `mask-type`) is E999
  (`not_yet_built`) and refuses the theme. A known CSS property the language leaves out
  (`width`, `margin`, `font-variant`, `rotate`) is W107, except where the rule's primitive
  has a parameter of that name: `width` (sheen), `margin-x`, `margin-y` and `font-dots`
  (lcd-ink) are then that parameter. An unknown name is W101
  (`unknown_property`). [Not in the language](not-in-the-language.md) lists them with
  what to use instead.
- Each refused example is `gui_forms_theme_check`'s output for a package named `demo`,
  so its sheet is `demo/demo.theme.css`.

```css
button::part(face) { background-clip: padding-box; }
```

```text
demo/demo.theme.css:1:22: error E999 not_yet_built: background-clip (in button::part(face), background-clip)
```

### Where a declaration may stand

Some placements are refused for whole groups of properties:

| Rule | Refused there | Code |
|---|---|---|
| a surface rule (`window`, `popup`) | every property but `backdrop`, `backdrop-filter` and, on `window`, the `band-` properties, and custom properties, `primitive` included; `layer` gives its own `W107 layer outside a rule of :family() alone`; a `band-` property on `popup` is W111 | W107 `... on a window or popup` |
| a geometry object (`well`, `seam`, `fold`, `shelf`, `relief`) | `seat`, `height`, `min-width`, `min-height`, `padding-inline`, `gap`, `margin-top`, `margin-bottom`, `taper`, `flare`, `stroke-width`, `translate`, `scale` and `font` | W107 `... a geometry object's lengths are the form's` |
| any rule | `--row-gap`, `--column-gap` | W107 `a theme sets no gap; set it in the form` |
| any rule | `row-rule`, `column-rule` | W107 `a seam; declare <seam gaps="rows"/> in the form` |
| `text-box::part(face)`, `text-box::part(edge)` | the surface properties | W112, kept |
| `text-box::part(content)` | the surface and text color properties | W112, kept |

```css
seam { height: 4px; }
```

```text
demo/demo.theme.css:1:8: warning W107 property_not_admitted: height: a geometry object's lengths are the form's (in seam, height)
```

## Text and fonts

### color

| Field | Value |
|---|---|
| Syntax | `<color> \| currentcolor \| inherit` |
| Initial | the built-in recipe's value |
| Applies to | control, named part, family |
| Inherited | `inherit` and `currentcolor` take the parent control's text color, resolved at paint |
| Animatable | neither |
| Per-frame expressions | no |
| Forced colors | text position; a literal is W201 |

`role(<pair>)` gives the pair's foreground. On a role it is W107 (`color on a part or a
role`).

- More than one value: E401 (`one color`).
- Not a color: E402 (`a color`).

```css
:root { ink-on-paper: #182d42 on #ffffff; }
label { color: role(ink-on-paper); }
```

```css
label { color: #182d42 #ffffff; }
```

```text
demo/demo.theme.css:1:24: error E401 value_syntax: one color (in label, color)
```

A literal compiles with a warning:

```css
label { color: #182d42; }
```

```text
demo/demo.theme.css:1:16: warning W201 literal_colour_unremappable: #182d42 (in label, color)
```

### muted-color, glyph-color, fill-text-color

| Field | Value |
|---|---|
| Syntax | `<color>` |
| Initial | the built-in recipe's value |
| Applies to | control, named part, family; not a role |
| Inherited | no |
| Animatable | neither |
| Per-frame expressions | no |
| Forced colors | text position; a literal is W201 |

The recipe's secondary text color, its glyph color, and the color of text over a fill
(a value bar's).

- More than one value: E401 (`one color`).
- On a role: W107 (`muted-color on a part or a role`).

```css
:root { muted-ink-on-paper: #5b6b79 on #ffffff; }
group-box::part(caption) { muted-color: role(muted-ink-on-paper foreground); }
```

```css
button::role(label) { muted-color: #5b6b79; }
```

```text
demo/demo.theme.css:1:23: warning W107 property_not_admitted: muted-color on a part or a role (in button::role(label), muted-color)
```

### font

| Field | Value |
|---|---|
| Syntax | `ui \| field \| caption \| heading \| title \| monospace \| inherit` |
| Initial | `ui` |
| Applies to | control, named part, role, family; not a geometry object |
| Inherited | `inherit` takes the parent control's text role |
| Animatable | neither |
| Per-frame expressions | no |
| Forced colors | none |

`font` picks a text role. It is not CSS's `font` shorthand: a size, a family or a weight
in it is refused. The font longhands below set the family, size, style and weight.

- Any second value: E405 (`font takes a text role alone`).
- A word that is no role: E406 (W302 in a sheet that declares a newer engine).

```css
group-box::part(caption) { font: heading; }
```

```css
label { font: bold 12px Selawik; }
```

```text
demo/demo.theme.css:1:20: error E405 value_form_not_admitted: font takes a text role alone (in label, font)
```

### The font longhands

`font-family`, `font-size`, `font-style`, `font-weight` and `letter-spacing` share
these rules. A font is a layout input and a control's states change without a layout,
so they are the control's at rest:

| Rule | Result |
|---|---|
| control rule | admitted |
| named part, in any state | admitted; the control lays the part out for the widest of its states |
| role | W107 `<property> on a part or a role` |
| a state rule that names no part (`button:hover`) | W107 `<property> in a state rule` |
| a relation-fact rule | W107 `<property> in a relation-fact rule` |
| a `:family()` rule | W107 `<property> in a :family() rule` |

None is inherited, animatable or takes a per-frame expression, and none has a color.
A font set in code (`set_font`) wins over the theme's.

```css
button:hover { font-family: Selawik; }
```

```text
demo/demo.theme.css:1:16: warning W107 property_not_admitted: font-family in a state rule (in button:hover, font-family)
```

### font-family

| Field | Value |
|---|---|
| Syntax | `[ <family-name> \| <generic> ]# [ , control \| , content \| , monospace ]?` |
| Initial | the built-in recipe's value |
| Applies to | see [the font longhands](#the-font-longhands) |

A `<family-name>` is a string or words joined by single spaces, in any ASCII case, naming
a bundled family. A `<generic>` is an unquoted CSS generic family, drawn as the bundled
family GUI.Forms maps it to. The last entry may be a font role: `control`, `content` or
`monospace` (`monospace` last is the role; elsewhere it is the generic).
[Theme properties: fonts](../theme-properties.md#fonts) lists the families and the
generics.

- A role anywhere but last: E405 (`a font role only as the last entry`).
- More than five families: E405 (`at most five font families`).
- An empty entry, or an entry that is neither words nor one string: E401 or E402
  (`a bundled font family or role`).
- A family no bundled family has, and no generic (`Arial`): W113 for that entry, which is
  passed over. A quoted generic (`"serif"`) is a family name, not the generic, and gives
  W113. In a composite's look a name may also be a live application font family.
  When no entry is available and no role is written, the declaration is dropped with
  W113.

```css
label.heading { font-family: "Portsmouth Rapids", Carlito, content; }
```

```css
label { font-family: content, Selawik; }
```

```text
demo/demo.theme.css:1:31: error E405 value_form_not_admitted: a font role only as the last entry (in label, font-family)
```

```css
label { font-family: Arial; }
```

```text
demo/demo.theme.css:1:22: warning W113 font_family_unavailable: Arial (in label, font-family)
```

### font-size

| Field | Value |
|---|---|
| Syntax | `<length>` |
| Initial | the built-in recipe's value |
| Applies to | see [the font longhands](#the-font-longhands) |

In px from 4px to 96px, or in em above 0 (of the control's own size, bounded when it
resolves).

- A percentage (`120%`): E402 (`a length`).
- Out of range, a `dpx` length (`12dpx`), a negative length (`-12px`) or `0em`: E403.
- More than one value: E401 (`one length`).

```css
label.heading { font-size: 18px; }
```

```css
label { font-size: 120px; }
```

```text
demo/demo.theme.css:1:20: error E403 value_out_of_range (in label, font-size)
```

### font-style

| Field | Value |
|---|---|
| Syntax | `normal \| italic` |
| Initial | the built-in recipe's value |
| Applies to | see [the font longhands](#the-font-longhands) |

The bundled faces draw no oblique, and italic is never synthesized: a family without an
italic face draws its upright face.

- `oblique`, or any second value: E405.
- Any other word: E406.

```css
label.note { font-style: italic; }
```

```css
label { font-style: oblique; }
```

```text
demo/demo.theme.css:1:21: error E405 value_form_not_admitted: oblique (in label, font-style)
```

### font-weight

| Field | Value |
|---|---|
| Syntax | `normal \| bold \| <number>` |
| Initial | the built-in recipe's value |
| Applies to | see [the font longhands](#the-font-longhands) |

`normal` is 400 and `bold` 700; a number is a whole number from 100 to 900.

- `bolder` or `lighter` (relative to a parent's weight): E405.
- A fraction or a number outside 100 to 900: E403.

```css
label.heading { font-weight: 600; }
```

```css
label { font-weight: bolder; }
```

```text
demo/demo.theme.css:1:22: error E405 value_form_not_admitted: bolder (in label, font-weight)
```

### letter-spacing

| Field | Value |
|---|---|
| Syntax | `normal \| <length>` |
| Initial | the built-in recipe's value |
| Applies to | see [the font longhands](#the-font-longhands) |

`normal` is 0. A px length lies from -24px to 96px; an em length, negative or not, is of
the resolved size and bounded at that size.

- Out of range: E403.

```css
label.caps { letter-spacing: 0.05em; }
```

```css
label { letter-spacing: 120px; }
```

```text
demo/demo.theme.css:1:25: error E403 value_out_of_range (in label, letter-spacing)
```

### text-shadow

| Field | Value |
|---|---|
| Syntax | `none \| [ <length>{2,3} && <color>? ] spread(<length>)?` |
| Initial | the built-in recipe's value |
| Applies to | control, named part, family; not a role |
| Inherited | no |
| Animatable | neither |
| Per-frame expressions | no |
| Forced colors | none: forced colors draw no text shadow |

One shadow: an offset of two lengths and an optional blur, each offset from -16px to
16px and the blur from 0 to 8px, and a color (by default `currentcolor`). A final
`spread(<length>)`, from 0 to 8px, grows the glyph mask before the blur.

- More than one shadow: E407 (`1 text shadow`).
- A length or blur out of range: E403 (`a text shadow`).
- Fewer than two lengths, or `spread()` not last: E401.
- On a role: W107 (`text-shadow on a part or a role`).

```css
label { text-shadow: 0 1px 2px #ffffffcc spread(1px); }
```

```css
label { text-shadow: 0 1px #000000, 0 2px #000000; }
```

```text
demo/demo.theme.css:1:22: error E407 too_many_layers: 1 text shadow (in label, text-shadow)
```

## Fills

The fill properties set a part's material: up to 8 layers over a color. The value types
(gradients, `pattern()`, `finish()`, images) are on [the values reference](values.md);
how they draw is on [Theme fills and gradients](../theme-fills.md). Every fill property
has these fields:

| Field | Value |
|---|---|
| Initial | the built-in recipe's value |
| Applies to | control, named part, role, family |
| Inherited | no |
| Animatable | neither |
| Per-frame expressions | no; a gradient positioned at the pointer is E405 |
| Forced colors | fill position for the color and the layers |

A material declaration in a rule with no `primitive` selects the `material` primitive
for the rule ([the primitives reference](primitives.md)).

### background

| Field | Value |
|---|---|
| Syntax | `<layer>#`, where `<layer> = [ <image> \| none ] \|\| [ <position> [ / <size> ]? ] \|\| <repeat> \|\| <color>` |

The color may stand only in the last layer. A layer that names no position, size or
repetition takes CSS's initial ones, and a color not written is transparent.

- More than 8 layers: E407.
- A color in any layer but the last, two images, two positions or two repetitions in a
  layer: E401.
- `none` beside other layers: E405 (`none among other layers`).
- A gradient, `pattern()` or `finish()` layer with a position, size or repetition other
  than the initial: E405.
- An attachment, origin or clip keyword (`fixed`, `padding-box`): E405.

```css
button::part(face) { background: linear-gradient(to bottom, #fbfbff, #e4e2f0); }
```

```css
button::part(face) { background: linear-gradient(#ffffff, #000000) center / 50%; }
```

```text
demo/demo.theme.css:1:34: error E405 value_form_not_admitted: a gradient or pattern layer's position, size or repetition (in button::part(face), background)
```

### background-color

| Field | Value |
|---|---|
| Syntax | `<color>` |

`role(<pair>)` gives the pair's background.

- More than one value: E401 (`one color`).

```css
:root { ink-on-paper: #182d42 on #ffffff; }
button::part(face) { background-color: role(ink-on-paper); }
```

```css
button::part(face) { background-color: #ffffff #000000; }
```

```text
demo/demo.theme.css:1:48: error E401 value_syntax: one color (in button::part(face), background-color)
```

### background-image

| Field | Value |
|---|---|
| Syntax | `none \| <image>#` |

At most 8 layers, the top layer first. An image layer is drawn at its own size, tiled.

- More than 8 layers: E407.
- More than one image in a layer: E401 (`one image per layer`).
- `none` beside other layers: E405 (`none among other layers`).

```css
button::part(face) { background-image: pattern(checker, #d4d0c8, #ffffff), linear-gradient(#ffffff, #e0e0e0); }
```

```css
button::part(face) { background-image: none, linear-gradient(#ffffff, #e0e0e0); }
```

```text
demo/demo.theme.css:1:40: error E405 value_form_not_admitted: none among other layers (in button::part(face), background-image)
```

### background-position

| Field | Value |
|---|---|
| Syntax | `<position>#`, where `<position> = [ left \| center \| right \| <length-percentage> ] [ top \| center \| bottom \| <length-percentage> ]?` |

One entry per layer, at most 8. Two keywords may come in either order (`top left`). A
percentage lies within 0% to 100% of the room the box leaves around the image, and a
length within ±4096px. It places image layers; a gradient layer covers the box.

- A position of three or four values: E405 (`a position of three or four values`).
- A percentage or a length out of range: E403 (`a position beyond the box's room`).

```css
button::part(face) { background-position: right 4px; }
```

```css
button::part(face) { background-position: right 4px bottom 2px; }
```

```text
demo/demo.theme.css:1:43: error E405 value_form_not_admitted: a position of three or four values (in button::part(face), background-position)
```

### background-size

| Field | Value |
|---|---|
| Syntax | `[ auto \| cover \| contain \| <length-percentage> [ auto ]? \| auto <length-percentage> \| 100% 100% ]#` |

One entry per layer, at most 8. The engine keeps an image's proportions, so one side is
given and the other follows; `100% 100%` stretches the image to the box.

- Two lengths other than `100% 100%`: E405 (`a size of two lengths but 100% 100%`).
- A size of zero: E405 (`a size of zero`).
- A negative length: E403.

```css
button::part(face) { background-size: 50%, cover, 100% 100%; }
```

```css
button::part(face) { background-size: 40px 20px; }
```

```text
demo/demo.theme.css:1:39: error E405 value_form_not_admitted: a size of two lengths but 100% 100% (in button::part(face), background-size)
```

### background-repeat

| Field | Value |
|---|---|
| Syntax | `[ repeat \| no-repeat \| mirror \| extend ]{1,2}#` |

One entry per layer, at most 8. Written twice, both words must be the same. `mirror`
reflects every other tile; `extend` draws one tile with its edge pixels carried to the
box's edges.

- `repeat-x`, `repeat-y`, `space`, `round`, or two different words: E405.
- Any other word: E406.

```css
button::part(face) { background-repeat: mirror; }
```

```css
button::part(face) { background-repeat: repeat-x; }
```

```text
demo/demo.theme.css:1:41: error E405 value_form_not_admitted: repeat-x (in button::part(face), background-repeat)
```

### background-blend-mode

| Field | Value |
|---|---|
| Syntax | `<blend-mode>#`, where `<blend-mode> = normal \| multiply \| screen \| overlay \| darken \| lighten \| color-dodge \| color-burn \| hard-light \| soft-light \| difference \| exclusion` |

One mode per fill layer, the top layer first.

- `hue`, `saturation`, `color`, `luminosity`, `plus-lighter`, `plus-darker`: E405.
- Any other word: E406.

```css
button::part(face) { background-blend-mode: multiply, normal; }
```

```css
button::part(face) { background-blend-mode: luminosity; }
```

```text
demo/demo.theme.css:1:45: error E405 value_form_not_admitted: luminosity (in button::part(face), background-blend-mode)
```

### gradient-dither

| Field | Value |
|---|---|
| Syntax | `none \| ordered \| blue-noise` |
| Forced colors | none |

How the material's finished pixels are quantized to 8 bits: rounded, by an 8 x 8 Bayer
matrix, or by a 64 x 64 blue-noise table.

- More than one value: E401. Any other word: E406.

```css
group-box::part(face) { gradient-dither: blue-noise; }
```

```css
group-box::part(face) { gradient-dither: floyd-steinberg; }
```

```text
demo/demo.theme.css:1:42: error E406 keyword_unknown: floyd-steinberg (in group-box::part(face), gradient-dither)
```

### gradient-stucco

| Field | Value |
|---|---|
| Syntax | `none \| <length>` |
| Forced colors | none |

The cell of a coarse ordered dither a linear gradient's transitions are drawn in, from 0
(smooth) to 32px. Only the `material` primitive draws it; in a rule that selects another
primitive it is W107 (`gradient-stucco: only material draws it`).

- A cell out of range: E403 (`a cell from 0 to 32px`).

```css
group-box::part(face) { primitive: material; background: linear-gradient(to right, #e8e4f0, #e8e4f0 40%, #a89cc0 70%); gradient-stucco: 3px; }
```

```css
group-box::part(face) { gradient-stucco: 40px; }
```

```text
demo/demo.theme.css:1:42: error E403 value_out_of_range: a cell from 0 to 32px (in group-box::part(face), gradient-stucco)
```

### overlay-image

| Field | Value |
|---|---|
| Syntax | `none \| <url> <position> [ / <size> ]? <blend-mode>?` |
| Forced colors | none: forced high contrast leaves it out |

One `resource:` or `bundle:` image drawn once over the finished face, placed as a
background layer is, joined by one of `background-blend-mode`'s modes (`normal` by
default). It is not a fill and weighs nothing in the material bake.

- No position: E401 (the detail is the grammar).
- `hue` and the other non-separable modes: E405. Another word: E406.
- Anything but a url first: E402 (`none or an image url()`).

```css
group-box::part(face) { overlay-image: url("bundle:window-light") right bottom / 520px screen; }
```

```css
group-box::part(face) { overlay-image: url("bundle:window-light"); }
```

```text
demo/demo.theme.css:1:40: error E401 value_syntax: overlay-image: none | url(...) <position> [/ <size>] [<blend-mode>] (in group-box::part(face), overlay-image)
```

## Borders and outlines

The border properties are material properties, with the fields of
[the fills](#fills); their colors lie at the edge position (W201 for a literal). The
outline properties and `default-outline` and `focus-mark` are recipe fields of the focus
ring and have their own rules.

### border and the edge shorthands

`border`, `border-top`, `border-right`, `border-bottom`, `border-left`.

| Field | Value |
|---|---|
| Syntax | `<line-width> \|\| <line-style> \|\| <color>` |
| Initial | the built-in recipe's value |
| Forced colors | edge position |

`border` sets all four edges, an edge shorthand one. A part the value omits keeps the
built-in recipe's value. A `<line-width>` is a length or `thin` (1px), `medium` (3px) or
`thick` (5px). A `<line-style>` is `none`, `hidden`, `solid`, `dashed`, `dotted`,
`double`, `groove` or `ridge`; `double`, `groove` and `ridge` are a solid edge drawn as
two lines.

- Two widths, two styles or two colors: E401 (`one width, one style and one color`).
- `inset` or `outset`: E405.

```css
:root { ordinary-line: #94acc8; }
button::part(face) { border: 1px solid role(ordinary-line); }
```

```css
button::part(face) { border: 1px inset; }
```

```text
demo/demo.theme.css:1:34: error E405 value_form_not_admitted: inset (in button::part(face), border)
```

### border-style, border-width, border-color

| Field | Value |
|---|---|
| Syntax | `<line-style>{1,4}`, `<line-width>{1,4}`, `<color>{1,4}` |
| Initial | the built-in recipe's value |

One to four values in CSS's box order (top, right, bottom, left).

- More than four values: E401 (`one to four values`).

```css
button::part(face) { border-width: 1px 2px; border-style: solid none; }
```

```css
button::part(face) { border-width: 1px 2px 3px 4px 5px; }
```

```text
demo/demo.theme.css:1:52: error E401 value_syntax: one to four values (in button::part(face), border-width)
```

### Edge longhands

`border-top-style`, `border-top-width`, `border-top-color`, and the same for `right`,
`bottom` and `left`.

| Field | Value |
|---|---|
| Syntax | `<line-style>`, `<line-width>`, `<color>` |
| Initial | the built-in recipe's value |

- More than one value: E401 (`one value`).

```css
button::part(face) { border-bottom-width: 2px; border-bottom-style: double; }
```

```css
button::part(face) { border-top-width: 1px 2px; }
```

```text
demo/demo.theme.css:1:44: error E401 value_syntax: one value (in button::part(face), border-top-width)
```

### border-radius

| Field | Value |
|---|---|
| Syntax | `<length-percentage>{1,4}` |
| Initial | the built-in recipe's value |

One to four radii in CSS's corner order. A percentage is of the box's shorter side.

- Elliptical radii (`/`): E405 (`elliptical radii`).
- More than four: E401. A negative radius: E403.

```css
button::part(face) { border-radius: 4px 4px 0 0; }
```

```css
button::part(face) { border-radius: 10px / 5px; }
```

```text
demo/demo.theme.css:1:42: error E405 value_form_not_admitted: elliptical radii (in button::part(face), border-radius)
```

### Corner radii

`border-top-left-radius`, `border-top-right-radius`, `border-bottom-right-radius`,
`border-bottom-left-radius`.

| Field | Value |
|---|---|
| Syntax | `<length-percentage>` |
| Initial | the built-in recipe's value |

- A second value: E405 (`elliptical radii`).

```css
button::part(face) { border-top-left-radius: 50%; }
```

```css
button::part(face) { border-top-left-radius: 10px 5px; }
```

```text
demo/demo.theme.css:1:51: error E405 value_form_not_admitted: elliptical radii (in button::part(face), border-top-left-radius)
```

### border-image

| Field | Value |
|---|---|
| Syntax | `none \| <url> <number-percentage>{1,4} fill / [ <length> \| auto ]{1,4} [ / 0{1,4} ]? stretch{0,2}` |
| Initial | the built-in recipe's value |
| Forced colors | none |

A nine-patch from a `resource:` or `bundle:` image, drawn as the top fill layer in place
of the border's lines. The slices are numbers (source pixels) or percentages of the
image; `fill` is required, and so are the widths, each in the same proportion to its
slice. Its longhands (`border-image-source` and the rest) are E999.

- A gradient as the image: E405 (`a gradient as a border image`).
- No slices, no `fill` or no widths: E405.
- Widths out of proportion to their slices: E405.
- An outset other than 0: E405 (`a border image outset`).
- `repeat`, `round` or `space`: E405.
- A unitless width other than 0 (a multiple of the border width): E405.

```css
button::part(face) { border-image: url("bundle:window-light") 8 fill / 8px; }
```

```css
button::part(face) { border-image: url("bundle:window-light") 4 / 4px; }
```

```text
demo/demo.theme.css:1:36: error E405 value_form_not_admitted: a border image without fill (its middle) (in button::part(face), border-image)
```

### keylines

| Field | Value |
|---|---|
| Syntax | `none \| [ <color>{1,4} ]#` |
| Initial | the built-in recipe's value |
| Forced colors | edge position |

One or two rings of lines one unit wide, each one to four colors in box order. The first
ring lies one unit inside the border, the second one unit inside the first.

- More than two rings: E401 (`at most two rings of keylines`).
- A ring of more than four colors: E401.

```css
:root { chrome-highlight: #ffffff; chrome-low: #a3c1ec; }
button::part(face) { keylines: role(chrome-highlight) role(chrome-low); }
```

```css
button::part(face) { keylines: #ffffff, #eeeeee, #dddddd; }
```

```text
demo/demo.theme.css:1:32: error E401 value_syntax: at most two rings of keylines (in button::part(face), keylines)
```

### outline

| Field | Value |
|---|---|
| Syntax | `<outline-color> \|\| <outline-style> \|\| <outline-width>` |
| Initial | the built-in recipe's value |
| Applies to | control, family, inner focus cue part |
| Inherited | no |
| Animatable | neither |
| Per-frame expressions | no |
| Forced colors | edge position |

The focus ring. The window draws a control's outer ring; an inner focus cue (a part whose
name ends `-focus`, such as `list-box::part(row-focus)`) takes the outline properties
for its own ring. A part the value omits keeps the built-in recipe's value; the offset
is not part of the shorthand. On any other part or a role the outline properties are
W107 (`<property> on a part or a role`).

- Two of one kind: E401.
- A style but `auto`, `solid`, `dotted` or `none`: E405 for `dashed`, `double`, `groove`,
  `ridge`, `inset` and `outset`; E406 for `hidden` and other words.
- A width above 16px: E403.

```css
:root { focus: #2060c0; }
button { outline: 2px solid role(focus); outline-offset: 1px; }
```

```css
button { outline: 2px dashed #2060c0; }
```

```text
demo/demo.theme.css:1:23: error E405 value_form_not_admitted: dashed (in button, outline)
```

```css
button::part(face) { outline-color: #2060c0; }
```

```text
demo/demo.theme.css:1:22: warning W107 property_not_admitted: outline-color on a part or a role (in button::part(face), outline-color)
```

### outline-style

| Field | Value |
|---|---|
| Syntax | `auto \| solid \| dotted \| none` |
| Initial | the built-in recipe's value |
| Applies to | as [`outline`](#outline) |

`auto` is the theme's ring, `solid` a line outside the bounds, `none` none.

```css
button { outline-style: auto; }
```

```css
button { outline-style: hidden; }
```

```text
demo/demo.theme.css:1:25: error E406 keyword_unknown: hidden (in button, outline-style)
```

### outline-width

| Field | Value |
|---|---|
| Syntax | `<line-width>` |
| Initial | the built-in recipe's value |
| Applies to | as [`outline`](#outline) |

From 0 to 16px.

```css
button { outline-width: thin; }
```

```css
button { outline-width: 20px; }
```

```text
demo/demo.theme.css:1:25: error E403 value_out_of_range (in button, outline-width)
```

### outline-color

| Field | Value |
|---|---|
| Syntax | `<color>` |
| Initial | the built-in recipe's value |
| Applies to | as [`outline`](#outline) |
| Forced colors | edge position |

```css
:root { focus: #2060c0; }
button { outline-color: role(focus); }
```

```css
button { outline-color: 2px; }
```

```text
demo/demo.theme.css:1:25: error E402 value_wrong_kind: a color (in button, outline-color)
```

### outline-offset

| Field | Value |
|---|---|
| Syntax | `<length>` |
| Initial | the built-in recipe's value |
| Applies to | as [`outline`](#outline) |

From -64px (inward) to 64px. The theme's ring (`auto`) has no offset.

```css
button { outline-offset: -2px; }
```

```css
button { outline-offset: 80px; }
```

```text
demo/demo.theme.css:1:26: error E403 value_out_of_range (in button, outline-offset)
```

### default-outline

| Field | Value |
|---|---|
| Syntax | `<line-width> \|\| <color>` |
| Initial | the built-in recipe's value |
| Applies to | control, family |
| Forced colors | edge position |

The default button's second perimeter, its width at most 16px. A part the value omits
keeps the built-in recipe's value.

- Two widths or two colors: E401.

```css
:root { focus: #2060c0; }
button.default-action { default-outline: 1px role(focus); }
```

```css
button { default-outline: 1px 2px; }
```

```text
demo/demo.theme.css:1:31: error E401 value_syntax: one width (in button, default-outline)
```

### focus-mark

| Field | Value |
|---|---|
| Syntax | `none \| <length> <length> <number-percentage>` |
| Initial | the built-in recipe's value |
| Applies to | inner focus cue part only |
| Forced colors | none: forced colors keep the ring |

A bar at the cue's leading edge in place of its ring: its width (above 0, at most
16px), its inset (0 to 64px) and its share of the cue's height (0 to 0.5, or 0% to 50%);
the bar is inset at top and bottom by the lesser of the inset and the share.

- On any other rule: W107 (`focus-mark off a focus cue part`).
- A width, inset or share out of range: E403.
- Not three values: E401.

```css
list-box::part(row-focus) { focus-mark: 2px 4px 25%; }
```

```css
list-box::part(row-focus) { focus-mark: 2px 4px 60%; }
```

```text
demo/demo.theme.css:1:49: error E403 value_out_of_range: a share from 0 to 50% (in list-box::part(row-focus), focus-mark)
```

## Shadows, light and finish

These are material properties with the fields of [the fills](#fills), except
`edge-shadow`, a part field. Their colors lie at position *none* unless an entry says
otherwise.

### box-shadow

| Field | Value |
|---|---|
| Syntax | `none \| [ inset? && <length>{2,4} && <color>? ]#` |
| Initial | the built-in recipe's value |

Up to 4 shadows, the first on top: x and y offsets, a blur (not negative) and a spread;
the color is `currentcolor` when not written. `seat` adds its shadows after these while
there is room among the four.

- More than 4 shadows: E407 (`4 shadows`).
- A negative blur: E403.
- Lengths not adjacent, two colors or two `inset`: E401.

```css
button::part(face) { box-shadow: 0 1px 2px #00000040, inset 0 1px 0 #ffffff80; }
```

```css
button::part(face) { box-shadow: 0 1px -2px #000000; }
```

```text
demo/demo.theme.css:1:40: error E403 value_out_of_range (in button::part(face), box-shadow)
```

### seat

| Field | Value |
|---|---|
| Syntax | `none \| <length-percentage> <color>?` |
| Initial | the built-in recipe's value |
| Applies to | control, named part, role, family; not a geometry object |

The part's height above its panel, negative for a part sunk into it, a percentage of its
shorter side; the shadow color is black at 30% by default. The height is clamped to 4
units when the material is assembled.

- More than two values: E401 (`a height and a color`).

```css
button::part(face) { seat: 6%; }
```

```css
button::part(face) { seat: 2px #000000 #ffffff; }
```

```text
demo/demo.theme.css:1:28: error E401 value_syntax: a height and a color (in button::part(face), seat)
```

### glow

| Field | Value |
|---|---|
| Syntax | `none \| [ <color>? && <length>{1,2} ]#` |
| Initial | the built-in recipe's value |

Up to 2 glows, each a blur and an optional spread (neither negative) and a color
(`currentcolor` by default). A glow's reach, its spread plus twice its blur, is at most 8
units.

- More than 2 glows: E407 (`2 glows`).
- A reach above 8: E403 (`a glow`).

```css
button::part(face):state(danger) { glow: #e2412c 3px 2px; glow-placement: over; }
```

```css
button::part(face) { glow: #e2412c 5px; }
```

```text
demo/demo.theme.css:1:28: error E403 value_out_of_range: a glow (in button::part(face), glow)
```

### glow-placement

| Field | Value |
|---|---|
| Syntax | `[ under \| over ]#` |
| Initial | the built-in recipe's value |

One placement per glow, repeated over the glows as CSS repeats a short list.

```css
button::part(face) { glow: #ffd66e 2px; glow-placement: under; }
```

```css
button::part(face) { glow-placement: above; }
```

```text
demo/demo.theme.css:1:38: error E406 keyword_unknown: above (in button::part(face), glow-placement)
```

### surface-finish

| Field | Value |
|---|---|
| Syntax | `<number> \| <percentage>` |
| Initial | the built-in recipe's value |

A gloss over the material, from 0 (as written) to 1.

- Out of 0 to 1: E403. More than one value: E401.

```css
button::part(face) { surface-finish: 0.55; }
```

```css
button::part(face) { surface-finish: 1.5; }
```

```text
demo/demo.theme.css:1:38: error E403 value_out_of_range (in button::part(face), surface-finish)
```

### reflection

| Field | Value |
|---|---|
| Syntax | `none \| [ above \| below \| left \| right ] <length>{0,2} [ <number> \| <percentage> ]{0,2} backplane?` |
| Initial | the built-in recipe's value |
| Forced colors | none: omitted under high contrast and reduced transparency |

The edge to mirror about; the gap and the reach (0 and the rest of 8 units by default,
together at most 8); the opacity next to the edge and at the far end (0.5 and 0 by
default); `backplane`, last, mirrors the window's backplane under the part. A unitless
`0` is a length while no opacity has been read.

- An edge word other than the four: E406.
- `backplane` not last: E401 (`backplane last`).
- A gap and reach past 8 units: E403 (`a reflection`).

```css
button::part(face) { reflection: below 1px 6px 40% 0; }
```

```css
button::part(face) { reflection: below 6px backplane 30%; }
```

```text
demo/demo.theme.css:1:44: error E401 value_syntax: backplane last (in button::part(face), reflection)
```

### rim-relief

| Field | Value |
|---|---|
| Syntax | `none \| [ sunk \| raised ] <length> [ <number> \| <percentage> ]` |
| Initial | the built-in recipe's value |

A rim that turns sunk or raised: its band (above 0, at most 64px) and its strength (0 to
1). `rim-shade` and `rim-light` color its deepest and brightest steps.

- Not one or three values: E401 (the detail is the grammar).
- A band or strength out of range: E403.
- A first word other than `sunk` or `raised`: E406.

```css
group-box::part(face) { rim-relief: sunk 3px 0.6; rim-shade: #00000060; rim-light: #ffffffa0; }
```

```css
group-box::part(face) { rim-relief: sunk 0 0.6; }
```

```text
demo/demo.theme.css:1:42: error E403 value_out_of_range: a band above 0 up to 64px (in group-box::part(face), rim-relief)
```

### rim-light, rim-shade

| Field | Value |
|---|---|
| Syntax | `<color>` |
| Initial | the built-in recipe's value |

The rim relief's brightest lit step and its deepest shaded step.

- More than one value: E401. Not a color: E402.

```css
group-box::part(face) { rim-light: #ffffffa0; }
```

```css
group-box::part(face) { rim-light: 2px; }
```

```text
demo/demo.theme.css:1:36: error E402 value_wrong_kind: a color (in group-box::part(face), rim-light)
```

### edge-shadow

| Field | Value |
|---|---|
| Syntax | `<length> && <color>` |
| Initial | the built-in recipe's value |
| Applies to | named part only |
| Inherited | no |
| Animatable | neither |
| Per-frame expressions | no |
| Forced colors | edge position |

A shadow along the part's edge: its width, 0 to 64px, and its color, both required.
On a control or a role it is W107.

- No color: E401 (`a length and a color`).
- A width above 64px: E403.

```css
:root { shadow: #00000030; }
tab-control::part(tab) { edge-shadow: 2px role(shadow); }
```

```css
tab-control::part(tab) { edge-shadow: 2px; }
```

```text
demo/demo.theme.css:1:39: error E401 value_syntax: a length and a color (in tab-control::part(tab), edge-shadow)
```

## Filters, masks and blending

`filter` and the `mask-` properties are material properties with the fields of
[the fills](#fills). On a rule that names no part, role or item (a control or family
rule) `filter`,
`mask-image`, `mask-mode` and `mask-composite` are the control's content effect: the
control and everything drawn inside it pass through them as one group
([Theme filters, masks and shapes](../theme-filters-and-masks.md#content-effects)).

### filter

| Field | Value |
|---|---|
| Syntax | `none \| [ <filter-function> \| url(#<id>) ]+` |
| Initial | the built-in recipe's value |
| Forced colors | none: under forced high contrast a content effect's color stages are not applied |

The functions are `blur()`, `brightness()`, `contrast()`, `drop-shadow()`,
`grayscale()`, `hue-rotate()`, `invert()`, `opacity()`, `saturate()`, `sepia()`, and the
GUI.Forms `fill(<color>)`, `duotone(<dark>, <light>)` and
`tritone(<shadow>, <midtone>, <highlight>)`. `url(#<id>)` composes a sheet's
`@filter <id>` ([the syntax reference](syntax.md)). The material draws its filters in one
order (the color stages, the drop shadow beneath, the blur). The stages in the table
below are refused; every other order is admitted. A per-channel color stage following
`drop-shadow()` (`brightness()`, `contrast()`, `invert()`) recolors the shadow too:

![The four stages a material draws a filter in: color stages, color table, drop shadow, blur; and refused lists.](../diagrams/theme-filter-stages.svg)

| Refused | Code |
|---|---|
| `drop-shadow()` following `blur()` | E405 `drop-shadow() after blur()` |
| a second `drop-shadow()` | E405 `a second drop-shadow()` |
| `opacity()` following `drop-shadow()` | E405 `opacity() after drop-shadow()` |
| `duotone()` or `tritone()` following `drop-shadow()`, or a second color table | E405 |
| `saturate()`, `grayscale()`, `sepia()`, `hue-rotate()` or `fill()` following `duotone()` or `tritone()` | E405 `<name>() after duotone() or tritone()` |
| a url that is a resource (an SVG filter) | E405, or E413 for a resource the manifest does not list |
| `url(#<id>)` that no `@filter` declares | E413 |
| a negative amount | E403 |
| on a content effect: `drop-shadow()`, an em or `dpx` length, `currentcolor` | E405 |

```css
button::part(face) { filter: saturate(0.6) drop-shadow(0 1px 2px #00000060) brightness(1.1); }
```

```css
button::part(face) { filter: blur(2px) drop-shadow(0 1px 2px #000000); }
```

```text
demo/demo.theme.css:1:40: error E405 value_form_not_admitted: drop-shadow() after blur() (in button::part(face), filter)
```

A named filter and a content effect:

```css
@filter warm {
  color-matrix: saturate(0.6);
  component-transfer: red linear(0.9 0.1);
}
button::part(face) { filter: url(#warm) brightness(1.1); }
button:disabled { filter: grayscale(1) blur(1px); }
```

```css
button { filter: drop-shadow(0 1px 2px #000000); }
```

```text
demo/demo.theme.css:1:18: error E405 value_form_not_admitted: drop-shadow() on a control's content effect; write it on ::part(face) (in button, filter)
```

### mask-image

| Field | Value |
|---|---|
| Syntax | `none \| [ <gradient> \| <url> ]#` |
| Initial | the built-in recipe's value |

Up to 4 layers, the top first; at most one may be an image. On a content effect, gradient
layers alone.

- More than 4 layers: E407 (`4 mask layers`).
- More than one image in a layer: E401 (`one image in each mask layer`).
- Two image layers: E403 (`a mask`).
- An image layer on a content effect: E405.
- The `mask` shorthand, `mask-clip`, `mask-origin`, `mask-type` and the other `mask-`
  names: E999.

```css
button::part(face) { mask-image: linear-gradient(black, transparent), radial-gradient(circle 6px, black, transparent); mask-composite: subtract; }
```

```css
button::part(face) { mask: linear-gradient(black, transparent); }
```

```text
demo/demo.theme.css:1:22: error E999 not_yet_built: mask (in button::part(face), mask)
```

### mask-mode

| Field | Value |
|---|---|
| Syntax | `[ alpha \| luminance \| match-source \| inverse-alpha \| inverse-luminance ]#` |
| Initial | the built-in recipe's value |

One per layer, at most 4. `match-source` is `alpha`.

```css
button::part(face) { mask-image: linear-gradient(black, transparent); mask-mode: inverse-alpha; }
```

```css
button::part(face) { mask-mode: luminosity; }
```

```text
demo/demo.theme.css:1:33: error E406 keyword_unknown: luminosity (in button::part(face), mask-mode)
```

### mask-composite

| Field | Value |
|---|---|
| Syntax | `[ add \| subtract \| intersect \| exclude ]#` |
| Initial | the built-in recipe's value |

One per layer, at most 4; the bottom layer's is not read.

```css
button::part(face) { mask-image: linear-gradient(black, transparent), linear-gradient(to right, black, transparent); mask-composite: intersect; }
```

```css
button::part(face) { mask-composite: xor; }
```

```text
demo/demo.theme.css:1:38: error E406 keyword_unknown: xor (in button::part(face), mask-composite)
```

### mask-position, mask-size, mask-repeat

| Field | Value |
|---|---|
| Syntax | as [`background-position`](#background-position), [`background-size`](#background-size) and [`background-repeat`](#background-repeat) |
| Initial | the built-in recipe's value |
| Applies to | named part, role; not a rule that names no part or role |

They place an image mask layer; a gradient layer covers the box. At most 4 entries. On a
rule that names no part, role or item (a control or family rule) they are W107
(`<property> on a control; write it on ::part(face)`).

```css
button::part(face) { mask-image: url("bundle:window-light"); mask-size: contain; mask-position: center; mask-repeat: no-repeat; }
```

```css
button { mask-size: contain; }
```

```text
demo/demo.theme.css:1:10: warning W107 property_not_admitted: mask-size on a control; write it on ::part(face) (in button, mask-size)
```

### mix-blend-mode

| Field | Value |
|---|---|
| Syntax | `<blend-mode>` (as [`background-blend-mode`](#background-blend-mode)) |
| Initial | `normal` |
| Applies to | control, named part, role, family |
| Inherited | no |
| Animatable | neither |
| Per-frame expressions | no |
| Forced colors | none |

How the part blends with what lies under it.

- A non-separable or `plus-` mode: E405. Another word: E406.
- A second value: E401 (`one keyword`).

```css
button::part(icon) { mix-blend-mode: multiply; }
```

```css
button::part(icon) { mix-blend-mode: plus-lighter; }
```

```text
demo/demo.theme.css:1:38: error E405 value_form_not_admitted: plus-lighter (in button::part(icon), mix-blend-mode)
```

### isolation

| Field | Value |
|---|---|
| Syntax | `auto \| isolate` |
| Initial | `auto` |
| Applies to | control, named part, role, family |

Admitted and without effect: every blend draws in its own group.

```css
button { isolation: isolate; }
```

```css
button { isolation: separate; }
```

```text
demo/demo.theme.css:1:21: error E406 keyword_unknown: separate (in button, isolation)
```

## Shape and transform

`transform` and `clip-path` are material properties with the fields of
[the fills](#fills). `taper` and `flare` are part fields. A part's outline shape
(`rounded-rectangle`, `pill`, `circle`, `cap-start`, `cap-end`) is the `shape` parameter
of the primitive that draws it ([the primitives reference](primitives.md#shape)).

### transform

| Field | Value |
|---|---|
| Syntax | `none \| [ rotate(<angle>) \| scale(<number-percentage> [ , <number-percentage> ]?) ]+` |
| Initial | the built-in recipe's value |

The material turned and scaled about its box's center, composed as CSS composes a list
(the last function first). There is no `transform-origin` (W107) and no `translate()`.

- Another function: W103, and the declaration is dropped.
- A flattening or oversized result (`scale(0)`): E403 (`a transform`).

```css
button::part(face) { transform: rotate(90deg) scale(1.5, 1); }
```

```css
button::part(face) { transform: scale(0); }
```

```text
demo/demo.theme.css:1:33: error E403 value_out_of_range: a transform (in button::part(face), transform)
```

### clip-path

| Field | Value |
|---|---|
| Syntax | `none \| polygon([ nonzero \| evenodd , ]? [ <length-percentage> <length-percentage> ]#) \| path([ nonzero \| evenodd , ]? [ box <number> <number> , ]? <string>)` |
| Initial | the built-in recipe's value |

A polygon of 3 to 8192 vertices, or SVG path data, optionally on a `w` by `h` grid
stretched over the box.

- A reference box keyword: E405 (`a reference box`).
- Another basic shape (`circle()`): W103, dropped.
- An em length in a polygon: E405.
- Fewer than three vertices or malformed path data: E401.
- More than 8192 vertices: E403 (`at most 8192 vertices`).

```css
tab-control::part(tab) { clip-path: polygon(10% 0, 90% 0, 100% 100%, 0 100%); }
```

```css
button::part(face) { clip-path: border-box; }
```

```text
demo/demo.theme.css:1:33: error E405 value_form_not_admitted: a reference box (in button::part(face), clip-path)
```

### taper

| Field | Value |
|---|---|
| Syntax | `<length> && <color>?` |
| Initial | the built-in recipe's value |
| Applies to | named part only; not a geometry object |
| Inherited | no |
| Animatable | neither |
| Per-frame expressions | no |
| Forced colors | edge position |

A part's tapered sides: a length from 0 to 64px and an optional color (the part's own
when not written).

- No length: E401 (`a length`). A length above 64px: E403.

```css
tab-control::part(tab) { taper: 6px; }
```

```css
tab-control::part(tab) { taper: 80px; }
```

```text
demo/demo.theme.css:1:33: error E403 value_out_of_range (in tab-control::part(tab), taper)
```

### flare

| Field | Value |
|---|---|
| Syntax | `<length> && <color>` |
| Initial | the built-in recipe's value |
| Applies to | named part only; not a geometry object |
| Inherited | no |
| Animatable | neither |
| Per-frame expressions | no |
| Forced colors | edge position |

A part's flared foot: a length from 0 to 64px and a color, both required.

- No color: E401 (`a length and a color`).

```css
:root { chrome-highlight: #ffffff60; }
tab-control::part(tab) { flare: 4px role(chrome-highlight); }
```

```css
tab-control::part(tab) { flare: 4px; }
```

```text
demo/demo.theme.css:1:33: error E401 value_syntax: a length and a color (in tab-control::part(tab), flare)
```

## Presentation and motion

`opacity`, `scale` and `translate` are the engine's presentational properties: they
move the part's composite without baking it again, and only they (with `face` and a
primitive's animated parameters) are moved by transitions and keyframes. How transitions
and animations run is on [GUI.Forms theme language: motion](../theme-language.md#motion).

### opacity

| Field | Value |
|---|---|
| Syntax | `<number> \| <percentage>` |
| Initial | 1 |
| Applies to | control, named part, role, family; not a surface |
| Inherited | no (`inherit` is E402) |
| Animatable | transition and keyframes |
| Per-frame expressions | no (E405) |
| Forced colors | none |

A multiplier from 0 to 1 on the part's whole composite.

- Out of 0 to 1: E403. More than one value: E401.

```css
button::part(face):disabled { opacity: 40%; }
```

```css
button::part(face) { opacity: calc(var(--time-in-state) * 2); }
```

```text
demo/demo.theme.css:1:31: error E405 value_form_not_admitted: an expression that reads inputs (in button::part(face), opacity)
```

### scale

| Field | Value |
|---|---|
| Syntax | `none \| <number> \| <percentage>` |
| Initial | 1 (`none`) |
| Applies to | control, named part, role, family; not a surface or geometry object |
| Inherited | no |
| Animatable | transition and keyframes |
| Per-frame expressions | no |
| Forced colors | none |

The part drawn at this multiple of its size about its center, from 0.5 to 2, within the
overflow its control grants; its hit region and layout are unchanged.

- Two or three values (a scale on each axis): E405.
- Out of 0.5 to 2: E403.

```css
button::part(face):hover { scale: 1.02; transition: scale 90ms ease; }
```

```css
button { scale: 1.1 1.2; }
```

```text
demo/demo.theme.css:1:21: error E405 value_form_not_admitted: a scale on each axis (in button, scale)
```

### translate

| Field | Value |
|---|---|
| Syntax | `none \| <length> <length>?` |
| Initial | `0 0` (`none`) |
| Applies to | control, named part, role, family; not a surface or geometry object |
| Inherited | no |
| Animatable | transition and keyframes (no em length in keyframes) |
| Per-frame expressions | no |
| Forced colors | none |

The part drawn moved across and down, each px offset within ±32px; an em offset is
taken at the part's em.

- A percentage: E405 (`a percentage`).
- A third value: E405 (`a translation in depth`).
- An offset beyond 32px: E403.

```css
button::part(face):active { translate: 0 1px; }
```

```css
button { translate: 10%; }
```

```text
demo/demo.theme.css:1:21: error E405 value_form_not_admitted: a percentage (in button, translate)
```

### The motion properties

The `transition-` and `animation-` properties share these fields:

| Field | Value |
|---|---|
| Initial | CSS's: no transitions, `0s`, `ease`, `0s`; no animation |
| Applies to | control, named part, role, family; not a surface |
| Inherited | no (`inherit` is E402) |
| Animatable | neither |
| Per-frame expressions | no (E405) |
| Forced colors | none |

`initial` resets the lists the property sets. A list shorter than the properties
repeats, as in CSS. A rule's part runs at most 6 transitions (E407) and a transition at
most 8 states (E407).

A `<timing-function>` is one of:

| Form | Meaning |
|---|---|
| `linear`, `ease`, `ease-in-out` | the engine's linear, cubic ease and smoothstep |
| `ease-in`, `ease-out` | CSS's exact cubic Béziers |
| `step-start`, `step-end` | one step |
| `cubic-bezier(<x1>, <y1>, <x2>, <y2>)` | each x from 0 to 1 (E403 outside); each y clamped to the overshoot |
| `steps(<n> [, jump-start \| jump-end \| start \| end ]?)` | 1 to 32 steps; `jump-none` and `jump-both` are E405 |
| `follow(<time>)`, `decay(<time>)` | the engine's physical curves, paced by their own time |
| `spring(<time>, <damping>)` | damping from about 0.63 (an 8% overshoot) to 1 (critically damped); outside it E403 |

### transition

| Field | Value |
|---|---|
| Syntax | `none \| [ <property> \|\| <time> \|\| <time> \|\| <timing-function> ]#` |

A `<property>` is `opacity`, `scale`, `translate`, `face` (the cross-fade between two
faces of a primitive-drawn part), an animated number parameter of the rule's primitive
in kebab case, or a registered animatable custom property (`--name`). The first time is
the duration, the second the delay.

- `all`: E405 (`all: a transition names its property`).
- No property: E405 (`a transition names its property`).
- A name that is none of these: E405 (detail: what transitions move).
- A primitive parameter that is not animated: E402 (`an animated parameter`).
- A duration with `follow()`, `spring()` or `decay()`: E405.
- A negative duration: E403. A negative delay: E405.

```css
button::part(face):hover { scale: 1.02; transition: scale 90ms ease, opacity 120ms linear 20ms; }
```

```css
button::part(face) { transition: all 200ms; }
```

```text
demo/demo.theme.css:1:34: error E405 value_form_not_admitted: all: a transition names its property (in button::part(face), transition)
```

### transition-property

| Field | Value |
|---|---|
| Syntax | `none \| <property>#` |

A rule that writes a duration, timing or delay and no property is refused: CSS's initial
property is `all`, which the engine does not move (E405, `a transition names its
properties (transition-property)`).

```css
button::part(face):hover { transition-property: opacity, translate; transition-duration: 120ms, 80ms; }
```

```css
button::part(face) { transition-property: background-color; transition-duration: 120ms; }
```

```text
demo/demo.theme.css:1:43: error E405 value_form_not_admitted: background_color: transitions move opacity, scale, translate, face and the animated parameters of the rule's primitive (in button::part(face))
```

### transition-duration, transition-delay

| Field | Value |
|---|---|
| Syntax | `<time>#` |

`s` or `ms`. A negative duration is E403; a negative delay is E405, because the engine's
moves do not start part of the way through.

```css
button::part(face) { transition-property: opacity; transition-duration: 1s; transition-delay: 100ms; }
```

```css
button::part(face) { transition-property: opacity; transition-duration: 1s; transition-delay: -100ms; }
```

```text
demo/demo.theme.css:1:95: error E405 value_form_not_admitted (in button::part(face), transition-delay)
```

### transition-timing-function

| Field | Value |
|---|---|
| Syntax | `<timing-function>#` |

```css
button::part(face) { transition-property: scale; transition-duration: 200ms; transition-timing-function: cubic-bezier(0.2, 0, 0, 1); }
```

```css
button::part(face) { transition: scale 200ms steps(4, jump-both); }
```

```text
demo/demo.theme.css:1:55: error E405 value_form_not_admitted: jump-both (in button::part(face), transition)
```

### animation

| Field | Value |
|---|---|
| Syntax | `[ <time> \|\| <time> \|\| <timing-function> \|\| <count> \|\| normal \|\| none \|\| running \|\| [ none \| <keyframes-name> ] ]#` |

Plays a sheet's `@keyframes` ([the syntax reference](syntax.md)). Run once (`1`, the
default), each track moves `opacity`, `scale`, `translate` or an animated number
parameter of the rule's primitive. Looped (`infinite`), each track moves a number
parameter of the rule's primitive, and the loop is the rule's ambient effect, at most 30
frames a second.

- An iteration count other than `1` or `infinite`: E405.
- A direction, fill mode or play state other than `normal`, `none` and `running`: E405.
- A name no `@keyframes` defines: E411.
- `follow()`, `spring()` or `decay()`: E405.
- An animation and a transition of one property in one rule: E405.
- More than 4 keyframes between `from` and `to`: E407.
- A loop: a delay (E405); a duration not above 0s or above 60s (E403); a timing other
  than `linear`, `ease-in-out` or `steps()` (E405); a track that is not a primitive
  parameter (E405); loops of one rule with different durations, frame rates or rest
  poses (E405).
- A keyframe value in em: E405.

```css
@keyframes pop { from { scale: 0.9; } to { scale: 1; } }
button::part(face):hover { animation: pop 180ms ease-out; }
```

```css
@keyframes pop { from { scale: 0.9; } to { scale: 1; } }
button::part(face) { animation: pop 180ms 3; }
```

```text
demo/demo.theme.css:2:43: error E405 value_form_not_admitted: an iteration count other than 1 or infinite (in button::part(face), animation)
```

A loop of a primitive parameter:

```css
@keyframes breathe { from { amplitude: 0.4; } 50% { amplitude: 1; } to { amplitude: 0.4; } }
button::part(face) { primitive: bulge; animation: breathe 2s ease-in-out infinite; }
```

```css
@keyframes breathe { from { amplitude: 0.4; } to { amplitude: 1; } }
button::part(face) { primitive: bulge; animation: breathe 2s ease infinite; }
```

```text
demo/demo.theme.css:2:62: error E405 value_form_not_admitted: a looping animation's timing function: linear, ease-in-out or steps() (in button::part(face))
```

### animation-name

| Field | Value |
|---|---|
| Syntax | `[ none \| <keyframes-name> ]#` |

A name is an identifier or a string. In a list, `initial`, `inherit`, `unset` and
`default` are not names (E401); alone, `initial` resets, `inherit` is E402 and `unset`
E405.

```css
@keyframes pop { from { scale: 0.9; } to { scale: 1; } }
button::part(face):hover { animation-name: pop; animation-duration: 180ms; }
```

```css
button::part(face) { animation-name: default; }
```

```text
demo/demo.theme.css:1:38: error E401 value_syntax: default (in button::part(face), animation-name)
```

### animation-duration, animation-delay

| Field | Value |
|---|---|
| Syntax | `<time>#` |

A negative duration is E403, a negative delay E405; a looping animation takes no delay.

```css
@keyframes pop { from { scale: 0.9; } to { scale: 1; } }
button::part(face):hover { animation: pop; animation-duration: 180ms; animation-delay: 40ms; }
```

```css
@keyframes pop { from { scale: 0.9; } to { scale: 1; } }
button::part(face) { animation-name: pop; animation-duration: 2; }
```

```text
demo/demo.theme.css:2:63: error E402 value_wrong_kind: a time (in button::part(face), animation-duration)
```

### animation-timing-function

| Field | Value |
|---|---|
| Syntax | `<timing-function>#` |

No physical curve (E405); a loop takes `linear`, `ease-in-out` or `steps()` (E405).

```css
@keyframes pop { from { scale: 0.9; } to { scale: 1; } }
button::part(face):hover { animation: pop 180ms; animation-timing-function: ease-out; }
```

```css
@keyframes pop { from { scale: 0.9; } to { scale: 1; } }
button::part(face):hover { animation: pop 180ms; animation-timing-function: spring(300ms, 0.8); }
```

```text
demo/demo.theme.css:2:77: error E405 value_form_not_admitted: follow(), spring() or decay() in an animation, whose keyframes are placed in time (in button::part(face):hover)
```

### animation-iteration-count

| Field | Value |
|---|---|
| Syntax | `[ 1 \| infinite ]#` |

A negative count is E403; any other count E405.

```css
@keyframes breathe { from { amplitude: 0.4; } to { amplitude: 1; } }
button::part(face) { primitive: bulge; animation: breathe 2s linear; animation-iteration-count: infinite; }
```

```css
button::part(face) { animation-iteration-count: 2; }
```

```text
demo/demo.theme.css:1:49: error E405 value_form_not_admitted: an iteration count other than 1 or infinite (in button::part(face), animation-iteration-count)
```

### animation-direction, animation-fill-mode, animation-play-state

| Field | Value |
|---|---|
| Syntax | `normal#`, `none#`, `running#` |

Each admits its initial value alone; the other CSS keywords are E405 and a keyword of
another longhand is E406.

```css
@keyframes pop { from { scale: 0.9; } to { scale: 1; } }
button::part(face) { animation-name: pop; animation-duration: 180ms; animation-fill-mode: none; animation-direction: normal; animation-play-state: running; }
```

```css
button::part(face) { animation-play-state: paused; }
```

```text
demo/demo.theme.css:1:44: error E405 value_form_not_admitted: paused (in button::part(face), animation-play-state)
```

### animation-frame-rate

| Field | Value |
|---|---|
| Syntax | `<number>#` |

A loop's frames a second, above 0 and at most 30 (the default).

```css
@keyframes breathe { from { amplitude: 0.4; } to { amplitude: 1; } }
button::part(face) { primitive: bulge; animation: breathe 2s linear infinite; animation-frame-rate: 15; }
```

```css
button::part(face) { animation-frame-rate: 60; }
```

```text
demo/demo.theme.css:1:44: error E403 value_out_of_range (in button::part(face), animation-frame-rate)
```

### animation-rest-pose

| Field | Value |
|---|---|
| Syntax | `<time>#` |

Where a loop rests (under reduced motion), a time within the loop's duration.

```css
@keyframes breathe { from { amplitude: 0.4; } to { amplitude: 1; } }
button::part(face) { primitive: bulge; animation: breathe 2s linear infinite; animation-rest-pose: 500ms; }
```

```css
@keyframes breathe { from { amplitude: 0.4; } to { amplitude: 1; } }
button::part(face) { primitive: bulge; animation: breathe 2s linear infinite; animation-rest-pose: 3s; }
```

```text
demo/demo.theme.css:2:51: error E403 value_out_of_range: a rest pose within the loop's duration (in button::part(face))
```

## Recipe sizes

A named part's own metrics, read by the control that lays the part out and paints it, in
any of its states. They share these fields:

| Field | Value |
|---|---|
| Initial | the built-in recipe's value (the control's own length) |
| Applies to | named part only; not a geometry object. On a control or a role: W107 |
| Inherited | no |
| Animatable | neither |
| Per-frame expressions | no |
| Forced colors | none; forced colors keep each control's hit target minima |

A theme states one only to change the control's own length.
[Control-specific theme properties](../theme-control-parts.md#ribbon-groups-and-compact-commands)
lists the parts that read them.

### height, min-width, min-height, padding-inline

| Field | Value |
|---|---|
| Syntax | `<length>` |

From 0 to 512px.

```css
ribbon::part(command-face) { min-height: 22px; }
```

```css
button::part(face) { padding-inline: -2px; }
```

```text
demo/demo.theme.css:1:38: error E403 value_out_of_range (in button::part(face), padding-inline)
```

```css
button { height: 24px; }
```

```text
demo/demo.theme.css:1:10: warning W107 property_not_admitted: height (in button, height)
```

### gap

| Field | Value |
|---|---|
| Syntax | `<length>` |

From -64px (overlapping the pieces it separates) to 512px. This is a part's own gap;
the gap between a panel's children is the form's, and `--row-gap` and `--column-gap`
are W107.

```css
button::part(label) { gap: -2px; }
```

```css
button::part(label) { gap: -80px; }
```

```text
demo/demo.theme.css:1:28: error E403 value_out_of_range (in button::part(label), gap)
```

### margin-top, margin-bottom

| Field | Value |
|---|---|
| Syntax | `<length>` |

From -64px to 64px: negative runs the part into its neighbor. `margin` and the other
margin properties are W107.

```css
group-box::part(caption) { margin-top: -4px; margin-bottom: 2px; }
```

```css
group-box::part(caption) { margin-top: 70px; }
```

```text
demo/demo.theme.css:1:40: error E403 value_out_of_range (in group-box::part(caption), margin-top)
```

## Control-specific properties

Properties a few controls read
([Control-specific theme properties](../theme-control-parts.md)). Each is a recipe
field: initial is the built-in recipe's value (the control's stock value), none is
inherited, animatable or takes a per-frame expression.

### stroke-width

| Field | Value |
|---|---|
| Syntax | `<line-width>` |
| Applies to | control, named part, family; not a role or a geometry object |

An `arc` part's thickness and a `needle` part's width at its hub, or a canvas line's
width (the node canvas reads it from its named parts); 0 to 32px.

```css
radial-gauge::part(value-arc) { stroke-width: 6px; }
```

```css
radial-gauge::part(value-arc) { stroke-width: 40px; }
```

```text
demo/demo.theme.css:1:47: error E403 value_out_of_range (in radial-gauge::part(value-arc), stroke-width)
```

### needle-shape

| Field | Value |
|---|---|
| Syntax | `line \| tapered \| dot` |
| Applies to | control, named part, family; not a role |

```css
radial-gauge::part(needle) { needle-shape: tapered; }
```

```css
radial-gauge::part(needle) { needle-shape: arrow; }
```

```text
demo/demo.theme.css:1:44: error E406 keyword_unknown: arrow (in radial-gauge::part(needle), needle-shape)
```

### scrim-color

| Field | Value |
|---|---|
| Syntax | `<color>` |
| Applies to | control, named part, family; not a role |
| Forced colors | fill position |

What a `scrim` part dims the content behind it with; its alpha is the opacity.

```css
modal-layer::part(scrim) { scrim-color: #00000066; }
```

```css
modal-layer::part(scrim) { scrim-color: 40%; }
```

```text
demo/demo.theme.css:1:41: error E402 value_wrong_kind: a color (in modal-layer::part(scrim), scrim-color)
```

### ring-style

| Field | Value |
|---|---|
| Syntax | `dots \| arc` |
| Applies to | control, family; not a part or a role |

How a progress ring whose own style is `theme` draws its ring.

```css
progress-ring { ring-style: arc; }
```

```css
progress-ring::part(value-arc) { ring-style: arc; }
```

```text
demo/demo.theme.css:1:34: warning W107 property_not_admitted: ring-style on a part or a role (in progress-ring::part(value-arc), ring-style)
```

### Progress stripes

The `stripe-` properties are part fields: named part only (`progress-bar::part(fill)`),
W107 on a control or a role. The bands are clipped to the fill and follow its direction.

### stripe-pitch

Syntax `auto | <length>`: `auto` is the fill's inner thickness; a length lies from 4px to
64px.

```css
progress-bar::part(fill) { stripe-pitch: 12px; stripe-ratio: 0.4; stripe-angle: 45deg; }
```

```css
progress-bar::part(fill) { stripe-pitch: 2px; }
```

```text
demo/demo.theme.css:1:42: error E403 value_out_of_range (in progress-bar::part(fill), stripe-pitch)
```

### stripe-ratio

Syntax `<number>`, from 0.1 to 0.9: the pale band's share of the pitch. A percentage is
E402.

```css
progress-bar::part(fill) { stripe-ratio: 40%; }
```

```text
demo/demo.theme.css:1:42: error E402 value_wrong_kind: a number (in progress-bar::part(fill), stripe-ratio)
```

### stripe-angle

Syntax `<angle>`, from 15deg to 75deg.

```css
progress-bar::part(fill) { stripe-angle: 90deg; }
```

```text
demo/demo.theme.css:1:42: error E403 value_out_of_range (in progress-bar::part(fill), stripe-angle)
```

### stripe-lean, stripe-direction

Syntax `forward | backward`: which way each band leans, and which way the bands travel.

```css
progress-bar::part(fill) { stripe-lean: forward; stripe-direction: backward; stripe-speed: 1.2; }
```

```css
progress-bar::part(fill) { stripe-lean: left; }
```

```text
demo/demo.theme.css:1:41: error E406 keyword_unknown: left (in progress-bar::part(fill), stripe-lean)
```

### stripe-speed

Syntax `<number>`, 0 to 3 pitches a second, on the motion clock.

```css
progress-bar::part(fill) { stripe-speed: 4; }
```

```text
demo/demo.theme.css:1:42: error E403 value_out_of_range (in progress-bar::part(fill), stripe-speed)
```

### stripe-color, stripe-ground

Syntax `<color>`: the pale band's color, and a color painted under the bands. Opacity is
not enforced: a translucent ground is drawn as written.
Both lie at the fill position.

```css
progress-bar::part(fill) { stripe-color: #ffffff59; stripe-ground: #2a7ad5; }
```

```css
progress-bar::part(fill) { stripe-color: none; }
```

```text
demo/demo.theme.css:1:42: error E402 value_wrong_kind: a color (in progress-bar::part(fill), stripe-color)
```

### stripe-gloss

Syntax `auto | none`: a gloss over a painted ground, or none.

```css
progress-bar::part(fill) { stripe-gloss: none; }
```

```css
progress-bar::part(fill) { stripe-gloss: matte; }
```

```text
demo/demo.theme.css:1:42: error E406 keyword_unknown: matte (in progress-bar::part(fill), stripe-gloss)
```

### stripe-reduced-motion

Syntax `still | none`: under reduced motion the bands hold still, or are hidden.

```css
progress-bar::part(fill) { stripe-reduced-motion: none; }
```

```css
progress-bar::part(fill) { stripe-reduced-motion: hide; }
```

```text
demo/demo.theme.css:1:51: error E406 keyword_unknown: hide (in progress-bar::part(fill), stripe-reduced-motion)
```

### The node canvas

`fill-color`, `stroke-color`, `stroke-dash`, `halo`, `corner-radius`, `grid-spacing`,
`grid-band`, `background-texture`, `flow`, `flow-speed`, `flow-spacing` and the canvas's
`stroke-width` are part fields of a named part of `node-canvas`
([the parts that read each](../theme-control-parts.md#the-node-canvas)): W107 on the
control or a role. Where a theme derives its dark variant, each canvas color is mapped
by what it paints.

```css
node-canvas { fill-color: #fbfbfd; }
```

```text
demo/demo.theme.css:1:15: warning W107 property_not_admitted: fill-color (in node-canvas, fill-color)
```

### fill-color, stroke-color

Syntax `<color>`: an area's color (fill position) and its line's (edge position, W201 for
a literal).

```css
:root { dark-line: #7a8699; }
node-canvas::part(node) { fill-color: #fbfbfd; stroke-color: role(dark-line); stroke-width: 1px; corner-radius: 6px; }
```

```css
node-canvas::part(node) { fill-color: 6px; }
```

```text
demo/demo.theme.css:1:39: error E402 value_wrong_kind: a color (in node-canvas::part(node), fill-color)
```

### stroke-dash

Syntax `none | <length> <length>`: the dash and the gap, each 0 or 1px to 64px; a gap of 0
draws solid, and a dash of 0 with a gap is refused.

```css
node-canvas::part(marquee) { stroke-dash: 4px 3px; }
```

```css
node-canvas::part(marquee) { stroke-dash: 0 3px; }
```

```text
demo/demo.theme.css:1:43: error E403 value_out_of_range: a dash of 0 draws nothing (in node-canvas::part(marquee), stroke-dash)
```

### halo

Syntax `none | <length> && <color>`: a wider stroke under a link, its width 0 to 16px;
both are required. The color lies at the edge position.

```css
:root { focus: #2060c040; }
node-canvas::part(link):state(selected) { halo: 4px role(focus); }
```

```css
node-canvas::part(link) { halo: 4px; }
```

```text
demo/demo.theme.css:1:33: error E401 value_syntax: none or a width and a color (in node-canvas::part(link), halo)
```

### corner-radius

Syntax `<length>`, 0 to 64px. It is the canvas part's radius; a primitive's
`corner-radius` parameter is not reached by this name
([the primitives reference](primitives.md#parameters-that-share-a-propertys-name)).

```css
node-canvas::part(node) { corner-radius: 80px; }
```

```text
demo/demo.theme.css:1:42: error E403 value_out_of_range (in node-canvas::part(node), corner-radius)
```

### grid-spacing, grid-band

Syntax `<length>`: the minor grid's spacing at zoom 1, 2px to 512px; the smallest minor
spacing on screen, 2px to 128px.

```css
node-canvas::part(region) { grid-spacing: 16px; grid-band: 6px; }
```

```css
node-canvas::part(region) { grid-spacing: 1px; }
```

```text
demo/demo.theme.css:1:43: error E403 value_out_of_range (in node-canvas::part(region), grid-spacing)
```

### background-texture

Syntax `none | [ [ procedural(<kind>, <seed>, <tile>, <strength>) | <finish> ] multiply <percentage> ]{1,3}`
(comma-separated, bottom first). `<kind>` is a `pattern()` name; the seed a whole number
from 0 to 4294967295; the tile 2px to 96px; the strength 0 to 1. A `finish()` is written
as in a fill, any finish but a glint. The contrast is 0% to 3%. In dark the layers are
screened. `procedural()` is known to this property alone.

- More than three layers or a contrast above 3%: E403.
- A glint: E402 (`a finish other than a glint`).
- A blend other than `multiply`: E406.

```css
node-canvas::part(region) { background-texture: procedural(paper-fibre, 7, 64px, 0.8) multiply 2%; }
```

```css
node-canvas::part(region) { background-texture: procedural(paper-fibre, 7, 64px, 0.8) multiply 5%; }
```

```text
demo/demo.theme.css:1:96: error E403 value_out_of_range (in node-canvas::part(region), background-texture)
```

### flow

Syntax `none | dots | dashes`: marks moving along a link at rest.

```css
node-canvas::part(link) { flow: dots; flow-speed: 48; flow-spacing: 16px; }
```

```css
node-canvas::part(link) { flow: beads; }
```

```text
demo/demo.theme.css:1:33: error E406 keyword_unknown: beads (in node-canvas::part(link), flow)
```

### flow-speed, flow-spacing

`flow-speed` is a plain `<number>`, 0 to 512 world units a second; `flow-spacing` a
`<length>`, 4px to 128px.

```css
node-canvas::part(link) { flow-speed: 48px; }
```

```text
demo/demo.theme.css:1:39: error E402 value_wrong_kind: a number (in node-canvas::part(link), flow-speed)
```

## Surfaces

A surface rule selects `window` or `popup`, with the surface root's classes and stable
ID and no control type, part, role or state
([Theme rules for windows and popups](../theme-surfaces.md)). It holds these properties
alone: any other is W107 (`<property> on a window or popup`). None is inherited or
animatable, none takes a per-frame expression, and none is admitted in `@keyframes`.

### backdrop, backdrop-filter

| Field | Value |
|---|---|
| Syntax | `none \| [ blur(<length>) \| saturate(<number-percentage>) \| tint(<color> [ / <number-percentage> ]?) ]{1,8}` |
| Initial | `none` |
| Applies to | surface rule (`window`, `popup`); every selector of the rule |
| Forced colors | a role color in `tint()` follows forced high contrast |

The chain of operations over what lies beneath the surface, in order. The two names set
one chain, so the later of them in a rule wins. A blur is 0 to 32px, at most one; a
saturation 0 to 4; a tint's alpha 0 to 1 scales the color's own. A `role(<pair>)` in
`tint()` gives its background.

- In a rule with any selector that is not a surface: W110 (`backdrop_not_on_window`).
- A second `blur()`, a ninth operation, an amount out of range: E403.
- `brightness()`, `contrast()`, `drop-shadow()`, `grayscale()`, `hue-rotate()`,
  `invert()`, `opacity()`, `sepia()`, `url()`: E405.
- Another function or value: E402 (`blur(), saturate() or tint()`).
- `inherit`, `unset`, `revert`: E405.

```css
:root { ink-on-paper: #182d42 on #ffffff; }
window { backdrop: blur(12px) saturate(140%) tint(role(ink-on-paper) / 0.6); }
```

```css
popup { backdrop-filter: blur(8px) brightness(1.2); }
```

```text
demo/demo.theme.css:1:36: error E405 value_form_not_admitted: brightness (in popup, backdrop-filter)
```

### band-width

| Field | Value |
|---|---|
| Syntax | `<length>` (px or a unitless 0) |
| Initial | not set: the window's own width |
| Applies to | `window` rule only; every selector of the rule |

The window band's width, 0 to 32px; the window's own width wins, and the band is snapped
to whole device pixels. Each band property is taken from the last matching rule that
sets it.

- In any other rule, `popup` included: W111 (`band_not_on_window`).
- Out of range: E403. An em length or other kind: E402.
- A CSS-wide keyword, `initial` included, a second value or an expression that reads
  inputs: E405. A constant expression folds and is admitted.

```css
window { band-width: 2px; band-lit-color: #c0392b; band-effect: flash; }
```

```css
popup { band-width: 2px; }
```

```text
demo/demo.theme.css:1:9: warning W111 band_not_on_window: band-width (in popup, band-width)
```

### band-color, band-lit-color

| Field | Value |
|---|---|
| Syntax | `<color>` |
| Initial | not set: transparent at rest; lit, the window's focus-ring color |
| Applies to | `window` rule only |
| Forced colors | forced high contrast draws the band in the palette's focus color, steady |

A color literal (`#rrggbb`, `rgb()` and the other functions), a named color keyword
(`red`, `transparent`) or a role; anything else is E402 (`a color`).

```css
:root { focus: #2060c0; }
window { band-color: #00000000; band-lit-color: role(focus); }
```

```css
window { band-lit-color: red; }
```

```css
window { band-lit-color: 2px; }
```

```text
demo/demo.theme.css:1:26: error E402 value_wrong_kind: a color (in window, band-lit-color)
```

### band-effect

| Field | Value |
|---|---|
| Syntax | `none \| flash` |
| Initial | not set: `none` |
| Applies to | `window` rule only |

A lit band flashes, at most twice a second; reduced motion holds the lit color.

```css
window { band-effect: flash; }
```

```css
window { band-effect: pulse; }
```

```text
demo/demo.theme.css:1:23: error E402 value_wrong_kind: none or flash (in window, band-effect)
```

## Primitives and effects

### primitive

| Field | Value |
|---|---|
| Syntax | `<primitive-name> \| built-in \| initial` |
| Initial | `built-in` |
| Applies to | control, named part, role, family; on a surface rule W107 (`primitive on a window or popup`): no primitive of a sheet's draws a surface |
| Inherited | no (`inherit` is E402) |
| Animatable | neither |
| Per-frame expressions | no |

Selects the drawing primitive of the rule; its parameters are declarations of the same
rule. [The primitives reference](primitives.md) has the rules and every primitive.

- An unknown name: W102, and the rule's parameters are dropped with it.
- On a role the primitive does not paint, or a part whose role it does not paint: E402.

```css
button::part(face) { primitive: bulge; amplitude: 0.6; light-colour: #ffffff; }
```

```css
button::part(face) { primitive: emboss; }
```

```text
demo/demo.theme.css:1:33: warning W102 unknown_primitive: emboss (in button::part(face), primitive)
```

### effect

| Field | Value |
|---|---|
| Syntax | `none \| <effect-name>` |
| Initial | `none` |
| Applies to | control, named part, role, family; not a surface |
| Inherited | no (`inherit` is E402) |
| Animatable | neither |
| Per-frame expressions | no |

A registered effect program in kebab case. The built-in effects are `progress-stripes`,
`progress-pulse`, `progress-laser`, `progress-woven-stripes`, `progress-bubbles`,
`scope-sweep`, `link-flow`, `drop-pulse` and `scrub-glow`
([Theme light maps, generators and effects](../theme-light-maps.md#effects)).

- A name the registry does not hold: E417.
- A name not in kebab case: E406.
- A second name: E405 (`effect takes one effect's name alone`).

```css
:root { on-accent-on-accent: #ffffff on #255fa6; }
progress-bar::part(fill) { effect: progress-woven-stripes; effect-primary: role(on-accent-on-accent background); effect-secondary: role(on-accent-on-accent foreground); }
```

```css
button { effect: no-such-effect; }
```

```text
demo/demo.theme.css:1:18: error E417 effect_unknown: no-such-effect (in button, effect)
```

### effect-primary, effect-secondary

| Field | Value |
|---|---|
| Syntax | `role(<role>)` |
| Initial | the effect's own |
| Applies to | as `effect` |
| Forced colors | the role follows forced high contrast |

The effect's two colors, each one color role, never a literal; `role(<pair>)` gives the
pair's foreground.

- A literal, `initial` or `inherit`: E402 (`a color role, role(<name>)`).

```css
progress-bar::part(fill) { effect-primary: #2060c0; }
```

```text
demo/demo.theme.css:1:44: error E402 value_wrong_kind: a color role, role(<name>) (in progress-bar::part(fill), effect-primary)
```

### layer

| Field | Value |
|---|---|
| Syntax | `back \| surface \| raised \| overlay \| ink \| accent` |
| Initial | not set |
| Applies to | a rule of `:family()` selectors alone |
| Inherited | no |
| Animatable | neither |
| Per-frame expressions | no |

A family's layer of depth, recorded for the sheet's depth checks
([Theme depth checks](../theme-depth-checks.md)); it sets no field of any part.

- In any other rule: W107 (`layer outside a rule of :family() alone`).
- Another word: E406. Not one word: E402.

```css
:family(card) { layer: raised; }
```

```css
:family(card) { layer: floating; }
```

```text
demo/demo.theme.css:1:24: error E406 keyword_unknown: floating (in :family(card), layer)
```

## See also

- [The primitives reference](primitives.md)
- [The values reference](values.md)
- [The diagnostics reference](diagnostics.md)
- [Theme properties](../theme-properties.md)
