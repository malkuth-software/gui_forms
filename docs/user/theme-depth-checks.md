(theme-depth-checks)=
# Perceptual depth checks

A GUI.Forms theme can state which layer of depth each control family sits on, which
colors it keeps for one meaning, and which relations between its layers and states must
hold. The GUI.Forms theme compiler then checks the compiled theme against them, in light
and, where the theme has a dark variant, in dark: a broken contrast relation refuses the
theme, and any other broken relation is a warning. A sheet that uses none of this
compiles without these checks. No Windows Forms or WPF mechanism checks a theme's colors;
contrast there is checked by tools such as Accessibility Insights after the fact.

## Reading a contrast result

Measure the ink against the material where it appears. A mean face
colour can hide a reflection crossing the letters. Inspect both the
light and the dark ends of a gradient, and composite translucent ink
before computing contrast. The current sampler uses 17 positions on
gradients. A narrow highlight can fall between them. Where the report
says “not measured”, inspect the rendered control at its intended scale.
An unknown relation can have `passed` set so it does not block compilation.
Check `known` before counting a pass.

The reference for reading is `#82B361` on `#111111`, about 7.71:1.
Pure black gives 8.57:1 for the same green. These values describe
one pair and a comparison. The older generator's 0.577 separation
and saturation choices remain compatibility parameters.

Use `near` to flag a change of lightness for review. Two inks with
the same luminance can have very different chroma. Compare complete
controls at the same scale and state, then inspect the reading area,
a thin outline and a selected value separately. A warning about hover
distance does not determine whether text is readable. Programs can
still choose stricter warning handling than the compiler.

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
| `near(<state>, <state>, <least>, <greatest>) [within(<family>)]` | the absolute change in Y^0.55 of the representative faces lies within the authored bounds |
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
derives the theme from one color using the same rules as
`build_perceptual_theme`. The sheet is compiled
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

## The depth report

`gui_forms_theme_check --depth [<package>...]` prints, for the packages compiled onto the
base (or the base alone), or with `--familiar <id>` for a familiar theme:

- each layer's family, ground, lightness, step, chroma, ink and contrast per scheme;
- every relation with its measure, bounds and verdict;
- the families and roles the sheet placed;
- each reserved color with the nearest layer ground.

The Gallery's Perceptual depth page draws the window's theme the same way.
`read_theme_depth` and `theme_depth_report` are the library's functions.

## Where it lives

- {src}`include/gui_forms/theme/perception/theme_depth.hpp`: `read_theme_depth`,
  `theme_depth_report`.
- {src}`tools/theme_check/theme_check.cpp`: `gui_forms_theme_check`.

## See also

- [Theme compilation](theme-compilation.md)
- [Theme color schemes and media queries](theme-color-schemes.md)
