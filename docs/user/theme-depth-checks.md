(theme-depth-checks)=
# Perceptual depth checks

A GUI.Forms theme can state which layer of depth each control family sits on, which
colors it keeps for one meaning, and which relations between its layers and states must
hold. The GUI.Forms theme compiler then checks the compiled theme against them, in light
and, where the theme has a dark variant, in dark: a broken contrast relation refuses the
theme, and any other broken relation is a warning. A sheet that uses none of this
compiles without these checks. No Windows Forms or WPF mechanism checks a theme's colors;
contrast there is checked by tools such as Accessibility Insights after the fact.

## Layers

The layers are, back to front, `back`, `surface`, `raised` and `overlay`, with two marks
drawn on a layer, `ink` and `accent`. Each family has a default layer:

| Layer | Families |
|---|---|
| `back` | window |
| `surface` | panel |
| `raised` | card, editor, button, choice, command-button, notice |
| `overlay` | menu-item, tool-tip |
| `accent` | accent-button, selection, progress, link, visited-link, badge |

`layer: <layer>` restates a family's layer, in a rule of `:family()` selectors alone
(anywhere else it is W107 and dropped): `:family(card) { layer: overlay }`. A palette role
may name the layer it paints after its colors, last:
`ink-on-chrome: #153765 on #d2e4fb layer(back)`. The depth report lists both.

## Reserved colors

`reserved: <name> role(<role> [foreground | background])` or `reserved: <name> <color>`
on `:root` keeps a color for one meaning, as each scheme resolves it: a role's dark
variant in dark, and a literal written under `@media (prefers-color-scheme: dark)` for
dark alone. GUI.Forms' theme reserves `active-gold` (`role(ink-on-gold background)`).

## Relations

`@relations { <name>: <form>; ... }` holds one named rule per declaration. Lightness is
the perceived lightness Y^0.55, with Y the WCAG relative luminance. A layer's color is
its first family's resting face over the layers behind it: back over white, surface over
back, the rest over surface.

| Form | Holds when |
|---|---|
| `order(<layer>, <layer>, ...)` | each layer is lighter than the one before: in dark by at least 0.01; in light lighter or equal, an equal one carrying a shadow |
| `order(<state>, <state>, ...) [within(<family>)]` | each state is no lighter than the one before (deeper is darker), for the family named or else every family a user acts on (button, accent-button, command-button, choice, menu-item); the states are `rest`, `hover`, `pressed`, `selected` and `disabled` |
| `step(<layer>, <layer>, <least>, <greatest>)` | the lightness step between the two layers lies in the bounds |
| `near(<state>, <state>, <least>, <greatest>) [within(<family>)]` | the lightness distance between the two states lies in the bounds: a quiet hover is noticeable but no jump |
| `distinct(<layer or family>, reserved(<name>), <margin>)` | the OKLab distance between the two colors is at least the margin |
| `contrast(ink, <layer, family or every-layer>, <ratio>)` | each family's text on its face, at rest, hover, pressed and selected (not disabled), meets at least the WCAG ratio |
| `recede(<layer>, <layer>, ..., <step>)` | back to front, in atmospheric order: the further back a layer, the grayer its ground, each layer's OKLab chroma below the next one's by at least the step |

Recession is a property of the layers' flat grounds, never a gradient inside a control,
so no border cuts across it.

A broken `contrast` relation refuses the theme (E420 `relation_contrast_broken`); any
other broken relation is a warning (W406 `relation_broken`), and the theme is kept. A
rule named again replaces the earlier one, so a package may restate a base's. A layered
user theme is not checked alone.

GUI.Forms' theme states `text-on-layers: contrast(ink, every-layer, 4.5)`,
`quiet-hover: near(rest, hover, 0, 0.14)` and
`accent-apart: distinct(accent, reserved(active-gold), 0.03)`, which every package
compiled onto it inherits. It states no depth order: its window and panel share one
ground, and in dark a pressed command button or menu item is lighter than at rest.

## Seeded themes

`@seed { accent: <color>; elevation-step: <number>; gold: <color>; gold-margin: <degrees>; }`
derives the theme from one color, as the familiar theme `lodestone` is derived
([GUI.Forms themes: the built-in themes](themes.md#the-built-in-themes)). The sheet is compiled
again onto the theme its seed derives, whose base declares the 26 built-in color roles
from the seed (light, and dark under `@media (prefers-color-scheme: dark)`), so `role()`
reads the seed's colors, reserves the derived gold and states the seeded relations.
Everything the sheet writes stands over what the seed derives.

| Descriptor | Values | Default | Effect |
|---|---|---|---|
| `accent` | a color | required | the seed |
| `elevation-step` | 0.005 to 0.12 | 0.035 | the lightness step between layers |
| `gold` | a color | #ffcf66 | the reserved active gold |
| `gold-margin` | degrees of hue | 30 | how far the accent is kept from the gold |

The layers are tinted toward the accent's hue, least at the back and more on each layer
in front (atmospheric order, `depth-recede`). A seeded theme does not follow the host's
accent.

## What the checks measure

A relation measures each layer's and family's resting face as the compiler resolves it,
never the rendered pixels. The face's fills are composited over the layers behind it at
17 positions (0, 1/16, ..., 1 along each gradient) and averaged into one color.

| Fill layer | Sampled |
|---|---|
| A solid color | at every position |
| A linear, radial or conic gradient | at the 17 positions along its stops |
| A stretched bundled image | at 17 points of the decoded image, on an 8 by 8 grid |
| A pattern, a finish or any other image | not sampled |

Two limits follow from the average. A highlight or reflection that crosses the letters
lowers the contrast where it lies and barely moves the mean, so the light and dark ends
of a gradient face are inspected on screen. A face with a layer that is not sampled has
no measure: its rows have `known` false (`ThemeRelationRow`,
`ThemeDepthLayerRow::sampled` for a layer), pass, and print as `not measured`. A tool
that counts passes reads `known` first.

A ratio is a floor, not a test of reading. Grain at the scale of the strokes hides letters
at a passing ratio, and two inks of one luminance can differ widely in chroma. `near`
bounds a change of lightness between two states; it says nothing about whether text reads.
The generator behind `build_perceptual_theme` separates text from its ground by 0.577 in
Y^0.55 (`perceived_text_distance`,
{src}`include/gui_forms/theme/perception/perception.hpp`).

## Reading on texture and night grounds

GUI.Theme's reading rules cover what a ratio does not:

- Long passages take subdued inks; the brightest colors go to small signals.
- Text lightness stays independent of the accent's saturation.
- Headings, body text and fine detail are checked over the finished surface at reading
  size, because grain near the scale of the strokes hides letters at a passing ratio.
- Where text is hard to resolve, size, weight and the display's light output change
  before color does.

## Specifying a color

A color in a GUI.Theme package does one job, and its record says which. Each family has a
permanent name and version, and each use records:

- its sRGB reference and OKLCH coordinates;
- the ground or surround it was measured on;
- its state and any material stops.

One rendered control at its intended size is the visual reference, so a name such as
*Fern · night · ink* names a reproducible pairing. The same family's wash has a record
of its own.

GUI.Theme's chart sets the margins for flat parts:

| Element | Start | Target |
|---|---|---|
| Ink | OKLCH lightness 0.50, moved toward the readable pole | 7:1 on the paper, and 4.5:1 on its family's wash, measured on the rounded swatch |
| Line | | 3:1 |

A gradient or textured face is outside the chart, and its proof is the measurement above
plus inspection on screen. Where several categories coexist, six series in a chart for
example, each is chosen for its least pairwise distance across normal and simulated
color-vision views and carries a second cue, a label or a mark shape.

## The depth report

`gui_forms_theme_check --depth [<package>...]` prints, for the packages compiled onto the
base (or the base alone), or with `--familiar <id>` for a familiar theme:

- each layer's family, ground, lightness, step, chroma, ink and contrast per scheme;
- every relation with its measure, bounds and verdict;
- the families and roles the sheet placed;
- each reserved color with the nearest layer ground.

```sh
gui_forms_theme_check --depth themes/my_app
gui_forms_theme_check --depth --familiar gui-theme
```

A relation's verdict is `ok`, `warn` (W406) or `ERROR` (a broken `contrast` relation,
E420), followed by its measure and bounds, or by `not measured`. The Gallery's Perceptual depth page draws the window's theme the same way.
`read_theme_depth` and `theme_depth_report` are the library's functions.

## Where it lives

- {src}`include/gui_forms/theme/perception/theme_depth.hpp`: `read_theme_depth`,
  `theme_depth_report`.
- {src}`tools/theme_check/theme_check.cpp`: `gui_forms_theme_check`.

## See also

- [Theme compilation](theme-compilation.md)
- [Theme color schemes and media queries](theme-color-schemes.md)
