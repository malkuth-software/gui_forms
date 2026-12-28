(theme-filters-and-masks)=
# Theme filters, masks and shapes

A GUI.Forms part's finished material can be transformed, clipped to an outline,
filtered, masked, blended and reflected. On a part these apply to the part alone; on a
rule that names no part they apply to the control with everything drawn inside it, as
CSS's `filter` and `mask` apply to an element and its descendants. Every color stage is
an integer matrix or a 256-level table, so a filter gives the same bytes on every host.
The properties are listed in [Theme properties](theme-properties.md#properties-by-area).

## Transform

A material's `transform` is `none`, or a list of `rotate(<angle>)` and
`scale(<number> [, <number>])`, a scale factor being a number or a percentage. It turns
and scales the whole material, shadows and glows included, about the center of its box.
The list composes as CSS composes it, the last function first:
`transform: rotate(90deg) scale(2)` doubles the face, then turns it a quarter clockwise.

What the material paints and repaints grows with it: the box and the reach of its
shadows and glows, turned and scaled about the center, bound both, so a face scaled to
1.5 repaints its whole scaled box and a turned box its turned corners, nothing cut. For a
turn, the repainted rectangle is a little larger than the turned box, computed so that it
never shrinks for a larger box. A transform's entries are at most 64 in size, and it must
not flatten the face (`scale(0)` refuses the theme). There is no `transform-origin`: the
center is the only origin.

## Clip path

A material's `clip-path` (`none`, `polygon()` or `path()`) draws only the inside of an
outline: the face, its shadows, glows, filters and reflection alike.

- `polygon([nonzero | evenodd,] <x> <y>, ...)` takes 3 to 8192 vertices, each a length
  or a percentage of the box. An em length refuses the theme, so the outline never
  follows the font.
- `path([nonzero | evenodd,] "<SVG path data>")` takes every SVG path command (`M`, `L`,
  `H`, `V`, `C`, `S`, `Q`, `T`, `A`, `Z`), absolute or relative, in pixels from the box's
  top-left corner, up to 8192 points after lowering. That is what one string can hold,
  because a string is at most 4096 bytes (E505) and a byte of path data adds at most two
  points. A longer path is refused with E403 (`value_out_of_range`), the detail naming
  the limit.
- `path([nonzero | evenodd,] box <w> <h>, "...")` draws the path on a `w` by `h` grid
  stretched over the box, so an icon's outline (`box 24 24`) fits any size.

The path data is read by STXlib's path reader, the one the SVG reader uses
([GUI.Forms and SVG](svg.md)). `S` and `T` become a cubic and a quadratic whose first control point is
the previous curve's last one reflected about the current point, as in SVG. An arc
becomes cubic curves by a fixed subdivision: SVG's conversion to a center and sweep
(radii enlarged when too small for the endpoints, a zero radius drawn as a line, an arc
to its own start drawn as nothing), then ceil(sweep / 90°) equal pieces (one to four),
each a cubic whose handles are 4/3 tan(piece / 4) of the radius, ending exactly at the
arc's end point.

The outline lies in the box's own coordinates, so a `transform` turns it with the face.
The reference box is always the part's box: a box keyword, another basic shape or a
`url()` refuses the theme. Both are drawn by a transform group and a path clip around
however the part is drawn, so a baked face composites under the path's coverage mask, the
same on every host. For example, a tab's slanted face:
`clip-path: polygon(10% 0, 90% 0, 100% 100%, 0 100%)`.

## Filters

`filter` takes CSS's `brightness()`, `contrast()`, `saturate()`, `grayscale()`,
`sepia()`, `invert()`, `hue-rotate()`, `blur()` and `drop-shadow()`, and three GUI.Forms
color functions:

- `fill(<color>)` paints every covered pixel in the color and keeps its coverage: the
  color channels become the color's, and the alpha is the pixel's times the color's.
- `duotone(<dark>, <light>)` maps each pixel's luminance
  L = 0.2126 R + 0.7152 G + 0.0722 B (on the sRGB-encoded values) from dark at 0 to light
  at 1, keeping its alpha; the colors' own alpha is not read.
- `tritone(<shadow>, <midtone>, <highlight>)` maps luminance through the three colors:
  shadow at 0, midtone at one half and highlight at 1.

`duotone()` and `tritone()` mix their colors in linear light, as a gradient does.
`fill()` is a color matrix, composed with the CSS color functions in order. `duotone()`
and `tritone()` are the luminance matrix followed by a color table: each straight
channel, rounded to 8 bits once, is looked up in a table of 256 levels made when the
theme compiles. After either, a function that reads only its own channel
(`brightness()`, `contrast()`, `invert()`, `opacity()`) folds into the table. One that
mixes channels (`saturate()`, `grayscale()`, `sepia()`, `hue-rotate()`, `fill()`), a
second `duotone()` or `tritone()`, and either after `drop-shadow()` refuse the theme. For
example, `filter: tritone(#14213d, #fca311, #e5e5e5)`.

## Named filters

`@filter <id> { ... }` declares a filter at the top level of a sheet, and
`filter: url(#<id>)` (or `url("#<id>")`) composes it into a list where it stands,
anywhere a color function may stand. A rule may name a filter declared after it, and the
last declaration of a name wins. The block holds SVG's color primitives in CSS form:

- `color-matrix` is feColorMatrix: 20 numbers (the red, green, blue and alpha rows, each
  four factors and an offset, on straight color from 0 to 1), or `saturate(<number>)`,
  `hue-rotate(<angle>)` or `luminance-to-alpha`. Several compose in order.
- `component-transfer` is feComponentTransfer: up to four `<channel> <function>` pairs,
  the channel `red`, `green`, `blue` or `alpha`, the function `identity`,
  `table(<n> ...)`, `discrete(<n> ...)` (1 to 32 values), `linear(<slope> <intercept>)`
  or `gamma(<amplitude> <exponent> <offset>)`. A channel not named is unchanged. At most
  one, after every `color-matrix`.

A filter lowers to the same color stages as `tritone()`: the matrix, then a 256-level
table per channel, so a list holds at most one table (a `tritone()` or a filter with a
`component-transfer`). A name no `@filter` declares is an error (`E413`):

```css
@filter warm {
  color-matrix: saturate(0.6);
  component-transfer: red linear(0.9 0.1);
}
button::part(face) { filter: url(#warm) brightness(1.1); }
```

## Masks

A material's mask fades the whole finished part, its shadows and glows included.

- `mask-image` is `none` or up to 4 comma-separated layers, the top layer first as in
  CSS, each a gradient or an image. At most one may be an image; CSS allows any number.
- `mask-mode` reads each layer's weight: `alpha`, the layer's alpha (also `match-source`,
  because every layer is an image or a gradient); `luminance`,
  0.2126 R + 0.7152 G + 0.0722 B of the layer's premultiplied color on its sRGB-encoded
  values; or the GUI.Forms additions `inverse-alpha` and `inverse-luminance`, one minus
  either.
- `mask-composite` joins each layer to the layers beneath it, with w the layer's weight
  and c theirs: `add` gives w + c (1 - w), `subtract` w (1 - c), `intersect` w c and
  `exclude` w (1 - c) + c (1 - w); the bottom layer's is not read.
- `mask-size`, `mask-position` and `mask-repeat` place an image layer as the matching
  `background-` properties place an image, `mirror` and `extend` included; a gradient
  layer covers the box.

Each list is in CSS's order, the top layer first, and a short list repeats over the
layers. Outside the box each layer continues at its edge value, so a shadow fades with
the face beside it. The `mask` shorthand, `mask-clip`, `mask-origin` and `mask-type` are
errors (E999) that refuse the theme. A face that fades from the top, except under a hole the lower layer cuts:

```css
button::part(face) {
  mask-image: linear-gradient(black, transparent), radial-gradient(circle 6px, black, transparent);
  mask-composite: subtract;
}
```

## Content effects

On a rule that names no part, role or item (a `:family()` rule included), `filter` and
`mask-*` are the control's content effect: the control and everything drawn inside it, its children included, are
drawn into one group, and the group's image passes the filter's color stages, then its
blur, then the mask, before it is shown. `button { filter: grayscale(1) blur(1px); mask-image: linear-gradient(black, transparent) }`
grays, softens and fades a button with its label and glyph together, where
`button::part(face) { ... }` does it to the face alone. A panel's filter grays everything
in it.

- The effect takes the color functions, `url(#<id>)` and `blur()`. Its blur is in
  logical units, read as `filter_blur` is (the standard deviation is half of it), at most
  16 (`maximum_paint_group_effect_blur`).
- Its mask takes up to 4 gradient layers with `mask-mode` and `mask-composite`.
- `drop-shadow()` and an image mask layer refuse the theme (`E405`), the detail naming
  `::part(face)`; so do an em length and `currentcolor` in the effect. `mask-size`,
  `mask-position` and `mask-repeat`, which place only an image, are warnings that drop
  the declaration (`W107`).
- A damage inside the control spreads by the effect's reach: 1.5 times the blur, rounded
  up, plus 3 units.

A program can also set `PaintGroupEffect::drop_shadow` on an isolated
group. Its alpha casts the shadow before the other stages run. Offsets
on each axis and the blur radius are limited to 16 logical units.
Forced colors suppress a control's group shadow.

Code sets the same effect with `Control::set_content_effect` (C:
`gf_controls_table.set_content_effect`), which wins over the theme's. Under forced high
contrast, the effect's color stages (the color functions, `fill()`, `duotone()`,
`tritone()`, the color matrix and the tables) are not applied, so the user's contrast
colors are not recolored; its blur and mask stay, and an effect of color stages alone
draws no group. This holds for the theme's effect and the one set in code alike.

## Blend modes

The separable blend modes (`mix-blend-mode` on a part, `background-blend-mode` between a
material's fill layers) are `normal`, `multiply`, `screen`, `overlay`, `darken`,
`lighten`, `color-dodge`, `color-burn`, `hard-light`, `soft-light`, `difference` and
`exclusion`. They follow Compositing and Blending Level 1: each color channel is
s × (1 − αd) + d × (1 − αs) + αs × αd × B(d, s), with B the mode's function of the
straight colors. A part's blend is drawn in integers on premultiplied 8-bit color
(soft-light's square root an exact integer one), so it gives the same bytes on every
platform; a fill layer's blend is drawn in the material kernel's precision. `hue`,
`saturation`, `color`, `luminosity`, `plus-lighter` and `plus-darker` are refused.

## Reflections

`reflection: none | <edge> [<gap> [<reach>]] [<start> [<end>]] [backplane]` mirrors the
part's finished face (its fills, borders, glows, filters and mask; not its text), or with
`backplane` the window's backplane under the part (as glass samples it), about one edge
into the space past it.

- The edge is `above`, `below`, `left` or `right`, as in `-webkit-box-reflect`.
- The gap and the reach are lengths: 0, and the rest of the 8 units a reflection may
  reach, by default; together at most 8 units.
- The start and end are the opacity next to the edge and at the far end, numbers or
  percentages, 0.5 and 0 by default. A unitless 0 is a length until an opacity has been
  read, so `below 0 6px 1 0` is a gap of 0.

The reflection is drawn beneath what the face draws past that edge, and is omitted under
high contrast and reduced transparency. A part drawn in the backplane plane reflects no
backplane. For example, `reflection: below 1px 6px 40% 0` or
`reflection: below 6px 30% backplane`.
[GUI.Forms transparency, glass and reflections](transparency.md) covers glass and the
backplane.

## See also

- [Theme properties](theme-properties.md)
- [Theme fills and gradients](theme-fills.md)
- [GUI.Forms and SVG](svg.md)
