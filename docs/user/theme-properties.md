(theme-properties)=
# Theme properties

A property in a GUI.Forms theme is named as CSS names it where CSS has the property, and
by GUI.Forms otherwise (`shape`, `surface-finish`, `glow`, `reflection`). Each part draws
one drawing primitive: `primitive: <name>` selects it, and its parameters are then
properties under their registered names (`primitive: bulge; amplitude: 0.5`). A rule
that declares only material fields selects the `material` primitive. Geometry and layout
are not theme properties: they belong to the layout engine and to forms. This page lists
the properties by area and covers text and fonts; the detail pages cover the rest.

## Properties by area

| Area | Properties | Details |
|---|---|---|
| fills | `background-color`, `background-image`, `background` (up to 8 layers), `background-blend-mode`, `background-size`, `background-repeat` (`repeat`, `no-repeat`, and the GUI.Forms additions `mirror` and `extend`), `background-position`, `gradient-dither`, `gradient-stucco`, `overlay-image` | [Theme fills and gradients](theme-fills.md) |
| images in fills | linear, radial and conic gradients and their `repeating-` and `reflecting-` forms, images, `pattern()`, `finish()` | [Theme fills and gradients](theme-fills.md) |
| borders | `border`, `border-<edge>`, `border-width`, `border-color`, `border-style` (`solid`, `dashed`, `dotted`, `double`, `groove`, `ridge`), `border-radius` (1 to 4 values), `border-image`, `outline`, `outline-style` (`auto`, `solid`, `dotted`, `none`), `outline-offset`, `default-outline`, `keylines` | [Theme properties reference](theme-reference/properties.md#borders-and-outlines) |
| shadows and light | `box-shadow` (up to 4, `inset` admitted), `seat`, `text-shadow` (optional `spread()` on a control or named part), `glow`, `glow-placement`, `surface-finish`, `reflection` | [Seats](theme-fills.md#seats), [Text shadows](theme-fills.md#text-shadows), [Reflections](theme-filters-and-masks.md#reflections) |
| filters and blending | `filter`, `mix-blend-mode`, `isolation`, `mask-image` (up to 4 layers), `mask-mode`, `mask-composite`, `mask-size`, `mask-position`, `mask-repeat` | [Theme filters, masks and shapes](theme-filters-and-masks.md) |
| presentation | `opacity`, `scale`, `translate` | animated by `transition` ([Motion](theme-language.md#motion)) |
| shape | `transform` (`rotate()`, `scale()`) and `clip-path` (`polygon()`, `path()`), on a material | [Theme filters, masks and shapes](theme-filters-and-masks.md) |
| primitives and effects | `primitive` (including [dithered plates](theme-fills.md#dithered-plates)) and its parameters (`bake` and the light-map's, `shape` for the plates and wells: [Theme primitives reference](theme-reference/primitives.md)), the texture generators, `effect`, `effect-primary`, `effect-secondary` | [Theme light maps, generators and effects](theme-light-maps.md) |
| text | `color`, `muted-color`, `glyph-color`, `fill-text-color`, `font` | below |
| fonts | `font-family`, `font-size` (4px to 96px, or em of the control's own size), `font-weight` (`normal`, `bold`, 100 to 900), `font-style` (`normal`, `italic`), `letter-spacing` (`normal`, px or em) | below |
| dials, overlays, progress stripes, node canvas | `stroke-width`, `needle-shape`, `scrim-color`, `ring-style`, the `stripe-` properties, the node canvas's part fields | [Control-specific theme properties](theme-control-parts.md) |
| windows and popups | `backdrop`, `backdrop-filter`, `band-width`, `band-color`, `band-lit-color`, `band-effect` | [Theme rules for windows and popups](theme-surfaces.md) |

A named part's recipe takes `height`, `min-width`, `min-height`, `padding-inline`, `gap`,
`margin-top` and `margin-bottom`; on a control or a role they are warnings that drop the
declaration (W107). These are always warnings that drop the declaration: `rotate`,
`transform-origin` and the other `transform-` longhands, text decoration and spacing, and
the other layout properties (`width`, `margin`, `padding` and the rest). A `background-`,
`border-`, `mask-`, `outline-` or `transition-` property the table does not list
(`background-clip`, `border-inline`, `mask-type`) is an error, E999, that refuses the
theme.

## Borders and keylines

- `outline` and its longhands are the focus ring's, set on a control. The window draws
  the control's outer ring itself ([Input and focus](input-and-focus.md)); an inner
  focus cue, a part whose name ends `-focus` such as `list-box::part(row-focus)`,
  `::part(cell-focus)` or `::part(tab-focus)`, takes them too, and a rule naming the cue
  sets its ring over the family's. On any other part they are dropped with a warning.
- `focus-mark: none | <width> <inset> <share>`, on an inner focus cue only, draws a bar
  `<width>` wide at the cue's leading edge in place of its ring, inset from top and bottom
  by the lesser of `<inset>` and `<share>` of the cue's height (a number up to 0.5 or a
  percentage up to 50%), in the focus color. Forced colors, `outline-style: solid` and
  dotted focus keep the ring. GUI.Theme sets `::part(row-focus), ::part(cell-focus)
  { focus-mark: 2px 4px 25%; }`.
- `default-outline: <width> <color>`, on a control, is the default button's second
  perimeter.
- `keylines` is `none`, or one or two comma-separated rings of one to four colors in box
  order: lines one unit wide, the first ring one unit inside the border and the second
  inside it.

## Text

- `color` is the text color.
- `muted-color`, `glyph-color` and `fill-text-color` are the recipe's secondary text
  color, its glyph color, and its text's color where the text lies over a fill such as a
  value bar's. They are set on a control or a named part, such as
  `group-box::part(caption)`, never on a role.
- `font: <role>` picks a font role: `ui`, `field`, `caption`, `heading`, `title` or
  `monospace`.

## Fonts

The font properties style a control's own text, the font it holds; its fixed secondary
text keeps its fonts. `font-family` names families bundled with every program, never a
host font: a comma-separated list, quoted or not and in any case, optionally ended by one
of the three roles `control`, `content` or `monospace`:

```css
button { font-family: Selawik; }
label.heading { font-family: "Portsmouth Rapids", Carlito; }
text-box.code { font-family: Selawik, monospace; }
```

The bundled families are `Portsmouth Rapids`, `Carlito`, `Cousine`, `Selawik`,
`Selawik Semibold`, `Arimo`, `Tinos` and `Portsmouth Mono`
([GUI.Forms factory bundle](factory-bundle.md#families-and-uses)). The first listed family the program has draws
first, with its face nearest the requested weight and slant. Faces are never
synthesized: Selawik has no italic, so italic text draws its upright face. The other
families follow in order, and the role's faces draw whatever no family covers.

A role's family written alone stands for its role: `Portsmouth Rapids` is `control`,
`Carlito` is `content`, `Cousine` is `monospace`. Without a written role, a list
beginning with a role's family takes that role, and any other list the content role.
`monospace` as the last entry is the monospace role.

CSS generic families, unquoted, can stand anywhere in the list and draw bundled
families. CSS leaves a generic's face to the browser; GUI.Forms maps them
(`generic_font_families`):

| Generic | Draws |
|---|---|
| `sans-serif`, `system-ui`, `ui-sans-serif`, `ui-rounded`, `cursive`, `fantasy`, `math`, `fangsong` | Carlito |
| `serif`, `ui-serif` | Tinos |
| `monospace`, `ui-monospace` | Cousine |
| `emoji` | no family: the bundled emoji face draws emoji in every font |

A name no bundled family has that is not a generic (a host font such as Arial, or a
quoted `"serif"`) is passed over with warning W113 (`font_family_unavailable`), and the
next family or the role draws. When no family in the list is available and no role is
written, the declaration is dropped with that warning. A list holds at most five
families.

A font is a layout input, and a control's states change without a layout, so the font
properties are the control's at rest. They are admitted on a control and on a named part
(`group-box::part(caption)`); a named part's font can follow its states, and the
control lays the part out for the widest of them. They are warning W107
(`property_not_admitted`), dropping the declaration, on a role, in a state rule that
names no part, in a relation-fact rule and in a `:family()` rule. They can differ by color
scheme under `@media (prefers-color-scheme: dark)`. A font set in code (`set_font`) wins over the
theme's. A change of the resolved font measures the control again. `font-variant`,
`font-stretch`, `line-height` and the rest of CSS typography are warnings.

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| A control's font | `Font = new Font("Segoe UI", 9)` with any installed family | `font-family` from the bundled families; `set_font` in code |
| Flat or 3-D look | `FlatStyle`, `BorderStyle` | `border-style`, `box-shadow`, `seat`, `keylines` |
| Rounded corners | Owner draw or a region | `border-radius` |

## See also

- [GUI.Forms theme language](theme-language.md)
- [Theme values](theme-values.md)
- [GUI.Forms factory bundle](factory-bundle.md)
