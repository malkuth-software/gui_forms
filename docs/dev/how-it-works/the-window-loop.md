# GUI.Forms window loop

Draft, 2026-12-05. Source: gui_forms `942c5f6bd`. macOS host read in full;
Windows and Linux hosts read for their loop, entries, collect and wakes.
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
3. `take_damage()`: open a frame, run frame preparation (next section),
   return its region.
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

`detail::FrameSequence::prepare_frame()`, fixed order. A frame sequence is
written once, in window's area, for `Window` and `SubSurface` alike. Each
frame entry (`paint`, `take_damage`) makes one for that call and keeps
nothing. It runs the engines and the resolve pass itself and reaches a
surface root only through `SurfaceFrameAccess`; a surface root keeps its
tree, its marks and its bits, and calls no engine and no resolver. (As on
branch `claude/layer-order` at `4e3ce934a`; in `942c5f6bd` this was
`SurfaceRoot::prepare_frame()`, same steps, same order.)


| Step | Symbol | Effect | Layer |
|---|---|---|---|
| settle | `settle_dirty` | recorded marks become owed work | Evaluation |
| resolve | `run_resolve_engine` | controls whose style inputs changed get current resolved style | Acquisition |
| layout | `ensure_layout` | measure and arrange dirty subtrees | Evaluation |
| draw order | `refresh_draw_order` | kept per-plane order of controls | Production |
| describe | `run_describe_engine` | each control owing one runs its paint routine once; picture kept | Production |
| present | `run_present_engine` | each part's kept product (raster, composite) made current | Acquisition into Production |
| plan | `refresh_frame_plan` | window plan updated from pictures that changed | Production |
| region | collected during describe | old picture against new; unchanged pictures add nothing | Production |

Work is driven by per-control bits (`resolve_owed`, `describe_owed`,
`present_owed`): cost follows what changed, not tree size. Preparation
runs once at `take_damage()` and again at draw, since OS schedules draw
and marks can arrive between. Input arriving while paint routines run is
queued (`defer_input`) and delivered after.

## Draw and present

Draw request, in order: open frame on window raster for region; apply
scroll copies; copy new live-surface frames at their places; paint region
from window plan (select items, generate pixels); close frame; hand to OS;
take `PaintReceipt`. Rendered revision becomes presented revision only by
that receipt.

A live surface publishing a new frame with nothing else changed costs: a
row copy of changed rows, plus repaint of whatever sits above it. Its
control is not described again and no layout runs.

## Writes

A property write changes its value at once and records a mark. It lays out
nothing and paints nothing. One paint wake is posted if a frame is now
owed. Next collect settles all writes since last frame together.

Consequences for ported code:

- Fifty writes in a handler cost one settle, one layout, one frame.
  `SuspendLayout` / `ResumeLayout` still exist per control;
  `Window::begin_update()` batches every kind of change window-wide.
- Reading arranged geometry outside an update scope forces layout for what
  is dirty (a read barrier). A getter can therefore be expensive; a loop
  alternating writes and geometry reads lays out per iteration.
- `Invalidate()` followed by `Update()` or `Refresh()` to force a
  synchronous paint has no counterpart. `invalidate(Dirty)` states what
  changed; paint happens at next frame.
- Writing an equal value does nothing: no mark, no event.
- A write from a wrong thread throws and applies nothing.

## Time

| Need | GUI.Forms | Behaviour hidden |
|---|---|---|
| `System.Windows.Forms.Timer` | `Timer(Window&)`, `tick()` on UI thread | keeps running; late deadlines coalesce into one callback |
| animation | motion values on one `motion_clock` per window | every value jumps to its end; nothing scheduled |
| caret-style blink | resting UI timer | stops; cadence restarts on show |
| continuous content (games, video, plots) | `LiveSurface` on its own thread | frames are not placed while occluded |

Occluded and minimised are window states (`set_occluded`,
`set_native_window_state`), not sizes. A hidden window keeps size, raster
and pictures; damage waits until shown.

## Threads

One UI thread per window (thread that constructed it). `begin_invoke`
posts from any thread and returns a cancellable `DispatchOperation`. One
drain consumes one FIFO snapshot, fixed by sequence number when a turn
starts: work posted by a callback waits for a later turn. Each item
leaves its queue only as it runs, so a callback that opens a modal window
leaves rest of its turn for that nested loop. Limits
(`dispatcher_types.hpp`): 4,096 pending, 1,024 per turn; overflow is
rejected, not dropped. `invoke` from a worker blocks that
worker until its callback ran. UI code blocking on a worker that is
blocked in `invoke` deadlocks; nothing pumps to hide it.

## Posting from another thread

A post takes no lock. `begin_invoke` reserves a place against the pending
bound with one atomic count (a full queue refuses, as before) and hands its
work to a lock-free queue. It asks its host for a wake only when it finds
none already asked; a turn clears that flag before it takes work, so no
work is left queued with no wake asked. Cancelling is one compare-exchange
on a work's state, and a turn honours it with its own. Shutdown seals the
queue: a racing post is refused or cancelled, never lost. That handoff is
model-checked under two weak-memory models (four scenarios, and four
broken variants that must fail). Windows Forms' `BeginInvoke` takes a lock
and posts a window message; Qt's `postEvent` takes a per-thread mutex.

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

(Both sections as on integration head `1ee65e350`, 2026-12-05.)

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

## Read

macOS: `src/surface/macos/view/macos_view_scheduling.mm`, `macos_view.mm`,
`macos_view_input.mm`, `macos_view_drawing.mm` (call order). Windows:
`src/surface/windows/application/windows_host.cpp` (`collect_damage`,
`arm_scheduled_wake`, `present_pending_frame`, run loop, edge names).
Linux: `src/surface/linux/application/linux_host.cpp` (`Runtime::step`,
edge names). Core: `scheduler/window_scheduler.cpp`,
`engines/surface_root_engines.cpp`,
`presentation/surface_root_presentation.cpp`,
`dispatcher/surface_root_dispatcher.cpp`. Surface manager:
`src/host/surface/manager/surface_manager.cpp`. Guide: `lifecycle.md`,
`threading.md`, `painting-and-damage.md`,
`for-windows-forms-developers.md`, `update-scopes-and-dirtiness.md`.

## Not read

- Windows `paint()` and `present_live_surface_updates()` bodies; Linux
  `service_windows` body beyond its calls into a window.
- macOS draw request body beyond its call order.
- Layer of "present" (Acquisition or Production): table gives my reading.
