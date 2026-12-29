# GUI.Forms painting and damage

GUI.Forms paints on the CPU in response to damage or explicit frame requests.
There is no GPU path and no perpetual redraw loop. Windows Forms paints each
control window on its own `WM_PAINT`; GUI.Forms paints a window once per
frame, from pictures it kept. This page is the home of the frame sequence: how
a mutation becomes a damaged rectangle, how a frame is painted and presented
coherently, and how to read the counters that prove it. To make something
move (an animated control, a sub-surface or your own pixels), start with
[Animation and live content](animation-and-live-content.md).

## The frame

A write records a mark on its control and decides nothing. The frame turns
the marks recorded since the last frame into pixels, in one fixed sequence,
written once for every surface root that presents (`detail::FrameSequence`,
{src}`src/core/window/frame/frame_sequence.cpp`): a `Window` and a
sub-surface's `SubSurface` both run it. The host starts it: `take_damage`
runs the sequence through its damage step and returns the region to repaint;
`paint` runs it again for the marks that arrived since, then draws. Where the
host calls in, and when, is [GUI.Forms window loop](the-window-loop.md).
"Frame", "paint" and "surface" each have several meanings in GUI.Forms; see
[Words with more than one meaning](how-gui-forms-works.md#words-with-more-than-one-meaning).

1. **Settle.** Each control marked since the last frame is settled once,
   from its final state. A paint mark owes the control its description. A
   style mark (what its parts are made of changed) owes its resolution as
   well. A state mark is decided ([State marks](#state-marks)). A layout
   mark is passed to layout. A localized rectangle and a scroll copy's
   bands are placed as damage at the control's place.
2. **Resolve.** Each control owing its resolution has its kept look made
   current: its style place, its fonts and its clarity. Its kept recipes and
   plans are cleared; they are filled again at first use.
3. **Lay out.** What is marked for layout is measured and arranged. A
   control whose committed size changed owes its description. A move or a
   resize damages the place the control left and the place it took. The
   kept draw order is then brought up to the new layout.
4. **Describe.** Each shown control owing its description runs its paint
   routines once, in slot order, in its own coordinates over its whole
   bounds. They write its specification, and its display chunk is recorded
   from the specification at once. The painter then prepares the chunk's
   kept products (`Painter::prepare_commands`). Controls in the backplane
   plane are described and presented first and the window's backplane image
   is made from them; only then is anything that reads it (glass, a
   reflection) described or presented, so it shows this frame's backplane.
5. **Present.** Each control owing a presentation has its chunk recorded
   again from its specification. No routine runs.
6. **Damage.** Each control described or presented adds to the repaint
   region the union of its old and its new chunk's extents, each within the
   visual bounds it is drawn with and grown by the reach of the content
   effects above it (`collect_region`).
7. **Draw.** The window scans the kept draw order against the rectangles it
   paints and appends one item for each chunk under them to the frame
   batch, with the paint groups around them and the window's own drawing
   (the backplane, the content wash, the model veil, the band). It hands the
   batch to the host painter in one call, `Painter::draw_frame`. No function
   of a control runs.

The draw order is the tree's: a control's chunk, then its descendants',
front to back. A control whose `paints_overlay` answers true (every
`ScrollableControl`, for its scroll bars) has what its `on_paint_overlay`
draws kept as a second chunk, drawn after its descendants: above them,
within the control's own clip, in the control plane when the control lies
in the backplane. Any damage that touches the overlay repaints it on top,
and a hit there is the control's before its children's
(`overlay_hit_rectangles`). The order is the same on every host.

The rules below say what each case does within that sequence.

- **Not shown.** A control with a hidden bit on itself or an ancestor
  (`visible` false, or collapsed by its parent), or whose visual bounds miss
  its clip (every ancestor's child viewport), is not described. It keeps
  its debt and is described in the first frame it is shown.
- **Hiding and showing.** When a control's hidden bit changes, the place of
  its subtree is damaged: where it was painted and where it is.
- **A localized mark.** `invalidate(Rect)` states that the change lies
  inside the rectangle. The rectangle is the region; the description it owes
  adds nothing to the region. Under published checking the claim is verified:
  outside the rectangle the old and the new chunk draw the same.
- **A scroll copy.** The copy moves the pixels and damages the bands it
  exposes. A description owed only by the copy (and, for a list that keeps
  rows, its items-moved mark) adds nothing to the region. What the copy
  moved of an overlay drawn over the viewport (a scroll container's bars)
  is repainted where it was and where the copy took it, so no copy of the
  bars is left behind.
- **A new size alone.** A description owed only by a new committed size
  adds nothing to the region: the arrange's damage is the region.
- **An engine part's presentation.** A part that reads an engine input (the
  pointer, a published value, the backplane) owes its control a
  presentation when the input changes. The part's extent is the region.
- **An image that changes under the same ID.** Every command that draws an
  image records the image's revision in the registry. A consumer described
  after its image changed records a chunk that differs, and its extents are
  added to the region. An image atlas repaints each user of a released or evicted
  slot whole.
- **An equal description.** A chunk that draws what the old one drew
  adds nothing to the region, and the frame paints nothing for it. When a
  frame's region is empty, `take_damage` reports the content revision
  rendered and presented, so that a host or a handshake waiting on that
  revision completes. A sub-surface publishes each configuration's epoch
  whole, so its parent's pairing completes.
- **A mark made during the frame.** A mark made while the frame describes or
  draws is owed to the next frame, and so are the rectangles of a paint
  requested from a routine.
- **A routine that throws.** Its control keeps its old description and its
  debt; the controls after it in the frame keep theirs.
- **The frame's start.** A frame begins once: at `take_damage`, or at a
  `paint` that no `take_damage` began. What was owed to the next frame is
  owed from then.
- **A live surface.** A chunk that draws a live surface is one item of the
  frame's batch, like any other. Where its turn comes it is drawn from the
  surface's newest frame (`acquire_latest`, which holds nothing past the
  draw). The window plan asks every frame whether that frame covers, because
  a producer states its promise per frame:
  - the frame is promised opaque, so its pixels are solid;
  - at opacity one under a scale and translation, so it replaces what lies
    beneath (a copy);
  - over whole device pixels, with no rounded, mask or path clip cutting
    holes, so it covers.

  What lies wholly beneath a covering frame in the same group is not drawn.
  A cover that spans a painted rectangle starts the draw there, as any
  cover does. A frame that is not promised opaque hides nothing, and a
  control drawn after the surface blends over the newest frame.

The window holds every chunk the batch names until `draw_frame` returns.
Items that a later item covers are hidden and not drawn. The window plan
marks them when it settles, and asks live surfaces' covers each frame
([GUI.Forms Generation](generation.md#window-plan)).

### Specifying and presenting

A routine's calls are stored as the control's specification. Each
`paint_part` call is an entry, with its text and key copied; every other
drawing call is stored as the commands it records; a `report_opaque_cover`
is a cover at its place. The chunk is recorded from the specification: the
routine's own commands as they are, each part painted through the theme
engine for its subject. A presentation records the chunk again from the
same specification. A chunk knows its extent: the union of what its
commands draw, cut by the clips in force.

What a control owes is kept in bits the window walks by index: describe
owed, describe deferred (owed but not shown), describe next (owed to the
next frame), resolve owed and present owed.

- A paint mark, a new size, a new frame scale or an attach owes the
  description.
- A frame of a theme transition, an ambient effect, an engine input a part
  reads, or a remembered variant made current owes a presentation.

`take_damage` runs the frame through its damage step and returns the
region; `paint` runs it again, then draws. Damage outside the rectangles
being painted stays damage for the next frame.

### State marks

A hover, a focus change, the focus cue, an enablement change and
`invalidate_states()` each record a state mark: the control's states
changed and nothing else its routines read. The settle step decides the mark
once, from the control's final states. A type that follows the framework's
states (see
[Custom controls](custom-controls.md#following-the-frameworks-states))
remembers up to eight specifications, each under the framework facts and
the states it was described in: states it has described before owe a
presentation of that specification, and new states owe a description,
remembered in turn. Any other mark on the control drops what it
remembered. For every other control a state mark is a paint mark.

### Item pieces

A list's routine opens a `PartItemScope` around each row; what it specifies
inside the scope is that row's item piece. A scroll that moves rows without
changing them records `mark_items_moved()`. In the description that
follows, `keep()` keeps a row's piece from the last specification at the
row's new place, and the routine draws nothing for that row. A row is kept
when its piece lay wholly inside the clips, lies wholly inside them again
and has the same extent. Any other paint mark on the list in the same frame
draws every row again ([Custom controls](custom-controls.md#rows-that-scroll)).

Captures at the window's own scale (`capture_window`, `capture_control`,
`snapshot_control`) describe what they show first, a control out of view
included. A capture at another scale records afresh at its own scale.

### Test switches

| Switch | What it does | What it proves |
|---|---|---|
| `GUI_FORMS_DIAGNOSTICS=published-checking` | Compares every published sample, remembered variant, kept resolution, localized claim and part entry with a fresh answer; stops the process on a difference. A control drawn with no current description stops it too. | The kept answers equal what the control would answer now. |
| `GUI_FORMS_DIAGNOSTICS=immediate-presenting` (or `detail::set_retained_presenting(false)`) | The reference path: the draw walk runs each marked control's routines as it reaches it, records ahead before it decides its covers, and `paint_part` paints at once. | The retained frame issues the same calls and pixels (`gui_forms_retained_reference_tests`). |
| `detail::set_item_pieces(false)` | A `PartItemScope` is transparent: every row is drawn. | Kept rows draw what drawing them again draws. |
| `GUI_FORMS_PARTIAL_PAINT_CHECK=1` (tests) | After each frame a test routes through it, the whole window is repainted into a scratch raster and compared with the raster the partial paint left. | The frame's region covers every pixel the frame changed. |

Set a switch before any window paints. A control's description and its
presentation are one state each per control (owed, deferred, owed next
frame; a presentation's kind), so the frame cannot hold two contradicting
facts about one control, and the engines' shown test reads visibility from
its inputs. `frame_engine_counts()`
says, after `take_damage`, how many controls the frame visited, described
and presented again.

Glyph memory follows the retained tree ([GUI.Forms text engine](text-engine.md#the-profile)).

## Damage regions

Rectangles accumulate in a `DamageRegion` per paint plane. The region
merges rectangles when their union fills its bounding box, and collapses to a
bounding box past `DamageRegion::maximum_rectangles()` rectangles: 64 unless
the program sets `ApplicationConfig::damage_limits` (`region_rectangles`, up
to 256). `damage_region_compactions` and
`damage_region_collapses` count both events, and `maximum_damage_rectangles`
records the peak count held.

Paint planes let a control choose where it paints: the ordinary content
plane, or the overlay paint plane (`PaintPlane::overlay`), which overlays,
tooltips and drag images use. Damage is tracked per plane and taken with
`take_damage(plane)`. Every plane draws into the window's one raster and
one native surface, so damage in the overlay plane repaints the content
beneath it in the same rectangles.

`Window::paint` takes either one rectangle or a set of rectangles. Given a
set, one paint pass paints each rectangle under its own clip, so pixels
between distant changes are left alone; rectangles that overlap or lie
within two logical units of each other are merged first, and an empty set
paints the accumulated damage rectangles. Given one rectangle, or none, it
paints that rectangle or the bounding rectangle of accumulated damage. The
Windows host invalidates each damage rectangle separately, reads the update
region rectangle by rectangle, paints that set and copies each rectangle to
the window. The macOS and X11 hosts paint their pending damage rectangles
the same way; macOS also clips its raster to them.

`display_chunks_rebuilt` counts the chunks the frame's describe and present
steps recorded, `paint_invalidations_consumed` the marks they consumed, and
`display_chunks_reused` the chunks the draw replayed that were recorded
before the frame began. A scroll that rebuilds every chunk is invalidating
text or style when it only moved geometry.

## The Painter

The host painter receives each frame as one batch, `FrameBatch`, in one
call, `Painter::draw_frame`. The items lie in drawing order; a chunk item
draws nothing outside its clip; every chunk the batch names is held by the
window and unchanged until the call returns, and no control code runs
during it. A painter may execute the batch as it chooses, provided the
pixels are those of the default, which replays each chunk under `save`,
`translate`, `clip_rect` and `restore`. A command's translate and clip
calls travel with it as a chain of the original calls, and the default
replay issues them only where the chain changes. `Painter::prepare_commands`,
called when a chunk is recorded, is the only place a painter writes a
product it keeps with a command; a draw reads it and makes nothing.
Controls draw through the renderer-neutral `Painter` vocabulary: fills,
strokes, paths, rounded rectangles, images by `ImageId`, text runs by font
role, clips and transforms. The `Painter` is implemented by the private
Skia-based CPU adapter on every host; the Windows host only presents its
frames, from DIB sections. No Skia type is visible to a control, and the renderer can be
replaced without touching one. How the CPU raster turns a batch into
pixels (the window plan, item selection, pixel generation, the kernels) is
[GUI.Forms Generation](generation.md). The raster blends with one
arithmetic on every path: a call drawn on a window and the same call drawn
on a `PaintFramebuffer` give the same bytes
([One blend arithmetic](generation-frame-and-kernels.md#one-blend-arithmetic)).

Layout gives controls unsnapped logical boxes, identical at every display
scale. The painters snap at paint time: a filled rectangle, a stroked
rectangle, a gradient fill and the bounds of a rounded rectangle, filled or
stroked, have each edge rounded to the nearest device pixel, halves upward,
so a rounded border sits exactly on its fill. The extent is not
rounded. Two boxes that share a logical edge therefore share a device edge,
with no seam between them and no pixel covered twice, at 1.25 or 1.5 as
at 1 or 2. Rounded corners, paths, lines, text and images keep their
antialiasing. Under a rotated or skewed transform nothing snaps. A box
narrower than a device pixel can round to nothing.

PNG is the supported encoded image format. The resource registry validates
the PNG structure and retains its encoded bytes; the renderer decodes and
caches the pixels. Controls refer to resources by `ImageId`. The registry
also accepts raw pixels through `load_bgra32_premultiplied`.

## Image atlases

Many small images of one size made at run time (avatars, thumbnails, icons)
go into an `ImageAtlas` (`gui_forms/resources/image_atlas/image_atlas.hpp`)
instead of one registry image each. The atlas owns one backing image in the
`ApplicationResources` it was made with, so its slots are valid in every
window sharing them, and divides it into fixed-size slots
(`ImageAtlasLayout`: the slot size, the slot count, a gutter of repeated
edge pixels so that scaled drawing samples only the slot's own colors, and
the replacement policy).

- **Slots.** `acquire(key)` gives a key a slot (`hit`, `assigned`, or
  `replaced` when the least recently used key loses its slot; under
  `ImageAtlasReplacement::caller` a full atlas answers `full` and the caller
  releases a slot itself). Handles carry a generation, so a handle kept past
  its slot's replacement or release is refused as stale.
- **Fills.** `fill(slot, row_bytes, pixels)` writes premultiplied BGRA
  pixels into the backing image in place, so its `ImageId` never changes and
  recorded display chunks stay valid. A fill made while a window sharing the
  resources runs its frame is deferred (`ImageAtlasError::deferred`) and
  written at the frame's end: the end of its paint, or of `take_damage`
  when it leaves nothing to paint.
- **Drawing and damage.** `draw(painter, user, slot, destination)` draws a
  slot and remembers the control that drew it (up to
  `users_per_slot`), so a later fill repaints only where those controls drew
  the slot, and a replacement or a release repaints each of them whole.
- **Memory and threads.** The constructor allocates every table; acquire,
  fill, release, find and draw allocate nothing of the atlas's own. All
  mutations belong to the resources' UI thread. `statistics()` counts hits,
  assignments, replacements, fills and deferred fills.

## Coherent frames

A paint pass holds one exclusive UI-thread paint lease. Every routine of
the frame runs in its describe step, before the draw; a routine that throws
leaves its control's old description and its debt. The draw replays only
recorded chunks. If the host painter throws, or a native callback during
the draw resizes, rescales or retires the window, the pass is abandoned, no
receipt is given and the damage stays for a later pass. A mutation made
during the frame increments `content_revision` and is owed to the next
frame rather than reentering the current one.

`Window::paint(painter, requested_damage)` returns `stxlib::Optional<PaintReceipt>`:
there is no receipt when no frame is produced. A receipt is returned only after
the backend has replayed every command and the window has re-validated the
surface epoch. The host presents that exact receipt and then calls
`notify_presented(receipt, duration)`. Duplicate, backward, forged-future and
stale-epoch receipts are rejected and counted. A resize or scale change
increments the surface epoch, so a frame rendered for the old size can never
be presented into the new surface.

`PaintLeaseSnapshot` exposes `content_revision`, `rendered_revision`,
`presented_revision`, `surface_epoch`, the lease state (`dirty_queued`,
`rendering`, `rendering_dirty`, `ready`) and the number of requests queued or
merged. Intermediate revisions are never stored as render jobs; a burst of
mutations produces one frame.

## Input during paint

Pointer, key, text, drag and semantic events that arrive while a paint lease
is held are queued, not dispatched. Consecutive moves from one pointer
compact to the latest; downs, ups, wheels, keys and text keep causal order.
The queue holds 1,024 entries; overflow is rejected and reported. One drain
runs after the outermost lease releases. `DeferredInputSnapshot` reports
pending, delivered, compacted and rejected counts.

## Waking the host

Model-originated damage does not paint by itself; it arms one wake through
`set_paint_wake_handler`. The host consumes all damage, presents, and the wake
is rearmed for the next independent mutation. Occlusion suppresses the wake
without discarding dirtiness, and exposure requests one wake. This is why a
second window controlled by the first can mutate it and have it present
without any input passing through the changed window.

Animations request frames explicitly. A control that animates owns
an `AnimationTimer`: each tick damages what it changed, and the timer waits
for the next paint before it ticks again, so a hidden control or a covered
window holds no wake. Work that is not drawing, such as a press-and-hold
repeat, runs on `Window::schedule_ui_timer`, which the control stops itself.
[Animation and live content](animation-and-live-content.md) shows the
recipe. `schedule_paint` requests one later repaint. Deadlines coalesce, callback
faults are isolated per request, and nothing repaints while the window is
idle: `Window::next_wake` is empty in a resting window.

(schedule-wakes)=
### Schedule wakes

A host arms its clock for `next_wake` after each poll of the frame schedule.
On Windows and AppKit, input and repaint collect damage without
moving that deadline, unless it has already passed. The [window loop](the-window-loop.md#damage-collection)
describes when the host polls.
A frame request made anywhere else would wait for unrelated activity: a
Timer started or restarted from posted work or from another window's
callback, a `schedule_paint` deadline, motion frames, or the idle frames the
engine arms while painting (procedural patterns, finish tiles, keyframes).
`set_schedule_wake_handler` closes that gap: such a request calls the
handler once until the host's next `poll_frame_schedule`, and a request made
inside a poll calls nothing, because the host arms after the poll. The handler
runs inside model calls, painting included, so it only schedules: it posts
work, writes a pipe or posts a message, and returns. The work it schedules
polls, takes damage and re-arms the clock.

Host contracts for the schedule wake:

- macOS: a damage collection posted through the run loop (CollectDamageWake),
  which polls and arms the wake timer. The wake timer's own handler only
  posts the wake, so that a nested loop entered from application code (a
  modal opened from a Timer) does not hold the main dispatch queue.
- Linux (X11, including under XWayland): a write to the run's wake pipe.
  `Runtime::step` reads every window's `next_wake` after its update each
  turn, so ending the wait is enough.
- Windows posts `schedule_wake_message`. Its handler calls `collect_damage`
  to poll and set the next wake. Nested modal loops also process the
  message. If posting fails, the host requests a one-millisecond window
  timer. If both routes fail, the next damage collection polls the
  schedule. During native moves and resizes, Windows uses a window timer
  because the nested loop cannot wait on the scheduler handle.
  `gui_forms_windows_schedule_wake_tests` restarts a Timer from another
  window's posted work and requires the tick with no other input, and
  requires a paint deadline set from `on_paint` to repaint by itself.

## Live surfaces and sub-surfaces

A live surface's newest frame is one item of the frame batch (above). Its
buffers, pacing and per-tick placement are on
[GUI.Forms live surfaces and pacing](live-surfaces.md). A sub-surface runs
the same frame sequence on its own thread and publishes into a live surface
([GUI.Forms sub-surfaces](sub-surfaces.md)).

## Capturing a window

`window.capture_window()` returns the whole window as it presents itself: the
backplane, every paint plane of the content, the in-surface overlays (menus,
drop-downs, tooltips) and the outer band. It replays the retained display
offscreen through the host's own CPU raster, so it needs no timer and no
host capture flag. Call it at any time after the host attached the window
(from `ready`, a command, or a test that installs a framebuffer painter), as
long as the window is not painting.

```cpp
gf::WindowCaptureOptions options{};
options.include_overlays = false;  // the content beneath an open menu
options.scale = 2.0;               // 0, the default, is the window's scale
std::optional<gf::WindowCapture> capture = window.capture_window(options);
std::vector<std::byte> png;
if (capture && gf::encode_window_capture_png(*capture, png)) {
    // write png to a file
}
```

The capture owns its pixels: premultiplied BGRA rows, `pixel_width * 4` bytes
each. Unlike `snapshot_control`, which draws one subtree over transparency
and registers an image, it draws the backplane and registers nothing. What
the host composites outside the window's own pixels (the system backdrop,
the native frame and shadow) is not in it. A window of its own, such as an
owned window or a splash, is captured through that window. It returns
nothing without a framebuffer painter (a headless window, or fonts not
ready), during a paint, or for a scale outside (0, 8].

## Reading the counters

`MetricsSnapshot` carries `paint_passes`, `controls_painted`,
`paint_invalidations_consumed`, `requested_damage_area`,
`painted_damage_area`, `paint_bounding_area`, `damage_rectangles_painted`,
`full_window_paints`, `partial_paints`,
`frames_presented`, `present_duration_nanoseconds`,
`worst_present_duration_nanoseconds`, `renderer_name` and `cpu_only`. A
healthy interaction shows `partial_paints` climbing while
`full_window_paints` stays at the resize count, and `painted_damage_area`
close to `requested_damage_area`. A sparse frame shows `painted_damage_area`
well below `paint_bounding_area`, the summed bounding box of each pass's
painted rectangles. `cpu_only` is always true; the field exists so that a
snapshot states it.

What reaches the screen is counted apart, in device pixels (four bytes
each). `retained_pixels_presented` and
`retained_rectangles_presented` count what each retained present copied;
`live_frames_presented`, `live_pixels_presented`,
`live_rectangles_presented` and `live_present_duration_nanoseconds` count
live-surface frames: one per surface per new frame, with the fragments its
clip is cut into around overlays as its rectangles. A surface the window
pairs with content (`Window::require_live_surface_content`) counts
`live_pairing_waits` for each present tick it kept its previous frame while
its newest one was older than that content, and
`live_unpaired_presentations` for each such frame presented anyway at the
next tick. When one present copies both, the duration is split by the pixels each copied. The present durations
cover painting and composing as well as the copy; `screen_copy_nanoseconds`
counts only the copy to the screen (pixel conversion and the native copy),
retained and live together, so the copy itself compares across hosts. Divide by `frames_presented` or `live_frames_presented`
for the copy per frame. Before the present, `settle_nanoseconds` sums the
frames' settles (dirt, resolve, layout and the focus ring) and
`record_nanoseconds` the recording after them under retained presenting
(describe, present and the plan). `overlay_damage_area` and
`content_damage_area` split the declared damage frames took between the
overlay plane and the backplane and control planes: a window whose only
change is its focus ring, composed at present time, shows neither.
A host that presents its rectangles separately shows
`retained_rectangles_presented` above `frames_presented`; one that copies a
bounding box shows them equal. Both Windows profiles copy each damage
rectangle (the transactional one still swaps its whole candidate only after
every rectangle is copied); the X11 host copies each damage rectangle; the
macOS host copies the rectangles AppKit draws, with live frames counted inside
the same copy. AppKit merges the macOS host's display requests into their
union, so its count shows one rectangle where the host painted several; the
pixels outside the painted set are copied unchanged. A macOS draw with
nothing to paint and no live frame (a window shown again, activated or
restored, or an exposure while hidden) copies the raster as it stands and
reports nothing: it adds no present, no pixels and no
`screen_copy_nanoseconds`. Every host composes a new opaque live frame the same way: the
frame's changed region is drawn straight into the raster, and retained
painting covers only real damage, such as the share of an overlay above the
change, in the same frame. On X11 a frame that is not opaque is composed by
retained painting over what lies beneath it.

`Window::presentation_availability()` reports what the attached host offers:
the paint-contract version it meets (`paint_contract_version`, 2; a host
that cannot meet it fails to attach), the optional extensions, and the live
paint lease. Under contract version 2 every host presents the rectangle set it paints,
never their union; `partial_present` is reported true for readers of
version 1. `to_json()` serializes it, and the Windows host includes it in its
host diagnostics.
