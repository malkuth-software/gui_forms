(the-window-loop)=
# GUI.Forms window loop

Symbols are C++ unless marked.

![GUI.Forms window loop](diagrams/window-loop.svg)

## Model in one paragraph

A GUI.Forms window is a retained tree with one native window around it.
Controls are not windows: no `HWND`, no window procedure, no per-control
message queue. An OS event loop owns its UI thread and calls in through a
fixed set of entries. Each call runs one dispatch to completion, records
what changed, and returns. Nothing is laid out or painted at a write.
Before a frame, GUI.Forms settles every recorded change at once, works out
exactly which pixels differ, draws those, presents, and sleeps. An idle
window has no timer armed and produces zero frames.

Windows Forms differs on each point: every `Control` is an `HWND` with its
own `WndProc`; order of effects follows Win32 message order, including
sent messages that nest inside a running handler; layout runs at each
layout-affecting write unless suspended; paint is a low-priority message
per control window.

## Loop ownership

| Host | Who runs UI thread | Shape |
|---|---|---|
| macOS | AppKit run loop | view, window and display-link callbacks call in; each ends in `collectDamage`; AppKit calls back to draw |
| Windows | GUI.Forms host runs a Win32 message loop (`MsgWaitForMultipleObjectsEx` on messages plus two waitable clocks) | one window procedure for a top-level window; a turn takes at most 32 messages or 4 ms, then `present_pending_frame` paints and presents |
| Linux (X11) | GUI.Forms host runs `Runtime::step` | woken work, then every pending X event, then `service_windows`; waits on X connection and a wake pipe until earliest `next_wake` |
| headless (tests) | explicit pump | same `Window` entry points, no native window |
| single-surface (browser) | GUI.Forms surface manager, `run_surface_application` | `NativeWindow::update` per window per turn |

Windows turn bound matters under load: input and posted callbacks cannot
starve presentation, since a frame is presented after each bounded batch.

No call exists for application code to pump messages: `DoEvents` has no
counterpart. Nested loops occur in two deliberate cases only: a modal
window (`ApplicationWindows::show_modal`, where a host supports it) or a
host dialog, and OS modal loops such as Win32 size/move. Posted work
keeps draining there: a turn's remaining items stay queued when a
callback opens a modal window, and that nested loop's turns reach them.

## Native entries

Every entry is a declared exception edge (`call_failing_fast`, checked by
`tools/check_exception_edges.py`). An exception reaching one stops
execution there with its shadow frames. It never unwinds into system
frames. Edges by host: macOS, one per native callback; Windows,
`windows.window_procedure`, `windows.present_pending_frame`,
`windows.modal_live_clock`; Linux, `linux.run_woken_work`,
`linux.x11_event`, `linux.service_windows`. Table below is macOS's set;
other hosts carry same work under those edges.

| Entry | Raised by | Body |
|---|---|---|
| input, window events | OS: pointer, key, text, drag, resize, scale, activation, occlusion, close | normalise to a `HostEvent` (sequence, timestamp, payload); `HostSession::dispatch`; collect |
| dispatch wake | `begin_invoke` / `invoke` from any thread | `drain_posted_work()`; collect |
| paint wake, schedule wake, live-surface idle wake | a mark that owes a frame; a schedule change; a live surface leaving rest | collect |
| wake timer | one timer per window, armed at `next_wake()` | collect |
| display tick | display refresh, only while `wants_display_frames()` or live presentations exist | report display timing; collect; place live frames |
| draw request | OS, for rectangles a collect asked it to redraw | draw and present |

Wakes are posted to a UI thread and coalesce while one is pending. No wake
does work on its calling thread.

## Collect

Every entry ends in one step (macOS: `-[GUIFormsView collectDamage]`;
Windows: `collect_damage`, after every message its window handles; Linux:
inside `service_windows`). A frame begins nowhere else.

1. `poll_frame_schedule(now)`: fire due requests. Four kinds exist:
   `deadline` (a control's scheduled paint), `motion_clock` (one per
   window), `engine_idle`, `ui_timer`.
2. Publish accessibility changes if semantic generation or focused control
   changed.
3. `take_damage()`: open a frame, run frame preparation (below), return
   its region.
4. `take_scroll_copies()`: moves done by copying presented pixels.
5. Ask OS to redraw those rectangles: `setNeedsDisplayInRect:` per
   rectangle on macOS; `InvalidateRect` per rectangle on Windows, whose
   update region keeps them apart so distant changes do not repaint what
   lies between.
6. Start display tick if display-paced frames are now wanted (macOS
   display link; on Windows a waitable live clock).
7. Arm wake at `next_wake()`, or disarm when absent: a dispatch timer on
   macOS; on Windows a high-resolution waitable timer when near and
   `WM_TIMER` when far or inside size/move; on Linux a bounded wait.

Nothing owed: no redraw request, no timer. That is GUI.Forms idle state.

## Frame preparation

`take_damage()` runs the frame sequence up to collect: settle, resolve,
layout, describe, present, then the window plan and the region
([Painting and damage](painting-and-damage.md#the-frame) states each step
and its cases). The sequence is written once (`detail::FrameSequence`,
`src/core/window/frame/`) and run by a `Window` and by a sub-surface's
`SubSurface`; the surface root keeps the tree, the marks and the bits.
Work is driven by per-control bits (`resolve_owed`, `describe_owed`,
`present_owed`; [GUI.Forms marks and frame bits](marks-and-frame-bits.md)),
so cost follows what changed, not tree size. Preparation runs at
`take_damage()` and again at draw, since the OS schedules the draw and marks
can arrive between. Input arriving while paint routines run is queued
(`defer_input`) and delivered after.

## Draw and present

Draw request, in order: open frame on window raster for region; apply
scroll copies; copy new live-surface frames at their places; paint region
from window plan (select items, generate pixels); close frame; hand to OS;
take `PaintReceipt`. Rendered revision becomes presented revision only by
that receipt.

A live surface publishing a frame with nothing else changed costs a row
copy of the changed rows plus a repaint of what sits above it
([GUI.Forms live surfaces and pacing](live-surfaces.md#placement-in-a-window)).

## Writes

A property write changes its value at once, records a mark, and posts one
paint wake if a frame is now owed. It lays out nothing and paints nothing;
the next collect settles every write since the last frame together. Fifty
writes in a handler cost one settle, one layout and one frame. A geometry
read outside an update scope forces layout for what is dirty, so a loop
alternating writes and reads lays out per iteration. `Invalidate()`
followed by `Update()` or `Refresh()` has no counterpart. An equal value
records nothing; a write from a wrong thread throws and applies nothing.
Marks are [GUI.Forms marks and frame bits](marks-and-frame-bits.md);
batching is [Update scopes and dirtiness](update-scopes-and-dirtiness.md).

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

## Where it lives

macOS: {src}`src/surface/macos/view/macos_view_scheduling.mm` (`collectDamage`),
`macos_view_input.mm`, `macos_view_drawing.mm`. Windows:
{src}`src/surface/windows/application/windows_host.cpp` (`collect_damage`,
`arm_scheduled_wake`, `present_pending_frame`, the run loop). Linux:
{src}`src/surface/linux/application/linux_host.cpp` (`Runtime::step`).
Frame sequence: {src}`src/core/window/frame/frame_sequence.cpp`. Dispatcher:
{src}`src/core/surface_root/dispatcher/surface_root_dispatcher.cpp`. Surface
manager: {src}`src/host/surface/manager/surface_manager.cpp`.
