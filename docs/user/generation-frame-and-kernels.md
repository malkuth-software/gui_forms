(generation-frame-and-kernels)=
# GUI.Forms Generation: the frame and the kernels

Companion to [GUI.Forms Generation: from pictures to pixels](generation.md), which covers paint items, the keep policy and the {term}`window plan`. This page covers how a frame draws the plan (Gather, then Generate), the work between frames, the `stx_skia` kernels and the counters.

## A frame: Gather, then Generate

**Gather** selects the plan items under the rectangles being painted,
skips hidden ones, and fills a frame batch. A live surface's cover is asked
here, every frame, because a producer states its promise per frame.

**Generate** draws that batch onto the window raster:

- A stretch of items whose route is a kernel is taken level by level,
  each level's items by order key, cut into runs of one kind.
- A level goes to the thread pool by its estimated work: each item's
  device pixels times its kind's cost per pixel (`frame_kind_cost`, in
  sixteenths of a translucent fill's pixel: a store or solid copy 8, an
  antialiased shape about 40). It gets one slot per `frame_work_quantum`
  (a megapixel of translucent fill), at most one per task and per
  processor, and only those workers are woken. A level of less than two
  quanta is drawn on the calling thread and wakes no worker. A large store
  or copy is cut into bands of rows. This is safe without locks because
  items of one level touch no common pixel.
- Kinds routed to a painter fallback, and every group effect, are drawn
  on the calling thread in batch order between those stretches.

One table says where each kind goes:
`fill_store`, `fill_blend`, `pixels_in_place`, `pixels_other`,
`coverage_mask`, `rect_fill`, `rounded_rect_fill`, `rect_stroke`,
`rounded_rect_stroke`, `line`, `path_fill`, `path_stroke`, `gradient`,
`shadow`, `glyphs`; each to `kernel` or `painter`. All fifteen route to
`kernel`. A painter draws what a kernel declines for a given item
(`frame_kernel_takes`), such as a stroke thinner than a device pixel that
is not exactly one pixel wide, and every group effect.

## One blend arithmetic

The CPU raster blends every pixel by one arithmetic, the kernels' shared
composite: straight color, `(color × weight + target × (255 − weight)) / 255`
rounded once per channel, the weight being coverage × color alpha × clip
coverage, rounded once. It holds whichever way a call reaches the raster.
A frame batch's items take the kernels in Generate. A painter call drawn
immediately (on a `PaintFramebuffer`, inside a group's layer, or by the
default for an item Generate leaves to the painter) is described as the
same kernel input, under the canvas's map, clip and shaped clip, and drawn
by the same kernel (`FrameGenerator::draw_now`). A call therefore gives the
same bytes on a window and on a framebuffer.

Skia still draws what no kernel takes: a canvas under a turning transform
group or a path clip no mask describes, a call under more than one shaped
clip, a stroke of no width, hatches, projected images, image regions that
are sampled nearest, start or end inside a source pixel or are shrunk, live
frames that are not pixel exact, and text whose coverage cannot be
composited directly. A linear region of whole source pixels at or above its
own size is drawn by the image painter, as `draw_image` is, from the
region's pixels alone.

## Between frames

A frame generator's workers are idle between frames. Long tasks that a
frame would otherwise wait for run there as one group
(`FrameGenerator::run_between_frames`): a theme's named bundled images
decode together, one image a worker, before a walk needs them. A pool's
ordinary `run` keeps a small group of short tasks on its caller, because
waking workers would cost more; `run_on_workers` always publishes to
workers, for a few long tasks.

## Kernels (`stx_skia`)

The kernels are stateless functions. Every call states its target raster,
its arguments and its clip. None keeps a canvas, a save stack or a device.
The first four families are in the stx repository's `stx_skia`, which
GUI.Forms builds as part of the stx package.

| Family | Header | Does |
|---|---|---|
| blitters | `blit_kernels.hpp` | `store`, `copy_rows`, `blend_pixels`, `blend_coverage`; each unscaled, scaled and affine; `blend_colour`, a color over whole pixels; under a rectangle, a rounded rectangle or a shaped clip's coverage |
| generators | `generator_kernels.hpp` | coverage of rounded rectangle, stroke, line, path; gradient pixels from a prepared ramp; blur; glyph coverage; all into scratch a caller owns |
| glyph runs | `glyph_kernels.hpp` | a run's prepared coverage blended in one color, without an intermediate plane |
| drawing | `draw_kernels.hpp` | Skia's own draws entered below its canvas, for exact agreement with a canvas call |
| image painter | {src}`src/render/frame/frame_image_painter.hpp` (GUI.Forms) | every raster drawn from pixels, one kernel for every map |

Their contracts state these properties:

- **Integer arithmetic** in blitters: the same inputs give the same bytes
  on every machine.
- **Validate, then write.** A call checks its target, clip and every row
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
then replayed into the host painter. Only a window counting its blend
statistics (`Window::set_blend_study`, or `GUI_FORMS_DIAGNOSTICS=blend`
in the environment) draws such frames, because those counters walk the
frame's recorded commands.

## Where it lives

- {src}`src/render/frame/frame_generate.hpp`: Generate and
  `FrameGenerator`.
- {src}`src/render/frame/frame_routes.hpp`: the route table.
- {src}`src/render/frame/frame_image_painter.hpp`: the image painter.
- {src}`include/gui_forms/diagnostics/blend_study/blend_study.hpp`: the
  blend counters.

## See also

- [GUI.Forms Generation: from pictures to pixels](generation.md)
- [GUI.Forms painting and damage](painting-and-damage.md)
