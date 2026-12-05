# GUI.Forms live surfaces and pacing

Draft, 2026-12-05. Source: gui_forms `942c5f6bd`:
`include/gui_forms/live_surface/` (surface, types, pacer),
`docs/user/animation-and-live-content.md`, `painting-and-damage.md`,
GUI.Forms design records kept outside this repository (placement rules
R1 to R7 and their fix). Companion to
[GUI.Forms window loop](the-window-loop.md).

![A live surface between its producer and a window](diagrams/live-surface.svg)

## What it is for

Content that changes on its own schedule (a game, video, a plot, a ticker,
a text editor under heavy input) should not run a window's settle, layout
and describe for every frame, and should not run on a window's UI thread.
A GUI.Forms live surface is a small pool of pixel buffers between one
producer thread and one window. Its producer writes whole frames; its
window shows whichever is newest at each present tick, by copying rows.
A control places it; that control is not described again when a frame
arrives.

Windows Forms has two answers and each has a cost. `DoubleBuffered` and
`BufferedGraphics` stay on a UI thread and repaint through `OnPaint`. A
child `HWND` owned by a renderer (DirectX, OpenGL, a media player) leaves
that thread but cannot have other controls drawn over it (airspace), and
its focus, input and DPI are its own. A live surface keeps content off a
UI thread while it remains an ordinary rectangle of one retained tree:
other controls draw over it, clip it and scroll it.

## Two word senses, kept apart

"Surface" names two families in GUI.Forms:

- **A separate stack.** `SurfaceRoot`: one control tree with its own
  marks, layout, paint and dispatcher. A `Window` has one. A sub-surface
  is one on its own thread.
- **A buffered route to a screen.** `LiveSurface`: buffers, generations,
  pacing. No tree, no input, no callbacks.

A sub-surface is a member of first family that publishes through second.
A content surface is a boundary around foreign pixels. A splash is
neither: per guide it "has no surface root, layout pass or theme state of
its own"; its owner measures and paints, and a splash window only
presents. Tooltips and a splashscreen are splash windows.

## Buffer pool

`LiveSurfaceDescription`: width and height in device pixels;
`buffer_count` 2 to 8, default 3; `opaque` (producer's promise that every
pixel has alpha 255); `pacing`. One pixel format on every host:
premultiplied sRGB BGRA8.

Each buffer is in one of four states:

| State | Meaning | Leaves by |
|---|---|---|
| free | nobody holds it | producer's `try_acquire_write()` |
| being written | producer holds a write lease | `publish(damage)` |
| granted | published, waiting for a present tick | window's `acquire_for_presentation`, or retired by a newer frame |
| presenting | frame a window last took | retired when a later frame is shown |

Rules a producer must meet:

- A publication is a whole frame. Every pixel outside `damage` equals
  previous frame. Partial frames do not exist.
- A buffer taken may hold an old frame. `held_generation()` says which;
  bring it up to date from rectangles published since, or take it with
  `try_acquire_write(true)`, which copies newest frame in first.
- `try_acquire_write()` never blocks. An empty lease means no buffer is
  free: wait on `connect_presented_wake`, never in a sleep loop.

`acquire_for_presentation` takes newest frame and, in same step, takes and
clears region published since that presenter's previous call. Code
comments compare it to `BeginPaint` taking an update region. Frames a
window never took are retired; their damage is folded into what it takes
next, so nothing damaged is lost. `LiveSurfaceSnapshot::skipped_frames`
counts them.

## Pacing

![Inventory pacing: buffers, grants and receipts](diagrams/inventory.svg)

A live surface presents updates, not content. Content sets its own rate.
Pacing decides only when a producer may start its next frame. Nothing
ties a present to display refresh.

| | `LivePacing::inventory` (default) | `LivePacing::display` |
|---|---|---|
| producer may start | whenever a buffer is free | once a window has shown its last frame, or after one and a half refreshes if that window stalls |
| frames ahead of screen | up to `frames_in_flight`: 2 with three buffers, 1 with two | one |
| untaken frame at a newer publication | stays granted until next tick | replaced at once (latest wins) |
| a 25 ms frame on 60 Hz | about 40 frames a second | 30 frames a second |
| spends | memory, to hold rate when a machine is busy | rate, to shorten time from input to screen |
| for | animation, video, live boards, games | editors, a canvas under a pen |

`LiveSurfacePacer` serves both: `wait_for_frame(stop)` under display
pacing; `display_time(now)` under either, naming display time a frame
begun now will be shown at, so motion is stepped for that instant;
`idle()` and `arm()` for a producer with nothing to draw. After each
present tick a host reports, per surface, generation shown and display
timing (`notify_presented`). A stalled UI thread never stops a producer.

## Placement in a window

A control draws its surface in `on_paint` with
`Painter::draw_live_surface(surface, destination)` and registers it once
with `Window::queue_live_surface_presentation(control, surface)`. From
then on a window presents new frames itself.

Per present tick, for each registered surface:

1. **Placed or not.** Placed when its window is not occluded, its control
   and every ancestor are visible, and it has a frame. Destination: that
   control's absolute bounds. Clip: destination, cut by window content
   rectangle and by each ancestor's child viewport.
2. **What stays above.** Rectangles of anything drawn above it are
   subtracted from its clip: controls in overlay plane, overlay
   attachments, and controls painted after it in tree order (its
   descendants, later siblings of it and of each ancestor).
3. **Whether to present.** Only when it has a new generation, its
   placement changed, or a host asked for unchanged surfaces (after a
   resize or a lost frame).
4. **Copy.** A promised-opaque frame is copied at its destination, limited
   to rows and columns its damage covers. A frame not promised opaque
   adds its region to window damage instead and is blended by retained
   paint.
5. **Repaint what is above.** Where a new frame changed pixels beneath
   something drawn above it, that area is damaged and painted over
   new frame in same tick.
6. **Report.** Generation shown and display timing go back to its
   producer's pacer.

Match surface size to control size in device pixels, so frames are copied
and never scaled. `reconfigure` changes size and starts a new epoch; a
previous epoch's last frame stays showable, scaled, until first
publication of new epoch. Reconfiguring to an unchanged description does
nothing. Size a surface when its device size changes, not on every
arrange.

## Sub-surfaces

`SubSurfaceHost` is a control whose region is drawn by a whole control
tree on a thread of its own (`SubSurface`, a surface root with its own
marks, layout, paint and dispatcher). That tree publishes each paint into
a live surface; a window composes newest frame over its host's region. A
window's tree sees only that host.

- **Frames.** Published only when its tree is dirty. Each carries bounding
  box of what was painted since last one.
- **Epochs.** Sized in device pixels. A size or scale change opens a
  content epoch: host sends a new configuration and its window pairs that
  region with a frame of that epoch (one tick of waiting, then shown
  unpaired). `redraw_all(update)` is for chrome that must land in same
  frame as content.
- **Input.** Pointer events over its host, and key and text events while
  it has focus, are forwarded in order to its thread. A key it leaves
  unhandled returns to its window asynchronously and continues there
  (bubble, accelerators, dialog keys, Tab).
- **Environment.** It shows its window's theme, settings and user theme.
  Its controls see no `Window`: `AnimationTimer` never ticks there; use
  `SurfaceRoot::schedule_ui_timer`.
- **Crossing threads.** Window to sub-surface: `SubSurfaceHost::dispatcher()`.
  Sub-surface to window: atomics, or a window's dispatcher. Never touch
  its controls from a window's thread.

## Content surfaces

`ContentSurface` is a control whose region's pixels come from a program's
own engine: on its own thread, or in its own process. It is an integrity
boundary, not a security boundary: content that stalls, fails or
publishes nonsense cannot stop or corrupt an interface, but it is not
confined.

- **Carried by a live surface.** A content channel makes a `LiveSurface`
  and its control registers it for presentation, as a raw producer would
  (`content_channel.cpp`, `content_surface.cpp`). Pacing, buffers and
  placement above therefore hold for content surfaces unchanged.
- **Channel.** `open_content(opaque)` returns a `ContentFrameSink` any
  thread may hold: `publish(frame)`, `request()` and `wait_for_request`
  (device size and scale wanted, with a generation), `heartbeat()`,
  `publish_semantics` (text for assistive technology, since pixels carry
  none).
- **Validation before a byte is read.** Shape, limits (16,384 pixels per
  axis, 256 MiB), format, stride, span reach, damage. A refused frame
  leaves last good frame on screen.
- **Watchdog.** No frame and no heartbeat for `set_stale_interval` (one
  second by default): status `stale`, last good frame kept under a veil
  with a caption, busy state published to assistive technology,
  `status_changed` raised. It rests while its window is hidden.
- **Termination never waits.** `terminate()` returns at once. A program
  that ignores its stop token past `set_termination_grace` (250 ms) is
  abandoned: channel revoked, thread detached. Closing a window follows
  same bounded path and never joins a hung thread.
- **Hosted content.** `start_hosted_content` runs a program in a process
  of its own, with frame slots, forwarded input, and a client library
  (`GUIForms::HostedClient`) that links nothing of an interface.

Direction recorded 2026-12-03 by GUI.Forms' owner, not yet built:
sub-surface and content surface become one concept; a sub-surface hosts
no other; a very large rows view typically lives on its own surface. See
[GUI.Forms surfaces, unified](surfaces-unified.md).

## Choosing

| Need | Use | Thread |
|---|---|---|
| parts of a window move now and then | `AnimationTimer` in a retained control | window's UI thread |
| a region that changes continuously, built from controls | `SubSurfaceHost` | its own |
| pixels a program writes itself | `LiveSurface` | producer's |
| pixels from an engine that may stall or crash, in process or in its own process | `ContentSurface` | its own thread or process |

## Porting notes

| Windows Forms habit | In GUI.Forms |
|---|---|
| timer at 16 ms calling `Invalidate()` on a `DoubleBuffered` panel | producer thread publishing to a `LiveSurface`; panel is not painted per frame |
| child `HWND` for a renderer, controls cannot overlap it | live surface inside one tree; overlay-plane controls and later-painted controls draw over it |
| render thread calling `Control.Invoke` to push a bitmap | `publish(damage)`; no UI-thread call |
| `Thread.Sleep(16)` render loops | `LiveSurfacePacer`; never sleep |
| vsync as a rate limiter | pacing bounds frames in flight; display timing is reported for motion, not imposed |
| partial updates into a shared bitmap | whole-frame semantics with a damage rectangle |

## Not read

- `LiveSurfaceState` beyond `live_surface_slots.hpp` (slot ownership read;
  generation, damage folding and wake code not).
- Per-host timing sources beyond their header comment.
- `SubSurfaceHost` header: statistics names are guide's.
- Splash windows' own presentation path.
