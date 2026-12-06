# Order of events in a GUI.Forms window

Draft, 2026-12-04. Source: gui_forms `942c5f6bd`,
`manifests/abi/interaction_order.json`, `docs/user/input-and-focus.md`,
`mouse-events.md`, `lifecycle.md`. Companion to
[GUI.Forms window loop](the-window-loop.md).

![One press and release, Windows Forms and GUI.Forms](diagrams/press-and-release.svg)

## What replaces a window procedure

In Windows Forms, order inside a window is whatever a control's `WndProc`
makes of Win32's message stream. Each control is an `HWND`; queued
messages arrive in turn; sent messages (`WM_SETFOCUS`, `WM_KILLFOCUS`,
`WM_CAPTURECHANGED`, notifications to a parent) call another window
procedure immediately, inside a running handler. Published sequences
(`MouseDown`, `Click`, `MouseClick`, `MouseUp`; `Enter`, `GotFocus`,
`Leave`, `Validating`, `Validated`, `LostFocus`) describe what falls out.

GUI.Forms has one dispatcher of input per window, in portable code:
`SurfaceRoot::dispatch_pointer`, `dispatch_key`, `dispatch_text`,
`dispatch_drag`, `dispatch_gesture`, `perform_semantic_action`. A host
only translates OS events into `PointerEvent`, `KeyEvent` and text. Tests
call same entry points with no host. Order is specified, recorded in
`manifests/abi/interaction_order.json`, and identical on every host.

## Calling out

Every call from GUI.Forms into application code (a handler, a delegate, an
overridable hook) goes through one primitive, a call-out. A handler may
destroy its own sender, its window, or both; so a call-out reports whether
its caller survived, and every step that calls out returns that answer to
whoever called it. Nothing holds an index or a reference across a
call-out. A checker (`tools/check_call_outs.py`) fails a raw call outside
that primitive. Windows Forms has no counterpart: a handler that disposes
its sender leaves a caller holding a disposed object, and each control
guards with `IsDisposed` where someone remembered. (As on integration head
`1ee65e350`.)

## Rules

1. **One dispatch at a time, to completion.** Posted work never runs
   inside a dispatch, and no call lets a handler pump. One deliberate
   exception: a handler that opens a modal window or a host dialog enters
   a nested loop, as `ShowDialog` does, and input and posted work for that
   modal window run inside it.
2. **State first, then events.** GUI.Forms updates its own interaction
   state before calling application code, so a handler observes a
   consistent window. On release: pressed state is cleared and capture
   released before any release handler runs. A `MouseUp` or `Click`
   handler sees its control released and may open a modal window at once.
3. **Physical events, then derived events, then activation.** `MouseUp`
   precedes `Click` and `MouseClick`; a button's `clicked` follows them.
   Windows Forms raises `MouseUp` last. (Owner's input order, ADR-003
   amendment 2026-11-12.)
4. **Three-phase route.** Preview from root to target
   (`on_pointer_preview`, `on_key_preview`), target (`on_mouse_down` and
   peers), bubble back to root (`on_pointer_bubble`, `on_key_bubble`).
   Setting `handled` ends a route. Window rules and command shortcuts
   run around a key route, with editors and open menus given first
   refusal.
5. **Focus moves before a press is delivered, and can refuse it.** A
   primary press on a focusable control calls `request_focus` after
   preview and before `MouseDown`. If validation on a control losing
   focus cancels, that press is consumed: no `MouseDown`, no capture, no
   click.
6. **Target is captured control, else hit test.** Hit testing reads
   arranged geometry, so it forces layout for what is dirty. A hit taken
   for hover is reused for routing when nothing changed between.
7. **Writes take effect at once; consequences wait.** A handler's
   property writes are visible to its next line. Layout, description and
   paint wait for GUI.Forms settle pass before next frame.
8. **Input during paint routines is queued.** A dispatch arriving while
   describe runs is stored (`defer_input`) and delivered when routines
   finish.
9. **A handler may close its window.** After each raiser GUI.Forms checks
   window lifetime and stops raising if that window is gone. Remaining
   steps of a sequence are dropped, as they are when a control is
   disposed, a modal opens, or capture is lost.
10. **Failures.** Where a contract gives an exception somewhere to go, it
    is delivered there and execution continues: a `Value`'s `validating`
    handler rejects its write; `BackgroundWorker` work fills its
    completion's error; a binding's `format` or `parse` completes with its
    error; `invoke` rethrows on its calling thread; a posted callback keeps
    its exception on its `DispatchOperation`. Everywhere else (an ordinary
    event handler, a `changed` handler, a rule action, a paint callback,
    an accelerator) an exception is a defect: reported, then process ends.
    Windows Forms' `SetUnhandledExceptionMode` catch-and-continue has no
    counterpart.

## Sequences

From `manifests/abi/interaction_order.json` (format 1):

| Sequence | Order |
|---|---|
| click | `pointer_preview_observed`, `mouse_down`, `mouse_move`, `mouse_up`, `click`, `mouse_click`, `ButtonBase.clicked`, `mouse_capture_changed` |
| double click | `pointer_preview_observed`, `mouse_down`, `mouse_move`, `mouse_up`, `double_click`, `mouse_double_click`, `mouse_capture_changed` |
| key | `preview_key_down`, `Window.key_down`, `Control.key_down`, `Window.key_press`, `Control.key_press`, `Window.key_up`, `Control.key_up` |
| keyboard activation | `preview_key_down`, `key_down`, `key_up`, `ButtonBase.clicked` |
| relative pointer | `relative_pointer` per host sample, never merged, then `relative_pointer_ended` |

Cancellation: `suppress_click` set in `mouse_up` cancels clicks and
activation; `suppress_key_press` set in `key_down` cancels `key_press` and
text, except an IME commit. Core never counts clicks: a host supplies
click count per press. `DoubleClick` arrives on second release, never on a
press, and is not an activation.

## Focus change

`SurfaceRoot::request_focus(B)` with focus on A, in order:

1. Refused at once if B is not focusable, visible and enabled, if an open
   focus scope excludes it, or if a validation is already running.
2. A validates, when B has `causes_validation`: `Validating`, then
   `Validated`. A cancel under `AutoValidate` prevent mode leaves focus on
   A and ends here.
3. Both ends are checked again: a validation handler may have disposed,
   hidden or disabled either.
4. A loses focus: `on_focus_changed(false)`, `LostFocus`, `Leave`.
5. B gains focus: `Enter`, `on_focus_changed(true)`, `GotFocus`.
6. Window raises `focused_control_changed`.

A finishes losing before B begins gaining, and neither runs inside
another handler. Windows Forms documents `Enter`, `GotFocus`, `Leave`,
`Validating`, `Validated`, `LostFocus` for keyboard focus changes and a
different order for mouse and `Focus()`; GUI.Forms has one order for
every cause. A focus change's paint is a state mark, decided at settle.

## A key, in order

1. `key_state_changed`: raw press or release, once, no auto-repeat.
2. Window key rules.
3. `preview_key_down` on focused control.
4. Accelerators (as `ProcessCmdKey`).
5. Window's `key_down` (as `KeyPreview`, always on for a subscriber).
6. Preview route from root, focused control's `key_down` or `key_up`,
   bubble to ancestors.
7. `key_press` with committed text, on window and then focused control,
   unless a `key_down` handler set `suppress_key_press`. Input-method
   marked text passes untouched.
8. For a key nothing handled: accelerators, then dialog keys and Tab
   traversal (as `ProcessDialogKey`), unless focused control claimed it
   as an input key.

`handled` ends a key at its step.

## One primary press and release, step by step

Press (`route_pointer`, `PointerAction::down`):

1. Interaction state notes event; keyboard focus cue hides.
2. Target: captured control, else hit test.
3. Preview phase, root to target. `handled` ends here.
4. `request_focus(target)` if focusable: `Validating` / `Validated` on
   control losing focus, then focus moves. Refusal consumes press.
5. Pressed state set; pointer captured.
6. Target phase: `MouseDown`.
7. Bubble phase.

Release (`PointerAction::up`):

1. Pressed state cleared; capture released (its notification deferred).
2. Preview phase.
3. Target phase: `MouseUp`.
4. Bubble phase.
5. Derived events on pressed control, if release is over it: `Click`,
   `MouseClick`, activation (`on_activate`, `clicked`). Window rules see
   each before that control's subscribers; a rule that consumes `Click`
   also keeps it from activation. After every handler GUI.Forms checks
   that sequence is intact (control alive, no modal opened, capture not
   lost); if not, what remains is dropped.
6. `MouseCaptureChanged`, always: capture ending is physical.

Then, outside dispatch: host entry collects; a frame follows if any mark
owes one.

## Window lifetime order

Four identities stay separate: retained control, window session, native
window, and (Windows compatibility only) a leased handle. Session phases:
`constructed → attached → close_authorized → closed → shutdown`. Any
other transition is rejected without touching retained state.

Start-up, same on every host:

1. Construct controls; connect handlers.
2. Construct `Window`; subtree attaches.
3. Create native window; bind it privately in adapter.
4. Establish geometry, scale, renderer resources, services.
5. Exactly one attach event.
6. Publish wake, close, dialog, tooltip, clipboard services.
7. Drain one snapshot of already-posted work; `ready` runs here (`Load`
   in a Forms facade). Work posted by it waits for a later turn.
8. Commit, request first presentation.
9. Accept activation, input, paint.

No half-initialised frame is shown: writes during step 7 coalesce into
first frame. Close: `closing(HostCloseRequest&)` may cancel; otherwise
`close_authorized`, native destroy, `closed`. `closed` revokes posted
work, frame requests, capture and drag state synchronously.

## Porting notes from Windows Forms

| Windows Forms habit | In GUI.Forms |
|---|---|
| Override `WndProc`, handle raw messages | none; use raisers (`on_mouse_down`), window rules, or host services |
| `Handle`, `HandleCreated` as readiness | no handles on controls; readiness is attachment (`loaded()`), window readiness is `ready` |
| Logic in `MouseUp` assuming `Click` already ran | reversed: `MouseUp` first; use `suppress_click` to cancel |
| `Click` handler assuming control still pressed and capturing | already released, capture gone |
| Focus events arriving nested inside another handler | never nested; focus changes complete inside one dispatch at a defined step |
| Code relying on `Enter`/`GotFocus` on new control before `Leave`/`Validating` on old | old control validates and loses focus first; then new control gains it |
| `Validating` cancel leaves a click half-delivered | press is refused whole |
| `Application.DoEvents()` in long handlers | `Worker` plus `begin_invoke`; no pump |
| `Invalidate(); Update();` for synchronous repaint | write state; frame follows at next collect |
| `BeginInvoke` re-entrancy (callback running inside a modal pump) | one FIFO snapshot per turn; never nested |
| `Application.ThreadException` to keep running after a handler throws | fail fast at edge; fix handler |

## Checked against Microsoft's documentation

Windows Forms orders quoted on this page match
[Order of Events in Windows Forms](https://learn.microsoft.com/en-us/dotnet/desktop/winforms/order-of-events-in-windows-forms)
(focus by keyboard: `Enter`, `GotFocus`, `Leave`, `Validating`,
`Validated`, `LostFocus`; by mouse or `Focus()`: `Enter`, `GotFocus`,
`LostFocus`, `Leave`, `Validating`, `Validated`) and
[Using mouse events](https://learn.microsoft.com/en-us/dotnet/desktop/winforms/input-mouse/events)
(`MouseDown`, `Click`, `MouseClick`, `MouseUp`; a double click ends
`MouseDown`, `DoubleClick`, `MouseDoubleClick`, `MouseUp`; `Button`,
`CheckBox`, `ComboBox` and `RadioButton` raise `Click` twice instead).
`Invalidate`, `Update` and `Refresh` are as
[Control.Update](https://learn.microsoft.com/en-us/dotnet/api/system.windows.forms.control.update)
describes. Where focus and capture fall relative to `MouseDown` inside a
window procedure is not documented by Microsoft and is general knowledge
here.

## Read

`src/core/surface_root/surface_root_tree.cpp`: `dispatch_pointer`,
`dispatch_pointer_in_frame`, `route_pointer`, `raise_mouse_events`,
`raise_release_clicks`, `request_focus`,
`FocusChangePublication::operator()`, `dispatch_gesture`;
`manifests/abi/interaction_order.json`; `docs/user/input-and-focus.md`,
`mouse-events.md`, `lifecycle.md`, `reliability-errors.md`.

## Not read

- `dispatch_key` and text and IME paths in code; their order above is
  `input-and-focus.md`'s, which matches recorded key sequence.
- `validate_focus_transition` body.
- Native drag and drop order per host. Guide states inbound drops exist
  on macOS and X11, not on Windows, and outbound drags on no host.
- C# facade: whether it offers a `ThreadException`-shaped hook lives in
  its own repository, not in this tree.
