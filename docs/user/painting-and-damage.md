# Painting and damage

GUI.Forms paints on the CPU in response to damage or explicit frame requests.
There is no GPU path and no perpetual redraw loop. This page explains how a
mutation becomes a damaged rectangle, how a frame is painted and presented
coherently, and how to read the counters that prove it. To make something
move (an animated control, a sub-surface or your own pixels), start with
[Animation and live content](animation-and-live-content.md).

## The frame

A write records a mark on its control and decides nothing. The frame turns
the marks recorded since the last frame into pixels, in one fixed sequence.
The host starts it: `take_damage` runs the sequence up to collect and
returns the region to repaint; `paint` runs it again for the marks that
arrived since, then draws.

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
   kept products (`Painter::prepare_commands`).
5. **Present.** Each control owing a presentation has its chunk recorded
   again from its specification. No routine runs.
6. **Collect.** Each control described or presented puts on the repaint
   list the union of its old and its new chunk's extents, each within the
   visual bounds it is drawn with and grown by the reach of the content
   effects above it.
7. **Draw.** The window scans the kept draw order against the rectangles it
   paints and appends one item for each chunk under them to the frame
   batch, with the paint groups around them and the window's own drawing
   (the backplane, the content wash, the model veil, the band). It hands the
   batch to the host painter in one call, `Painter::draw_frame`. No function
   of a control runs.

The rules below say what each case does within that sequence.

- **Not shown.** A control with a hidden bit on itself or an ancestor
  (`visible` false, or collapsed by its parent), or whose visual bounds miss
  its clip (every ancestor's child viewport), is not described. It keeps
  its debt and is described in the first frame it is shown.
- **Hiding and showing.** When a control's hidden bit changes, the place of
  its subtree is damaged: where it was painted and where it is.
- **A localized mark.** `invalidate(Rect)` states that the change lies
  inside the rectangle. The rectangle is the region; the description it owes
  collects nothing more. Under published checking the claim is verified:
  outside the rectangle the old and the new chunk draw the same.
- **A scroll copy.** The copy moves the pixels and damages the bands it
  exposes. A description owed only by the copy (and, for a list that keeps
  rows, its items-moved mark) collects nothing more.
- **A new size alone.** A description owed only by a new committed size
  collects nothing more: the arrange's damage is the region.
- **An engine part's presentation.** A part that reads an engine input (the
  pointer, a published value, the backplane) owes its control a
  presentation when the input changes. The part's extent is the region.
- **An image that changes under the same id.** Every command that draws an
  image records the image's revision in the registry. A consumer described
  after its image changed records a chunk that differs, and its extents are
  collected. An image atlas repaints each user of a released or evicted
  slot whole.
- **An equal description.** A chunk that draws what the old one drew
  collects nothing, and the frame paints nothing for it. When a frame
  collects nothing at all, `take_damage` reports the content revision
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
  draw). Whether that frame covers is asked at Gather every frame, because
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
- **The blend study.** Its frames take the transaction: one frame-wide
  recording, replayed into the host painter after the draw, which the study
  walks.

The window holds every chunk the batch names until `draw_frame` returns.
Items that a later item covers are hidden at Gather and not drawn. The
plan marks them when it settles, and asks live surfaces' covers each
frame.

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

`take_damage` runs the frame to collect and returns the region; `paint`
runs it again, then draws. A region collected outside the rectangles being
painted stays damage for the next frame.

### State marks

A hover, a focus change, the focus cue, an enablement change and
`invalidate_states()` each record a state mark: the control's states
changed and nothing else its routines read. The settle decides the mark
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
| `GUI_FORMS_PUBLISHED_CHECKING=1` | Compares every published sample, remembered variant, kept resolution, localized claim and part entry with a fresh answer; stops the process on a difference. A control drawn with no current description stops it too. | The kept answers equal what the control would answer now. |
| `GUI_FORMS_IMMEDIATE_PRESENTING` (or `detail::set_retained_presenting(false)`) | The reference path: the draw walk runs each marked control's routines as it reaches it, records ahead before it decides its covers, and `paint_part` paints at once. | The retained frame issues the same calls and pixels (`gui_forms_retained_reference_tests`). |
| `detail::set_item_pieces(false)` | A `PartItemScope` is transparent: every row is drawn. | Kept rows draw what drawing them again draws. |
| `GUI_FORMS_PARTIAL_PAINT_CHECK=1` (tests) | After each frame a test routes through it, the whole window is repainted into a scratch raster and compared with the raster the partial paint left. | The collected region covers every pixel the frame changed. |

Set a switch before any window paints. Without published checking, a
control the draw finds with no current description is counted
(`frame_holes()`) and described at the next frame. `frame_engine_counts()`
says, after `take_damage`, how many controls the frame visited, described
and presented again.

Glyph coverage lives with the command that drew it and is released with
its chunk. There is no global glyph cache and no eviction policy; memory
follows the retained tree.

## Damage regions

Rectangles accumulate in a `DamageRegion` per paint plane. The region
merges rectangles when their union fills its bounding box, and collapses to a
bounding box when its fixed capacity is exceeded; `damage_region_compactions` and
`damage_region_collapses` count both events, and `maximum_damage_rectangles`
records the peak count held.

Paint planes let a control choose where it paints: the ordinary content
plane, or the overlay paint plane (`PaintPlane::overlay`), which overlays,
tooltips and drag images use. Damage is tracked separately and can be consumed
with `take_damage(plane)`, but this does not guarantee separate native surfaces
or eliminate repainting beneath an overlay.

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
replaced without touching one.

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
edge pixels so that scaled drawing samples only the slot's own colours, and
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

Animations request frames explicitly (ADR-016). A control that animates owns
an `AnimationTimer`: each tick damages what it changed, and the timer waits
for the next paint before it ticks again, so a hidden control or a covered
window holds no wake. Work that is not drawing, such as a press-and-hold
repeat, runs on `Window::schedule_ui_timer`, which the control stops itself.
[Animation and live content](animation-and-live-content.md) shows the
recipe. `schedule_paint` requests one later repaint. Deadlines coalesce, callback
faults are isolated per request, and nothing repaints while the window is
idle: `Window::next_wake` is empty in a resting window.

A host arms its clock for `next_wake` after each poll of the frame schedule.
A frame request made anywhere else would wait for unrelated activity: a
Timer started or restarted from posted work or from another window's
callback, a `schedule_paint` deadline, motion frames, or the idle frames the
engine arms while painting (procedural patterns, finish tiles, keyframes).
`set_schedule_wake_handler` closes that gap: such a request calls the
handler once until the host's next `poll_frame_schedule`, and a request made
inside a poll calls nothing, since the host arms after the poll. The handler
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
- Windows: a posted window message, `schedule_wake_message`. `initialize`
  installs the seam next to the paint wake; its `noexcept` target only posts
  the message and returns, and the model coalesces its calls until the
  next poll. The message's handler calls `collect_damage`, which polls and
  calls `arm_scheduled_wake`. Posted messages are pumped by the window's own
  nested loops (the native size/move loop and modal loops), so the wake
  works inside them. The handler is cleared wherever the paint wake handler
  is (destruction and `WM_DESTROY`). A refused post leaves the wake owed
  until the window's next poll.
  `gui_forms_windows_schedule_wake_tests` restarts a Timer from another
  window's posted work and requires the tick with no other input, and
  requires a paint deadline set from `on_paint` to repaint by itself.

## Live surfaces

A live surface (`LiveSurfaceDescription`, `LiveSurfaceFrame`) lets a producer (an audio visualizer, a video decoder, a
game board) write pixels directly into a pooled frame and have the window
composite it. Frames are premultiplied BGRA8, the format of every raster; the surface can promise
`opaque`, which lets the presenter copy instead of blend and skip painting
what lies beneath. On macOS a live-only redraw can omit retained painting
entirely when the existing raster is valid and opaque clips cover every
damaged device pixel. Presents copy that format to the screen as it is.
A surface under a content effect (`Control::set_content_effect` on its
control or an ancestor) is never copied raw: a new frame damages what it
changed, and retained painting draws it inside the effect's paint group, as
it does for the pixels an overlay or a later control covers.

## Sub-surfaces

A `SubSurfaceHost` puts a control subtree on a thread of its own. The host
hands its `SubSurfaceContent` to a `SubSurfaceThread`, which builds the tree
there in a `SubSurface` (a surface root like the window, with its own dirty
structure, layout, paint and dispatcher) and publishes each paint into a
live surface the window composes over the host's region. The window's tree
sees only the host: the sub-surface's paints never damage it.

The sub-surface is sized in device pixels (the region's size times the
window scale, rounded outward), so the window copies its frames and never
scales them. It produces nothing before the first size, and each change of
device size or scale opens a new content epoch: the host sends a new
`SubSurfaceConfiguration`, asks the window to pair the region with a frame of
that epoch, and schedules a present itself. Configurations coalesce (the
newest wins). Work for the sub-surface is posted through
`SubSurfaceHost::dispatcher`; its controls see no `Window`. When the host
leaves its window the thread is stopped and joined, and the tree is released
on its own thread.

A sub-surface shows the window's environment: the application theme, the
presentation settings (with reduced motion) and a layered user theme. Its
themed parts, motion values and ambient effects run on its own thread, and
ambient frames tick on the display time its pacer names. An effect reading
the backdrop samples the sub-surface's own backplane, never the window's.

### Pacing producers

A producer is paced by its surface's buffers (inventory pacing, the
default) or by the display (display pacing); [Choose a pacing](animation-and-live-content.md#choose-a-pacing)
says which to use. Under inventory pacing it renders whenever a buffer is
free, and the window's refresh takes the newest frame and gives the older
buffers back. Under display pacing it paces itself with a
`LiveSurfacePacer`, never with a sleep loop.
After each present tick the window's host reports, per surface, the
generation it showed and the display timing of the tick
(`LiveSurface::notify_presented`, a `LiveDisplayTiming`). The pacer lets a
producer render its next frame once its last one was shown (or, if it
published nothing, once a tick passed), and names the display time that
frame will be shown for. If the window shows nothing for one and a half
refreshes (a busy UI thread) the pacer releases the frame anyway and counts
the refreshes missed, so a stalled window never stops a producer. A
sub-surface under display pacing paces every frame this way; the Windows
host reports the compositor's vertical blank, or its 60 Hz cadence without
one. Under either pacing the pacer's display time is the time a producer's
motion ticks on; under inventory pacing it is one refresh later, since a
frame started now is shown at the refresh after next.

### Sub-surface input

A `SubSurfaceHost` is a tab stop. The pointer events that reach it and the
key and text events it receives while focused are forwarded, in order and
with growing sequence numbers, to the sub-surface's thread, which
dispatches them to its own tree; pointer positions arrive in the
sub-surface's coordinates. The window's accelerator pre-filter runs before
anything is forwarded. A key the sub-surface leaves unhandled comes back to
the window asynchronously and continues there as though the host had not
handled it: bubble from the host's parent, accelerators, dialog keys, and
Tab. The sub-surface's own Tab traversal does not wrap, so Tab at its last
stop comes back and moves focus past the host; Tab onto the host enters at
the first stop, Shift+Tab at the last, and a click or programmatic focus
restores the control focused before. The sub-surface is active only while
the host has focus in an active window. `SubSurfaceStatistics` counts the
inputs received and dispatched and the keys returned.

A secondary or middle press on the host holds the window's pointer capture
until its release, as the window already does for the primary button, so a
drag that leaves the region still reaches the sub-surface. For an input
method, `SurfaceRoot::text_input_caret` gives the caret box in window
coordinates: the focused control's `Control::text_input_caret`, or a narrow
box at its left edge. A sub-surface publishes its own caret at the end of
each turn and the host reports it at its offset, so the input method never
waits on the sub-surface's thread.

### Requests: tooltips beyond a control

A control that wants something shown beyond itself asks its root:
`SurfaceRoot::request_tool_tip(owner, ToolTipRequest, answer)` carries the
content as data (text, an optional semantic description, an anchor in the
root's coordinates, a duration) and returns an ID; the answers
(`SurfaceRequestOutcome`: shown, declined, closed, revoked or stale) are
posted to the `SurfaceRequestAnswer` target through the root's dispatcher,
and `withdraw_tool_tip_request` takes the request back. One request is
current per root; a newer one replaces it. The control never needs to know
which kind of root it lives in: a window's tooltip presenter shows the
request at once, as `show_tool_tip` does, and a sub-surface forwards it to
its parent, which decides.

Alerts take the same path. `SurfaceRoot::raise_alert(owner, AlertRequest,
answer)` carries a message, a caption, the buttons, an icon and the default
button, and returns at once; a window shows its alerts one at a time, in the
order raised, through the host's message dialog, and a sub-surface forwards
each to its parent, which raises it on the host. The one answer is closed
with the chosen button (`SurfaceRequestOutcome::choice`), declined when
there is no host or the host refuses, or revoked when `withdraw_alert` took
it back, or its owner left the root, before it showed.

### Sub-surface tooltips

A sub-surface borrows its region from its parent and never shows anything
beyond it itself: no tooltip bubble and no native popup (native popups are
opened from a window). Instead it asks its parent. When the thing under the
pointer, under keyboard focus, or named by `SurfaceRoot::show_tool_tip` or
`request_tool_tip` changes, the sub-surface's thread posts a
`SubSurfaceRequest` (the text, the thing's semantic description, and its
anchor in the sub-surface's coordinates) and revokes its request for the
previous thing; it does no timing of its own. The host receives the request
on the window's thread. It drops a request measured in an older content
epoch, or made before the pointer or focus left the host, as stale (the
sub-surface asks again once it has the new configuration); declines one
whose origin the window's tooltip switches turn off; and otherwise offers it
to the window's tooltip presenter as one of its tooltip parts
(`Control::tool_tip_items`), anchored at the host's origin. The presenter
applies its delays, reshow, auto-pop and placement as for any other tooltip;
a program request shows at once. The answer goes back asynchronously to the
sub-surface's thread, and an answer to `request_tool_tip` on to its target
there. The host
revokes the pointer's requests when the pointer leaves it and the keyboard's
when its focus leaves, and drops every request when its thread stops.
`SubSurfaceHost::request_statistics` and `SubSurfaceStatistics` count both
sides.

Overlays opened with `SurfaceRoot::open_overlay` inside a sub-surface stay
within its region.

### Sub-surface accessibility

Assistive technology sees one tree per window. At the end of each turn in
which its tree's semantic generation moved, a sub-surface publishes an
immutable `SemanticSnapshot` and tells the host through the window's
dispatcher; the host publishes that snapshot's nodes as its own virtual
children, so the Windows, macOS and Linux adapters read them from the
window's snapshot like any other node and never call into the sub-surface's
thread. Each node is translated into the window: its stable identity is
prefixed with the host's (`<host>.<node>`), its bounds move by the host's
position, its runtime identity is derived from the host and the node's own
runtime identity (so a replaced control, or a restarted sub-surface, gives
new nodes), and it is focused only while the sub-surface has keyboard
focus. An action on one of those nodes is posted to the sub-surface's thread
with the node's own runtime identity and performed or refused there
(`SubSurfaceStatistics` counts the snapshots and the actions); a focus
action also focuses the host. Editable text inside a sub-surface publishes
its value and selection but no text layout, so hosts offer no text ranges
there.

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
nothing without a framebuffer painter (a headless window, or fonts not yet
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

What reaches the screen is counted apart, in device pixels (four bytes each
in today's rasters). `retained_pixels_presented` and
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
for the copy per frame. A host that presents its rectangles separately shows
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
the paint-contract version it meets (`paint_contract_version`, now 2; a host
that cannot meet it fails to attach), the optional extensions, and the live
paint lease. Since version 2 every host presents the rectangle set it paints,
never their union; `partial_present` is reported true for readers of
version 1. `to_json()` serializes it, and the Windows host includes it in its
host diagnostics.
