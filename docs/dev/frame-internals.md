# GUI.Forms frame internals

This page is for contributors who change `Core`. It names the parts of a
frame, who owns each piece of state, which code may run when, and the
switches that prove the retained frame equals a fresh one. The user pages
describe the same frame from outside: [GUI.Forms window loop](../user/the-window-loop),
[Marks and frame bits](../user/marks-and-frame-bits) and
[GUI.Forms Generation](../user/generation). The terms are those of the
glossary in [How GUI.Forms works](../user/how-gui-forms-works.md).

## Inside Core

`Core`'s areas are ranked ([GUI.Forms layer order](../user/layer-order)). The
four that run a frame:

- **GUI.Forms tracker** (`detail::tracker`) keeps each control's record, in
  sections: its link in the tree, its root's facts, layout, the states and
  geometry reports it published, what its parent grants, its style, what
  was authored, and the slots the style resolver, the specification and the
  presenter own. A surface's segment holds the records and the marks. Each
  section is reached only from the areas `manifests/tracker_sections.toml`
  names.
- **The control** marks what a write changed and, in the describe step,
  writes its specification. It reads its look from the resolved product
  (`gui_forms::product`), never from the theme.
- **The surface root and the window.** The surface root keeps the tree, its
  marks and its bits. The window runs the frame as one sequence
  (`detail::FrameSequence`, `src/core/window/frame/`), which a sub-surface's
  `SubSurface` runs too: the settle step, the resolve engine, layout and the
  kept draw order, the describe and present engines (the backplane plane
  first, then the window's backplane image, then the rest), the window plan,
  and region collection (`collect_region`), which puts each described or
  presented control's old and new extents in the damage region.
  `take_damage` runs the sequence; `paint` runs it again and then draws.
  Each engine walks a bitset of its segment by index, so no tree is walked to
  find the work. The describe engine records each chunk from its
  specification and paints the parts through the GUI.Forms theme engine
  ([GUI.Forms part walkers](parts-walkers.md)). The draw step scans the kept
  draw order into the frame batch and hands it to the host painter in one
  call.
- **GUI.Forms style resolver** (`src/core/resolver/`) comes last: it renews
  the product from the theme and the tree, and nothing below it calls it.

## Who owns which state

One owner each:

| State | Owner | Written | Read |
|---|---|---|---|
| The segment's bitsets: `describe_owed`, `describe_deferred`, `describe_next`, `resolve_owed`, `present_owed`; `hidden`, `out_of_view` | the surface root, in the window's segment | the settle step, layout, the draw order's build, the engines | the engines, by index |
| A control's record: published facts, specification (parts slot), display chunk, presenter slot | the control's tracker record | the settle step (facts), the describe and present engines (specification, chunk) | the engines, the draw step, inspection |
| The kept draw order: per paint plane a hot row array (kind, box grown out a pixel, skip) and a cold array (frame, visual bounds, clip, outsets, reach, slot) | the surface root | its build after layout (whole, or one subtree rewritten in place) | the draw step's scan (hot rows only until an entry is drawn), region collection, the cover search |
| The frame batch: items, the chunks they hold, effects, rectangles | the surface root, reused frame to frame | the draw step's scan | the host painter during `draw_frame` |
| A chunk's commands and its state chain table | the chunk | its recording | replay, extent, equality, the window plan |
| Kept products (memos) in a command's `RetainedDrawCache` | the command | the painter's `prepare_commands` only | the painter's draws, through a const pointer |
| `stx_skia`'s prepared objects (clip, shader, stroke, blur, image) | their caller | their prepare functions, which make every object and do the only resource-cache lookups | the kernels, const |

## Which code may run when

- The settle step and layout run the control's sampling and layout
  functions.
- The describe step runs one control's paint routines at a time. While it
  describes one control, nothing of another control runs; a mark made then
  is owed to the next frame.
- The present step, region collection and the draw step run no function of
  any control. While drawing, no theme engine runs and no cache is looked
  up: everything a command draws was produced at the describe step and
  travels with it.
- `prepare_commands` runs after a chunk is recorded, on the window's thread;
  it is the only writer of a kept product.

The thread rule is checked at the handover points.
`manifests/handover_points.toml` lists the public entries that call
`require_root_thread` once on behalf of everything they reach, and
`tools/check_layers.py` fails a call in any other function and a listed
entry that does not call it.

## One clip model

A command's clip is its state chain's `clip_rect` rectangles, in recorded
order, plus the shaped clips of the scopes it lies in. The draw item's
`clip` bounds a chunk in window coordinates. The Skia raster resolves each
command's clip once, into a device rectangle or a prepared clip built from
the same clip calls the canvas would receive, in their order; its integer
compositor reads the same clip for text, part rasters and group images.

## Kernels

`stx_skia`'s drawing kernels (`stx_skia/draw_kernels.hpp`) each take the
target pixels, a device map (scale and translation), a clip (a device
rectangle or a prepared clip) and plain arguments. They run the canvas's
quick reject and the same draw core and blitters the canvas would, and hold
no state of their own. Several threads may run them on one target when
their clips are disjoint device rectangles. Kept products use the header's
prepared objects (shaders, blurs).

Each frame worker reuses its own `FrameKernelScratch`. For a rounded
rectangle the worker reserves coverage for the drawing area when the
existing buffer is too small. The blitter reads that coverage directly.
Consecutive items with the same shaped clip, mapping and area can reuse
the clip mask.

## The window plan and hidden items

Beside the kept draw order the window keeps its plan (`detail::FramePlan`,
`src/core/display/frame_plan/`): per paint plane, a flat list of plan items,
one per paint item of each entry's paint list. An empty list has none, and
a control holding no chunk has one item that draws nothing, so the draw
step's hole check reaches it. Items are placed in device pixels on a grid of
64-pixel cells.

The draw order's triggers (a whole rebuild, a subtree rewritten, a chunk
changed) mark the entries placed again. The settle step then links each
group's ends, fills the grid and computes each item's level (items of one
level reach no common whole device pixel), its order key within the level,
and its hidden mark: an item whose box lies inside the covers of a later
item in the same innermost group is hidden.

A frame's Gather step reads only the plan's grid cells under the paint's
rectangles, skips and counts the hidden items, and hands the rest to the
painter as paint items (`FrameBatchItemKind::paint_item`). Group effects stay
on the window's thread, in batch order. A picture that draws a live surface
is kept whole and drawn where the batch reaches it, from the surface's
newest frame; glass replays the backplane subtree without the hidden marks.
The counts are in `FrameDrawCounts` and on the diagnostics card.

## Generate on the CPU raster

The Skia raster's `draw_frame` draws a batch's paint items with `stx_skia`'s
blit and generator kernels (`src/render/frame/frame_generate.cpp`), level by
level. One table (`src/render/frame/frame_routes.hpp`) sends each of its
fifteen route kinds to a kernel; a painter draws what a kernel declines for
a given item (`frame_kernel_takes`) and every group effect. A level of at
least 256K device pixels runs on the thread pool, one scratch per worker; a
store or copy item of more than 128K pixels is cut into bands of rows.
Everything else goes through the default.

## The reference adapter

The raster's ordinary calls through the default `draw_frame` are the exact
reference: the painter route of an item, and the whole frame when it takes
the transaction (recorded frame-wide, then replayed). A frame takes the
transaction only while `blend_study_mode()` is not `BlendStudyMode::off`
(`SurfaceRoot::frame_takes_transaction`). A live surface is one item of the
batch either way.

## Test switches

| Switch | Proves |
|---|---|
| `GUI_FORMS_DIAGNOSTICS=published-checking` | Every published sample, remembered variant, kept resolution, localized claim and part entry equals a fresh answer; no control is drawn without a current description. |
| `GUI_FORMS_DIAGNOSTICS=immediate-presenting` | The retained frame issues the calls and pixels of the reference path, which runs routines as its walk reaches them. |
| `detail::set_item_pieces(false)` | Kept rows draw what drawing them again draws. |
| `GUI_FORMS_PARTIAL_PAINT_CHECK=1` (tests) | The collected region covers every pixel a frame changed: a whole repaint into a scratch raster equals the partial paint. |
