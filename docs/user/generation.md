(generation)=
# GUI.Forms Generation: from pictures to pixels

Companion to [How GUI.Forms works](how-gui-forms-works.md).

![From pictures to pixels](diagrams/generation.svg)

## What this layer is, against others

Windows Forms draws inside `OnPaint`: control code calls GDI+ and pixels
change during that call. WPF keeps a retained visual tree and renders it
on a composition thread with a GPU. Qt Widgets paints through `QPainter`
into a backing store inside `paintEvent`.

GUI.Forms separates three things those systems run together. A control's
paint routine only describes. What it described is kept as data. A frame
turns that data into pixels on a CPU raster with no control code, no
theme lookup and no layout running. Generation is that last step. It has
no GPU path by design: no devices, shaders or swap chains appear in any
contract, so output is identical in a remote session, a virtual machine
or a headless test.

Statements about Windows Forms, WPF and Qt above are general knowledge
of those systems.

## Input: a picture is a list of items

`paint_item.hpp`. A picture (one per control per paint plane) is a list
of fixed-size records in drawing order. A record owns nothing; what it
draws sits in a side table of its kind.

| Kind | Group | Content |
|---|---|---|
| `fill` | straight through | a colour over a box |
| `pixels` | straight through | a raster: part raster, baked material, image, pattern |
| `coverage` | straight through | an 8-bit mask and a colour |
| `shape` | to generate | rectangle, rounded rectangle, line, path; filled or stroked |
| `gradient` | to generate | linear, radial, conic, focal, with spread |
| `shadow` | to generate | outer or inset box shadow |
| `glyphs` | to generate | a text run |
| `begin_group` / `end_group` | scope | a composite: opacity, blend, effect |
| `begin_clip_shape` / `end_clip_shape` | scope | a rounded or path clip |
| `live` | reference | a live surface, drawn from its newest frame |

Every item carries a box, a clip, a map and three facts set once by its
writer:

- **solid**: every pixel of its content has full alpha;
- **replaces**: its write does not read its destination (solid, full
  opacity, full coverage, no shaped clip);
- **covers**: a pixel-aligned rectangle inside its box where it replaces
  every pixel with no clip cutting holes.

Solid does not imply replaces (solid at half opacity blends). Replaces
does not imply covers (a solid raster under a rounded clip).

## Keeping: decided once, at write time

`paint_keep_policy.hpp`, `paint_keeper.hpp`. One policy decides whether a
`shape`, `gradient` or `shadow` is generated once when its picture is
written and stored as `coverage` or `pixels`, or regenerated at every
draw.

- Decided when a picture is written, never inside a paint pass.
- Inputs: regeneration effort in fixed units (no clock); how many times
  that payload was written before at that scale and subpixel phase; bytes
  left in a per-window budget.
- A blurred shadow is always kept: a frame only blends it.
- Rectangles, simple rounded rectangles and lines are never kept:
  generating their coverage is cheaper than blending a kept product.
- Nothing under a map that turns or skews is kept.
- Past budget, least recently written entries go first; an item that does
  not fit stays a drawing kind.
- A kept product is shared read-only with every item naming it, so
  eviction never takes pixels from a list still drawing them.

Generation is told nothing about keeping. It sees a `coverage` item and
blends it.

## Window plan

`frame_plan.hpp`. Per paint plane, every shown picture's items placed in
drawing order with window device boxes. Kept, and updated only where
something changed: a rebuilt draw order rebuilds it; a subtree's range
rewritten in place rewrites that range; a picture recorded again rewrites
its entry.

Per item, computed at settle:

- **level**: one more than highest level among earlier items whose box it
  overlaps; 0 if it overlaps none. Items of one level share no pixel.
- **hidden**: its box lies wholly inside covers of a later item of same
  innermost group.
- **order**: within a level, by kind, then by colour or source, so alike
  items run together.

Overlap is found through grids of cells, not pairwise.

## See also

How a frame draws the plan, the kernels and the counters: [GUI.Forms Generation: the frame and the kernels](generation-frame-and-kernels.md).
