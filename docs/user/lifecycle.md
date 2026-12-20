# GUI.Forms window lifecycle

A Windows Forms `Form` is born when its handle is created and dies with it:
`HandleCreated`, `Load`, `Shown`, `FormClosing`, `FormClosed` and
`HandleDestroyed` are all events of one Win32 window. GUI.Forms keeps three
lifetimes apart: a control's retained identity, a window's host session,
and the native window the platform creates. Each has its own states and
events, and every host (macOS, Windows, Linux X11, the headless host)
produces the same portable trace of host-session phases. A GUI.Forms
control is never a native window, so `Handle`, `IsHandleCreated`,
`HandleCreated` and `HandleDestroyed` do not exist
({src}`manifests/members.json` lists them as excluded).

## Three lifetimes

| Lifetime | Created by | Authority over | Lives from |
|---|---|---|---|
| Retained control | `make_control`, or a form document's generated class | properties, tree membership, events, paint state | construction to `dispose()` |
| Window session (`HostSession`) | `Application::run`, or a test's host pump | portable geometry, input, presentation, close order | one host run |
| Native host window | the platform adapter in `src/surface/<platform>/` | the platform's presentation and services | native create to native destroy |

A retained identity is never cast to or returned as a native handle. The
native window never becomes the visual or input authority for the
retained tree: the adapter translates its events into `HostEvent`s and
the window applies them.

## Host session phases

`HostSessionSnapshot::phase` (a `HostLifecyclePhase`) says where a window
is, and `Window::host_lifecycle_phase` reports the same phase while the
window lives:

```text
constructed → attached → close_authorized → closed → shutdown
```

| Phase | Accepts | Moves on |
|---|---|---|
| `constructed` | one attach event, or shutdown | to `attached` on the accepted attach |
| `attached` | resize, scale, display, activation, occlusion, input, drag, a close request, a closed event | to `close_authorized` on a close request no handler cancels; straight to `closed` on a native or forced close |
| `close_authorized` | a closed event, shutdown, a passive terminal notification | to `closed`; input is suppressed |
| `closed` | shutdown only | to `shutdown`; work posted to the window's {term}`dispatcher`, frame requests, pointer capture and drag state are revoked synchronously on entry |
| `shutdown` | nothing | terminal; host services are detached |

`HostSession::dispatch` checks every event before it changes anything, and
answers a refusal in `HostDispatchResult::error`:

| `HostDispatchError` | Refused because |
|---|---|
| `sequence_zero` | the event's `sequence` is 0 |
| `non_monotonic_sequence` | the sequence is not greater than the last accepted one |
| `after_shutdown` | the session is in `shutdown` |
| `invalid_lifecycle` | the phase does not accept the event (the table above) |
| `invalid_geometry` | a size that is negative or not finite, or a scale that is not above 0 |
| `invalid_payload` | a payload its own rules refuse: invalid UTF-8 text, input settings out of range, a stale compositor report |
| `wrong_thread` | the call is off the thread that constructed the session |

A refused event advances no sequence and leaves the retained window as it
was. The transitions are declared once, in
{src}`include/gui_forms/host/session/host_session.ic.toml`, which generates
the entry checks in `host_session_ic_checks.hpp`.

## Initialization order

Every presenting host runs the same sequence. The headless host is the
reference the conformance tests compare the native hosts against.

1. Construct the retained controls and connect handlers with `on(...)`.
2. Construct the `Window`; its subtree attachment completes.
3. Begin native surface creation.
4. Bind the native surface identity privately inside the adapter.
5. Establish ownership, client geometry, scale, renderer resources and
   services.
6. Dispatch exactly one accepted attach event.
7. Publish the wake, close, dialog, tooltip and clipboard services.
8. Drain one FIFO snapshot of already-posted initialization work. The
   `ready` callback of `ApplicationWindowOptions` runs here; work it posts
   waits for an ordinary later turn.
9. Commit the adapter as ready and request native presentation.
10. Accept activation, input and paint from the presented surface.

Properties and children written in step 8 coalesce their damage into the
first presented frame. The host paints that frame before it shows the
window (`ApplicationWindowOptions::first_frame_show_ceiling`), so no empty
or half-initialized frame reaches the screen. Draining one snapshot keeps
a `begin_invoke` that posts itself again from starving the first
presentation.

| Adapter | How it keeps the order |
|---|---|
| Win32 | `CreateWindowExW` reenters the window procedure before it returns; creation-time messages are fenced from portable dispatch until step 6, and the window is shown only after step 8 |
| AppKit | the `NSWindow` owns its view, and every service is in place before `makeKeyAndOrderFront:` |
| X11 | the same order, with `XMapRaised` as the presentation step |

A control's attachment (`detached → attaching → attached → detaching →
detached`, with `disposed` terminal) runs independently of these phases
and creates or destroys nothing native. Its hooks and their order are in
[GUI.Forms retained tree](retained-tree.md#tree-operations).

## Closing

A close request from the user, the platform or
`ApplicationWindowHandle::request_close()` reaches the `closing` callback of
`ApplicationWindowOptions` with a `HostCloseRequest`:

- `reason` is a `HostCloseReason`: `user` (close button, Alt+F4, the window
  manager's delete request), `application`, `session_end` (log out, restart
  or shut down), `quit` (Cmd-Q, the Dock's Quit) or `test`.
- Setting `cancel` keeps the window `attached`. For `session_end`, Windows
  and macOS let the program refuse; the Linux host tells the handler and
  closes anyway.
- `query_only` marks a question: a quit asks every window first, and an
  allowed query authorizes nothing, so a quit that a later window refuses
  leaves every window that agreed live.

An uncancelled close moves the session to `close_authorized`, the host
destroys the native window, and `closed` runs. Closing the primary window,
the one window with no owner that is not a tool window, ends the host
session: the host closes the remaining windows and `Application::run`
returns its `ApplicationResult`. A close requested inside `ready` is
honored before any input is delivered.

`ApplicationWindowOptions::hide_on_close` turns the close gesture into a
hide: the window stays `attached` and its handle shows it again. It applies
to owned and tool windows. `run` refuses a primary window that sets
`hide_on_close` or clears `initially_visible`, with
`ApplicationWindowRefusal::hidden_primary`.

## Disposal

Disposal is synchronous. `Component::dispose()` marks the object
`disposing`, revokes its owned subscriptions and posted work, calls
`on_dispose()` and marks it `disposed`. A disposed control refuses
mutation. What a control's disposal releases is in
[GUI.Forms retained tree](retained-tree.md#disposal). Disposing the root
after `Application::run` returns is ordinary; disposing it while the
window is `attached` detaches it from the live window first.

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| Run code once the window exists | `Load`, `HandleCreated` | `ApplicationWindowOptions::ready` (step 8) |
| Know the control is in a window | `HandleCreated`, `IsHandleCreated` | `on_attached_to_window`, `UserControl::loaded()` |
| Refuse a close | `FormClosing`, `e.Cancel` | `closing`, `HostCloseRequest::cancel` |
| Know why it closes | `FormClosingEventArgs.CloseReason` | `HostCloseRequest::reason` |
| Run code after the close | `FormClosed`, `HandleDestroyed` | `closed` |
| Hide instead of close | cancel in `FormClosing`, then `Hide()` | `hide_on_close` |
| Call a native API on a control | `Control.Handle` | none; host services and capability bits ([GUI.Forms host capabilities](hosts-and-capabilities.md)) |

## Conformance cases

The lifecycle conformance tests in `malkuth-software/gui_forms_tests` run
the same cases against the headless host and every native host:

- activation or input before attach is refused, and so is a second attach;
- a canceled close returns to `attached`, and an allowed close suppresses
  input;
- `closed` accepts only shutdown;
- the callback order is `ready`, input, `closing`, `closed`, and a close
  requested during `ready` suppresses later input;
- callbacks posted before the host attached run after attach and before
  presentation, and nested posted callbacks stay separate turns;
- every host produces the same portable phase trace for equivalent events.

## Where it lives

- {src}`include/gui_forms/host/session/host_session.hpp`: `HostSession`.
- {src}`include/gui_forms/host/types/host_types.hpp`: `HostEvent`,
  `HostCloseRequest`, `HostCloseReason`, `HostDispatchError`.
- {src}`include/gui_forms/application/application.hpp`:
  `ApplicationWindowOptions`.

## See also

- [GUI.Forms application and windows](application-and-windows.md)
- [GUI.Forms window loop](the-window-loop.md)
- [Focus, key and press order](focus-key-and-press-order.md)
