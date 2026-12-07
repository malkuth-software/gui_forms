(order-of-events-in-a-window)=
# Order of events in a GUI.Forms window

Companion to [GUI.Forms window loop](the-window-loop.md).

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
guards with `IsDisposed` where someone remembered.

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
   Windows Forms raises `MouseUp` last.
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

Each sequence (click, double click, key, keyboard activation, relative
pointer) is recorded in `manifests/abi/interaction_order.json` and tabled
per gesture in [Mouse events](mouse-events.md#order) and
[Input and focus](input-and-focus.md#key-events). `suppress_click` set in
`mouse_up` cancels clicks and activation; `suppress_key_press` set in
`key_down` cancels `key_press` and text, except an input-method commit.
Core never counts clicks: a host supplies the click count per press.

## Window lifetime order

Start-up, attachment, `ready` (`Load` in a Forms facade) and closing follow
one order on every host; it is [Lifecycle](lifecycle.md). Writes made in
`ready` coalesce into the first frame, so no half-initialised frame is
shown.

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

## See also

A focus change, a key and one press and release, step by step, with porting notes: [Focus, key and press order](focus-key-and-press-order.md).
