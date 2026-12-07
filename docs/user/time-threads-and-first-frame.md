(time-threads-and-first-frame)=
# GUI.Forms window time, threads and first frame

Companion to [GUI.Forms window loop](the-window-loop.md), which covers who calls in, collect and the frame. This page covers what wakes a window over time, its thread, how its first frame is shown, and how the loop compares with other toolkits.

## Time

| Need | GUI.Forms | Behaviour hidden |
|---|---|---|
| `System.Windows.Forms.Timer` | `Timer(Window&)`, `tick()` on UI thread | keeps running; late deadlines coalesce into one callback |
| animation | motion values on one `motion_clock` per window | every value jumps to its end; nothing scheduled |
| caret-style blink | resting UI timer | stops; cadence restarts on show |
| continuous content (games, video, plots) | `LiveSurface` or a sub-surface, on its own thread ([GUI.Forms surfaces](surfaces.md)) | frames are not placed while occluded |

Occluded and minimised are window states (`set_occluded`,
`set_native_window_state`), not sizes. A hidden window keeps size, raster
and pictures; damage waits until shown.

## Threads

One UI thread per window: the thread that constructed it. `begin_invoke`
posts from any thread and returns a cancellable `DispatchOperation`. One
drain consumes one FIFO snapshot, fixed when a turn starts: work posted by
a callback waits for a later turn. Each item leaves the queue only as it
runs, so a callback that opens a modal window leaves the rest of its turn
to that nested loop. `invoke` from a worker blocks that worker until its
callback ran; UI code blocking on a worker that is blocked in `invoke`
deadlocks, and nothing pumps to hide it. Limits, the lock-free post and
workers are in [Threading](threading.md).

## First frame

A window is painted before it is shown, on every host: a program stuck in
contention never shows an empty frame. macOS and Linux paint off screen
and show a window with its frame. Windows sizes a window for its coming
client area, paints its whole client, and its first `WM_PAINT` only copies
that frame. A program's primary window is created and shown before its
other initial windows are created. Windows Forms shows first and paints on
a first `WM_PAINT`.

On Windows one vertical-blank clock serves every window of a run and loads
DXGI on its own thread, so starting a window costs no library load on a UI
thread.

## Compared

| | Loop owner | Unit of dispatch | Layout timing | Paint timing | Idle cost |
|---|---|---|---|---|---|
| Windows Forms | Win32, via `Application.Run` | target control's `WndProc`; sent messages nest | at each write unless suspended | `WM_PAINT` when queue is empty, per `HWND` | none; one `HWND` per control |
| WPF | Dispatcher over Win32 | dispatcher operation by priority | layout pass at Render priority | composition thread, retained visuals | none |
| Qt Widgets | Qt event loop over platform loop | receiver's `event()` behind filters; sent events nest | posted layout request | posted, coalesced paint event | none |
| immediate mode | application | whole interface code per frame | every frame | every frame | one frame per tick unless throttled |
| GUI.Forms | OS | one dispatch per window, to completion, then collect | at settle, or on a geometry read | when collect yields a region | no timer, no tick, zero frames |

Rows other than GUI.Forms come from general knowledge of those systems,
not from reading their sources for this page.
