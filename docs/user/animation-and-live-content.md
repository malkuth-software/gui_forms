(animation-and-live-content)=
# Animation and live content

This page shows how to make something move in a GUI.Forms window: a control
that animates, a region that changes all the time, or pixels your own code
produces. [Painting and damage](painting-and-damage.md) explains the
machinery underneath; this page is the how-to.

## Choose an approach

| You want | Use | Runs on |
|---|---|---|
| Parts of a window move now and then: a spinner, a progress sweep, a hover fade | An `AnimationTimer` in a retained control | The window's UI thread |
| A region that changes continuously, or work that should not load the window's thread: a ticker, a live board, a busy chart | A `SubSurfaceHost` with a control tree of its own | The sub-surface's own thread |
| Pixels your code writes itself: a decoder, a waveform, a game view | A `LiveSurface` paced by its `LiveSurfacePacer` | Your producer thread, or the window's UI thread woken by the pacer |

All three follow the same rule: change what changed, damage only that, and
let the window decide when to paint. Nothing redraws every frame by itself,
and a window with nothing moving holds no wake.

## Choose a pacing

A sub-surface or a live surface presents updates, not content. The content
sets its own pace: a video chooses its feed rate, an animation its step.
Each time the content changes, the surface renders that change into a
buffer and hands it to the window, which shows the newest one. Nothing ties
presents to the display's refresh, and nothing on the present side holds
them back. The aim is motion that is sustained and smooth, without tearing
or stutter.

A surface has one of two pacings, which decide when the producer may render
its next update. Choose one per surface: on a `SubSurfaceHost` with
`set_pacing(LivePacingPolicy)`, on a `LiveSurface` with
`LiveSurfaceDescription::pacing`.

| Pacing | The producer starts a frame | Use it for |
|---|---|---|
| `LivePacing::inventory` (the default) | Whenever a buffer is free | Animation, video, live boards, anything that should render as soon as it can |
| `LivePacing::display` | Once the window has shown its last frame | Latency-critical, input-heavy regions: a text editor, a canvas under the pen |

**Inventory pacing** spends more buffers and memory to keep a high rate when
the machine is busy. It renders each update as soon as a buffer is free,
and bounds the work by the surface's buffers, not by the display. The
producer paints whenever it has something to paint and a buffer
is free. When none is free, it is refused (an empty write lease) and waits;
the window's next refresh takes the newest frame and gives the older buffers
back. With `frames_in_flight` 2 (three buffers, the default) the producer
runs up to two frames ahead of the screen; with 1 (two buffers), one ahead.
A frame that takes longer than a refresh to paint lowers the rate to what
painting costs: a 25 ms frame on a 60 Hz display shows about 40 frames a
second.

**Display pacing** keeps overhead to a minimum and makes the time from an
invalidation to its update on screen as short as it can. It keeps one frame
in flight. The producer starts its next
frame only once the window has shown the last one (or after one and a half
refreshes, if the window stalls), and a newer frame replaces one the window
has not taken. Input reaches the screen in the fewest refreshes. The cost
is the rate: once a frame takes longer than a refresh, the producer waits a
whole refresh for each one, and the rate halves (the same 25 ms frame shows
30 frames a second).

Both show the frame the window took at its refresh; neither drops what was
damaged. A frame the window skipped has its damage folded into the next
one it shows. `LiveSurfaceSnapshot::skipped_frames` counts frames that were
published but never shown, and `SubSurfaceStatistics::inventory_waits`
counts the times a sub-surface waited for a buffer.

Sub-surface threads inherit the program's scheduling priority. They are
neither raised nor lowered, so when the system demotes the program, they
follow it.

## Damage only what changed

A control marks what needs repainting with `invalidate`:

- `invalidate(Dirty::paint)` repaints the whole control.
- `invalidate(Rect local_damage)` repaints one rectangle, in the control's
  own coordinates.

Prefer the rectangle when only part of a control changed. The window keeps
the damage of one frame as a set of at most
`DamageRegion::maximum_rectangles` rectangles, which is 64. A new rectangle
joins one already in the set only when together they form an exact
rectangle (one contains the other, or they tile side by side); rectangles
that merely overlap or sit near each other stay separate. Past 64
rectangles, the whole set collapses to its bounding box, and everything
inside that box repaints.

So damage in spans, not in tiny pieces. If a frame changes many small
items, unite the changed items of each row (or column) into one rectangle
before you invalidate. Pocket Reference's tile sweep does exactly this: it
damages one span per row of boxes, from the first changed box to the last,
so a frame of about 80 changed boxes stays well under the limit.

## An AnimationTimer in a retained control

`AnimationTimer` (`<gui_forms/animation.hpp>`) is a paint-gated timer for
one control's animation. The control owns the timer as a member.

1. Start it with `start(owner, interval, tick)` for a stepped animation, or
   `start_every_frame(owner, tick)` for continuous motion that should use
   every refresh. `display_frame_interval` (16 ms) moves at the pace of a
   60 Hz display; `animation_interval_for_travel` gives the interval at
   which something moving at a given speed travels about one device pixel a
   tick.
2. Call `note_painted()` at the start of the control's `on_paint`.
3. In the tick, advance the state to the time it receives (the time the
   frame is shown, so easing matches what appears), invalidate what
   changed, and return `AnimationTickResult::damaged`. Return
   `AnimationTickResult::unchanged` when nothing moved.
4. Call `stop()` when the animation ends. Destroying the timer stops it.

The timer ticks only while the control is in a window and shown, and only
as fast as the control is painted. A hidden control, or one not painted
since its last damaging tick, stops the timer; its next paint starts it
again. The window rounds the interval to whole display refreshes, so
animations of different speeds share frames.

The timer needs a `Window`. It never ticks inside a sub-surface, where a
control's `attached_window()` is null (see below).

Work that is not drawing, such as a press-and-hold repeat, uses
`Window::schedule_ui_timer` instead, and the control stops it itself.

## A SubSurfaceHost for a region that keeps changing

A `SubSurfaceHost` is a control of the window that runs a control tree on a
thread of its own. The sub-surface lays out, paints and publishes into a
live surface, and the window composes the newest frame over the host's
region. The window's tree sees only the host, so the sub-surface's frames
never repaint the rest of the window.

The pattern:

1. Write a `SubSurfaceContent`. Its `build_root()` makes the root control,
   on the sub-surface's thread. Its `root_started(dispatcher)` runs once the
   root is attached and before the loop starts: start your clock there.
2. Give it to the host with `set_content(content, opaque)`. Pass `opaque`
   as true when the content covers its whole region with opaque pixels; the
   window then copies its frames instead of blending them. The thread
   starts when the host is in a window with a non-empty size.
3. Animate inside with the sub-surface's own timer. There is no `Window`
   inside a sub-surface, so `AnimationTimer` never ticks there. Get the
   surface root with `attached_surface_root()` and call
   `SurfaceRoot::schedule_ui_timer(owner, interval, first_deadline, callback)`.
   It returns a `FrameRequestToken`; call `disconnect()` on it to stop, and
   do so in `on_detached_from_window`.
4. In each tick, step the model and invalidate what changed, as above.

The sub-surface paints and publishes only when its tree is dirty: a tick
that changed nothing produces no frame. Under inventory pacing, the default,
it paints whenever its tree is dirty and a buffer is free; under display
pacing, at most one frame per display frame (see
[Choose a pacing](#choose-a-pacing)). Each published frame carries the
bounding box of what was painted since the last one, which is the part the
window composes again. Into each buffer it copies only that, plus what the
buffer missed since it last held the newest frame.

### Talking to a sub-surface

The sub-surface's controls belong to its thread. Never touch them from the
window's thread.

- **Window to sub-surface:** post work with `SubSurfaceHost::dispatcher()`,
  for example `begin_invoke` with a named callable. The work runs on the
  sub-surface's thread. The dispatcher is empty while the sub-surface is not
  running, so check `window_alive()` first.
- **Sub-surface to window:** write atomics that the window's thread reads
  (counters for a status line, say), or post to the window's dispatcher
  (`SurfaceRoot::dispatcher()` on the window).

A change of chrome that must appear in the same frame as the sub-surface's
content (a scroll, a column width) goes through
`SubSurfaceHost::redraw_all(update)` instead; see
[Sub-surfaces](painting-and-damage.md#sub-surfaces).

## A raw LiveSurface for pixels you write

When your code produces the pixels itself, use a `LiveSurface`
(`<gui_forms/live_surface.hpp>`) directly.

1. Make it with `LiveSurface::create(description)`. A
   `LiveSurfaceDescription` gives the width and height in device pixels,
   the buffer count and whether every pixel is opaque. Frames are
   premultiplied BGRA. Match the control's size in device pixels so the
   window copies frames instead of scaling them; `reconfigure` changes the
   size.
2. In the control that shows it, draw it in `on_paint` with
   `Painter::draw_live_surface(surface, destination)`, and register it with
   `Window::queue_live_surface_presentation(control, surface)` when the
   control is attached to its window. The window then presents new frames
   without repainting the control.
3. On your producer thread, loop. Under inventory pacing (the default):
   - take a buffer with `try_acquire_write()`. When it fails, no buffer is
     free: wait for the window to give one back. Connect a wake with
     `LiveSurface::connect_presented_wake`; it is called after each refresh
     that showed the surface or freed a buffer;
   - bring the buffer up to date. `held_generation()` names the frame it
     holds (0 for none) and `latest_generation()` the newest published. If
     you keep the rectangle each publication changed, copy only those
     published after `held_generation()`; otherwise take the buffer with
     `try_acquire_write(true)`, which copies the whole newest frame first;
   - write the changed pixels and call `publish(damage)` with the changed
     rectangle, in the surface's pixels. Every pixel outside the damage must
     equal the previous frame.

   Under display pacing, wait first with `LiveSurfacePacer::wait_for_frame(stop)`:
   it returns when the window has shown your last frame (or after one and a
   half refreshes if it has not), never on a fixed sleep. A producer whose
   motion depends on time uses the pacer's `display_time(now)` under either
   pacing: the display time its frame will be shown at.
4. With nothing to produce, call `idle()` on the pacer; any thread wakes it
   with `arm()`. To stop, request the stop token and join the producer from
   the UI thread.

### A producer on the window's UI thread

A producer that draws on the window's UI thread (a game view that draws a
frame in a few milliseconds) does not loop or block, and runs no timer. It
connects its step with
`LiveSurfacePacer::connect_ready(window.dispatcher(), step)`: the step is
posted after each frame the window shows, by whatever route (presented
directly, drawn by the control's paint, or drawn into a framebuffer), and
after each `arm()`.

1. The step asks `plan(now)`. On `frame` or `deadline` it steps its motion
   to `frame_time` and publishes; on `pending` it returns, and the next
   report posts it again.
2. While anything moves, publish at every frame the pacer allows. Moving
   content runs at the pacer's rate.
3. When nothing moves, call `idle()`. Input that starts motion calls
   `arm()`.
4. A producer waiting on work of its own (a future, a delay, a scene that is
   loading) arms the pacer when that work completes: the completion posts
   the `arm()`. A producer that animates slower than the display on purpose
   steps by `display_time` and may skip publishing between its own steps;
   it wakes itself for its next step and arms then. A step that publishes
   nothing is not woken by the pacer again until the next `arm()`.

No window frame clock, paint or show event drives it, and the window copies
no unchanged frames for it.

[Pacing producers](painting-and-damage.md#pacing-producers) explains the
pacer's reports.

## Worked examples

- Pocket Reference's speed mockups, in
  [gui_forms_devkit](https://github.com/malkuth-software/gui_forms_devkit)
  under `pocket_reference/src/mockups/`. `speed_stage.hpp` and
  `speed_stage.cpp` are the smallest complete sub-surface pattern: a
  content that builds the root and starts its clock in `root_started`, a
  stage that steps on `SurfaceRoot::schedule_ui_timer`, and toolbar
  commands posted through the host's dispatcher. `tile_sweep.cpp` damages
  one span per row and reports its counts back through atomics. The strip
  across their top, `frame_meter.hpp` and `frame_meter.cpp`, is the
  smallest producer on the window's UI thread: a `LiveSurface` the program
  writes, stepped by its pacer through `connect_ready`.
- The devkit's `programs/labs/vsync_lab.cpp`: a raw
  `LiveSurface` with a producer thread paced by `LiveSurfacePacer`.
- The Gallery's live surfaces page, {src}`src/controls/gallery/pages/live-surfaces.cpp`:
  a write lease, damage and a sub-surface side by side.
