(sub-surfaces)=
# GUI.Forms sub-surfaces

A `SubSurfaceHost` is a control of a window whose region is drawn by a
whole control tree on a thread of its own. The host hands its
`SubSurfaceContent` to a `SubSurfaceThread`, which builds the tree there in
a `SubSurface`: a surface root like the window, with its own marks, layout,
paint and dispatcher ([GUI.Forms surfaces](surfaces.md)). The sub-surface
publishes each paint into a live surface, and the window composes the
newest frame over the host's region. The window's tree sees only the host,
so a sub-surface's frames never repaint the rest of the window, and a busy
sub-surface never delays it.

Windows Forms has no counterpart inside one form: a region that must not
freeze its form needs a second UI thread with its own top-level window, or
a child `HWND` created on another thread.

## The pattern

1. Write a `SubSurfaceContent`. Its `build_root()` makes the root control,
   on the sub-surface's thread. Its `root_started(dispatcher)` runs once the
   root is attached and before the loop starts: start a clock there.
2. Give it to the host with `set_content(content, opaque)`. Pass `opaque`
   true when the content covers its whole region with opaque pixels; the
   window then copies its frames instead of blending them. The thread
   starts when the host is in a window with a non-empty size.
3. Animate with the sub-surface's own timer. There is no `Window` inside a
   sub-surface (`attached_window()` is null), so `AnimationTimer` never
   ticks there. Call `SurfaceRoot::schedule_ui_timer(owner, interval,
   first_deadline, callback)` on `attached_surface_root()`; it returns a
   `FrameRequestToken`, disconnected in `on_detached_from_window`.
4. In each tick, step the model and invalidate what changed.

The sub-surface paints and publishes only when its tree is dirty: a tick
that changed nothing produces no frame. Each frame carries the bounding box
of what was painted since the last one, which is what the window composes
again; into each buffer it copies only that, plus what the buffer missed
since it last held the newest frame. Pacing is the host's
`set_pacing(LivePacingPolicy)`, inventory by default
([Pacing](live-surfaces.md#pacing)); `SubSurfaceStatistics::inventory_waits`
counts the waits for a buffer. Sub-surface threads inherit the program's
scheduling priority, neither raised nor lowered.

## Size, scale and epochs

A sub-surface is sized in device pixels (the region's size times the
window's scale, rounded outward), so the window copies its frames and
never scales them. It produces nothing before its first size. Each change
of device size or scale opens a new content epoch: the host sends a new
`SubSurfaceConfiguration`, asks the window to pair the region with a frame
of that epoch (`Window::require_live_surface_content`; one tick of waiting,
then the newest frame is shown unpaired), and schedules a present.
Configurations coalesce: the newest wins. A sub-surface publishes each
epoch's first frame whole.

A change of chrome that must appear in the same frame as the content (a
scroll, a column width) goes through `SubSurfaceHost::redraw_all(update)`;
new content discards a waiting update.

## Environment

A sub-surface shows its window's environment: the application theme, the
presentation settings (reduced motion included) and a layered user theme.
Its themed parts, motion values and ambient effects run on its own thread,
and ambient frames tick on the display time its pacer names. An effect
reading the backdrop samples the sub-surface's own backplane, never the
window's. Overlays opened with `SurfaceRoot::open_overlay` inside it stay
within its region; it opens no Popup or Splash window, because only a window
does.

## Talking to it

Its controls belong to its thread. A write to one from the window's thread
throws and applies nothing ([GUI.Forms threading](threading.md#the-ui-thread)).

- **Window to sub-surface:** post with `SubSurfaceHost::dispatcher()`, for
  example `begin_invoke` with a named callable. The dispatcher is empty
  while the sub-surface is not running.
- **Sub-surface to window:** write atomics the window's thread reads (a
  status line's counters), or post to the window's dispatcher.

## When content freezes

The thread is stopped when the host leaves its window (the window closes,
the application shuts down), when the host is destroyed, and when new
content replaces the old. A stop never waits longer than the host's
termination grace, as a content surface's does
([GUI.Forms content surfaces](content-surfaces.md#when-content-freezes)):

1. The stop is requested, and the thread's synchronous invokes onto any
   window are revoked, so they cannot hold it.
2. The stop waits up to `SubSurfaceHost::termination_grace()` (default
   `default_sub_surface_termination_grace`, 250 ms; `set_termination_grace`
   changes it, up to `maximum_sub_surface_termination_grace`, 10 s; C
   programs call `subsurfaces.set_termination_grace`, since C ABI 1.11). A
   thread whose loop sees the stop in time releases its tree on its own
   thread and is joined; the state becomes `stopped`.
3. Content still in user code when the grace passes (a database call that
   hangs) is killed. A sub-surface runs on a ManagedThread
   ([STXlib ManagedThread](managed-threads.md)) unless its content is
   GUI.Forms' own: the run is let go at once and taken to its root at its
   next safe point (an STXlib wait or system call, its heartbeat), where
   its tree's memory, its handles and its locks are reclaimed and its
   root's dispatcher is sealed, so a post to it is refused. Content that
   is computing when the grace passes is abandoned until then
   (`stxlib::ManagedThreadState::abandoned_unsafe`). Its tree's
   destructors do not run. Callbacks it
   posted to the window's thread or another sub-surface are dropped unrun
   and unreleased; its subscriptions are on its own objects only, so
   nothing live calls into it again. The state becomes `killed` and
   `stopped` reports `SubSurfaceStopped::killed()`.
4. GUI.Forms' own content runs on a GUI.Forms thread, which is abandoned
   at the grace instead: detached, it runs on until its code returns. It
   owns its tree and its channel, so nothing it touches is freed under it,
   and nothing it does reaches the window any more. The state becomes
   `abandoned`, `stopped` reports `SubSurfaceStopped::abandoned()`, and
   `abandoned_sub_surface_threads()` counts it until it returns.

A ManagedThread's content also ends without a stop: `killed` once its
budget runs out (`SubSurfaceContent::execution` returning
`ContentExecution::managed_thread(budget)`; C content sets `deadline_ms`
and `heartbeat_ms` in `gf_subsurface_content`, since C ABI 1.12), and
`crashed` when it faults, with the fault in `failure()`; a crashed run is
abandoned, never reclaimed. Either raises
`stopped`. `SubSurfaceHost::managed_diagnostics()` says what the
supervisor saw.

After `set_content(nullptr)` an abandoned or killed thread's last frame
stays, drawn dimmed, until new content starts. A host that leaves its
window or is destroyed keeps nothing.

## Input

A `SubSurfaceHost` is a tab stop. Pointer events reaching it, and key and
text events it receives while focused, are forwarded in order, with growing
sequence numbers, to the sub-surface's thread, which dispatches them to its
own tree; pointer positions arrive in its coordinates. The window's
accelerator pre-filter runs before anything is forwarded. A key the
sub-surface leaves unhandled comes back to the window asynchronously and
continues there as though the host had not handled it: bubble from the
host's parent, accelerators, dialog keys, Tab.

Its Tab traversal does not wrap: Tab at its last stop comes back and moves
focus past the host. Tab onto the host enters at the first stop, Shift+Tab
at the last, and a click or programmatic focus restores the control focused
before. It is active only while the host has focus in an active window. A
secondary or middle press on the host holds the window's pointer capture
until release, as the primary does, so a drag leaving the region still
reaches it. For an input method, the sub-surface publishes its caret at the
end of each turn and the host reports it at its offset, so the input method
never waits on the sub-surface's thread. `SubSurfaceStatistics` counts the
inputs received and dispatched and the keys returned.

## Tooltips and alerts

A sub-surface borrows its region and shows nothing beyond it itself. When
the thing under the pointer, under focus, or named by `show_tool_tip` or
`request_tool_tip` changes, its thread posts a `SubSurfaceRequest` (the
text, the semantic description, the anchor in its coordinates) and revokes
its request for the previous thing; it does no timing of its own. The host
receives it on the window's thread and drops it as stale if it was measured
in an older content epoch or made before the pointer or focus left the
host; declines it where the window's tooltip switches turn its origin off;
and otherwise offers it to the window's tooltip presenter as one of the
host's tooltip parts (`Control::tool_tip_items`). The presenter applies its
delays, reshow, auto-pop and placement as for any tooltip. Answers go back
asynchronously. Alerts take the same path to the parent
([Requests beyond a control](surfaces.md#requests-beyond-a-control)).
`SubSurfaceHost::request_statistics` and `SubSurfaceStatistics` count both
sides.

## Accessibility

Assistive technology sees one tree per window. At the end of each turn in
which its semantic generation moved, a sub-surface publishes an immutable
`SemanticSnapshot` and tells the host through the window's dispatcher; the
host publishes that snapshot's nodes as its own virtual children, so the
Windows, macOS and Linux adapters read them like any other node and never
call into the sub-surface's thread. Each node's stable identity is prefixed
with the host's (`<host>.<node>`), its bounds move by the host's position,
its runtime identity derives from the host's and its own (a replaced
control or a restarted sub-surface gives new nodes), and it is focused only
while the sub-surface has keyboard focus. An action on such a node is
posted to the sub-surface's thread and performed or refused there; a focus
action also focuses the host. Editable text inside a sub-surface publishes
its value and selection but no text layout, so hosts offer no text ranges
there.

## Used by

`DataGridView`'s cells region (`cells_on_sub_surface`) and `PlotView`'s live
plot. Both run on a GUI.Forms thread, except a cells region with a text
provider (`set_cells_text_provider`): the provider is your code, so that
region runs on a ManagedThread. Pocket Reference's speed mockups in
[gui_forms_devkit](https://github.com/malkuth-software/gui_forms_devkit)
(`pocket_reference/src/mockups/speed_stage.cpp`) are the smallest complete
pattern: a content that starts its clock in `root_started`, a stage
stepping on `schedule_ui_timer`, and toolbar commands posted through the
host's dispatcher.
