(theme-reference-primitives)=
# GUI.Forms theme primitives reference

A primitive is the engine kernel that paints a part's raster. A theme rule selects one
with the `primitive` property, and the primitive's parameters are declarations in the
same rule. This page gives the rules for selecting a primitive and writing its
parameters, then every built-in primitive with its parameters. The parameter tables are
the registered declarations: the primitive sources in
`src/core/engine/primitives/` and the `engine.primitives` list of
{src}`manifests/control-schema.json` give the same names, kinds, ranges, defaults and
choices. The other properties are on [the properties reference](properties.md).

## Selecting a primitive

```text
primitive: <primitive-name> | built-in | initial
```

| Written | Selects |
|---|---|
| a primitive's name, in kebab case (`pill-plate`) | that primitive |
| `built-in` or `initial` | the built-in recipe: the control's own drawing |
| no `primitive` declaration at all, not even a dropped one, in a rule that sets material fields (`background`, `border`, `box-shadow` and the rest) | the `material` primitive |
| nothing, in a rule with no material field | nothing: the rule leaves the part's primitive to other rules |

The last usable `primitive` declaration of a rule selects. The registry holds the 18
primitives below; a program can register its own
([Custom controls](../custom-controls.md#declarations-tools-can-read)).

| Refused | Code |
|---|---|
| a name the registry does not have | W102 `unknown_primitive`; the rule's parameters are dropped with it, without a warning each (a name from a left-out CSS family, such as `width`, is still W107); the rule's material fields select no `material` primitive |
| a primitive that declares no cost bound, or more than 512 operations per device pixel | W109 `primitive_cost_unbounded`, W108 `primitive_over_budget`; dropped as an unknown one is |
| a primitive that does not paint the role a `::role()` selector names | E402 `the primitive does not paint the role <role>` |
| a primitive that does not paint the role of the part a `::part()` selector names, as the type's anatomy declares it | E402 `the primitive does not paint the part <part>'s role <role>` |
| `inherit` | E402 |
| `unset`, `revert`, `revert-layer` | E405 |
| more than one word | E402 `a primitive's name` |

The role check reads both selectors: a `::role()` names its role, and a `::part()` names
a part whose role the type's anatomy declares. A part the anatomy does not list (an item
part) is left to the cascade.

```css
lcd-pane::role(trace) { primitive: lcd-film; }
```

```text
demo/demo.theme.css:1:36: error E402 value_wrong_kind: the primitive does not paint the role trace (in lcd-pane::role(trace), primitive)
```

```css
button::part(label) { primitive: bulge; }
```

```text
demo/demo.theme.css:1:34: error E402 value_wrong_kind: the primitive does not paint the part label's role label (in button::part(label), primitive)
```

```css
button::part(face) { primitive: emboss; depth: 2; }
```

```text
demo/demo.theme.css:1:33: warning W102 unknown_primitive: emboss (in button::part(face), primitive)
```

A dropped primitive also keeps the rule's material fields from selecting `material`:

```css
button::part(face) { primitive: emboss; background: #ffffff; }
```

```text
demo/demo.theme.css:1:33: warning W102 unknown_primitive: emboss (in button::part(face), primitive)
```

## Writing parameters

A parameter is written under its registered name in kebab case: the registered name's
`_` becomes `-` (`light_colour` is written `light-colour`). The names keep the code's
spelling, so a color parameter is `-colour`, never `-color`. A name written with `_` is
no parameter's.

| Written | Result |
|---|---|
| a parameter of the primitive the rule selects | the parameter's value for the rule |
| a parameter name in a rule that selects no primitive, or the built-in recipe | W101 `unknown_property`, dropped |
| a parameter of a dropped (unknown) primitive | dropped, without a warning |
| a parameter name in snake case, or a misspelling (`light-color`) | W101, dropped |

```css
lcd-pane::part(dots) { pitch: 2; }
```

```text
demo/demo.theme.css:1:24: warning W101 unknown_property: pitch (in lcd-pane::part(dots), pitch)
```

```css
button::part(face) { primitive: bulge; light_colour: #ffffff; }
```

```text
demo/demo.theme.css:1:40: warning W101 unknown_property: light_colour (in button::part(face), light_colour)
```

A parameter's name may fall in a CSS family the language leaves out: `width` (sheen),
`margin-x`, `margin-y` and `font-dots` (lcd-ink) are parameters in a rule that selects
their primitive, and W107 in any other rule.

### Parameters that share a property's name

A parameter the selected primitive declares is the primitive's, whatever else its name
names. `border` and `corner-radius` of `pill-plate`, `gold-plate` and `inset-well` are
those primitives' color and number parameters in a rule that selects them, and the
material's `border` shorthand and the node canvas's `corner-radius` field in any other
rule:

```css
check-box::part(well) { primitive: inset-well; corner-radius: 3; border: #94acc8; }
```

The material's shorthand is no parameter there:

```css
check-box::part(well) { primitive: inset-well; border: 1px solid red; }
```

```text
demo/demo.theme.css:1:57: error E401 value_syntax: one value (in check-box::part(well), border)
```

### Parameter values

| Kind | Written | Refused |
|---|---|---|
| number | a plain number or a px length within the range; an em length, held within the range at the part's em; a `dpx` length, a whole number from 1 to 64; an expression (`calc()`, `clamp()`, `mix()`, `state()`, `param()`, the engine inputs) of unit none or px; an em or `dpx` value is not range-checked when the sheet compiles | out of range E403; an expression whose units do not agree E402 (the engine inputs carry units: `calc(1 + var(--pointer-x))` is `number and px`); another unit E402 (`a number or a length`); a `dpx` length that is not whole or out of 1 to 64 E403; `param()` of a parameter that is not a number E402 |
| color | a color, a single role, `role(<pair> foreground)` or `role(<pair> background)`, or a named color | a pair without its side E405; anything else E402 (`a color`) |
| choice | one of the choices, in kebab case | another word E406 (W302 in a sheet that declares a newer engine); a value that is not a word E402 (`a keyword`) |
| any | `initial`, the parameter's default | `inherit` E402; `unset`, `revert`, `revert-layer` E405; a second value E401 (`one value`); an unknown function W103 |

A number parameter is the one place an expression that reads an engine input is
evaluated per frame. An `!important` parameter needs an `!important` `primitive` in the
same rule: a parameter of a primitive selected without it is E405.

```css
button::part(face) { primitive: bulge; amplitude: mix(0.4, 1, state(hot)); }
```

```css
button::part(face) { primitive: bulge; amplitude: 1.5; }
```

```text
demo/demo.theme.css:1:51: error E403 value_out_of_range: 1.5 (in button::part(face), amplitude)
```

```css
button::part(face) { primitive: bulge; amplitude: 0.5 !important; }
```

```text
demo/demo.theme.css:1:40: error E405 value_form_not_admitted: !important on a parameter of a primitive selected without it (in button::part(face), amplitude)
```

```css
button::part(face) { primitive: bulge !important; amplitude: 0.5 !important; }
```

### Motion

A transition moves a number parameter declared animated: `amplitude` of `bulge` and
`dithered-bulge` is the only one. `@keyframes` run once move animated parameters; a
looping animation moves any number parameter of the rule's primitive
([the properties reference](properties.md#animation)).

```css
button::part(face) { primitive: bulge; transition: exponent 120ms ease; }
```

```text
demo/demo.theme.css:1:52: error E402 value_wrong_kind: an animated parameter (in button::part(face))
```

### Budgets

The compiler admits a primitive whose declared cost is at most 512 operations per
device pixel. A primitive that declares an animated parameter (`bulge`, `dithered-bulge`)
is also held to 4,000,000 operations per raster: its device pixels, outsets included,
times its cost per device pixel, plus its fixed cost. A part past it is drawn by the
built-in recipe. A looping light map is not held to it. Each section gives the
primitive's declared cost per device pixel, its fixed cost, and the cost of its
preparation per device pixel (the work done once per geometry); and its outsets, the
logical units it may draw outside the part's box on each side.

### shape

`pill-plate`, `gold-plate`, `inset-well` and `material` take a `shape`, the outline of the
part's box:

| Choice | Outline |
|---|---|
| `rounded-rectangle` | the box with all four corners rounded by the shape's radius, clamped to half the shorter side (the default) |
| `pill` | both ends of the long axis rounded by half the shorter side |
| `circle` | the circle inscribed in the box, centered |
| `cap-start` | only the start of the long axis (left, or top for an upright box) rounded by half the shorter side |
| `cap-end` | only the end of the long axis rounded by half the shorter side |

```css
button::part(face) { primitive: pill-plate; shape: rounded_rectangle; }
```

```text
demo/demo.theme.css:1:52: error E406 keyword_unknown: rounded_rectangle (in button::part(face), shape)
```

## The primitives

| Primitive | Roles | Per device pixel | Engine |
|---|---|---|---|
| [`material`](#material) | region, face, actuator, well, track, thumb, chip, plot, selection | 512 | 0.2 |
| [`bulge`](#bulge) | face | 320 | 0.1 |
| [`dithered-bulge`](#dithered-bulge) | face, actuator, selection | 90 | 0.1 |
| [`dithered-plate`](#dithered-plate) | face, actuator, selection | 90 | 0.3 |
| [`pill-plate`](#pill-plate) | face, actuator, thumb, chip | 256 | 0.2 |
| [`gold-plate`](#gold-plate) | face, actuator, chip | 192 | 0.2 |
| [`inset-well`](#inset-well) | well, track, plot | 160 | 0.2 |
| [`etched-divider`](#etched-divider) | divider, graticule, axis, tick, grid-major, grid-minor, crosshair | 32 | 0.2 |
| [`seam-line`](#seam-line) | seam | 16 | 0.2 |
| [`grip`](#grip) | grip | 16 | 0.2 |
| [`overlay-shadow`](#overlay-shadow) | shadow | 512 | 0.2 |
| [`sheen`](#sheen) | sheen | 16 | 0.2 |
| [`glass`](#glass) | region, face, well, plot | 48 | 0.2 |
| [`light-map`](#light-map) | region, face, well, actuator, thumb | 512 | 0.3 |
| [`lcd-film`](#lcd-film) | plot, well, face | 160 | 0.3 |
| [`lcd-ink`](#lcd-ink) | trace, graticule | 96 | 0.3 |
| [`lcd-glass`](#lcd-glass) | sheen | 160 | 0.3 |
| [`lcd-needle`](#lcd-needle) | indicator | 400 | 0.3 |

The engine column is the engine version the primitive's descriptor declares. The states
each primitive reads are the state names of [the selectors reference](selectors.md).

### material

The CSS material: fills, borders, radii, shadows, glows, keylines, filters, masks,
reflection, seat, finish, transform and clip path, as the material properties set them
([the properties reference](properties.md)). A rule of material properties and no
`primitive` selects it. `recipe` names the recipe whose material is the floor under the
rule's fields; `family`, the default, is the part's own family's. `recipe` and `shape`
need `primitive: material` written in the rule: without it they are W101.

| Field | Value |
|---|---|
| Roles | region, face, actuator, well, track, thumb, chip, plot, selection |
| States read | `hot`, `pressed`, `captured`, `selected`, `checked`, `current`, `open`, `active-tool`, `focus-visible`, `preselect`, `disabled`, `unavailable` |
| Cost | 512 per device pixel, 64 fixed, no preparation; the real bake is bounded by its effort |
| Outsets | 8 on each side |

| Parameter | Kind | Range | Default | Animated | Choices |
|---|---|---|---|---|---|
| `recipe` | choice |  | `family` | no | `window`, `panel`, `card`, `button`, `accent-button`, `command-button`, `choice`, `editor`, `menu-item`, `selection`, `progress`, `tool-tip`, `link`, `visited-link`, `notice`, `badge`, `popup`, `family` |
| `shape` | choice |  | `rounded-rectangle` | no | `rounded-rectangle`, `pill`, `circle`, `cap-start`, `cap-end` |

```css
button::part(face) { primitive: material; recipe: accent-button; shape: pill; background: linear-gradient(#3b7ddd, #255fa6); }
```

```css
button::part(face) { primitive: material; recipe: dialog; }
```

```text
demo/demo.theme.css:1:51: error E406 keyword_unknown: dialog (in button::part(face), recipe)
```

```css
button::part(face) { shape: pill; }
```

```text
demo/demo.theme.css:1:22: warning W101 unknown_property: shape (in button::part(face), shape)
```

### bulge

A smooth swelling of the plane: a lit slope toward the upper-left light, a shaded slope
away from it and a faint crown, with no edge. `pressed` turns it into a dent;
`active-tool`, or `gold` at 0.5 or more, draws it in gold. `amplitude` scales the relief,
from the flat plane at 0 to the full bulge at 1, and is animated.

| Field | Value |
|---|---|
| Roles | face |
| States read | `pressed`, `active-tool` |
| Cost | 320 per device pixel, 64 fixed, no preparation |
| Outsets | none |

| Parameter | Kind | Range | Default | Animated | Choices |
|---|---|---|---|---|---|
| `amplitude` | number | 0 to 1 | 1 | yes |  |
| `exponent` | number | 1 to 8 | 2.2 | no |  |
| `light-colour` | color |  | `#ffffffff` | no |  |
| `light-peak` | number | 0 to 1 | 0.55 | no |  |
| `shade-colour` | color |  | `#375a96ff` | no |  |
| `shade-peak` | number | 0 to 1 | 0.22 | no |  |
| `crown-colour` | color |  | `#ffffffff` | no |  |
| `crown-peak` | number | 0 to 1 | 0.12 | no |  |
| `gold-light-colour` | color |  | `#fffae1ff` | no |  |
| `gold-light-peak` | number | 0 to 1 | 0.7 | no |  |
| `gold-shade-colour` | color |  | `#be8219ff` | no |  |
| `gold-shade-peak` | number | 0 to 1 | 0.3 | no |  |
| `gold-crown-colour` | color |  | `#ffd66eff` | no |  |
| `gold-crown-peak` | number | 0 to 1 | 0.45 | no |  |
| `gold` | number | 0 to 1 | 0 | no |  |

```css
button::part(face):active { primitive: bulge; amplitude: 0.8; exponent: 2.4; shade-colour: #375a96; }
```

### dithered-bulge

The bulge drawn as a lattice of dots, three lit steps, three shaded steps and a crown, so
it reads on a flat ground at any scale. Its gold form adds a plate (`gold-plate-top`,
`gold-plate-bottom`, `gold-plate-border`).

| Field | Value |
|---|---|
| Roles | face, actuator, selection |
| States read | `pressed`, `active-tool` |
| Cost | 90 per device pixel, 64 fixed, 250 per device pixel of preparation |
| Outsets | none |

| Parameter | Kind | Range | Default | Animated | Choices |
|---|---|---|---|---|---|
| `amplitude` | number | 0 to 1 | 1 | yes |  |
| `exponent` | number | 1 to 8 | 2.2 | no |  |
| `lit-1` | color |  | `#ecf4feff` | no |  |
| `lit-2` | color |  | `#f6faffff` | no |  |
| `lit-3` | color |  | `#ffffffff` | no |  |
| `shaded-1` | color |  | `#b0c6e8ff` | no |  |
| `shaded-2` | color |  | `#84a2d4ff` | no |  |
| `shaded-3` | color |  | `#587abaff` | no |  |
| `lit-gain` | number | 0 to 4 | 1 | no |  |
| `shade-gain` | number | 0 to 4 | 0.85 | no |  |
| `crown-gain` | number | 0 to 4 | 0.25 | no |  |
| `gold-lit-1` | color |  | `#ffeab0ff` | no |  |
| `gold-lit-2` | color |  | `#fff4d4ff` | no |  |
| `gold-lit-3` | color |  | `#fffcf0ff` | no |  |
| `gold-body-1` | color |  | `#facd68ff` | no |  |
| `gold-body-2` | color |  | `#ffdc8cff` | no |  |
| `gold-body-3` | color |  | `#ffe8b2ff` | no |  |
| `gold-shaded-1` | color |  | `#e8ac3eff` | no |  |
| `gold-shaded-2` | color |  | `#ce8e28ff` | no |  |
| `gold-shaded-3` | color |  | `#aa7018ff` | no |  |
| `gold` | number | 0 to 1 | 0 | no |  |
| `gold-plate-top` | color |  | `#ffedbaff` | no |  |
| `gold-plate-bottom` | color |  | `#ffcf66ff` | no |  |
| `gold-plate-border` | color |  | `#c49332ff` | no |  |

```css
button::part(face):active { primitive: dithered-bulge; amplitude: 0.7; lit-gain: 1.2; shade-gain: 0.9; }
```

### dithered-plate

A standing plate with the dithered bulge's dot lattice at full relief: a gradient from
`plate-top` to `plate-bottom` with a `plate-border` keyline, and pressed faces. Its
amplitude is fixed; `plate-backing` below 0.5 leaves out the plate, its border and the
middle set of dots ([Theme fills and gradients](../theme-fills.md#dithered-plates)).

| Field | Value |
|---|---|
| Roles | face, actuator, selection |
| States read | `pressed` |
| Cost | 90 per device pixel, 64 fixed, 250 per device pixel of preparation |
| Outsets | none |

| Parameter | Kind | Range | Default | Animated | Choices |
|---|---|---|---|---|---|
| `plate-top` | color |  | `#ffedbaff` | no |  |
| `plate-bottom` | color |  | `#ffcf66ff` | no |  |
| `plate-border` | color |  | `#c49332ff` | no |  |
| `plate-pressed-top` | color |  | `#f6c15bff` | no |  |
| `plate-pressed-bottom` | color |  | `#ffe297ff` | no |  |
| `lit-1` | color |  | `#ffeab0ff` | no |  |
| `lit-2` | color |  | `#fff4d4ff` | no |  |
| `lit-3` | color |  | `#fffcf0ff` | no |  |
| `body-1` | color |  | `#facd68ff` | no |  |
| `body-2` | color |  | `#ffdc8cff` | no |  |
| `body-3` | color |  | `#ffe8b2ff` | no |  |
| `shaded-1` | color |  | `#e8ac3eff` | no |  |
| `shaded-2` | color |  | `#ce8e28ff` | no |  |
| `shaded-3` | color |  | `#aa7018ff` | no |  |
| `plate-backing` | number | 0 to 1 | 1 | no |  |

```css
ribbon::part(command-face):checked { primitive: dithered-plate; plate-backing: 1; }
```

### pill-plate

A plate of the relief set: a face gradient, a border, an upper and a lower line and a
contact shadow, with hot, pressed and disabled faces, and a `perimeter` ring drawn in
the `preselect` state unless the part is disabled. `text-padding` is the text slot's
inset.

| Field | Value |
|---|---|
| Roles | face, actuator, thumb, chip |
| States read | `hot`, `pressed`, `disabled`, `preselect` |
| Cost | 256 per device pixel, 64 fixed, no preparation |
| Outsets | none |

| Parameter | Kind | Range | Default | Animated | Choices |
|---|---|---|---|---|---|
| `shape` | choice |  | `rounded-rectangle` | no | `rounded-rectangle`, `pill`, `circle`, `cap-start`, `cap-end` |
| `corner-radius` | number | 0 to 64 | 3 | no |  |
| `face-top` | color |  | `#d2e4fbff` | no |  |
| `face-bottom` | color |  | `#a3c1ecff` | no |  |
| `border` | color |  | `#6384b2ff` | no |  |
| `upper-line` | color |  | `#ffffffe6` | no |  |
| `lower-line` | color |  | `#31568687` | no |  |
| `contact-shadow` | color |  | `#294b7755` | no |  |
| `hot-face-top` | color |  | `#dae9fcff` | no |  |
| `hot-face-bottom` | color |  | `#b1ccf2ff` | no |  |
| `hot-border` | color |  | `#355e96ff` | no |  |
| `pressed-face-top` | color |  | `#98b5daff` | no |  |
| `pressed-face-bottom` | color |  | `#b5ccebff` | no |  |
| `pressed-upper-line` | color |  | `#2c568482` | no |  |
| `pressed-lower-line` | color |  | `#ffffff9b` | no |  |
| `disabled-face-top` | color |  | `#becfe4ff` | no |  |
| `disabled-face-bottom` | color |  | `#b5c7deff` | no |  |
| `disabled-border` | color |  | `#8fa6c464` | no |  |
| `disabled-upper-line` | color |  | `#ffffff64` | no |  |
| `perimeter` | color |  | `#214b81ff` | no |  |
| `text-padding` | number | 0 to 32 | 4 | no |  |

```css
button::part(face) { primitive: pill-plate; shape: pill; face-top: #d2e4fb; face-bottom: #a3c1ec; text-padding: 6; }
```

### gold-plate

The relief set's gold plate: a warm face gradient, a border, lit upper and left lines and
a lower line, and a pressed face.

| Field | Value |
|---|---|
| Roles | face, actuator, chip |
| States read | `pressed` |
| Cost | 192 per device pixel, 64 fixed, no preparation |
| Outsets | none |

| Parameter | Kind | Range | Default | Animated | Choices |
|---|---|---|---|---|---|
| `shape` | choice |  | `rounded-rectangle` | no | `rounded-rectangle`, `pill`, `circle`, `cap-start`, `cap-end` |
| `corner-radius` | number | 0 to 64 | 2 | no |  |
| `face-top` | color |  | `#ffedbaff` | no |  |
| `face-bottom` | color |  | `#ffcf66ff` | no |  |
| `border` | color |  | `#c49332ff` | no |  |
| `pressed-face-top` | color |  | `#f6c15bff` | no |  |
| `pressed-face-bottom` | color |  | `#ffe297ff` | no |  |
| `upper-line` | color |  | `#fffff0ff` | no |  |
| `left-line` | color |  | `#fffff0b4` | no |  |
| `lower-line` | color |  | `#a06d1c23` | no |  |
| `text-padding` | number | 0 to 32 | 4 | no |  |

```css
badge::part(chip) { primitive: gold-plate; shape: rounded-rectangle; pressed-face-top: #f6c15b; }
```

### inset-well

The relief set's well: a face gradient, a border, an inner shade and an outer highlight.

| Field | Value |
|---|---|
| Roles | well, track, plot |
| States read | none |
| Cost | 160 per device pixel, 64 fixed, no preparation |
| Outsets | none |

| Parameter | Kind | Range | Default | Animated | Choices |
|---|---|---|---|---|---|
| `shape` | choice |  | `rounded-rectangle` | no | `rounded-rectangle`, `pill`, `circle`, `cap-start`, `cap-end` |
| `corner-radius` | number | 0 to 64 | 0 | no |  |
| `face-top` | color |  | `#f8fbffff` | no |  |
| `face-bottom` | color |  | `#ffffffff` | no |  |
| `border` | color |  | `#94acc8ff` | no |  |
| `inner-shade` | color |  | `#6f8eb14b` | no |  |
| `outer-highlight` | color |  | `#ffffffe1` | no |  |
| `text-padding` | number | 0 to 32 | 2 | no |  |

```css
check-box::part(well) { primitive: inset-well; shape: rounded-rectangle; inner-shade: #6f8eb14b; }
```

### etched-divider

An etched line: a shade line and a light line beside it.

| Field | Value |
|---|---|
| Roles | divider, graticule, axis, tick, grid-major, grid-minor, crosshair |
| States read | none |
| Cost | 32 per device pixel, 16 fixed, no preparation |
| Outsets | none |

| Parameter | Kind | Range | Default | Animated | Choices |
|---|---|---|---|---|---|
| `shade-line` | color |  | `#8faac97d` | no |  |
| `light-line` | color |  | `#ffffffeb` | no |  |

```css
combo-box::part(divider) { primitive: etched-divider; shade-line: #8faac97d; light-line: #ffffffeb; }
```

### seam-line

One line along a seam.

| Field | Value |
|---|---|
| Roles | seam |
| States read | none |
| Cost | 16 per device pixel, 16 fixed, no preparation |
| Outsets | none |

| Parameter | Kind | Range | Default | Animated | Choices |
|---|---|---|---|---|---|
| `line` | color |  | `#94acc8ff` | no |  |

```css
split-container::part(seam) { primitive: seam-line; line: #94acc8; }
```

### grip

A grip's dots.

| Field | Value |
|---|---|
| Roles | grip |
| States read | none |
| Cost | 16 per device pixel, 16 fixed, no preparation |
| Outsets | none |

| Parameter | Kind | Range | Default | Animated | Choices |
|---|---|---|---|---|---|
| `dot` | color |  | `#627997ff` | no |  |

```css
split-container::part(grip) { primitive: grip; dot: #627997; }
```

### overlay-shadow

The theme's overlay shadow around a casting surface's box (its high-contrast layers
under forced colors), drawn by the material kernel as outer shadows at the part's corner
radius. A built-in rule selects it for every `shadow` part. It has no parameters; a theme
that casts no overlay shadow draws nothing.

| Field | Value |
|---|---|
| Roles | shadow |
| States read | none |
| Cost | 512 per device pixel, 64 fixed, no preparation |
| Outsets | 32 on each side |

```css
modal-layer::part(shadow) { primitive: overlay-shadow; }
```

### sheen

A specular band that follows the pointer across a part, clipped to its shape. It is
baked once per size, state and scale, never per pointer position; while the pointer is
not over the part, and under reduced motion, the band rests at `rest`, a fraction of the
part's width.

| Field | Value |
|---|---|
| Roles | sheen |
| States read | none |
| Cost | 16 per device pixel, 16 fixed, no preparation |
| Outsets | none |

| Parameter | Kind | Range | Default | Animated | Choices |
|---|---|---|---|---|---|
| `colour` | color |  | `#ffffff60` | no |  |
| `width` | number | 2 to 96 | 24 | no |  |
| `rest` | number | 0 to 1 | 0.25 | no |  |

```css
lcd-pane::part(glass) { primitive: sheen; colour: #ffffff60; width: 24; rest: 0.25; }
```

### glass

The window's backplane behind the part, blurred, under a tint, within the part's rounded
shape. It samples the backplane alone; without one it is the tint alone. `recipe` names
a recipe whose material's color filter glass applies to the backdrop (`none`, the
default, applies none); `layers: material` draws that material's layers in place of the
tint. `corner` gives way to the part's own corner radius when the part sets one.

| Field | Value |
|---|---|
| Roles | region, face, well, plot |
| States read | none |
| Cost | 48 per device pixel, 64 fixed, no preparation |
| Outsets | none |

| Parameter | Kind | Range | Default | Animated | Choices |
|---|---|---|---|---|---|
| `blur` | number | 0 to 8 | 6 | no |  |
| `tint` | color |  | `#ffffff40` | no |  |
| `corner` | number | 0 to 64 | 0 | no |  |
| `recipe` | choice |  | `none` | no | `none`, `window`, `panel`, `card`, `button`, `accent-button`, `command-button`, `choice`, `editor`, `menu-item`, `selection`, `progress`, `tool-tip`, `link`, `visited-link`, `notice`, `badge`, `popup` |
| `layers` | choice |  | `filter` | no | `filter`, `material` |

```css
group-box::part(face) { primitive: glass; blur: 6; tint: #ffffff40; corner: 4; recipe: card; layers: material; }
```

### light-map

A part drawn from a baked light map that ships with the library, colored when it is
drawn ([Theme light maps, generators and effects](../theme-light-maps.md#light-maps)
describes each bake and parameter). None of its parameters is animated. Its bake and the
material's, with `over-material`, count against the one bake budget; a part past it is
drawn by the built-in recipe.

| Field | Value |
|---|---|
| Roles | region, face, well, actuator, thumb |
| States read | none |
| Cost | 512 per device pixel, 256 fixed, no preparation |
| Outsets | 8 on each side |

| Parameter | Kind | Range | Default | Animated | Choices |
|---|---|---|---|---|---|
| `bake` | choice |  | `dialog-ok` | no | `dialog-ok`, `dialog-cancel`, `key`, `bezel`, `candy`, `slot` |
| `lamp-colour` | color |  | `#ffffffff` | no |  |
| `lamp-power` | number | 0 to 2 | 0 | no |  |
| `press` | number | 0 to 1 | 0 | no |  |
| `room` | number | 0 to 2 | 1 | no |  |
| `over-material` | number | 0 to 1 | 0 | no |  |
| `filter-colour` | color |  | `#ffffffff` | no |  |
| `cap` | choice |  | `none` | no | `none`, `glass-cloud` |
| `cap-colour` | color |  | `#ffffffff` | no |  |
| `cap-cloud` | number | 0 to 1 | 1 | no |  |
| `cap-gloss` | number | 0 to 1 | 0.6 | no |  |
| `cap-lamp` | number | 0 to 1 | 0 | no |  |
| `travel` | number | 0 to 8 | 0 | no |  |
| `cap-bands` | number | 0 to 2 | 1 | no |  |
| `cap-gloss-height` | number | 0 to 1 | 0.46 | no |  |
| `cap-cloud-scale` | number | 4 to 128 | 28 | no |  |
| `cap-press-shade` | number | 0 to 1 | 1 | no |  |
| `inlay` | number | 0 to 1 | 0 | no |  |
| `turn` | number | 0 to 1 | 0 | no |  |

```css
button::part(face) { primitive: light-map; bake: key; lamp-colour: #ffb347; lamp-power: 1; travel: 1; }
```

```css
button::part(face) { primitive: light-map; bake: candy; cap: glass-cloud; cap-colour: #9ad0ff; cap-gloss: 0.6; }
```

```css
button::part(face) { primitive: light-map; bake: toggle; }
```

```text
demo/demo.theme.css:1:50: error E406 keyword_unknown: toggle (in button::part(face), bake)
```

### lcd-film

The liquid crystal film's backing and its lamp, a texture generator: a pane is drawn in
one raster, the film drawing the ink and the glass over itself by their parts' settings
([texture generators](../theme-light-maps.md#texture-generators)). `grain-size` and the
other lattice sizes are in logical units.

| Field | Value |
|---|---|
| Roles | plot, well, face |
| States read | none |
| Cost | 160 per device pixel, 64 fixed, no preparation |
| Outsets | none |

| Parameter | Kind | Range | Default | Animated | Choices |
|---|---|---|---|---|---|
| `base` | color |  | `#b8c4afff` | no |  |
| `sheen` | number | 0 to 1 | 0.1 | no |  |
| `sheen-across` | number | 0 to 2 | 0.55 | no |  |
| `sheen-down` | number | 0 to 2 | 0.75 | no |  |
| `grain` | number | 0 to 0.5 | 0.05 | no |  |
| `grain-size` | number | 0.25 to 8 | 0.5 | no |  |
| `streak` | number | 0 to 0.5 | 0.035 | no |  |
| `streak-run` | number | 0.5 to 32 | 2.5 | no |  |
| `mottle` | number | 0 to 0.5 | 0.03 | no |  |
| `mottle-cell` | number | 0.5 to 64 | 3 | no |  |
| `pearl` | number | 0 to 0.2 | 0.012 | no |  |
| `lamp-colour` | color |  | `#6bdbd6ff` | no |  |
| `lamp-ceiling` | number | 0 to 0.5 | 0.5 | no |  |
| `lamp-floor` | number | 0 to 2 | 0.3 | no |  |
| `lamp-rise` | number | 0 to 2 | 0.36 | no |  |
| `lamp-reach` | number | 0.05 to 4 | 0.55 | no |  |
| `lamp-spots` | number | 0 to 2 | 0.1 | no |  |
| `lamp-spot-width` | number | 0.01 to 1 | 0.1 | no |  |
| `lamp-corner` | number | 0 to 1 | 0.22 | no |  |
| `lamp-dim` | number | 0 to 1 | 0.25 | no |  |
| `blink-period` | number | 1 to 30 | 2.4 | no |  |
| `flash-rate` | number | 0.1 to 2.9 | 2 | no |  |
| `timed-hold` | number | 0 to 600 | 6 | no |  |
| `timed-fade` | number | 0 to 60 | 1.5 | no |  |

```css
lcd-pane::part(backing) { primitive: lcd-film; base: #b8c4af; grain: 0.05; grain-size: 0.5; lamp-colour: #6bdbd6; }
```

### lcd-ink

The film's dot lattice, the dots' shadow and the dots, or a gauge's scale ink.

| Field | Value |
|---|---|
| Roles | trace, graticule |
| States read | none |
| Cost | 96 per device pixel, 64 fixed, no preparation |
| Outsets | none |

| Parameter | Kind | Range | Default | Animated | Choices |
|---|---|---|---|---|---|
| `ink` | color |  | `#131816ff` | no |  |
| `ink-opacity` | number | 0 to 1 | 0.9 | no |  |
| `pitch` | number | 1 to 16 | 2 | no |  |
| `lit-share` | number | 0.1 to 1 | 0.75 | no |  |
| `coverage` | number | 0.01 to 0.99 | 0.5 | no |  |
| `ghost` | number | 0 to 0.5 | 0.03 | no |  |
| `ghost-lamp` | number | 0 to 0.5 | 0.03 | no |  |
| `shadow-x` | number | 0 to 8 | 1 | no |  |
| `shadow-y` | number | 0 to 8 | 1.5 | no |  |
| `shadow-blur` | number | 0 to 8 | 0.65 | no |  |
| `shadow` | number | 0 to 1 | 0.3 | no |  |
| `shadow-fade` | number | 0 to 2 | 0.85 | no |  |
| `edge` | number | 0 to 2 | 0.225 | no |  |
| `edge-lamp` | number | 0 to 2 | 0.175 | no |  |
| `ink-drop` | number | 0 to 1 | 0.02 | no |  |
| `leak` | number | 0 to 1 | 0.08 | no |  |
| `font-dots` | number | 4 to 64 | 13 | no |  |
| `line-dots` | number | 4 to 96 | 15 | no |  |
| `margin-x` | number | 0 to 64 | 2 | no |  |
| `margin-y` | number | 0 to 64 | 3 | no |  |
| `glass-margin` | number | 0 to 64 | 7 | no |  |

```css
lcd-pane::part(dots) { primitive: lcd-ink; pitch: 2; ghost: 0.03; font-dots: 13; margin-x: 2; }
```

### lcd-glass

The cover glass over the film: its bezel and its reflection, whose `style` is `none`,
`band`, `window` (the default) or `scatter`.

| Field | Value |
|---|---|
| Roles | sheen |
| States read | none |
| Cost | 160 per device pixel, 64 fixed, no preparation |
| Outsets | none |

| Parameter | Kind | Range | Default | Animated | Choices |
|---|---|---|---|---|---|
| `bezel` | number | 0 to 32 | 4.5 | no |  |
| `bezel-shade` | number | 0 to 1 | 0.34 | no |  |
| `style` | choice |  | `window` | no | `none`, `band`, `window`, `scatter` |
| `band` | number | 0 to 1 | 0.06 | no |  |
| `window` | number | 0 to 1 | 0.15 | no |  |
| `window-x` | number | -1 to 2 | 0.56 | no |  |
| `window-width` | number | 0.01 to 2 | 0.3 | no |  |
| `window-y` | number | -1 to 2 | 0.36 | no |  |
| `window-height` | number | 0.01 to 2 | 0.52 | no |  |
| `window-lean` | number | 0.1 to 100 | 2.6 | no |  |
| `mullion` | number | 0 to 1 | 0.045 | no |  |
| `transom` | number | 0 to 1 | 0.05 | no |  |
| `window-blur` | number | 0 to 16 | 2.5 | no |  |
| `window-falloff` | number | 0 to 1 | 0.45 | no |  |
| `wash` | number | 0 to 1 | 0.025 | no |  |
| `scatter` | number | 0 to 1 | 0.3 | no |  |
| `haze` | number | 0 to 0.2 | 0.012 | no |  |

```css
lcd-pane::part(glass) { primitive: lcd-glass; style: window; bezel: 4.5; }
```

### lcd-needle

A gauge's needle drawn as a small sprite under the glass: its blade, boss and cap and two
shadows. `sweep` is the needle's sweep in degrees.

| Field | Value |
|---|---|
| Roles | indicator |
| States read | none |
| Cost | 400 per device pixel, 64 fixed, no preparation |
| Outsets | none |

| Parameter | Kind | Range | Default | Animated | Choices |
|---|---|---|---|---|---|
| `blade` | color |  | `#cc2117ff` | no |  |
| `blade-shade` | number | 0 to 2 | 0.78 | no |  |
| `blade-flank` | number | 0 to 2 | 0.34 | no |  |
| `ridge` | number | 0 to 2 | 0.42 | no |  |
| `tip-deepen` | number | 0 to 1 | 0.18 | no |  |
| `boss` | number | 0 to 1 | 0.13 | no |  |
| `boss-sectors` | number | 0 to 2 | 0.34 | no |  |
| `boss-rings` | number | 0 to 32 | 7 | no |  |
| `boss-bevel` | number | 0 to 2 | 0.32 | no |  |
| `cap-steel` | number | 0 to 2 | 0.5 | no |  |
| `cap-dome` | number | 0 to 2 | 0.42 | no |  |
| `cap-slot` | number | 0 to 1 | 0.62 | no |  |
| `long-x` | number | 0 to 64 | 10 | no |  |
| `long-y` | number | 0 to 64 | 14 | no |  |
| `long-blur` | number | 0 to 32 | 4.6 | no |  |
| `long-shadow` | number | 0 to 1 | 0.38 | no |  |
| `tight-x` | number | 0 to 32 | 3 | no |  |
| `tight-y` | number | 0 to 32 | 4 | no |  |
| `tight-blur` | number | 0 to 16 | 1.2 | no |  |
| `tight-shadow` | number | 0 to 1 | 0.2 | no |  |
| `shadow-fade` | number | 0 to 2 | 0.85 | no |  |
| `sweep` | number | 5 to 175 | 58 | no |  |

```css
lcd-gauge::part(needle) { primitive: lcd-needle; blade: #cc2117; sweep: 58; }
```

```css
lcd-gauge::part(needle) { primitive: lcd-needle; sweep: 180; }
```

```text
demo/demo.theme.css:1:57: error E403 value_out_of_range: 180 (in lcd-gauge::part(needle), sweep)
```

## See also

- [The properties reference](properties.md)
- [Theme light maps, generators and effects](../theme-light-maps.md)
- [Theme fills and gradients](../theme-fills.md)
- [Custom controls](../custom-controls.md)
