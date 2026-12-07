The table of one application run's top-level windows, with their frames, order, visibility and modal loops.

Each host derives one `HostWindowing` for the run. The base class owns the
window identities, the admission rules and bounds, the UI-thread check and
capability gating, and the floating-window policy; the adapter implements
the protected `_impl` members with native calls. A program does not call it
directly: `ApplicationWindowHandle` and `ApplicationWindows` forward to it
(`frame`, `request_frame`, `bring_to_front`, `show_modal`,
`destroy_window`, `pointer_position`).

Opening a window is not a member, because it needs the window's model and
callbacks, which each adapter receives in its own entry type. The adapter
calls `admit` before it creates the native window and `retire` when the
native window is gone, whatever closed it. Where Windows Forms keeps
`Application.OpenForms` and lets each `Form` own its placement, GUI.Forms
keeps one table per run and applies one placement rule on every host.

Parameters
----------
capabilities
    What the host offers. Requests a host cannot perform report
    `unsupported` (bits `runtime_windows`, `window_frames`,
    `screen_pointer`, `window_at_point`, `window_ordering`).

Properties
----------
primary
    The run's primary window: the one main window, admitted first, without
    an owner. Invalid before it is admitted.
application_active
    Whether the application is active, as the adapter last reported it with
    `report_application_active`. True at construction.
window_count
    The number of live windows, at most `maximum_windows` (64).
floating_window_count
    The number of live floating tool and floating document windows, at most
    `maximum_floating_windows` (32).
capabilities
    The capabilities the host passed at construction.
snapshot
    A copy of the table's counters (`HostWindowingSnapshot`): live windows,
    windows admitted and retired, frame requests and reports, refusals, the
    floating policy's hides, shows and follow moves, frames fitted to a work
    area and frames that did not fit, and the activation, started and
    shutdown flags.

Events
------
frame_changed
    Raised once for every native move or resize the adapter reports, with
    the window's identity and its new `HostWindowFrame`, whoever caused it:
    the user, a frame request or the platform. Counterpart of
    `Form.Move` and `Form.Resize` together, in desktop logical units.

Methods
-------
pointer_position
    The pointer's position in desktop logical units (capability
    `screen_pointer`). A position the adapter reports outside the desktop
    bounds is `backend_failure`. Counterpart of `Control.MousePosition`.
find
    The live window with `stable_id`, or none. Needs no capability.
live
    Whether `window` names a live window of this run.
kind
    The window's `HostWindowKind`, fixed at admission, or none for an
    unknown window.
supports_splash_windows
    Whether the adapter opens Splash windows (tool tips and splash screens):
    click-through, never the key window, never activated. False unless the
    adapter can; `admit` refuses a Splash as `unsupported` without it, and
    GUI.Forms shows the content in an overlay instead.
transient_windows_translucent
    Whether the run's popup and Splash windows have per-pixel alpha, so
    GUI.Forms may draw a shadow or fade around their content. True unless
    the adapter says otherwise; an X11 run without a compositing manager
    reports false, and its transient windows are opaque, without shadow or
    fade.
request_frame_impl
    Adapter, required: asks the platform for a client rectangle. Called with
    a live identity and a finite request within the bounds.
pointer_position_impl
    Adapter, required: reads the pointer's desktop position.
bring_to_front_impl
    Adapter, required: orders the window above the run's other windows
    without activating it.
query_monitors_impl
    Adapter, required: enumerates the monitors in desktop logical units.
hide_impl
    Adapter, required: hides the native window. Called by the floating
    policy and by `set_visible`.

See Also
--------
HostServices : The host's other services: cursor, clipboard, dialogs, tray and drags.
ApplicationWindowHandle : The program's handle on one window of the run.
ApplicationWindows : The program's view of the run's windows: open, find, destroy, modal.

Notes
-----
Threads and identities: every member runs on the thread that constructed
the object; another thread gets `wrong_thread`, a request after `shutdown`
gets `after_shutdown`, and an unknown or retired identity is
`invalid_argument`. Identities count from 1 in admission order and are never
reused within a run.

Bounds: 64 live windows, 32 floating windows, stable IDs of 1 to 1,024
bytes, 8 nested modal loops, frame extents of 1 to 32,768 logical units and
origins within plus or minus 1,000,000.

Floating policy: a floating window is owned by the primary window, has no
taskbar button, is minimized with it and stays above it only. A floating
tool window hides while the application is inactive unless
`set_shown_while_inactive` keeps it; a floating document stays. A floating
window follows the primary window's moves at its own offset, clamped to the
work area of the screen it lands on; the offset changes only when the
floating window itself is moved.

Visible area: a primary, standard or tool window reported larger than its
monitor's work area is asked for a frame that fits; if the window keeps the
larger frame (a minimum size larger than the work area), it counts as unfit
and is not asked again until its size changes.
