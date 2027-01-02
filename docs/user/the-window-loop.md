(the-window-loop)=
# GUI.Forms window loop

Symbols are C++ unless marked. Frame, paint and surface each have several
meanings in GUI.Forms; see
[Words with more than one meaning](how-gui-forms-works.md#words-with-more-than-one-meaning).

A GUI.Forms window is a retained tree with one native window around it.
Controls are not windows: no `HWND`, no window procedure, no per-control
message queue. An OS event loop owns the window's UI thread and calls in
through a fixed set of entries. Each call runs one dispatch to completion,
records what changed, and returns. Nothing is laid out or painted at a write.
Before a frame, GUI.Forms settles every recorded change at once, works out
exactly which pixels differ, draws those, presents, and sleeps. An idle
window has no timer armed and produces zero frames.

Windows Forms differs on each point: every `Control` is an `HWND` with its
own `WndProc`; the order of effects follows Win32 message order, including
sent messages that nest inside a running handler; layout runs at each
layout-affecting write unless suspended; paint is a low-priority message
per control window.

A pointer move can change the pixels under the pointer while a caret
waits for its next blink. Windows and AppKit collect the damage immediately
and leave the caret’s deadline alone. The scheduler wakes independently
to run due work and set the next deadline.

![Native events and wakes converge on damage collection. Windows and AppKit skip steps 1 and 7 on ordinary input and repaint. Taking damage prepares the frame. A redraw request returns through the operating system.](diagrams/window-loop.svg)

The next figure shows what `take_damage` starts and what follows when the
OS asks for the region; look at which draw steps are Generation and which
are Emission.

![Frame preparation (settle, resolve, layout, draw order, describe, present, plan, region), run inside take_damage and again at the draw; then the draw and present steps from opening a frame to the receipt](diagrams/window-loop-frame.svg)

## Who runs the loop

| Host | Who runs the UI thread | Shape |
|---|---|---|
| macOS | the AppKit run loop | view, window and display-link callbacks call in; the view collects damage with `collectDamageForTurn:`; AppKit calls back to draw |
| Windows | the GUI.Forms Windows host, with a Win32 message loop (`MsgWaitForMultipleObjectsEx` on messages plus two waitable clocks) | one window procedure for each top-level window; a turn takes at most 32 messages or 4 ms, then `present_pending_frame` paints and presents |
| Linux (X11) | the GUI.Forms Linux host, with `Runtime::step` | woken work, then every pending X event, then `service_windows`; it waits on the X connection and a wake pipe until the earliest `next_wake` |
| headless (tests) | the test, which calls the entries itself | the same `Window` entry points, no native window |
| window manager (browser, framebuffer, Haiku) | GUI.Forms' window manager, `run_surface_application`, with `Runtime::step` | each turn handles its host's records, collects every window's damage, and draws the windows only while its surface can take a frame; it composes them into the surface and presents it to the page, the framebuffer or the `BWindow` |

The bound on a Windows turn matters under load: input and posted callbacks
cannot starve presentation, since a frame is presented after each bounded
turn.

### The window manager's turn

Each turn of the window manager's `Runtime::step` has a native host's shape:
1. it waits for the earliest window wake, touch hold, capsule frame or
   first-show ceiling, or a record, and handles the host's records;
2. it collects every window: posted work, what is due, the damage, the
   scroll copies and the live frames;
3. it draws the windows that have damage, but only while the surface can
   take a frame: no present is pending and the surface is on screen;
4. it composes the damage into the surface and presents it, with host
   scroll's moves, which a host that keeps what it shows applies first;
5. it acknowledges each drawn window's receipt once the host has taken
   the surface: when present returns `presented` (framebuffer, Haiku), or
   at the host's presented record (the browser).

While a frame is in flight, a window's due work still runs and its damage
waits for the next draw.

## Nested loops

Application code has no call that pumps messages: `DoEvents` has no
counterpart, and a synchronous `invoke` waits without pumping. A nested
loop runs in two cases only: a modal window (`ApplicationWindows::show_modal`,
on a host that reports `supports_modal_windows`) or a host dialog
(`HostServices::show_dialog`), and the OS's own modal loops such as the
Win32 size and move loop. An in-window dialog such as `TaskDialog` runs no
loop: `show()` returns at once and the answer arrives through its `closed`
event. Posted work keeps draining inside a nested loop: when a callback
opens a modal window, the rest of its turn stays queued, and the nested
loop's turns reach it.

## Native entries

Every entry is a declared exception edge (`call_failing_fast`, checked by
{src}`tools/check_exception_edges.py`). An exception reaching one stops
execution there with its shadow frames; it never unwinds into system
frames. The edges by host are: on macOS, one per native callback; on
Windows, `windows.window_procedure`, `windows.present_pending_frame` and
`windows.modal_live_clock`; on Linux, `linux.run_woken_work`,
`linux.x11_event` and `linux.service_windows`. The table below lists the
macOS entries; the other hosts do the same work under the edges named above.

| Entry | Raised by | What it does |
|---|---|---|
| input and window events | the OS: pointer, key, text, drag, resize, scale, activation, occlusion, close | normalizes the event to a `HostEvent` (sequence, timestamp, payload), calls `HostSession::dispatch`, then collects damage |
| dispatch wake | `begin_invoke` or `invoke`, from any thread | calls `drain_posted_work()`, then collects damage |
| paint wake, schedule wake, live-surface idle wake | a mark that owes a frame; a schedule change; a live surface leaving rest | collects damage |
| wake timer | one timer per window, armed at `next_wake()` | collects damage |
| display tick | the display refresh, only while `wants_display_frames()` is true or live presentations exist | reports display timing, collects damage and places live frames |
| draw request | the OS, for the rectangles that damage collection asked it to redraw | draws and presents |

Wakes are posted to the UI thread and coalesce while one is pending. No wake
does work on its calling thread.

## Damage collection

Windows collects damage in `collect_damage`, AppKit in
`collectDamageForTurn:` and X11 in `service_windows`.

The window manager collects every window on every turn in
`NativeWindow::update`: it runs posted work and the frame schedule, so a due
timer fires and marks its control, and gathers live frames. The collect leaves
the `Dirty` marks and their stated rectangles (a localized invalidate's) in
the window, as `InvalidateRect` notes a region until `WM_PAINT`. The draw runs
only while the surface has no frame in flight and is not inactive, as AppKit
and Win32 call the draw only when they are ready for it. It records the marked
controls, each once over every mark since the last frame, and takes the exact
region, narrowing whole-control marks by comparing each recording with the
last. Then it takes the scroll copies and paints in `NativeWindow::paint`.

What is already due runs before damage is taken, on every host. A
scheduler wake or display tick runs all the steps. Input and repaint wakes
run steps 1 and 7 only when a request's deadline has passed; otherwise they
leave the schedule and the armed clock alone, so a stream of input never
runs a timer faster than its interval. Lifecycle changes such as revealing
a window can make a deadline eligible again, so the host polls and rearms
then too. On Linux every turn of the loop polls, which fires only what is
due, and reads its wait again.

If the host cannot deliver an independent wake, it polls and rearms
while handling events. Windows also does this during a native move or
resize. See [schedule wakes](painting-and-damage.md#schedule-wakes).

1. `poll_frame_schedule(now)` fires the requests that are due. There are
   four kinds: `deadline` (a control's scheduled paint), `motion_clock` (one
   per window), `engine_idle` and `ui_timer`.
2. Accessibility changes are published if the semantic generation or the
   focused control changed.
3. `take_damage()` opens a frame, prepares it and returns its region.
4. `take_scroll_copies()` returns the moves made by copying presented pixels.
5. The host asks the OS to redraw those rectangles: `setNeedsDisplayInRect:`
   for each rectangle on macOS; `InvalidateRect` for each rectangle on
   Windows, whose update region keeps them apart so that distant changes do
   not repaint what lies between.
6. The host starts the display tick if display-paced frames are wanted
   (the display link on macOS; a waitable live clock on Windows).
7. The host arms the wake timer at `next_wake()`, or disarms it when there
   is none: a dispatch timer on macOS; on Windows a high-resolution waitable
   timer when the wake is near and `WM_TIMER` when it is far or inside the
   size and move loop; on Linux a bounded wait.

When nothing is owed, the host asks for no redraw and arms no timer. That
is the GUI.Forms idle state.

## Frame preparation

`take_damage()` runs the GUI.Forms frame sequence through its damage step;
the steps and their cases are on
[GUI.Forms painting and damage](painting-and-damage.md#the-frame). The work
is driven by per-control frame bits
([GUI.Forms marks and frame bits](marks-and-frame-bits.md)), so its cost
follows what changed, not the size of the tree. Preparation runs at
`take_damage()` and again at the draw, since the OS schedules the draw and
marks can arrive in between. Input that arrives while paint routines run is
queued (`defer_input`) and delivered after them.

## Draw and present

A draw request runs these steps in order. The host opens a frame on the
window's raster for the region, applies the scroll copies, and copies new
live-surface frames to their places. The window then paints the region from
the window plan, selecting items and generating their pixels
([GUI.Forms Generation](generation.md)). The host closes the frame, hands
it to the OS and takes the `PaintReceipt`. The rendered revision becomes the
presented revision only through that receipt.

Under the window manager, the host takes the composed surface when its
present returns `presented` (framebuffer, Haiku), or when the page reports
it presented (browser). The window's receipt is acknowledged then. A
surface takes one frame at a time, and a window paints once for each frame
its surface takes.

A live surface that publishes a frame while nothing else changed costs a
copy of its changed rows plus a repaint of what sits above it
([GUI.Forms live surfaces and pacing](live-surfaces.md#placement-in-a-window)).

## Writes

A property write changes its value at once, records a mark, and posts one
paint wake if a frame becomes owed. It lays out nothing and paints nothing;
the next damage collection settles every write since the last frame
together. Fifty writes in a handler cost one settle, one layout and one
frame. A geometry read outside an update scope forces layout for what is
dirty, so a loop that alternates writes and reads lays out on each
iteration. An equal value records nothing; a write from the wrong thread
throws and applies nothing. Marks are on
[GUI.Forms marks and frame bits](marks-and-frame-bits.md); batching is on
[GUI.Forms update scopes and dirtiness](update-scopes-and-dirtiness.md).

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| run the message loop | `Application.Run` | the host runs it (`Application::run`) |
| let pending messages run inside a handler | `Application.DoEvents` | no counterpart; return from the handler, or post the rest with `begin_invoke` |
| repaint now | `Invalidate()` then `Update()`, or `Refresh()` | no counterpart; a write marks, and the next frame paints |
| batch layout | `SuspendLayout` / `ResumeLayout` | not needed; an update scope (`begin_update`) holds geometry reads |
| modal dialog | `Form.ShowDialog`, a nested loop | `ApplicationWindows::show_modal`, a nested loop; or an in-window `TaskDialog`, no loop |
| run code on the UI thread | `Control.BeginInvoke` / `Invoke` | `begin_invoke` / `invoke`; `invoke` never pumps |

## Where it lives

macOS: {src}`src/surface/macos/view/macos_view_scheduling.mm` (`collectDamage`),
{src}`src/surface/macos/view/macos_view_input.mm`,
{src}`src/surface/macos/view/macos_view_drawing.mm`. Windows:
{src}`src/surface/windows/application/windows_host.cpp` (`collect_damage`,
`arm_scheduled_wake`, `present_pending_frame`, the run loop). Linux:
{src}`src/surface/linux/application/linux_host.cpp` (`Runtime::step`).
Frame sequence: {src}`src/core/window/frame/frame_sequence.cpp`. GUI.Forms
dispatcher: {src}`src/core/surface_root/dispatcher/surface_root_dispatcher.cpp`.
Window manager: {src}`src/host/surface/manager/surface_manager.cpp`
(`Runtime::step`, `NativeWindow::update`, `NativeWindow::paint`,
`Runtime::compose`); its hosts in {src}`src/surface/web/`,
{src}`src/host/framebuffer/` and {src}`src/host/haiku/`.

## See also

Timers, threads, the first frame and a comparison with Windows Forms, WPF,
Qt and immediate mode: [GUI.Forms window time, threads and first frame](time-threads-and-first-frame.md).
The order of events inside one dispatch:
[Order of events in a GUI.Forms window](order-of-events-in-a-window.md).
