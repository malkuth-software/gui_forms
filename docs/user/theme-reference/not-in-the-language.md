(theme-reference-not-in-the-language)=
# GUI.Forms theme: what is not in the language

The theme language is a subset of CSS with forms of its own. This page lists what a
writer used to browser CSS reaches for and the language refuses or drops, what happens,
and what to write instead. "Refused" means the whole theme is refused and the theme in
use stays; "dropped" means one declaration, selector or rule is left out with a warning
and the rest applies. The codes are in [GUI.Forms theme diagnostics](diagnostics.md).

## At a glance

| You wrote | What happens | Write instead |
|---|---|---|
| `font: 12px "Segoe UI"` | refused, E405 `font takes a text role alone` | `font: caption` (a text role: `ui`, `field`, `caption`, `heading`, `title`, `monospace`), and the longhands `font-family`, `font-size`, `font-weight`, `font-style`, `letter-spacing` |
| `transition: all 200ms` | refused, E405 `all: a transition names its property` | name each property: `transition: opacity 200ms, scale 200ms` |
| `animation: a 1s alternate`, `forwards`, `paused`, or the longhands `animation-direction`, `animation-fill-mode`, `animation-play-state` with any value but `normal`, `none`, `running` | refused, E405 | write the keyframes in the order to play; an animation runs once or loops (`infinite`) |
| `animation: a 1s 3` | refused, E405 `an iteration count other than 1 or infinite` | `1` or `infinite` |
| `animation-composition`, `animation-timeline` and the other `animation-*` the language does not list | dropped, W107 | — |
| `transition: opacity 200ms spring(250ms, 0.8)` | refused, E405: a physical curve keeps its own time | `transition: opacity spring(250ms, 0.8)` |
| `steps(3, jump-none)`, `steps(3, jump-both)` | refused, E405 | `jump-start`, `start`, `jump-end` or `end` |
| `scale: 1.1 1.2` | refused, E405 `a scale on each axis` | one number: `scale: 1.1` |
| `translate: 50% 0` | refused, E405 `a percentage` | a length in px or em: `translate: 4px 0` |
| `translate: 0 0 4px` | refused, E405 `a translation in depth` | one or two lengths |
| `rotate: 10deg` | dropped, W107 | — |
| `border-radius: 10px / 5px` | refused, E405 `elliptical radii` | one radius for each corner |
| `linear-gradient(red, 30%, blue)` | refused, E405 `a color hint` | explicit stops: `linear-gradient(red, #800080 30%, blue)` |
| `radial-gradient(circle at left 10px top 5px, ...)` | refused, E405 `a position of three or four values` | a position of one or two values: `at 10px 5px` |
| `linear-gradient(in oklab, ...)` | refused, E402 `srgb or srgb-linear` | `in srgb`, or nothing (linear light) |
| `background-size: 10px 20px` | refused, E405 `a size of two lengths but 100% 100%` | one length, or `100% 100%` |
| `font-style: oblique 10deg` | refused, E405 `normal or italic` | `italic` |
| `text-shadow: 0 1px 0 #fff, 0 -1px 0 #000` | refused, E407 `1 text shadow` | one text shadow |
| `rgb(from red r g b)`, `hsl(from ...)` | refused, E405 `relative color` | `oklch(from <color> l c h)` |
| `oklab()`, `lab()`, `lch()`, `hwb()`, `color()`, `light-dark()` | refused, E405 | `oklch()`, `rgb()`, `hsl()`, or `role()` with a dark variant of the palette |
| `color-mix(in hsl, ...)` | refused, E405 | `in srgb` or `in oklab` |
| `sin()`, `pow()`, `abs()`, `round()`, `attr()`, `if()`, `image-set()` and the rest of [the refused functions](values.md#refused-functions) | refused, E405 | `calc()`, `min()`, `max()`, `clamp()`, `mix()`, `smoothstep()`, `choose()`, the comparisons |
| a function the language does not know as a value (`clip-path: circle(50%)`) | dropped, W103 | — |
| `0.5rem`, `1ch`, `2vw`, `12pt` | refused, E404 | `px`, `em` or `dpx`. `rem` and `ch` are layout units: a form's `style` admits them ([Layout](../layout.md)); a theme sets no length that follows the root font size |
| `unset`, `revert`, `revert-layer` | refused, E405 | `initial` |
| `inherit` on any property but `color` and `font` | refused, E402 | write the value; nothing inherits implicitly ([No implicit inheritance](selectors.md#no-implicit-inheritance)) |
| `color: red` (a literal in a text or edge position) | kept, W201 | `role(...)`, or a color derived from one |
| `@property --x { ... }`, `@supports`, `@layer`, `@font-face`, `@namespace`, `@page` | dropped, W104: the at-rule is skipped | a registered style property is declared in the control's anatomy ([Custom controls](../custom-controls.md)) |
| `@container`, `@media (min-width: ...)`, `orientation`, `aspect-ratio` | refused, E305 | states and facts: a look never depends on a size |
| `@media not ...`, `only`, `or`, `print` | refused, E405 | a comma list, `and`, `all` or `screen` |
| `@import url("x")` | refused, E201 | `@import "x";` |
| `@theme` in a package sheet | refused, E207 | the package's `theme.json` holds its identity; `@theme` heads a user theme |
| `button { &:hover { ... } }`, `button { .x { ... } }` | refused, E206 | each selector in full: `button:hover { ... }` |
| `// comment` | refused: E201 inside a block, E301 `selector_syntax: /` at the top level | `/* comment */` |
| `button[disabled]` | refused, E304 | the state: `button:disabled` |
| `:nth-child()`, `:first-child`, `:has()`, `:focus-within`, `:empty`, `:dir()`, `:lang()` and the other [refused pseudo-classes](selectors.md#refused-css-selectors) | refused, E303 | a class the program sets, `:item()`, `:state()`, or a relation fact |
| `::before`, `::after`, `::placeholder`, `::selection`, `::marker` | refused, E303 | `::part()` of the control's own parts, `::role()` |
| `label + text-box`, `label ~ text-box` | refused, E302 | a class, or a relation fact such as `:edge(start, joined)` |
| `group-box:hover button` | refused, E301: an ancestor holds only a type, an ID and classes | style the control's own state |
| `:edge(left, seam)`, `:edge(right, ...)` | refused, E301 | logical sides: `start`, `end`, `top`, `bottom` |
| `:pressed`, `:lead`, `:root.dark` | dropped, W106: the rule is left out | `:active`, `:state(lead)`, a `:root` block alone |
| `:not(:not(...))` | refused, E303 | one `:not()` with several arguments |
| `!important` in `@keyframes` | refused, E205 | — |
| `!important` in the palette | refused, E405 | — |
| layout and box properties (`display`, `width`, `margin`, `padding`, `position`, `float`, `flex`, `grid-*`, `z-index`, `overflow`) | dropped, W107 | the form's layout ([Layout](../layout.md)) |
| `--row-gap`, `--column-gap` | dropped, W107 `a theme sets no gap; set it in the form` | the form's `gap` |
| `row-rule`, `column-rule` | dropped, W107 `a seam` | `<seam gaps="rows"/>` in the form |
| a background, border, mask, outline or transition longhand the language does not list (`background-attachment`, `border-inline`, `border-image-outset`, `mask-type`, `mask-clip`, `transition-behavior`) | refused, E999 | the listed longhands ([GUI.Forms theme properties](properties.md)) |
| `outline` on a part or a role | dropped, W107 `outline on a part or a role` | `outline` on the control: `button { outline: ... }` |
| `font-family: "Comic Sans MS"` | the entry is passed over, W113; with no family available and no role, the declaration is dropped | a family the program's registry has |
| `cursor`, `pointer-events`, `user-select`, `visibility`, `text-align`, `text-decoration`, `line-height`, `text-transform` | dropped, W107 | — |
| `color-scheme` outside `:root` | dropped, W107 | `:root { color-scheme: light dark; }` |

## The properties left out (W107)

A declaration of one of these names is dropped with W107, naming the property, and the
rest of the rule applies. A primitive parameter of the same name is the parameter's
(`lcd-ink`'s `margin-x` is no CSS margin).

`accent-color`, `align-content`, `align-items`, `align-self`, `appearance`,
`aspect-ratio`, `backface-visibility`, `block-size`, `bottom`, `box-sizing`,
`caret-color`, `clear`, `clip`, `column-count`, `column-fill`, `column-gap`,
`column-rule`, `column-span`, `column-width`, `columns`, `contain`, `content`,
`content-visibility`, `counter-increment`, `counter-reset`, `cursor`, `direction`,
`display`, `flex`, `flex-basis`, `flex-direction`, `flex-flow`, `flex-grow`,
`flex-shrink`, `flex-wrap`, `float`, `font-feature-settings`, `font-kerning`,
`font-stretch`, `font-variant`, `gap`, `grid`, `grid-area`, `grid-auto-columns`,
`grid-auto-flow`, `grid-auto-rows`, `grid-column`, `grid-column-end`,
`grid-column-start`, `grid-row`, `grid-row-end`, `grid-row-start`, `grid-template`,
`grid-template-areas`, `grid-template-columns`, `grid-template-rows`, `height`,
`hyphens`, `inline-size`, `inset`, `inset-block`, `inset-inline`, `justify-content`,
`justify-items`, `justify-self`, `left`, `line-height`, `list-style`, `margin`,
`margin-block`, `margin-bottom`, `margin-inline`, `margin-left`, `margin-right`,
`margin-top`, `max-block-size`, `max-height`, `max-inline-size`, `max-width`,
`min-block-size`, `min-height`, `min-inline-size`, `min-width`, `object-fit`,
`object-position`, `order`, `overflow`, `overflow-wrap`, `overflow-x`, `overflow-y`,
`padding`, `padding-block`, `padding-bottom`, `padding-inline`, `padding-left`,
`padding-right`, `padding-top`, `perspective`, `perspective-origin`, `place-content`,
`place-items`, `place-self`, `pointer-events`, `position`, `quotes`, `resize`, `right`,
`rotate`, `row-gap`, `scroll-behavior`, `tab-size`, `table-layout`, `text-align`,
`text-decoration`, `text-decoration-color`, `text-decoration-line`,
`text-decoration-style`, `text-decoration-thickness`, `text-indent`, `text-overflow`,
`text-transform`, `text-underline-offset`, `text-wrap`, `top`, `transform-box`,
`transform-origin`, `transform-style`, `unicode-bidi`, `user-select`, `vertical-align`,
`visibility`, `white-space`, `width`, `will-change`, `word-break`, `word-spacing`,
`word-wrap`, `writing-mode`, `z-index`, `zoom`.

So is every property of these families, the name or the name and a `-`: `animation`,
`column`, `flex`, `font`, `grid`, `inset`, `margin`, `overflow`, `overscroll`, `padding`,
`scroll`, `text-decoration`, `transform`. The families' members the language admits are
read first and are not dropped: `animation` and its listed longhands, the font
longhands (`font-family`, `font-size`, `font-style`, `font-weight`), `transform`, and a
named part's metrics (`height`, `min-width`, `min-height`, `padding-inline`, `gap`,
`margin-top`, `margin-bottom`), which are admitted on `::part()` and dropped with W107 on
a control or a role.

```css
button { float: left; display: flex; width: 20px; }
```

```text
sheet.theme.css:1:10: warning W107 property_not_admitted: float (in button, float)
sheet.theme.css:1:23: warning W107 property_not_admitted: display (in button, display)
sheet.theme.css:1:38: warning W107 property_not_admitted: width (in button, width)
```

```css
button::part(face) { height: 20px; min-width: 10px; padding-inline: 4px; margin-top: 2px; }
```

## The families that refuse (E999)

A property of the `background`, `border`, `mask`, `outline` or `transition` family that
the language does not list refuses the whole theme with E999 `not_yet_built`, so that no
interim meaning ships. The listed members of these families are lowered first
([GUI.Forms theme properties](properties.md)).

```css
button::part(face) { background-attachment: fixed; }
```

```text
sheet.theme.css:1:22: error E999 not_yet_built: background-attachment (in button::part(face), background-attachment)
```

```css
button::part(face) { mask-type: alpha; }
```

```text
sheet.theme.css:1:22: error E999 not_yet_built: mask-type (in button::part(face), mask-type)
```

```css
button::part(face) { transition-behavior: allow-discrete; }
```

```text
sheet.theme.css:1:22: error E999 not_yet_built: transition-behavior (in button::part(face), transition-behavior)
```

## Assumptions that do not hold

- **Nothing inherits.** A part's color and font do not follow its control or parent
  unless the rule says `inherit` on `color` or `font`.
- **Specificity alone does not reach across origins.** The base sheet's rules lose to
  every package rule, whatever their specificity; inline styles beat the theme unless the
  theme's declaration is `!important` and the inline one is not
  ([The cascade](selectors.md#the-cascade)).
- **Selectors match parts, not elements.** A rule styles a control or one of its parts
  (`::part()`, `::role()`); there is no document tree of elements, no generated content
  and no sibling order.
- **A state written after `::part()` is the same selector as one written before it**
  ([States and parts](selectors.md#states-and-parts)).
- **There is no error recovery.** One malformed rule refuses the whole sheet; CSS's
  skipping applies only to the warnings.
- **Lengths in a theme are logical units, em or device pixels.** A theme sets no layout
  length; the form owns sizes, gaps and margins.

## See also

- [GUI.Forms theme language](../theme-language.md)
- [GUI.Forms theme diagnostics](diagnostics.md)
