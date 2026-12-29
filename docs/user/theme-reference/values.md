(theme-reference-values)=
# GUI.Forms theme values

This page gives every value form a declaration may write: units and numbers, colors,
expressions, images, gradients, timing functions, `var()` and the CSS-wide keywords.
Which form each property takes is in [GUI.Forms theme properties](properties.md). The
notation is defined in [GUI.Forms theme reference](index.md#notation). The reader is
{src}`src/core/theme_language/value/theme_value.cpp`; gradients are read by
{src}`src/core/theme_language/material/theme_material_lowering.cpp` and timing functions
by {src}`src/core/theme_language/motion/theme_motion_lowering.cpp`.

## Numbers and units

A number is written as in [GUI.Forms theme syntax](syntax.md#source-text): at most 19
significant digits, zero or a magnitude from 10^-40 up to but not including 10^40.
Units match in any ASCII case.

| Unit | Kind | Read as | Notes |
|---|---|---|---|
| `px` | length | logical units | a unitless `0` stands for a length or an angle where one is taken |
| `dpx` | physical length | whole device pixels, the same count at every scale | a whole number from 1 to 64, written alone, never in an expression (E403 `a dpx length is a whole number of device pixels from 1 to 64`); the compiler lists each one as an audited exception; refused in a control's content effect, as `em` is |
| `em` | length | a multiple of the part's em, the size of its text role | refused in `@keyframes`, and in a control's content effect (E405 `an em or dpx length or currentcolor in a control's content effect`); a part rule's `filter: blur(1em)` compiles; `mask-size` on a control is W107 |
| `s` | time | seconds | |
| `ms` | time | seconds: `250ms` is the double nearest 0.25 | |
| `deg` | angle | degrees | |
| `rad` | angle | degrees: times 180/π | |
| `turn` | angle | degrees: times 360 | |
| `dppx`, `x` | resolution | device pixels per logical unit | in `@media` resolution features |
| `%` | percentage | the position's own fraction | |

Every other unit is E404: `rem`, `ch`, `ex`, `vw`, `vh`, `vmin`, `vmax`, `cm`, `mm`,
`in`, `pt`, `pc`, `q`, `dpi`, `dpcm`, `fr` and the rest. A theme sets no length that
follows the root font size; `rem` and `ch` belong to layout, where a form's `style`
admits them ([Layout](../layout.md)).

```css
button::part(face) {
  border-radius: 0.25em;
  border-width: 1dpx;
  transition: opacity 150ms ease-out, scale 0.2s;
}
```

```css
button::part(face) { border-radius: 0.5rem; }
```

```text
sheet.theme.css:1:37: error E404 unit_not_admitted: rem (in button::part(face), border-radius)
```

## Colors

```text
color = hex | named-color | "transparent" | "currentcolor"
      | rgb | hsl | color-mix | oklch | contrast-hold | text-on | role | env ;
```

| Form | Grammar | Rules |
|---|---|---|
| hex | `#rgb` \| `#rgba` \| `#rrggbb` \| `#rrggbbaa` | a short form's digit `d` stands for `dd`; any other length is E401 |
| named | the 148 CSS Color 4 names, and `transparent` | any ASCII case |
| `rgb()`, `rgba()` | `rgb(r, g, b [, a])` \| `rgb(r g b [/ a])` | the two names are one function. Channels are numbers from 0 to 255 or percentages, clamped and rounded; with commas they are all numbers or all percentages (E401). Alpha is a number from 0 to 1 or a percentage; above its range it is clamped, not refused. |
| `hsl()`, `hsla()` | `hsl(h, s%, l% [, a])` \| `hsl(h s l [/ a])` | the hue a number (degrees) or an angle; saturation and lightness percentages, or, in the space form, numbers read as percentages (E402 otherwise) |
| `color-mix()` | `color-mix(in ( srgb \| oklab ), color [p], color [p])` | `srgb` mixes with premultiplied alpha, `oklab` perceptually. Each percentage from 0% to 100% (E403). Both omitted are 50% each; one omitted is the rest of 100%; a sum below 100% scales the alpha; a sum of 0% is E403. Another space is E405. |
| `oklch()` | `oklch(L C H [/ A])` | `L` a number from 0 to 1 or a percentage, clamped to that range; `C` a number, or a percentage of 0.4; `H` a number or an angle in degrees; `A` as an alpha |
| relative `oklch()` | `oklch(from color L C H [/ A])` | each channel may be the source's own `l`, `c`, `h` or `alpha`, or a `calc()` of them: `oklch(from role(chrome) calc(l - 0.1) c h)` |
| `contrast-hold()` | `contrast-hold(color, ratio, ground {, ground})` | the color moved in lightness, away from the grounds, to the first lightness that holds the ratio (1 to 21) against each of up to six grounds. A ratio outside 1 to 21, or a seventh ground, is E401. |
| `text-on()` | `text-on(ground [, ratio])` | the text color the ground takes: dark text on a ground brighter than the polarity luminance (0.179), light text on a darker one, in the ground's own hue at a third of its chroma, moved in lightness to hold the ratio (4.5 where none is written; outside 1 to 21 it is E401). It resolves to a literal color, so in `color` it is W201. |
| `role()` | `role(name [foreground \| background])` | a palette role's color ([palette](palette.md#reading-a-role)) |
| `env()` | `env(( system-accent \| system-highlight \| palette-accent ), color)` | the host's accent or highlight where it gives one, else the fallback, which is required (E401). `palette-accent` is the accent family the host's accent resolves to. |
| `currentcolor` | the keyword | in `color`, the parent control's text color, as `inherit`; in any other color position, the part's own text color; refused in a control's content effect (E405) and in the palette (E402 `one color`) |

A literal color in a text or edge position (`color`, the border colors, keylines and
the outline) is W201: forced high contrast can replace it only by its position. The
declaration still applies; write a `role()` there, or a color derived from one, so that
the high-contrast pass knows what it means. A color derived from a role (`oklch(from
role(...) ...)`, `contrast-hold(role(...), ...)`, a `color-mix()` of roles) keeps the
role; a literal in it makes the whole value a literal.

```css
button::part(face) { background-color: #abc; }
check-box::part(well) { background-color: #aabbccdd; }
radio-button::part(well) { background-color: rgb(20 30 40 / 50%); }
toggle-switch::part(track) { background-color: rgba(20, 30, 40, 0.5); }
group-box::part(face) { background-color: hsla(210, 50%, 40%, 0.8); }
text-box::part(well) { background-color: rebeccapurple; }
panel::part(face) { background-color: transparent; }
track-bar::part(track) { background-color: color-mix(in srgb, #0067c0 30%, white); }
progress-bar::part(fill) { background-color: oklch(62% 0.15 250); }
link-label::part(label) { color: oklch(from role(command-link-ink-on-paper foreground) calc(l - 0.05) c h); }
label::part(label) { color: contrast-hold(role(muted-ink-on-paper foreground), 4.5, role(chrome)); }
button::part(label) { color: role(ink-on-paper); }
combo-box::part(face) { background-color: env(system-accent, #0067c0); }
```

Warned: a literal color in a text position.

```css
button::part(label) { color: #123456; }
```

```text
sheet.theme.css:1:30: warning W201 literal_colour_unremappable: #123456 (in button::part(label), color)
```

### Refused color forms

| Written | Code |
|---|---|
| `rgb(from ...)`, `rgba(from ...)`, `hsl(from ...)`, `hsla(from ...)` | E405 `relative color` |
| `oklab()`, `lab()`, `lch()`, `hwb()`, `color()`, `light-dark()`, `device-cmyk()` | E405 |
| `color-mix()` in any space but `srgb` and `oklab` | E405 |
| `#12345` and other hex lengths | E401 |
| `rgb(10, 50%, 30)`: numbers and percentages mixed with commas | E401 |
| `hsl(210, 50, 40)`: numbers for saturation or lightness with commas | E402 |
| `env(system-accent)` without a fallback | E401 |

```css
button::part(face) { background-color: rgb(from red r g b); }
```

```text
sheet.theme.css:1:44: error E405 value_form_not_admitted: relative color (in button::part(face), background-color)
```

```css
button::part(face) { background-color: lab(50% 40 59); }
```

```text
sheet.theme.css:1:40: error E405 value_form_not_admitted: lab( (in button::part(face), background-color)
```

```css
button::part(face) { background-color: color-mix(in hsl, red, blue); }
```

```text
sheet.theme.css:1:53: error E405 value_form_not_admitted: hsl (in button::part(face), background-color)
```

## Expressions

An expression gives a number from constants, the engine's inputs, the part's states and
the primitive's other parameters. It is compiled into the engine's bounded program
({src}`include/gui_forms/theme/engine_expression/engine_expression.hpp`).

```text
expression = function | input ;
function   = "calc(" sum ")" | "min(" sum { "," sum } ")" | "max(" sum { "," sum } ")"
           | "clamp(" sum "," sum "," sum ")" | "mix(" sum "," sum "," sum ")"
           | "smoothstep(" sum "," sum "," sum ")" | "choose(" sum "," sum "," sum ")"
           | comparison "(" sum "," sum ")"
           | "state(" state ")" | "param(" parameter ")" ;
comparison = "less" | "less-equal" | "greater" | "greater-equal" | "equal" | "not-equal" ;
sum        = product { ( " + " | " - " ) product } ;
product    = operand { ( "*" | "/" ) operand } ;
operand    = number | dimension | percentage | "(" sum ")" | function | input ;
input      = "var(" ( "--pointer-x" | "--pointer-y" | "--time-in-state"
                    | "--display-scale" | "--text-scale" | "--" published-value ) ")" ;
```

| Function | Gives | Units |
|---|---|---|
| `calc(x)` | `x` | `x`'s |
| `min(a, ...)`, `max(a, ...)` | the least, the greatest | all one unit |
| `clamp(lo, x, hi)` | `max(lo, min(x, hi))`, so `lo` wins over a lower `hi`, as in CSS | all one unit |
| `mix(a, b, t)` | `a + (b - a) * t` | `a` and `b` one unit; `t` plain |
| `smoothstep(e0, e1, x)` | the smooth step of `x` from `e0` to `e1`, 0 to 1 | all one unit; the result plain |
| `choose(c, a, b)` | `a` where `c` is not 0, else `b` | `c` plain; `a` and `b` one unit |
| `less`, `less-equal`, `greater`, `greater-equal`, `equal`, `not-equal` | 1 where the comparison holds, else 0 | both one unit; the result plain |
| `state(name)` | 1 while the part has the standard state, else 0 | plain |
| `param(name)` | the value of another number parameter of the rule's primitive | plain |

| Input | Unit | Value |
|---|---|---|
| `var(--pointer-x)`, `var(--pointer-y)` | px | the pointer from the part's top-left corner, published only while the part is hot |
| `var(--time-in-state)` | s | seconds from the last change of the part's published states |
| `var(--display-scale)` | plain | device pixels per logical unit |
| `var(--text-scale)` | plain | the presentation's text scale |
| `var(--<name>)` | plain | a value the application publishes (`Window::publish_value`) that the manifest's `published_values` lists |

The rules:

- `+` and `-` need whitespace on both sides (`calc(1-0.5)` is E401), so `1px -2px` is
  two numbers. `*` and `/` bind tighter.
- Units: `+`, `-`, `min`, `max` and `clamp` take one unit; `*` takes at least one plain
  number; `/` by a plain number keeps the unit, by the same unit gives a plain number.
  A mismatch is E402 (`px and seconds`).
- An expression that reads nothing is folded to a number when it is read. A constant
  division by zero is E403 `division_by_zero`.
- `state()` takes a standard state's name in kebab case (E401 otherwise); `param()`
  takes a number parameter of the rule's primitive (E401 for an unknown name, E402
  `param() of <name>, not a number` for a color or a choice).
- At most 64 instructions and a stack 16 deep (E507). Groups nest at most 32 deep.
- A theme may not define an input: `--pointer-x: 4px` is E701.
- **Where an expression that reads an input, a state or a parameter may stand:** as the
  value of a primitive's number parameter, giving a number or a px length. Everywhere
  else (`opacity`, `scale`, `translate`, the material properties, times, the band, a
  backdrop step, `@keyframes`) it is E405 `an expression that reads inputs`. A constant
  expression is a number and stands wherever a number does.

Worked examples. A hover-dependent parameter and one read from another:

```css
button::part(face) {
  primitive: bulge;
  light-peak: choose(state(hot), 0.7, 0.55);
  shade-peak: calc(param(light-peak) / 2);
}
```

A parameter that follows the pointer across the face, held from 0 to 1:

```css
button::part(face) {
  primitive: bulge;
  amplitude: clamp(0, var(--pointer-x) / 120px, 1);
}
```

A parameter that eases in over the first 0.3 s after a state change, with a comparison:

```css
button::part(face) {
  primitive: bulge;
  amplitude: mix(0.4, 1, smoothstep(0s, 0.3s, var(--time-in-state)));
}
button.toolbar-key::part(face) {
  primitive: bulge;
  amplitude: choose(less(var(--pointer-x), 20px), 1, max(0.2, 0.3, 0.4));
}
```

A constant expression stands where a number does:

```css
button::part(face) { opacity: calc(1 - 0.25 * 2); border-radius: clamp(2px, 1px * 3, 8px); }
```

Refused: an input outside a primitive parameter.

```css
button::part(face) {
  opacity: clamp(0.5, var(--pointer-x) / 100px, 1);
}
```

```text
sheet.theme.css:2:12: error E405 value_form_not_admitted: an expression that reads inputs (in button::part(face), opacity)
```

Refused: `param()` of a color parameter.

```css
button::part(face) {
  primitive: bulge;
  light-peak: param(light-colour);
}
```

```text
sheet.theme.css:3:15: error E402 value_wrong_kind: param() of light_colour, not a number (in button::part(face), light-peak)
```

Refused: `-` without spaces.

```css
button::part(face) { opacity: calc(1-0.5); }
```

```text
sheet.theme.css:1:37: error E401 value_syntax: expected an operator (in button::part(face), opacity)
```

Refused: units that do not agree.

```css
button::part(face) { border-radius: calc(2px + 1s); }
```

```text
sheet.theme.css:1:46: error E402 value_wrong_kind: px and seconds (in button::part(face), border-radius)
```

### Refused functions

These CSS functions are E405 wherever a value stands: `hwb()`, `lab()`, `lch()`,
`oklab()`, `color()`, `light-dark()`, `device-cmyk()`, `round()`, `mod()`, `rem()`,
`sin()`, `cos()`, `tan()`, `asin()`, `acos()`, `atan()`, `atan2()`, `pow()`, `sqrt()`,
`hypot()`, `log()`, `exp()`, `abs()`, `sign()`, `calc-size()`, `attr()`, `if()`,
`image()`, `image-set()`, `cross-fade()`, `element()`, `paint()`, `counter()`,
`counters()`, `symbols()`. Inside an expression any other function is E402. As a
property's value, a function the language does not know is W103 and the declaration is
dropped.

```css
button::part(face) { opacity: sin(1); }
```

```text
sheet.theme.css:1:31: error E405 value_form_not_admitted: sin( (in button::part(face), opacity)
```

```css
button::part(face) { opacity: wobble(1); }
```

```text
sheet.theme.css:1:31: warning W103 unknown_function: wobble (in button::part(face), opacity)
```

## Images

| Form | Names | Refused |
|---|---|---|
| `url("resource:<name>")` | a resource the package's manifest lists (`resources`), read as an image | a name the manifest does not list: E413 |
| `url("bundle:<name>")` | an image that ships with GUI.Forms: `window-light` and `colour-splash`, each with variants `-0` to `-5`; the stem names variant 0 | a name GUI.Forms does not ship: E413 `bundle:<name>` |
| `url(#<id>)`, `url("#<id>")` | a theme-declared `@filter`, in `filter` ([@filter](syntax.md#filter)) | `url(#)`: E401 |
| anything else in quotes | — | E405: a URL with another scheme, or a bare file name |
| unquoted `url(a.png)` | — | E106 |

`url()` takes exactly one string or one `#id` (E401 `url() takes one string`).

```css
button::part(face) { background-image: url("bundle:window-light"); }
```

```css
button::part(face) { background-image: url("https://example.com/a.png"); }
```

```text
sheet.theme.css:1:44: error E405 value_form_not_admitted: https://example.com/a.png (in button::part(face), background-image)
```

```css
button::part(face) { background-image: url("resource:missing.png"); }
```

```text
sheet.theme.css:1:44: error E413 resource_unknown: missing.png (in button::part(face), background-image)
```

## Gradients

```text
gradient      = kind "(" [ configuration "," ] stop { "," stop } ")" ;
kind          = [ "repeating-" | "reflecting-" ] ( "linear-gradient" | "radial-gradient" | "conic-gradient" ) ;
stop          = color [ position [ position ] ] ;
interpolation = "in" ( "srgb" | "srgb-linear" ) ;
linear-config = [ interpolation ] [ angle | "to" side-or-corner ] [ interpolation ] ;
radial-config = [ interpolation ] [ shape || size ] [ "at" position ] [ "focus" position ] [ interpolation ] ;
conic-config  = [ interpolation ] [ "from" angle ] [ "at" position ] [ interpolation ] ;
shape         = "circle" | "ellipse" ;
size          = "closest-side" | "farthest-side" | "closest-corner" | "farthest-corner"
              | length | length length ;
position      = one or two values: "left" | "center" | "right" | "top" | "bottom" | length | percentage ;
```

| Function | Rule |
|---|---|
| `linear-gradient()` | an angle (`90deg`, or a unitless `0`) or `to` a side or corner (`to bottom right`); default `to bottom` |
| `radial-gradient()` | a shape and a size in either order; one length for a circle, two radii for an ellipse; `at` the center; `focus` (GUI.Forms, not CSS) where position 0 lies, from which a repeating gradient's periods count |
| `conic-gradient()` | `from` the start angle, `at` the center; stop positions are angles or percentages of a turn |
| `repeating-*` | the stops repeat past their last position, as in CSS |
| `reflecting-*` | GUI.Forms, not CSS: the stops repeat, each period the one before mirrored |

- Interpolation is in linear light (`srgb-linear`) unless `in srgb` is written, at the
  start or the end of the configuration. Another space is E402 `srgb or srgb-linear`.
- A stop is a color and up to two positions; two positions make two stops of that
  color. A lone position, a color hint, is E405 `a color hint`. More than three values
  in one stop is E401.
- At most 30 stops (E403). A gradient with no stop is E401 `a color stop`.
- A position of three or four values (`left 10px top 5px`) is E405. Two keywords may
  come in either order (`top left`).

```css
button::part(face) {
  background-image: linear-gradient(to bottom right, #ffffff, #e0e0e0 60%, #c8c8c8);
}
check-box::part(well) {
  background-image: radial-gradient(ellipse 20px 10px at center focus 40% 40%, #fff, #ccc);
}
radio-button::part(well) {
  background-image: conic-gradient(from 90deg at 50% 50%, red, yellow 120deg, red);
}
group-box::part(face) {
  background-image: repeating-linear-gradient(in srgb 45deg, #eee 0 4px, #ddd 4px 8px);
}
panel::part(face) {
  background-image: reflecting-radial-gradient(circle 8px, #fff, #ccc);
}
```

```css
button::part(face) {
  background-image: linear-gradient(red, 30%, blue);
}
```

```text
sheet.theme.css:2:42: error E405 value_form_not_admitted: a color hint (in button::part(face), background-image)
```

```css
button::part(face) {
  background-image: radial-gradient(circle at left 10px top 5px, red, blue);
}
```

```text
sheet.theme.css:2:47: error E405 value_form_not_admitted: a position of three or four values (in button::part(face), background-image)
```

## Timing functions

```text
timing   = "linear" | "ease" | "ease-in" | "ease-out" | "ease-in-out" | "step-start" | "step-end"
         | "cubic-bezier(" x1 "," y1 "," x2 "," y2 ")"
         | "steps(" count [ "," ( "jump-start" | "start" | "jump-end" | "end" ) ] ")"
         | "follow(" time ")" | "decay(" time ")" | "spring(" time "," damping ")" ;
```

| Form | Rule |
|---|---|
| `linear`, `ease`, `ease-in-out` | the engine's own easings (`ease-in-out` is its smoothstep) |
| `ease-in`, `ease-out` | CSS's exact `cubic-bezier(0.42, 0, 1, 1)` and `cubic-bezier(0, 0, 0.58, 1)` |
| `step-start`, `step-end` | one step at the start, at the end |
| `cubic-bezier()` | four numbers; each x from 0 to 1 (E403); each y clamped to the engine's overshoot |
| `steps()` | a whole count from 1 to 32 (E403); `jump-start`/`start` or `jump-end`/`end` (the default). `jump-none` and `jump-both` are E405. |
| `follow(t)`, `decay(t)` | the engine's physical curves, with their own time constant |
| `spring(t, d)` | a spring with response `t` and damping ratio `d`, above 0 and at most 1, whose overshoot is at most 0.08 (a damping ratio of about 0.627 or more; E403 otherwise) |

- `follow()`, `spring()` and `decay()` keep their own time: a transition that also
  writes a duration is E405 `a duration with follow(), spring() or decay(), whose own
  time sets the pace`. In an animation, whose keyframes are placed in time, they are
  E405.
- An unknown keyword is E406 in the timing-function longhands and E401 `one property` in
  `transition`, where a word is read as a property. An unknown function is W103.

```css
button::part(face) {
  transition: opacity 120ms ease-out, scale 200ms cubic-bezier(0.2, 0, 0, 1) 50ms,
    translate 0.3s steps(4, jump-start);
}
check-box::part(indicator) {
  transition: opacity follow(80ms), scale spring(250ms, 0.8), translate decay(150ms);
}
```

```css
button::part(face) { transition: opacity 1s steps(3, jump-none); }
```

```text
sheet.theme.css:1:54: error E405 value_form_not_admitted: jump-none (in button::part(face), transition)
```

```css
button::part(face) { transition: opacity 200ms spring(250ms, 0.8); }
```

```text
sheet.theme.css:1:48: error E405 value_form_not_admitted: a duration with follow(), spring() or decay(), whose own time sets the pace (in button::part(face))
```

## Custom properties and var()

```text
definition = "--" name ":" { token } ;
reference  = "var(" "--" name [ "," { token } ] ")" ;
```

- A custom property is defined in a style rule, `:root` included, and holds any
  balanced tokens. A `var()` is replaced by the definition's tokens before the value
  is read. The names are case sensitive.
- A definition holds for the parts its rule's selector matches, at its rule's place in
  the cascade, as a CSS custom property does: a name defined in more than one place is
  read per part, and the compiler lowers a rule reading it once for each definition that
  may win.
- A name no definition holds and no fallback is E409. A cycle is E410. A name that
  varies, read where it cannot vary (in `@keyframes` or in the palette), is E416.
- A name defined in the palette under `@media` varies by window; a rule reading it is
  lowered once for each combination of the conditions.
- The engine inputs and published values are read with `var()` and may not be defined
  (E701).
- Limits: 1,024 names (E511), 4,096 tokens after substitution (E512), 128 copies of one
  rule (E508), 64 names redefined by selectors (E515).

```css
:root {
  --key-tint: #e8f1fb;
}
button.primary {
  --key-tint: #cfe3f7;
}
button::part(face) {
  background-color: var(--key-tint);
  opacity: var(--missing, 0.95);
}
```

```css
button::part(face) { opacity: var(--missing); }
```

```text
sheet.theme.css:1:35: error E409 variable_undefined: --missing (in button::part(face), opacity)
```

## CSS-wide keywords

| Keyword | Where | Meaning |
|---|---|---|
| `initial` | every property | the built-in recipe's value ([initial](selectors.md#initial)) |
| `inherit` | `color` and `font` only | the parent control's text color or text role; elsewhere E402 |
| `unset`, `revert`, `revert-layer` | nowhere | E405 |

```css
button::part(face) { opacity: revert-layer; }
```

```text
sheet.theme.css:1:31: error E405 value_form_not_admitted: revert-layer (in button::part(face), opacity)
```

## See also

- [GUI.Forms theme values](../theme-values.md), the guide
- [GUI.Forms theme fills](../theme-fills.md)
- [GUI.Forms theme properties](properties.md)
- [GUI.Forms theme diagnostics](diagnostics.md)
