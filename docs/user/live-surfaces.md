(live-surfaces)=
# GUI.Forms live surfaces and pacing

Content that changes on its own schedule (a game, video, a plot, a ticker)
does not need a window's {term}`settle <settle>`, layout and
{term}`describe <describe>` steps for every frame, and does not belong on
the window's UI thread. A GUI.Forms live surface
(`<gui_forms/live_surface.hpp>`) is a small pool of pixel buffers between
one producer thread and one window. The producer writes whole frames; the
window shows the newest at each present tick, by copying rows. The control
that places it is not described again when a frame arrives.

Windows Forms has two answers, each with a cost. `DoubleBuffered` and
`BufferedGraphics` stay on the UI thread and repaint through `OnPaint`. A
child `HWND` owned by a renderer leaves that thread but nothing else can be
drawn over it (airspace), and its focus, input and DPI are its own. A live
surface keeps content off the UI thread while it stays an ordinary
rectangle of one retained tree: other controls draw over it, clip it and
scroll it. Sub-surfaces and content surfaces publish through live surfaces
too ([GUI.Forms surfaces](surfaces.md)), so everything below holds for them.

The figure below follows one frame from the producer into the buffer pool;
look at which side names which: the pool names nothing and calls back into
no producer or window code.

![Two bands. The producer on its own thread: try_acquire_write, write the changed pixels, publish with damage, and its LiveSurfacePacer. The live surface's pool of 2 to 8 buffers: one being written (write lease held), one granted (waiting for a tick), one presenting (on screen), and the presentation record. The producer takes a free buffer, writes pixels into it and grants it; its pacer reads the generation shown and the display timing. Below, the two pacing policies are summarized.](diagrams/live-surface.svg)

The next figure takes the same pool from the window's side; look at what
the present tick reads from the pool and what the window writes back.

![The window side of a live surface: the present tick reads the newest frame, retires older ones, places and copies rows, and writes what was shown](diagrams/live-surface-window.svg)

## Buffer pool

`LiveSurfaceDescription`: width and height in device pixels;
`buffer_count`, 2 to 8, default 3; `opaque`, the producer's promise that
every pixel has alpha 255; `pacing`. One pixel format on every host:
premultiplied sRGB BGRA8, the format of every raster.

| Buffer state | Meaning | Leaves by |
|---|---|---|
| free | nobody holds it | the producer's `try_acquire_write()` |
| being written | the producer holds a write lease | `publish(damage)` |
| granted | published, waiting for a present tick | the window's `acquire_for_presentation`, or retired by a newer frame |
| presenting | the frame the window last took | retired when a later frame is shown |

The producer's contract has three rules; nothing checks them at run time:

- **A publication is a whole frame.** Every pixel outside `damage` equals
  the previous frame. There are no partial frames.
- **A buffer may hold an old frame.** `held_generation()` names the frame it
  holds (0 for none), `latest_generation()` the newest published. Copy the
  rectangles published since, or take the buffer with
  `try_acquire_write(true)`, which copies the newest frame in first.
- **`try_acquire_write()` never blocks.** An empty lease means no buffer is
  free: wait on `connect_presented_wake`, called after each refresh that
  showed the surface or freed a buffer, rather than sleeping in a loop.

`acquire_for_presentation` takes the newest frame and, in the same step,
the region published since that presenter's previous call, as `BeginPaint`
takes an update region. Frames the window never took are retired and their
damage folded into what it takes next, so nothing damaged is lost;
`LiveSurfaceSnapshot::skipped_frames` counts them.

## Pacing

The figure below draws the same three buffers under both pacings with one
slow producer; compare the producer's waits (red) and how many refreshes
show a new frame under each.

![Two timelines of buffers A, B and C against 60 Hz ticks, with a 24 ms producer. Inventory pacing: the producer never waits and two of every three refreshes show a new frame, about 40 a second. Display pacing: it waits for each frame to be shown, one new frame every second refresh, 30 a second.](diagrams/inventory.svg)

The next figure gives inventory pacing a 5 ms producer; look at where it is
refused a buffer and which frames are retired unshown.

![Inventory pacing with a 5 ms producer and three buffers: at most two frames ahead; try_acquire_write is refused while two frames are granted and one presents; each tick takes the newest frame, retires the older ones unshown (g2, g4), and its wake releases the producer.](diagrams/inventory-fast-producer.svg)

A live surface presents updates, not content. The content sets its own
rate: a video its feed rate, an animation its step. Pacing decides only
when the producer may start its next frame. Nothing ties a present to the
display's refresh. Choose per surface: `LiveSurfaceDescription::pacing`,
or `SubSurfaceHost::set_pacing(LivePacingPolicy)`.

| | `LivePacing::inventory` (default) | `LivePacing::display` |
|---|---|---|
| producer may start | whenever a buffer is free | once the window has shown its last frame, or after one and a half refreshes if the window stalls |
| frames ahead of the screen | up to `frames_in_flight`: 2 with three buffers (default), 1 with two | one |
| an untaken frame when a newer one is published | stays granted until the next tick | replaced at once |
| a 25 ms frame on a 60 Hz display | about 40 frames a second | 30 frames a second |
| spends | memory, to hold the rate when the machine is busy | rate, to shorten the time from input to screen |
| for | animation, video, live boards, games | latency-critical, input-heavy regions: an editor, a canvas under a pen |

`LiveSurfacePacer` serves both. `wait_for_frame(stop)` paces a producer
under display pacing; it returns when the window has shown the last frame
or the stall bound passed, never on a fixed sleep. `display_time(now)`,
under either pacing, names the display time a frame begun now will be
shown at, so motion is stepped for that instant (under inventory pacing,
one refresh later). `idle()` rests a producer with nothing to draw; any
thread wakes it with `arm()`. After each present tick the host reports, per
surface, the generation shown and the tick's display timing
(`LiveSurface::notify_presented`, `LiveDisplayTiming`). A stalled UI thread
never stops a producer: the pacer releases the frame after one and a half
refreshes and counts the refreshes missed. The Windows host reports the
compositor's vertical blank, or a 60 Hz cadence without one. The pacer
hosts `PublicationGate` in continual mode
([Preview availability](animation-and-live-content.md#preview-availability)):
an armed producer holds a need, each frame decision is a grant, and no
producer is granted more than one frame per refresh.

## Placement in a window

A control draws its surface in `on_paint` with
`Painter::draw_live_surface(surface, destination)` and registers it once,
when attached, with `Window::queue_live_surface_presentation(control,
surface)`. From then on the window presents new frames itself. In a frame,
the drawn surface is one item of the frame batch, drawn from its newest
frame ([Painting and damage](painting-and-damage.md#the-frame)).

Per present tick, for each registered surface:

1. **Placed or not.** Placed while its window is not occluded, its control
   and every ancestor are visible, and it has a frame. The destination is
   the control's absolute bounds, clipped by the window's content rectangle
   and each ancestor's child viewport.
2. **What stays above.** Anything drawn above it is cut out of its clip:
   overlay-plane controls, overlays, and controls painted after it.
3. **Whether to present.** Only for a new generation, a changed placement,
   or when the host asks for unchanged surfaces (after a resize or a lost
   frame).
4. **Copy.** A promised-opaque frame is drawn straight into the raster at
   its destination, limited to the rows and columns its damage covers. A
   frame not promised opaque adds its region to the window's damage and is
   blended by retained paint. So is a surface under a content effect
   (`Control::set_content_effect` on its control or an ancestor), never
   copied raw: retained paint draws it inside the effect's paint group.
5. **Repaint what is above.** Where the new frame changed pixels beneath
   something drawn above it, that area is painted over it in the same tick.
6. **Report.** The generation shown and the display timing go back to the
   producer's pacer.

A frame publishing alone costs a row copy of the changed rows plus a
repaint of what sits above it: no describe step and no layout. On
[GUI.Forms' window manager](the-window-manager.md), a frame taken while the
window has scroll copies waiting widens to the surface's whole visible clip,
so it costs a copy of that whole area. The live-surface
counters (`live_frames_presented`, `live_pixels_presented` and the rest)
are in [Painting and damage](painting-and-damage.md#reading-the-counters).

Match the surface's size to the control's size in device pixels, so frames
are copied and never scaled. `reconfigure` changes the size and starts a
new epoch; the previous epoch's last frame stays showable, scaled, until
the new epoch's first publication. Reconfiguring to an unchanged
description does nothing. Reconfigure when the device size changes, not on
every arrange.

## A producer, step by step

1. `LiveSurface::create(description)`.
2. In the control that shows it: `draw_live_surface` in `on_paint`, and
   `queue_live_surface_presentation` when the control is attached.
3. On the producer thread, loop: under display pacing wait first with
   `wait_for_frame(stop)`; take a buffer with `try_acquire_write()` (empty:
   wait for the presented wake); bring it up to date; write the changed
   pixels; `publish(damage)` with the changed rectangle in the surface's
   pixels.
4. With nothing to produce, `idle()`. To stop, request the stop token and
   join the producer from the UI thread.

The devkit's `programs/labs/vsync_lab.cpp` is a raw producer paced by
`LiveSurfacePacer`; the Gallery's live surfaces page,
{src}`src/controls/gallery/pages/live-surfaces.cpp`, shows a write lease,
damage and a sub-surface side by side.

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
2. While anything moves, publish at every frame the pacer allows.
3. When nothing moves, call `idle()`. Input that starts motion calls
   `arm()`.
4. A producer waiting on work of its own (a future, a delay, a scene that is
   loading) arms the pacer when that work completes. A producer that
   animates slower than the display on purpose steps by `display_time`, may
   skip publishing between its own steps, and arms itself for its next
   step. A step that publishes nothing is not woken by the pacer again
   until the next `arm()`.

No window frame clock, paint or show event drives it, and the window copies
no unchanged frames for it. Pocket Reference's `frame_meter.cpp` is the
smallest example.

## Porting notes

| Windows Forms habit | In GUI.Forms |
|---|---|
| a 16 ms timer calling `Invalidate()` on a `DoubleBuffered` panel | a producer thread publishing to a `LiveSurface`; the panel is not painted per frame |
| a child `HWND` for a renderer that controls cannot overlap | a live surface inside the tree; overlay-plane and later-painted controls draw over it |
| a render thread calling `Control.Invoke` to push a bitmap | `publish(damage)`; no UI-thread call |
| `Thread.Sleep(16)` render loops | `LiveSurfacePacer`, which waits on the presented wake instead of a fixed sleep |
| vsync as a rate limiter | pacing bounds frames in flight; display timing is reported for motion, not imposed |
| partial updates into a shared bitmap | whole frames with a damage rectangle |
