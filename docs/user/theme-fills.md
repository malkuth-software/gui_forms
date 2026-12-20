(theme-fills)=
# Theme fills and gradients

A GUI.Forms part's material is a stack of fill layers (colors, gradients, images,
procedural patterns and surface finishes) under its borders and shadows. Gradients mix in
linear light by default, every procedural layer is computed in integers, and every fill
gives the same bytes on every host. A browser mixes CSS gradients on sRGB-encoded values;
GDI+ `LinearGradientBrush` mixes in sRGB unless `GammaCorrection` is set. The fill
properties are listed in [Theme properties](theme-properties.md#properties-by-area).

## Gradients in linear light

Between two color stops, both are decoded from sRGB to linear light, mixed
premultiplied there, and the mixture is encoded back to an sRGB color. A gradient from
red to blue passes through a brighter purple (188, 0, 188 at the middle) than CSS draws
(128, 0, 128), and a black to white gradient is 188 gray at its middle. Alpha mixes as it
is, and a stop fading to transparent fades the other stop's color. The conversions are
integer tables, so a gradient has the same bytes on every host. This holds for every
gradient GUI.Forms makes: material layers, the painter's gradient fills, GUI.Drawing
brushes and the `duotone()` and `tritone()` tables. Hard stops, solid fills and
`color-mix(in srgb, ...)` are unchanged.

A gradient may name the space it mixes in, as CSS Color 4 writes it, at the start or the
end of its first argument: `linear-gradient(to bottom in srgb, #c4cbd7, #1d2538)`,
`radial-gradient(in srgb, red, blue)`. `in srgb` mixes premultiplied on the sRGB-encoded
values, as CSS does by default; `in srgb-linear` is the default and changes nothing. Any
other space refuses the theme.

The layer keeps its space and its stops, and the material kernel mixes them in that
space exactly: each bake builds the layer's ramp once, and every pixel mixes its two
neighboring stops as CSS does, to the byte (or between bytes, for a dithered material).
Two routes draw a material's layers with the painter's gradient fills, which mix in
linear light: a large part's wash, which leaves an `in srgb` gradient in the bake, and a
minimal painter (one that neither records nor bakes), which draws an `in srgb` gradient
with stops added between its own until its linear-light ramp is within a step of the
sRGB ramp, within 32 stops.

The ColorPicker's saturation and value field and its hue strip are not gradients. A
picker must show the exact color under the pointer, so they are drawn pixel by pixel
from HSV.

## Gradient forms

- **Radial focus.** A `radial-gradient()` may name a focus after its center,
  `focus <position>` (a GUI.Forms addition): the first stop lies there and the rings grow
  from it to the ending shape, so a lens can be lit off center, as in
  `radial-gradient(at 50% 50% focus 30% 40%, white, #4060a0)`. The focus must lie inside
  the ending shape; for a box where it does not, the gradient is drawn about its center.
  A `repeating-radial-gradient()` or `reflecting-radial-gradient()` takes one too: its
  periods are counted from the focus, which must lie inside one period's ellipse.
- **Reflecting gradients.** `reflecting-linear-gradient()`,
  `reflecting-radial-gradient()` and `reflecting-conic-gradient()` (GUI.Forms additions)
  are written as the `repeating-` forms and repeat in the same periods, but each period
  is the one before it mirrored, so the colors run there and back without a seam:
  `reflecting-linear-gradient(90deg, #303030, #a0a0a0 8px)` is a brushed bar of soft
  ridges. A reflecting conic gradient whose periods do not divide the turn into an even
  count meets unmirrored at its `from` angle. A reflecting radial gradient takes at most
  15 color stops.

## Dither

`gradient-dither: none | ordered | blue-noise` sets how the material kernel quantizes a
part's finished pixels to 8 bits. `none` rounds. `ordered` adds an 8 x 8 Bayer threshold
and `blue-noise` a 64 x 64 blue-noise threshold to each device pixel, so a smooth,
low-contrast gradient over a large face shows no bands. It covers the whole material:
gradients, a finish or pattern under them, shadows and edges. The pattern is anchored to
the part's first device pixel, so it moves with the part when it scrolls. It is the same
on every host, and any repaint rectangle gives the bytes of a full repaint.

The cost is a fixed amount per device pixel at quantization. A tall face at a high scale
can exceed the bake budget with a dither, because each slice reference then holds a
whole period of the pattern (8 or 64 pixels). The dither gives way first, never the
material: such a face is drawn with the ordered table in place of blue noise, or with no
dither, whichever fits. The `engine_dither_degradations` statistic counts each step. The
Gallery's theme has an opt-in class, `.metallic-fade`, that uses it: a thin fade with a
one-unit edge catch over a panel's or a group's own color.

## Stucco transitions

`gradient-stucco: none | <length>` draws a part's linear gradients' transitions as a
coarse ordered dither instead of a smooth blend. Where two stops meet, the later stop's
color scatters over the earlier one in square cells of the given size (logical units, at
most 32px), by a 4 x 4 Bayer threshold of each cell's place, so the share of later-stop
cells grows across the transition. This is how a watercolor edge breaks one wash into
another, and how a Watercolor-style title bar dissolves its light ground under the title
into the deeper bar beyond: place the transition where the content ends, for example
`background: linear-gradient(to right, #e8e4f0, #e8e4f0 40%, #a89cc0 70%); gradient-stucco: 3px`.
The cells are anchored to the part's first device pixel. Radial and conic gradients stay
smooth, and a stuccoed part is baked whole, never in slices. `none` (or 0) is the
default. Only the material primitive draws it, so a rule of the built-in families draws
it only where it also selects `primitive: material`.

## Rim relief

Rim relief is deprecated: GUI.Theme draws none, and it stays for the
compatibility packages that use it (`gui-material`). New themes take depth
from [dithered plates](#dithered-plates), seats and shadows.

`rim-relief` takes `none` or a mode, a positive width and a strength from
0 to 1. A percentage also works for strength.

| Mode | Side of the outline | Top and left | Maximum width |
|---|---|---|---|
| `raised` | inside | light | 64px |
| `sunk` | inside | shade | 64px |
| `outer-raised` | outside | light | 8px |
| `outer-sunk` | outside | shade | 8px |

The width of an exterior rim counts toward visual overflow. The part
keeps its layout and hit bounds. Give it space inside any clipping ancestor.

```css
button::part(face) {
  rim-relief: outer-raised 7px 0.83;
  rim-light: #ffffffee;
  rim-shade: #2c365c57;
}
button:active::part(face) { rim-relief: outer-sunk 7px 0.83; }
```

One square dot occupies a quarter of each lattice cell. Its side is the
display scale rounded to a whole device pixel, at least one. The outline
normal faces light from the upper left. At distance *d* the tone falls
as `1 - (d / width)^2.2`. The far side receives 0.7 of the light.
A 4 by 4 Bayer table quantizes each side to three steps after normalizing
its strongest tone and applying the strength.

An interior rim mixes the first fill color toward `rim-light` and
`rim-shade`. An exterior rim composites one third, two thirds or all of
the specified alpha over the local ground. This lets the same cached
piece shade a different part of the window as the control moves.
The material primitive draws the rim. Forced colors drop it. An invalid
band or strength produces E403.

## Dithered plates

A selected row or latched tool can use `primitive: dithered-plate`.
The plate uses the same three light fields and dot lattice as an active
dithered bulge. Its amplitude is fixed. The engine caches the result
and bakes it again on a state, size, scale or theme change. The
animated bulge retains its separate frame budget.

```css
ribbon::part(command-face):checked { primitive: dithered-plate; }
```

A plate has three stops for its lit dots (`lit-1` through `lit-3`),
three for the body (`body-1` through `body-3`) and three for shade
(`shaded-1` through `shaded-3`). The gradient uses `plate-top` and
`plate-bottom`, with a `plate-border` keyline. Pressing reverses the
normal and uses `plate-pressed-top` and `plate-pressed-bottom`. The
defaults are gold. Set all fourteen colors together for a different
palette.

For a stationary field on a list's own paper, set `plate-backing` to `0`.
The default is `1`. A value below `0.5` omits the plate, border and
middle set of dots. The six light and shade colors draw the same relief
as an unbacked bulge at full amplitude, including its pressed orientation.
This lets a wide row keep the fine field at high display scales. Use a
bulge when the amplitude itself needs to change over time.

```css
:family(selection)::part(row):hover {
  primitive: dithered-plate;
  plate-backing: 0;
  lit-1: #cfdef6;
  lit-2: #e4efff;
  lit-3: #f8fbff;
  shaded-1: #8fb7ea;
  shaded-2: #538ad2;
  shaded-3: #285da6;
}
```

Keep the field on an object's face, row or cell. A character range uses
a continuous highlight with square ends. The content editor receives
text already painted by the application, so the highlight has to let
the ink through. Adjacent selected clusters share one painted band.
Their individual rectangles are still available to the application.

## Text shadows

`text-shadow: 0 0 2px #ffffffcc` draws a soft copy of the glyphs under
the sharp run. The CPU painter derives its shadow from the isolated
glyph coverage. A text inspector sees one run in its actual ink color.
Use it on a control or on a named part such as
`list-view::part(text):state(selected)`. The rest of the row stays
clear. Each offset can range from −16px to 16px and blur from 0 to 8px.
An optional final `spread()` expands the glyph mask along both axes
before the blur. It accepts a nonnegative length up to 8px. The painter
rounds the distance to the nearest device pixel. A painter without
group effects skips a blurred or expanded shadow. Forced colors omit
all text shadows.

A halo in the ground's own colour softens a textured ground behind each
word; the glyphs keep their coverage.

```css
label { text-shadow: 0 0 6px #e7e9f5 spread(3px); }
```

## Patterns

`pattern(<name>, <ground>, <figure> [, <tile>])` is a procedural pattern in two colors:

| Pattern | Look | Default tile |
|---|---|---|
| `checker` | a checkerboard; at 2px, a 50% dither of logical pixels, as a Windows scroll track | 2px |
| `felt`, `wood-grain`, `paper-fibre`, `brushed-metal` | the named surface | 64px |
| `pinstripe` | fine stripes | 4px |
| `carbon-fibre` | a 2/2 twill of 4px tows; tows across catch the light in the figure color, tows down stay near the ground; the tile rounds to whole 16px twill repeats | 32px |
| `hatch-horizontal`, `hatch-vertical`, `hatch-forward-diagonal`, `hatch-backward-diagonal`, `hatch-cross`, `hatch-diagonal-cross` | one cell of 8 by 8 squares per tile, lines in the figure color | 8px |

The tile is a length from 2px to 256px. The GUI.Forms theme engine generates the pattern
for each display scale in an idle frame and draws the ground until it is ready. A pattern
layer takes no position, size or repetition. For example,
`background: pattern(checker, #d4d0c8, #ffffff)`.

## Surface finishes

`finish(<name>, <paint>, <second> [, <seed> [, <grain>]])` is paint or metal lit by one
light from the upper left, painted for each device pixel as the part is baked, with no
tile and no seam.

| Finish | Surface |
|---|---|
| `dusty-matte` | flat enamel under settled dust; the second color is the dust's |
| `orange-peel` | satin powder coat |
| `hammertone` | hammered enamel with aluminum flake |
| `wrinkle` | enamel cured into fine ridges |
| `bead-blast` | bare peened steel, in its own steel color |
| `sand-cast` | a casting's skin under paint; the second color is the dust's |
| `flat` | the paint as a plain solid |
| `cloth-weave` | a plain weave; the paint is the warp's color and the second the weft's |

The glints are blasted metal drawn from its facets' glints instead of its relief:
`bead-blast-glint`, `sand-blast-glint`, `iridescent-glint`, `coarse-grit-glint`,
`painted-sand-glint` (the sand blast under a thin coat of the paint),
`blasted-enamel-glint` and `blasted-enamel-heavy-glint` (the sand blast under a thinner
and a heavier coat, lit from a lamp above the part's upper left, so the sheen falls away
from that corner whatever the part's size). For a glint the second color is the metal's. A glint costs about eight times a finish; a part
too large to bake with it is painted from the finish's world tiles, anchored at the
part's corner.

The seed, a whole number from 0 to 2147483647 (7 by default), chooses the noise; the
grain, a number from 0.5 to 4 (1 by default), scales every feature. A finish layer, like
a pattern, takes no position, size or repetition. For example,
`background-image: finish(hammertone, #4d676d, #bdb6a8, 11)`.

## Image layers

An image layer's `background-repeat` may also be `mirror` or `extend` (GUI.Forms
additions), written once or twice. `mirror` tiles the image with every other tile
reflected, so neighbors join without a seam; `extend` draws one tile, placed as
`no-repeat` places it, with its edge pixels carried out to the box's edges. For example,
`background: url("resource:grain") mirror`.

## Overlay images

`overlay-image: none | url(...) <position> [/ <size>] [<blend-mode>]` (a GUI.Forms
addition) composites one image over a part's finished face: a light, a glare or a stain
that lies on the surface, not in it, such as
`overlay-image: url("bundle:window-light") right bottom / 520px screen`.

- The image is a `resource:` or `bundle:` url ([Theme values](theme-values.md#images)).
- Its position and size are a background layer's. The position is required; the size is
  one length (the other side follows the image's proportions), `cover`, `contain` or
  `100% 100%`; without one the image is drawn at its natural size.
- The blend mode is one of `background-blend-mode`'s: `screen` adds light, and `normal`,
  the default, lays the image over the face.
- The image is drawn once, never tiled, inside the part's box, clipped to its rounded
  outline, and fades with the part's opacity.

It is not baked into the part's material: the GUI.Forms theme engine draws it as an image
after the part's face, so it costs the material bake nothing, and a large panel with it
is baked (or sliced) as its fills alone allow. It takes no color, so the dark scheme
draws it as written; forced high contrast leaves it out. It is not drawn under a
material's own `transform` or `clip-path` when the built-in recipe draws the part. An
image that is not a url, a missing position, an unknown blend mode or a word after it is
an error.

## Seats

`seat: none | <height> [<color>]` seats a part in its panel: the height it stands above
the panel, a length or a percentage of its shorter side, negative for a part sunk into
it (a well), and its shadow's color (black at 30% by default). Under the one light from
the upper left, a raised part casts a thin contact shadow half its height down and to the
right and darkens the crevice all round where it meets the panel; a sunk part's lip
shades its upper left inside and its seam darkens. The seat adds these as shadows after
the `box-shadow` ones, while there is room among the four, the contact shadow first. The
height is at most 4 units, so a share of a long part's side stays a seat. A theme gives
each role its own height: `button::part(face) { seat: 6% }`,
`check-box::part(well) { seat: -10% }`.

## See also

- [Theme properties](theme-properties.md)
- [Theme filters, masks and shapes](theme-filters-and-masks.md)
- [Theme light maps, generators and effects](theme-light-maps.md)
