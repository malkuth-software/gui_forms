# How GUI.Forms works

Draft, 2026-12-05. Source: gui_forms `942c5f6bd`; layer names and control
flow are GUI.Forms' owner's. This page is a map. Each layer has its own page.

![Seven layers of GUI.Forms beside Windows Forms](diagrams/seven-layers.svg)

## In one paragraph

A GUI.Forms window is a retained tree of controls inside one native
window. A form document says what exists; a theme says how things look;
neither names another. Input and writes record marks and nothing else.
Marks are settled together before a frame: styles are resolved for what
changed, layout runs for what changed, each changed control describes
itself once and its picture is kept. A frame draws only where a new
picture differs from an old one, from kept pictures, with no control code
running. Content with its own clock publishes into buffers and is copied
in. An idle window does nothing.

## Seven layers

From a thing coming to exist to its pixels on a screen:

| Layer | What happens | What lives there | Page |
|---|---|---|---|
| Instantiation | things come to exist | form documents, controls, each control's tracker Record, attachment to a root, window session | [look hierarchy](diagrams/look-hierarchy.svg), [order of events](order-of-events-in-a-window.md) |
| Interaction | things are done to them | native entries, input dispatch, posted work, timers, property writes; marks recorded | [window loop](the-window-loop.md), [order of events](order-of-events-in-a-window.md) |
| Evaluation | what that means is decided | settle, layout, theme engine (part plans) | [marks and frame bits](marks-and-frame-bits.md) |
| Acquisition | information is gathered | resolver and resolved state; presenter gathering kept products | [look hierarchy](diagrams/look-hierarchy.svg) |
| Production | drawing is yielded, as data | describe (paint routine, once), retained specification, picture per control as a paint list, window plan, region | [window loop](the-window-loop.md) |
| Generation | pixels are made | selection from window plan; `stx_skia` kernels: blitters and generators | [Generation](generation.md) |
| Emission | pixels reach a screen | window raster to OS, live-surface buffers and pacing, receipts, window backdrop | [live surfaces and pacing](live-surfaces-and-pacing.md) |

## Control flow

![GUI.Forms control flow, cut by lane](diagrams/control-flow.svg)

Lanes are where work runs; a wire that leaves its lane is cut into a pair
of named ports. Seven ports carry everything that crosses.

**Interaction, Evaluation and Acquisition loop.** They go round per event
with no frame involved: a dispatch records marks; a hit test or a
geometry read settles and lays out what is dirty; a style question
resolves what it needs. A burst of input can go round many times before
anything is drawn.

**Production is triggered.** It runs when a host entry collects and finds
work owed: describe for controls whose `describe_owed` bit is set, present
for `present_owed`, then plan and region.

**Generation follows.** It draws that region from kept pictures. No
control code, no theme lookup, no layout.

**Emission is managed.** A host decides when a frame is handed over;
pacing decides when a producer may start another. Neither is driven by
application code.

## Who names whom

![Who names whom in GUI.Forms core, with each exception traced](diagrams/layer-matrix.svg)

Core's nine ranked areas stand in one order, and an area names only areas
before it. `tools/check_layers.py` holds that on every change. What stands
above the diagonal is either a named exception with its reason, or a debt
held at a count that may not rise. Qt, GTK and Windows Forms publish no
such table; their layering is convention.

## Each layer: what it owns and what it never does

**Instantiation.** A control owns its anatomy (parts), states, values and
logic, and carries a Record in its own allocation. Only a top-level
window is native. A control has no handle and creating, reparenting or
hiding it creates nothing in OS. Four identities stay separate: retained
control, window session, native window, and (compatibility only) a leased
handle.

**Interaction.** One dispatch at a time, to completion. State changes
before events are raised; physical events, then derived events, then
activation. A write changes its value at once and records a typed mark.
It never lays out and never paints.

**Evaluation.** Settle turns merged marks into owed work, deciding state
marks once from final state. Layout is a retained two-phase pass, measure
then arrange, in logical pixels that are identical at every scale; edges
snap to device pixels only at paint. A container asks a child with a
constraint per axis (`definite`, `at_most`, `min_content`, `max_content`);
answers are kept per control and stamped with its measure generation. A
measure invalidation stops at first ancestor whose size does not depend
on its content. A flush runs at most four passes; a control that keeps
invalidating its own layout is recorded (`layout_loop`,
`layout_not_converged`) and left at its last geometry. A container grants
room; a control may ask and never takes. Theme engine plans each part
(`ThemeEngine::plan`): drawn by a primitive its cascade selects, by its
built-in recipe, or under forced high contrast.

**Acquisition.** Resolver answers "how should this part look" for a
control, from theme rules, that control's own facts and its place among
ancestors. It renews a kept state only when what parts are made of
changed; a state change (hover, press, focus) is a key into that state.
Control and presenter both read it. A control never reads its theme.

**Production.** A control's paint routine runs once per owed description
and yields a retained specification: parts in paint order, covers, and
its own commands. Presenting records a picture again from that
specification with no routine (`run_present_engine`); a part with a key
has a record in its window's part table and its primitive draws into
that record's kept raster. From it a picture is kept per control and plane, as a
list of fixed-size items. Item kinds: `fill`, `pixels`, `coverage`
(already pixels or coverage); `shape`, `gradient`, `shadow`, `glyphs`
(still to generate); group and shaped-clip scopes; `live`. Each item
carries three facts set by its writer: *solid*, *replaces*, *covers*. One
keep policy (`paint_keep_policy.hpp`) decides, when a picture is written
and never in a paint pass, whether a shape, gradient or shadow is
generated once and yielded as coverage or pixels: a blurred shadow always;
rectangles, simple rounded rectangles and lines never (cheaper to generate
than to blend); others by regeneration effort, by how often that same
payload was written before, and by a byte budget with least-recently-
written eviction. Generation is told nothing about keeping. Comparing an
old picture with a new one gives an exact region.

**Generation.** A frame is Gather then Generate. Window plan
(`frame_plan.hpp`) keeps, per plane, every shown picture's items in
drawing order with device boxes, and per item a level (one more than
highest level among earlier items it overlaps), a hidden mark (its box
lies wholly inside covers of a later item of its innermost group) and an
order key (kind, then colour or source). Overlap is found through grids
of cells built at settle. Gather selects items under painted rectangles
and skips hidden ones. Generate (`frame_generate.hpp`) takes a segment's
items level by level; items of one level touch no common pixel, so a
level covering at least `minimum_parallel_frame_pixels` goes to a thread
pool, and a large copy is cut into bands of rows. One table
(`frame_routes.hpp`) routes each kind to a kernel or to a painter
fallback. An image painter draws every raster from pixels (part raster,
material bake, image, pattern, live-surface frame): its map is fixed
before any pixel is touched, and its loops read tables and decide
nothing. Three words kept
apart here: *solid* (content has full alpha), *replaces* (a write that
does not read its destination), *covers* (hides what is beneath).

**Emission.** A finished region of a window raster is handed to OS and
its receipt makes that revision presented. GUI.Forms output goes out
opaque; a transparent or material window backdrop is a declared
exception. Live surfaces and sub-surfaces publish whole frames into
buffer pools and are copied in at a present tick.

## Words with more than one meaning

| Word | Meanings | Say |
|---|---|---|
| surface | a separate stack (`SurfaceRoot`, window, sub-surface); a buffered route (`LiveSurface`); a window's pixel buffer; a part's material | surface root; live surface; raster; material |
| frame | a host's turn (collect, draw, present); one published buffer; a display refresh | host frame; published frame; refresh |
| paint | describe (routine runs, result kept); present (picture made again, no routine); draw (kept pictures to raster) | describe; present; draw |
| opaque | solid; replaces; covers; promised opaque (a producer's promise); window backdrop; present copy | each by its own name |
| pacing | when a producer may start its next frame: by free buffers (inventory) or by display (display). Not vsync | inventory pacing; display pacing |

## Eight things to hold when porting from Windows Forms

1. No control is a window. Nothing that assumes a handle, a window
   procedure or per-control messages carries over.
2. A write is not a repaint. There is no `Update()` or `Refresh()`.
3. Order of events is specified and identical on every host. `MouseUp`
   precedes `Click`.
4. Nothing nests. No handler runs inside another; no `DoEvents`.
5. Layout is not run at each write. Reading arranged geometry forces it
   for what is dirty.
6. A control does not draw to a screen. Its paint routine describes; what
   it described is kept and reused until it marks itself again.
7. A control never asks its theme. It reads resolved state.
8. Anything with its own clock belongs on a live surface or a
   sub-surface, off a UI thread.

## Not yet written

- Layout: measure, arrange, read barrier, update scopes, containers.
- Themes: language, cascade, parts and anatomies, engine primitives.
- Threads and workers; hosts and their capabilities.
- C ABI and a Forms-shaped facade.

## Not read for this page

`stx_skia` kernel sources themselves (their contracts are read from
`src/render/frame` headers); layout solvers for Flex, Grid and Block;
`present_again` and part baking bodies.
