(animation-and-live-content)=
# Animation and live content

This page shows how to make something move in a GUI.Forms window: a control
that animates, a region that changes all the time, or pixels your own code
produces. [Painting and damage](painting-and-damage.md) explains the
machinery underneath.

## Choose an approach

| You want | Use | Runs on |
|---|---|---|
| Parts of a window move now and then: a spinner, a progress sweep, a hover fade | An `AnimationTimer` in a retained control | The window's UI thread |
| A region that changes continuously, or work kept off the window's thread: a ticker, a live board, a busy chart | A `SubSurfaceHost` with a control tree of its own | The sub-surface's own thread |
| Pixels your code writes itself: a decoder, a waveform, a game view | A `LiveSurface` paced by its `LiveSurfacePacer` | Your producer thread, or the window's UI thread woken by the pacer |
| A preview that follows input faster than the display: a floating shape under the pointer, a drag readout | A `FramePublication` in the control | The window's UI thread, granted by the window |

All three follow the same rule: change what changed, damage only that, and
let the window decide when to paint. Nothing redraws every frame by itself,
and a window with nothing moving holds no wake. A sub-surface and a live
surface each have their own page, [GUI.Forms sub-surfaces](sub-surfaces.md)
and [GUI.Forms live surfaces and pacing](live-surfaces.md); every kind of
surface is compared in [GUI.Forms surfaces](surfaces.md#choosing).

## Damage only what changed

A control marks what needs repainting with `invalidate`:

- `invalidate(Dirty::paint)` repaints the whole control.
- `invalidate(Rect local_damage)` repaints one rectangle, in the control's
  own coordinates.

Prefer the rectangle when only part of a control changed. A frame's
damage is a bounded set of rectangles that collapses to its bounding box
past its limit ([Damage regions](painting-and-damage.md#damage-regions)).
So damage in spans, not in tiny pieces: if a frame changes many small
items, unite the changed items of each row (or column) into one rectangle
before you invalidate. Pocket Reference's tile sweep damages one span per
row of boxes, from the first changed box to the last, so a frame of about
80 changed boxes stays under the limit.

## An AnimationTimer in a retained control

`AnimationTimer` (`<gui_forms/animation.hpp>`) is a paint-gated timer for
one control's animation. The control owns the timer as a member.

1. Start it with `start(owner, interval, tick)` for a stepped animation, or
   `start_every_frame(owner, tick)` for continuous motion that uses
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
animations of different speeds share frames. On
[GUI.Forms' window manager](the-window-manager.md#one-frame-in-flight) a window
draws only when its surface can take a frame, so a timer whose ticks damage
advances at most once per draw there, and a window draws once per frame the host
takes, apart from the turns after a failed present. A tick that returns `unchanged` does not wait for a paint.

The timer needs a `Window`. It never ticks inside a sub-surface, where a
control's `attached_window()` is null; use the sub-surface's own timer
([GUI.Forms sub-surfaces](sub-surfaces.md#the-pattern)).

Work that is not drawing, such as a press-and-hold repeat, uses
`Window::schedule_ui_timer` instead, and the control stops it itself.

## Preview availability

Input can arrive far faster than a display shows frames: a pointer at
1,000 Hz over a 60 Hz display. Rendering each sample costs CPU for frames
nobody sees. GUI.Forms turns the exchange around: the producer says it has
something to publish and holds that need open; the host grants one
publication opportunity whenever it can take a frame. Neither side can
demand. The producer never forces a paint or a present, and the host never
pulls content outside a grant. The rule is `PublicationGate`
(`<gui_forms/scheduler/publication_gate/publication_gate.hpp>`):

- one grant outstanding at a time, released once the host took its
  content (a paint, or a presenter's report) or the producer declines;
- never more than one grant for a display frame, at any display rate;
- no grant and no wake while no need is open.

It has two hosts and two modes. `FramePublication<Owner, Value>`
(`<gui_forms/animation.hpp>`) hosts it on a control's window in retained
mode: `submit(value)` replaces the waiting value and opens the need; the
grant calls the owner's apply member with the newest value; the
control's `on_paint` reads `outstanding()` first and calls
`note_painted(ticket)` last. Cancel on detach and before applying a
terminal event (press, release, placement) directly. A handle that
outlives its control, or whose control left its window, is never granted.
`LiveSurfacePacer` hosts the same gate on a live surface in continual mode:
`arm()` opens the need, `idle()` closes it, and a frame decision is the
grant.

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
