(order-of-events-in-a-window)=
# Order of events in a GUI.Forms window

Companion to [GUI.Forms window loop](the-window-loop.md).

The figure below sets one primary press in Windows Forms (left) beside the
same press in GUI.Forms (right); compare where focus moves and where
capture is set.

![The press in Windows Forms and GUI.Forms: in Windows Forms the press reaches the control's WndProc and focus messages are sent inside it before MouseDown; in GUI.Forms the host normalizes the press, the target is the captured control or the hit-test result, focus moves and may cancel the press, then MouseDown](diagrams/press-and-release.svg)

The next figure continues with the release; compare where capture is
released and where `MouseUp` falls against `Click`.

![The release in Windows Forms and GUI.Forms: in GUI.Forms the pressed state and capture are cleared before MouseUp, Click, MouseClick and activation, and one frame follows if a mark owes one](diagrams/release-and-after.svg)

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
call the same entry points with no host. The order is specified, recorded
in {src}`manifests/abi/interaction_order.json`, and identical on every host.

## Calling out

Every call from GUI.Forms into application code (a handler, a delegate, an
overridable hook) goes through one primitive, a call-out. A handler may
destroy its own sender, its window, or both; so a call-out reports whether
its caller survived, and every step that calls out returns that answer to
whoever called it. Nothing holds an index or a reference across a
call-out. A checker ({src}`tools/check_call_outs.py`) fails a raw call
outside that primitive. Windows Forms has no counterpart: a handler that
disposes its sender leaves a caller holding a disposed object, and each
control guards with `IsDisposed` itself.

## Rules

1. **One dispatch at a time, to completion.** Posted work never runs
   inside a dispatch, and no call lets a handler pump. The one exception is
   a handler that opens a modal window or a host dialog: it enters a nested
   loop, as `ShowDialog` does, and input and posted work run inside it
   ([Nested loops](the-window-loop.md#nested-loops)).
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
6. **The target is the captured control, else the hit-test result.** Hit testing reads
   arranged geometry, so it forces layout for what is dirty. A hit taken
   for hover is reused for routing when nothing changed between.
7. **Writes take effect at once; consequences wait.** A handler's
   property writes are visible to its next line. Layout, description and
   paint wait for the frame's settle step before the next frame.
8. **Input during paint routines is queued.** A dispatch arriving while
   the frame's describe step runs is stored (`defer_input`) and delivered
   when the routines finish.
9. **A handler may close its window.** After each raiser GUI.Forms checks
   the window's lifetime and stops raising if that window is gone. The
   remaining steps of a sequence are dropped, as they are when a control is
   disposed, a modal opens, or capture is lost.
10. **Failures.** Where a contract gives an exception somewhere to go, it
    is delivered there and execution continues: a `Value`'s `validating`
    handler rejects its write; `BackgroundWorker` work fills its
    completion's error; a binding's `format` or `parse` completes with its
    error; `invoke` rethrows on its calling thread; a posted callback keeps
    its exception on its `DispatchOperation`. Everywhere else (an ordinary
    event handler, a `changed` handler, a rule action, a paint callback,
    an accelerator) an exception is a defect: it is reported, then the
    process ends.
    Windows Forms' `SetUnhandledExceptionMode` catch-and-continue has no
    counterpart.

## Sequences

Each sequence (click, double click, key, keyboard activation, relative
pointer) is recorded in {src}`manifests/abi/interaction_order.json` and tabled
per gesture in [Mouse events](mouse-events.md#order) and
[Input and focus](input-and-focus.md#key-events). `suppress_click` set in
`mouse_up` cancels clicks and activation; `suppress_key_press` set in
`key_down` cancels `key_press` and text, except an input-method commit.
GUI.Forms' core never counts clicks: a host supplies the click count per
press.

## Window lifetime order

Start-up, attachment, `ready` (Windows Forms' `Load`) and closing follow
one order on every host; it is [Lifecycle](lifecycle.md). Writes made in
`ready` coalesce into the first frame, so no half-initialized frame is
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
describes.

## See also

- [Focus, key and press order](focus-key-and-press-order.md): a focus
  change, a key and one press and release, step by step, with porting notes
- [GUI.Forms window loop](the-window-loop.md)
- [Mouse events](mouse-events.md) and [Input and focus](input-and-focus.md):
  each sequence per gesture
- [Lifecycle](lifecycle.md)
