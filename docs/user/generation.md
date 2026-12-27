(generation)=
# GUI.Forms Generation: from pictures to pixels

Companion to [How GUI.Forms works](how-gui-forms-works.md).

Windows Forms draws inside `OnPaint`: control code calls GDI+ and pixels
change during that call. WPF keeps a retained visual tree and renders it
on a composition thread with a GPU. Qt Widgets paints through `QPainter`
into a backing store inside `paintEvent`.

GUI.Forms separates three things those systems run together. A control's
paint routine only describes. What it described is kept as data. A frame
turns that data into pixels on a CPU raster with no control code, no
theme lookup and no layout running. Generation is that last step. It has
no GPU path: no devices, shaders or swap chains appear in any contract, so
output is identical in a remote session, a virtual machine or a headless
test.

The figure below shows a control's pictures and the {term}`window plan`
built from them; look at the item kinds by color, and at the keep policy
that turns a shape, gradient or shadow into coverage or pixels once.

![Two bands. Pictures: one paint list per control per plane, written at the describe step and kept; its item kinds are colored as straight through (fill, pixels, coverage), to generate (shape, gradient, shadow, glyphs), scopes (group, clip shape) and live; a keep policy decides at write time whether a shape, gradient or shadow becomes coverage or pixels once. Window plan, kept and updated only where a picture changed: items placed per plane in drawing order, grouped into levels that share no pixel, hidden items found, and ordered by kind.](diagrams/generation.svg)

The next figure continues below the window plan, where no control code,
theme lookup or layout runs; follow the plan through gather and generate to
the kernels that write the raster.

![Gather reads the window plan and selects items under the painted rectangles; Generate draws them level by level in runs of one kind, each kind's route taken from a route table, and calls the stx_skia kernels (blitters, generators, image painter, clip), which write the window raster, CPU premultiplied BGRA8.](diagrams/generation-kernels.svg)

## Input: a picture is a list of items

A picture (one per control per paint plane) is a list of fixed-size
records in drawing order. A record owns nothing; what it draws sits in a
side table of its kind.

| Kind | Group | Content |
|---|---|---|
| `fill` | straight through | a color over a box |
| `pixels` | straight through | a raster: part raster, baked material, image, pattern |
| `coverage` | straight through | an 8-bit mask and a color |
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

One keep policy decides whether a `shape`, `gradient` or `shadow` is
generated once when its picture is written and stored as `coverage` or
`pixels`, or generated again at every draw.

- It decides when a picture is written, never inside a paint pass.
- Its inputs are the regeneration effort in fixed units (no clock), how
  many times that payload was written before at that scale and subpixel
  phase, and the bytes left in a per-window budget.
- A blurred shadow is always kept: a frame only blends it.
- Rectangles, simple rounded rectangles and lines are never kept:
  generating their coverage costs less than blending a kept product.
- Nothing under a map that turns or skews is kept.
- Past the budget, the least recently written entries go first; an item
  that does not fit stays a drawing kind.
- A kept product is shared read-only with every item naming it, so
  eviction never takes pixels from a list still drawing them.

Generation is told nothing about keeping. It sees a `coverage` item and
blends it.

## Window plan

Per paint plane, the window plan places every shown picture's items in
drawing order, with window device boxes. It is kept and updated only where
something changed: a rebuilt draw order rebuilds it; a subtree's range
rewritten in place rewrites that range; a picture recorded again rewrites
its entry.

For each item, the plan computes at the {term}`settle step <settle>`:

- **level**: one more than the highest level among earlier items whose box
  it overlaps; 0 if it overlaps none. Items of one level share no pixel.
- **hidden**: its box lies wholly inside the covers of a later item in the
  same innermost group.
- **order**: within a level, by kind, then by color or source, so alike
  items run together.

Overlap is found through grids of cells, not pairwise.

(blending)=
## Blending

Every frame GUI.Forms paints is premultiplied BGRA8, 8 bits a channel, in
sRGB-encoded values: the window raster, part rasters, paint-group scratch
images, decoded images and live-surface frames. Straight alpha appears only
at the edges (PNG files, the PNG encoder's input option, the clipboard).
Every source is tagged sRGB, so nothing is converted at blend time; PNG
decode converts a file's colour profile to sRGB once.

GUI.Forms composites one rule. Every blend of one layer over another is
source-over, or a named group composite, in integer arithmetic: the source
weighted by opacity and clip coverage `w` is rounded once,
`s' = (s·w + 32640) / 65280`, then `out = s' + (d·(255 − α') + 127) / 255`.
Text coverage rounds each channel once the same way,
`(s·a + d·(255 − a) + 127) / 255`. A source the writer has proved opaque (a
part raster's `opaque()`, a decoded image whose every pixel is opaque, an
alpha-255 fill), at full weight and full coverage, is copied, and the copy
produces the bytes the blend would. Opacity is quantized as
`floor(o·255 + 0.5)`. A raster kernel produces coverage, in 1/256-pixel
fixed point, and a premultiplied source, and composites through this blend;
it brings no rounding of its own.

Colour is computed in linear light where a stage says so (lighting, finish
kernels, gradients: [theme fills](theme-fills.md)) and stored back as sRGB
bytes before it is composited. GUI.Forms' own engine is the reference.
Skia's pipeline, whose stages choose float or 16-bit fixed point per draw
and whose SIMD width follows the CPU, is compared against it and may differ
by a step on antialiased edges, gradients and filtered images. The
reference and conformance builds compile without floating-point
contraction (`GUI_FORMS_REFERENCE_ARITHMETIC=ON`); deployment builds may
contract. Hosts present the bytes; colour management for the display is the
host's (macOS tags the frame sRGB for the window server, Windows and X11 show
the bytes), so tests hash bytes, not screens.

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| Draw a control | override `OnPaint` and draw through `Graphics` at each repaint | a paint routine describes once into a picture; frames draw the kept picture |
| Repaint part of a control | `Invalidate(Rectangle)`, then `WM_PAINT` runs `OnPaint` clipped to it | `invalidate(Rect)` marks; the frame draws kept items under the {term}`damage region` |
| Avoid flicker | `DoubleBuffered` or `ControlStyles.OptimizedDoubleBuffer` | a frame draws into the window raster, which the host presents; nothing draws to the screen directly |
| Cache an expensive drawing | a `Bitmap` the control keeps and invalidates by hand | the keep policy keeps generated coverage or pixels and evicts by budget |
| Draw on several threads | `OnPaint` runs on the UI thread, one control at a time | Generate draws one level's items on a thread pool |

## Where it lives

- {src}`src/core/display/paint_list/paint_item.hpp`: the item kinds and
  their facts.
- {src}`src/core/display/paint_list/paint_keep_policy.hpp`,
  {src}`src/core/display/paint_list/paint_keeper.hpp`: the keep policy and
  the kept products.
- {src}`src/core/display/frame_plan/frame_plan.hpp`: the window plan
  (`FramePlan`).

## See also

- [GUI.Forms Generation: the frame and the kernels](generation-frame-and-kernels.md):
  how a frame draws the plan, the kernels and the counters
- [GUI.Forms painting and damage](painting-and-damage.md): the frame sequence
  that writes pictures and the damage region
- [How GUI.Forms works](how-gui-forms-works.md): the layers and the glossary
