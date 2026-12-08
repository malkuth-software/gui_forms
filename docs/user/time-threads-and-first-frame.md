(time-threads-and-first-frame)=
# GUI.Forms window time, threads and first frame

Companion to [GUI.Forms window loop](the-window-loop.md), which covers who
calls in, damage collection and the frame. This page covers what wakes a
window over time, its thread, how its first frame is shown, and how the loop
compares with other toolkits.

## Time

| Need | GUI.Forms | Behavior while the window is hidden |
|---|---|---|
| `System.Windows.Forms.Timer` | `Timer(Window&)`, `tick()` on the UI thread | keeps running; late deadlines coalesce into one callback |
| animation | motion values on one `motion_clock` per window | every value jumps to its end; nothing is scheduled |
| caret-style blink | a resting UI timer | stops; the cadence restarts when the window is shown |
| continuous content (games, video, plots) | a `LiveSurface` or a sub-surface, on its own thread ([GUI.Forms surfaces](surfaces.md)) | frames are not placed while the window is occluded |

Occluded and minimized are window states (`set_occluded`,
`set_native_window_state`), not sizes. A hidden window keeps its size,
raster and pictures; its damage waits until it is shown.

## Threads

Each window has one UI thread: the thread that constructed it.
`begin_invoke` posts from any thread and returns a cancelable
`DispatchOperation`. One drain consumes one FIFO snapshot, fixed when a turn
starts: work posted by a callback waits for a later turn. Each item leaves
the queue only as it runs, so a callback that opens a modal window leaves
the rest of its turn to that nested loop
([Nested loops](the-window-loop.md#nested-loops)). `invoke` from a worker
blocks that worker until its callback has run; UI code that blocks on a
worker blocked in `invoke` deadlocks, and nothing pumps to hide it. Limits,
the lock-free post and workers are on [GUI.Forms threading](threading.md).

## First frame

A window is painted before it is shown, on every host: a program stuck in
contention never shows an empty frame. The macOS and Linux hosts paint off
screen and show a window with its frame. The Windows host sizes a window
for its coming client area, paints its whole client (`paint_before_show`),
and its first `WM_PAINT` only copies that frame. A program's primary window
is created and shown before its other initial windows are created. Windows
Forms shows a window first and paints it on its first `WM_PAINT`.

On Windows one vertical-blank clock serves every window of a run and loads
DXGI on its own thread, so starting a window costs no library load on a UI
thread.

## Compared

| | Loop owner | Unit of dispatch | Layout timing | Paint timing | Idle cost |
|---|---|---|---|---|---|
| Windows Forms | Win32, through `Application.Run` | the target control's `WndProc`; sent messages nest | at each write unless suspended | `WM_PAINT` when the queue is empty, per `HWND` | none; one `HWND` per control |
| WPF | `Dispatcher` over Win32 | a dispatcher operation, by priority | a layout pass at `Render` priority | a composition thread, retained visuals | none |
| Qt Widgets | the Qt event loop over the platform loop | the receiver's `event()` behind filters; sent events nest | a posted layout request | a posted, coalesced paint event (`QWidget::update`) | none |
| immediate mode | the application | the whole interface code, per frame | every frame | every frame | one frame per tick unless throttled |
| GUI.Forms | the OS | one dispatch per window, to completion, then damage collection | at the frame's settle step, or on a geometry read | when damage collection yields a region | no timer, no tick, zero frames |
