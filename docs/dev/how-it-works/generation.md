# GUI.Forms Generation: from pictures to pixels

Draft, 2026-12-05. Source: gui_forms `942c5f6bd`
(`src/core/display/paint_list/`, `src/core/display/frame_plan/`,
`src/render/frame/`), stx `90446d5` (`stx_skia/include/stx_skia/`).
Read from header contracts and comments; kernel bodies not read.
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

## A frame: Gather, then Generate

**Gather** selects plan items under rectangles being painted, skipping
hidden ones, and fills a frame batch. A live surface's cover is asked
here, every frame, since a producer states its promise per frame.

**Generate** (`frame_generate.hpp`) draws that batch onto window raster:

- A stretch of items whose route is a kernel is taken level by level,
  each level's items by order key, cut into runs of one kind.
- A level covering at least `minimum_parallel_frame_pixels` goes to a
  thread pool, one task per worker with its own scratch; a large store or
  copy is cut into bands of rows. Safe without locks because items of one
  level touch no common pixel.
- Kinds routed to a painter fallback, and every group effect, are drawn
  on calling thread in batch order between those stretches.

One table (`frame_routes.hpp`) says where each kind goes:
`fill_store`, `fill_blend`, `pixels_in_place`, `pixels_other`,
`coverage_mask`, `rect_fill`, `rounded_rect_fill`, `rect_stroke`,
`rounded_rect_stroke`, `line`, `path_fill`, `path_stroke`, `gradient`,
`shadow`, `glyphs`; each to `kernel` or `painter`. In this tree all
fifteen route to `kernel`. A painter still draws what a kernel declines
for a given item (`frame_kernel_takes`), such as a stroke thinner than a
device pixel that is not exactly one pixel wide, and every group effect.

## Between frames

A frame generator's workers are idle between frames. Long tasks that a
frame would otherwise wait for run there as one group
(`FrameGenerator::run_between_frames`): a theme's named bundled images
decode together, one image a worker, before a walk needs them. A pool's
ordinary `run` keeps a small group of short tasks on its caller, since
waking workers would cost more; `run_on_workers` always publishes to
workers, for a few long tasks. (As on integration head `1ee65e350`.)

## Kernels (`stx_skia`)

Stateless functions. Every call states its target raster, its arguments
and its clip. None keeps a canvas, a save stack or a device.

| Family | Header | Does |
|---|---|---|
| blitters | `blit_kernels.hpp` | `store`, `copy_rows`, `blend_pixels`, `blend_coverage`; each unscaled, scaled and affine; under a rectangle, a rounded rectangle or a shaped clip's coverage |
| generators | `generator_kernels.hpp` | coverage of rounded rectangle, stroke, line, path; gradient pixels from a prepared ramp; blur; glyph coverage; all into scratch a caller owns |
| glyph runs | `glyph_kernels.hpp` | a run's prepared coverage blended in one colour, without an intermediate plane |
| drawing | `draw_kernels.hpp` | Skia's own draws entered below its canvas, for exact agreement with a canvas call |
| image painter | `frame_image_painter.hpp` (GUI.Forms) | every raster drawn from pixels, one kernel for every map |

Properties stated by their contracts:

- **Integer arithmetic** in blitters: same inputs give same bytes on every
  machine.
- **Validate, then write.** A call checks target, clip and every row
  before writing; an invalid one writes nothing.
- **No allocation** in a blit; a generator's scratch is reserved once and
  reused, and a generator that needs more refuses and writes nothing.
- **Threads.** A kernel touches only its arguments. Several threads may
  run on one raster when their clips reach disjoint pixels.
- **Decisions before loops.** An image painter fixes its map (scale and
  origin per axis, wrap, edge treatment) and builds tap tables once per
  call; pixel loops read tables and decide nothing.
- **Geometry rule.** A rectangle's edges snap to whole device pixels and
  fill without antialiasing; a rounded rectangle snaps its bounds and
  keeps corner antialiasing.

## Counters

`FrameDrawCounts`, per frame: `through_plan`, `items`, `items_by_kind`,
`plan_items`, `plan_items_placed`, `gather_touched`, `gathered_items`,
`runs`, `batch_bytes`, and, for comparison with an earlier route,
`commands`, `state_calls`, `chunks_replayed`.

## Not read

- Kernel bodies, `simd.hpp`, `gradient_kernels.hpp`, `shadow_kernels.hpp`
  beyond their names.
- `frame_plan.cpp` and `frame_generate.cpp` bodies; thresholds' values.
- Measured speed. Figures exist in GUI.Forms' kernel lab records; none is
  quoted here.
