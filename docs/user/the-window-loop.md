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

## Where it lives

macOS: {src}`src/surface/macos/view/macos_view_scheduling.mm` (`collectDamage`),
`macos_view_input.mm`, `macos_view_drawing.mm`. Windows:
{src}`src/surface/windows/application/windows_host.cpp` (`collect_damage`,
`arm_scheduled_wake`, `present_pending_frame`, the run loop). Linux:
{src}`src/surface/linux/application/linux_host.cpp` (`Runtime::step`).
Frame sequence: {src}`src/core/window/frame/frame_sequence.cpp`. Dispatcher:
{src}`src/core/surface_root/dispatcher/surface_root_dispatcher.cpp`. Surface
manager: {src}`src/host/surface/manager/surface_manager.cpp`.

## See also

Timers, threads, the first frame and a comparison with Windows Forms, WPF, Qt and immediate mode: [GUI.Forms window time, threads and first frame](time-threads-and-first-frame.md).
