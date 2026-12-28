(theme-control-parts)=
# Control-specific theme properties

Some GUI.Forms controls read theme properties no other control reads: dials, progress
stripes, the node canvas's parts, and stock hooks such as an indicator lamp's lens. Each
is set on a control or one of its named parts, never on a role; `ring-style` is set on a
control or a family only. The general properties
are in [Theme properties](theme-properties.md).

## Dials and overlays

Each is set on a control or a named part, such as `radial-gauge::part(value-arc)`:

| Property | Values | Effect |
|---|---|---|
| `stroke-width` | 0 to 32px | an `arc` part's thickness, and a `needle` part's width at its hub |
| `needle-shape` | `line`, `tapered`, `dot` | a needle's shape |
| `scrim-color` | a color; its alpha is the opacity | what a `scrim` part dims the content behind it with |
| `ring-style` | `dots` (the default), `arc` | a progress ring whose own `ring_style` is `theme` draws forty dots, or one continuous arc: its `arc-track` part the full circle and its `value-arc` part trimmed to the value |

## Progress stripes

The marching stripes over a progress bar's fill are set on `progress-bar::part(fill)`
only. The bands are clipped to the fill inside its rim and follow its direction.

| Property | Values | Default |
|---|---|---|
| `stripe-pitch` | `auto` (the fill's thickness), or 4px to 64px | |
| `stripe-ratio` | 0.1 to 0.9: the pale band's share of the pitch | 0.4 |
| `stripe-angle` | 15deg to 75deg | 45deg |
| `stripe-lean` | `backward`, each band leaning back from the leading edge; `forward` | `backward` |
| `stripe-direction` | `forward`, traveling toward the leading edge, the way the fill grows; `backward` | `forward` |
| `stripe-speed` | 0 to 3 pitches a second, on the motion clock | 0.8 |
| `stripe-color` | the pale band's color | |
| `stripe-ground` | an opaque color painted under the bands | none, so the fill shows between them |
| `stripe-gloss` | `auto`, a gloss over a painted ground; `none` | |
| `stripe-reduced-motion` | `still`, holding the bands; `none`, hiding them | `still` |

## Text boxes and containers

A themed TextBox paints its field as one part, `text-box::part(well)`: a background there
is the field's ground, and the control's own color (`text-box { color: ... }`) is its
text's. Its `face` and `edge` are painted only while the application overrides the
field's look (its background or style), and its text runs share no part identity. So a
surface property on the face or edge, and a color or surface property on
`::part(content)`, is warning W112 (`part_not_themed`), saying what to style instead; the
declaration is kept.

The containers `scrollable-control`, `container-control`, `flex-panel`,
`block-panel`, `grid-panel`, `user-control` and `split-container` have a ground, `::part(face)`, over their whole box, painted only when
a rule names that part (`user-control::part(face) { background: #202020 }`). A rule on
the panel family or the face role alone paints none.

## Ribbon groups and compact commands

A ribbon can give each group an inset surface on
`ribbon::part(group-region)` and place the caption on a separate band
with `ribbon::part(group-caption)`. A minimum height on
`ribbon::part(command-face)` replaces the command face's own height of
24 logical units, which sets the compact row pitch: three stacked
commands take 72 units and the command plane grows with them. The pitch
is never under 22. Hosted fields use the same row height.

The up, down and expansion keys in a ribbon gallery share the
`min-width` of `ribbon-gallery::part(more-button)`. The three end
buttons in a scrolling page strip share the `min-width` of
`page-strip::part(list-button)` on a horizontal strip and its
`min-height` on a vertical strip. Each is 24 units before text scaling
unless the theme asks for less, down to 16.

The controls' layout lengths are their own: a theme states one only to
change it. The ribbon's tab rail is 27 units, its tabs overlap by 5 and
rest 3 below the rail's top (a selected tab at the top, running 1 into
the command plane), and its group divider is 2 wide. A list-view cell
and a tree-list-view row are at least 28 units.
Forced colors retain these hit target minima.

## Indicator lamps and danger keys

An indicator lamp's lens is `indicator-lamp::part(lens)`, lit in `:state(on)` and
`:state(error)`. The lamp draws the lit lens over the dark one at its warm-up's power,
clipped to the lens, so whatever a theme gives the lit lens (a radial heart, an inset
glow) lights only the lens.

A button marked `danger` takes `:state(danger)` on its parts. The button draws its face
in that state over the plain face, bounded by the face, and fades it slowly between 72%
and full, steady under reduced motion. A theme lights a danger key with a glow placed
over its face:

```css
button::part(face):state(danger) { glow: #e2412c 3px 2px; glow-placement: over }
```

## The node canvas

A graph canvas (control type `node-canvas`) draws every part from the theme through
`resolve_canvas_look` ({src}`include/gui_forms/engine/canvas_look/canvas_look.hpp`), once per theme, color
scheme, contrast or class change, never per frame. The properties are part fields on a
named part of `node-canvas`, refused on the control itself:

| Property | Values |
|---|---|
| `fill-color`, `stroke-color` | an area's fill and its line |
| `stroke-width` | 0 to 32px |
| `stroke-dash` | `none`, or a dash and a gap, each up to 64px; a dash of 0 is refused, a gap of 0 is solid |
| `halo` | `none`, or a width of 0 to 16px and a color in either order: a wider stroke drawn under a link |
| `corner-radius` | 0 to 64px |
| `grid-spacing` | the minor grid's spacing in world units at zoom 1, 2px to 512px; 16px by default |
| `grid-band` | the smallest minor spacing on screen, 2px to 128px, 6px by default; the band runs to 4 times it, so minor lines show fully at zoom 1 |
| `background-texture` | `none`, or one to three layers (below) |
| `flow` | `none`, `dots`, `dashes`: marks moving along a link at rest |
| `flow-speed` | 0 to 512 world units a second; 48 by default |
| `flow-spacing` | 4px to 128px; 16px by default |

| Part | Role | States | Properties |
|---|---|---|---|
| `region` | region | none | `fill-color` (the canvas), `grid-spacing`, `grid-band`, `background-texture` |
| `grid-minor` | grid_minor | none | `stroke-color`, `stroke-width` (both levels' line width) |
| `grid-major` | grid_major | none | `stroke-color` |
| `node` | node | `:hover`, `:state(selected)`, `:disabled` | `fill-color`, `stroke-color`, `stroke-width`, `corner-radius` |
| `node-header` | header | as `node` | `fill-color`, `stroke-color` (the line under it), `color` (the title), `corner-radius` |
| `node-selection` | selection | none | `stroke-color`, `stroke-width`, `corner-radius` (a ring two units outside the node) |
| `port` | port | `:hover`, `:state(drop-accepted)`, `:state(drop-rejected)` | `fill-color`, `stroke-color`, `stroke-width` |
| `link` | link | `:hover`, `:state(selected)`, `:invalid` | `stroke-color`, `stroke-width`, `stroke-dash`, `halo`, `flow`, `flow-speed`, `flow-spacing` (the flow is read from the link at rest) |
| `dashed-link` | link | as `link` | as `link`; the static form of a flowing link |
| `lamp` | lamp | `:checked` (on), `:invalid` (error); neither is off | `fill-color`, `stroke-color`, `stroke-width` |
| `marquee` | marquee | none | `fill-color`, `stroke-color`, `stroke-width`, `stroke-dash` |
| `port-label` | label | as `port` | `color` (a port's name) |
| `focus` | focus | none | `stroke-color`, `stroke-width` (at least 2px), `corner-radius` (added to the item's): a ring two units outside the keyboard-focused node or port |
| `knife` | marquee | none | `stroke-color`, `stroke-width`, `stroke-dash`: the stroke drawn to cut links |
| `link-preview` | link | `:state(drop-accepted)`, `:state(drop-rejected)`; neither is seeking | as `link`, without the flow: the link being dragged |

A property no rule sets takes the canvas's stock value, colored from the theme's basic
style. The grid shows the level whose spacing on screen lies in the band, its minor lines
fading in across the band, so zooming never makes the grid jump. The grid variants are
classes on the canvas: the default theme has `paper` (its default), `blue`, `green` and
`grey`, as `node-canvas.blue::part(region)` and the two grid parts; switching is
`remove_class` and `add_class`. The default theme's `blue` and `grey` variants also
recolor the links, the ports' rims, the selection and the marquee so they read on their
canvas.

Where a theme derives its dark variant, every canvas color is mapped by the dark rule by
what it paints (the canvas as a well, nodes and ports as stock faces, headers as chrome,
lines as lines, the selection as a cue, titles as ink), so a theme writes its canvas in
light terms. The colors that carry state keep their hue: a lamp on stays green, in error
red, off a dim neutral; an accepted drop green, a rejected drop and an invalid link red.
Only their lightness moves, for contrast.

### Items

A rule reaches one item with `:item()`: `node-canvas::part(node):item(#n42)` styles the
node whose stable ID is `n42`, and `node-canvas::part(port):item(.warning)` every port of
that class. A socket's data type is a class on its port and on the links it carries, by
convention `socket-<type>`, so `node-canvas::part(link):item(.socket-float)` colors float
links. The canvas resolves one look per distinct item ID and class set it shows, on the
same triggers as its own.

The focus ring is at least two units wide and drawn two units outside the item, so focus
shows by shape as well as color; a refused link preview is dotted as well as red. Forced
high contrast draws areas in the plate and lines in the state's edge, a two-unit
focus-colored halo on the selected link only, no halo on the knife or a link preview, a
focus ring in the focus color, no minor grid, no marquee fill and no texture.

### Background textures

`background-texture` holds one to three comma-separated layers, bottom first, under the
grid and anchored to the canvas's world coordinates. Each layer is a baked surface, never
an image:

- `procedural(<kind>, <seed>, <tile>, <strength>) multiply <percentage>`: a kind of
  `felt`, `wood-grain`, `paper-fibre`, `pinstripe`, `brushed-metal`, `carbon-fibre`,
  `checker` or a hatch (`hatch-horizontal`, `hatch-vertical`, `hatch-forward-diagonal`,
  `hatch-backward-diagonal`, `hatch-cross`, `hatch-diagonal-cross`, whose seed is not
  read); the seed a whole number from 0 to 4294967295, the tile 2px to 96px, the strength
  0 to 1; the canvas chooses the colors.
- `finish(...) multiply <percentage>`: a surface finish written as in a fill
  (`finish(orange-peel, #ffffff, #c8c8c8, 5)`), any finish but a glint, in the colors
  written ([Theme fills and gradients](theme-fills.md#surface-finishes)).

The contrast is 0% to 3%; anything outside refuses the theme.

A procedural layer is one of the GUI.Forms theme engine's patterns, generated per display
scale in integer arithmetic (the same bytes on every host) in an idle frame, never inside
a paint, and baked into the window's part cache; a layer draws nothing while its pattern
is being made. It stays at its tile's own size at every zoom, so the grain stays sharp.
Each layer is at most 3% contrast, clamped again when painted. The pattern darkens toward
black, or in dark lightens toward white, by its strength times its contrast. In dark the
layers are screened instead of multiplied, at the same contrast; multiplied, they would
change a near-black canvas by less than one level.

A finish layer is a property of the canvas's world: each device pixel is the finish at
that world position, at the window's scale times the zoom, so the finish has no period
and no seam, pans with the canvas and grows as it zooms in. White and a light gray keep
it a grain only. The window paints it in tiles of 128 device pixels in idle frames and
keeps them within a 32 MiB budget, least recently used first: panning reuses them, another
zoom paints its own, and a tile waiting to be painted shows no finish. Adjacent
tiles join exactly, because each pixel depends only on its world position. A glint is
refused, because its light stands over its surface's center, which a world has none of.
A theme that wants the texture in dark declares `:root { color-scheme: light dark; }`, as
any theme with a dark variant does.

The `link_flow` effect draws the flow over the links that carry data, in the canvas's own
color, as beads or moving breaks. It runs only while some link flows and motion is not
reduced, and a still frame draws the marks at rest.

## See also

- [Theme properties](theme-properties.md)
- [GUI.Forms theme language: selectors](theme-language.md#selectors)
