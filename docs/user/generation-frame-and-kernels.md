(generation-frame-and-kernels)=
# GUI.Forms Generation: the frame and the kernels

Companion to [GUI.Forms Generation: from pictures to pixels](generation.md), which covers paint items, the keep policy and the window plan. This page covers how a frame draws the plan (Gather, then Generate), the work between frames, the `stx_skia` kernels and the counters.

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
workers, for a few long tasks.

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

`FrameDrawCounts`, per frame, on the diagnostics card and in the frame
benchmarks: among them `through_plan`, `items`, `items_by_kind`,
`plan_items`, `gathered_items`, `hidden_items`, `levels`, `runs`,
`runs_to_workers`, `kernel_items`, `by_call_items` (items a painter drew)
and `batch_bytes`. `through_transaction` marks a frame recorded whole and
replayed, which only the blend study does.
