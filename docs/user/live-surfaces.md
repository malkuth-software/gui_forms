(live-surfaces)=
# GUI.Forms live surfaces and pacing

![A live surface between its producer and a window](diagrams/live-surface.svg)

Content that changes on its own schedule (a game, video, a plot, a ticker)
should not run a window's settle, layout and describe for every frame, and
should not run on the window's UI thread. A GUI.Forms live surface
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

A producer must meet three rules:

- **A publication is a whole frame.** Every pixel outside `damage` equals
  the previous frame. There are no partial frames.
- **A buffer may hold an old frame.** `held_generation()` names the frame it
  holds (0 for none), `latest_generation()` the newest published. Copy the
  rectangles published since, or take the buffer with
  `try_acquire_write(true)`, which copies the newest frame in first.
- **`try_acquire_write()` never blocks.** An empty lease means no buffer is
  free: wait on `connect_presented_wake`, called after each refresh that
  showed the surface or freed a buffer. Never sleep in a loop.

`acquire_for_presentation` takes the newest frame and, in the same step,
the region published since that presenter's previous call, as `BeginPaint`
takes an update region. Frames the window never took are retired and their
damage folded into what it takes next, so nothing damaged is lost;
`LiveSurfaceSnapshot::skipped_frames` counts them.

## Pacing

![Inventory pacing: buffers, grants and receipts](diagrams/inventory.svg)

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
compositor's vertical blank, or a 60 Hz cadence without one.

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
   blended by retained paint.
5. **Repaint what is above.** Where the new frame changed pixels beneath
   something drawn above it, that area is painted over it in the same tick.
6. **Report.** The generation shown and the display timing go back to the
   producer's pacer.

A frame publishing alone costs a row copy of the changed rows plus a
repaint of what sits above it: no describe, no layout. The live-surface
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

## Porting notes

| Windows Forms habit | In GUI.Forms |
|---|---|
| a 16 ms timer calling `Invalidate()` on a `DoubleBuffered` panel | a producer thread publishing to a `LiveSurface`; the panel is not painted per frame |
| a child `HWND` for a renderer that controls cannot overlap | a live surface inside the tree; overlay-plane and later-painted controls draw over it |
| a render thread calling `Control.Invoke` to push a bitmap | `publish(damage)`; no UI-thread call |
| `Thread.Sleep(16)` render loops | `LiveSurfacePacer`; never sleep |
| vsync as a rate limiter | pacing bounds frames in flight; display timing is reported for motion, not imposed |
| partial updates into a shared bitmap | whole frames with a damage rectangle |
