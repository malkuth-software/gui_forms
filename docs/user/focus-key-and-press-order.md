(focus-key-and-press-order)=
# Focus, key and press order in a GUI.Forms window

[Order of events in a GUI.Forms window](order-of-events-in-a-window.md) states the rules.
This page walks, step by step, the sequences a port most often depends on, and lists the
Windows Forms habits they break.

## Focus change

`SurfaceRoot::request_focus(B)`, with focus on control A, runs in this order:

1. The request is refused at once if B is not focusable, visible and enabled, if an
   open focus scope excludes it, or if a validation is already running.
2. A validates when B has `causes_validation`: `Validating`, then `Validated`. A
   cancel under the `AutoValidate` prevent mode leaves focus on A, and the change ends
   here.
3. GUI.Forms checks both controls again, because a validation handler may have
   disposed, hidden or disabled either.
4. A loses focus: `on_focus_changed(false)`, `LostFocus`, `Leave`.
5. B gains focus: `Enter`, `on_focus_changed(true)`, `GotFocus`.
6. The window raises `focused_control_changed`.

A finishes losing focus before B begins gaining it, and neither runs inside another
handler. Windows Forms documents `Enter`, `GotFocus`, `Leave`, `Validating`,
`Validated`, `LostFocus` for a keyboard focus change and a different order for a
mouse click or `Focus()`. GUI.Forms has one order for every cause. The repaint a focus
change needs is a state mark, decided at the frame's settle step.

## A key

A key travels through eight steps, from `key_state_changed` to dialog keys and Tab
traversal. The sequence and the arguments each step sees are in
[GUI.Forms input and focus: key events](input-and-focus.md#key-events).

The keyboard focus cue shows when the key navigates: before focus moves to another
control, before Tab or F6 traversal, or after the route when another item inside the
focused control is focused. A key that does none of these leaves the cue as it is.

## One primary press and release

A press arrives as `route_pointer` with `PointerAction::down`:

1. The interaction state notes the event, and the keyboard focus cue hides.
2. The target is the control holding capture or, if none does, the control the hit
   test finds.
3. The preview phase runs from the root to the target. A handler that sets `handled`
   ends the press here.
4. If the target is focusable, GUI.Forms calls `request_focus(target)`: the control
   losing focus runs `Validating` and `Validated`, then focus moves. A refused focus
   change consumes the press.
5. The control's pressed state is set, and it captures the pointer.
6. The target phase raises `MouseDown`.
7. The bubble phase runs from the target to the root.

The release arrives with `PointerAction::up`:

1. The pressed state is cleared and capture is released. The capture notification is
   deferred to step 6.
2. The preview phase runs.
3. The target phase raises `MouseUp`.
4. The bubble phase runs.
5. If the release is over the pressed control, that control raises the derived events:
   `Click`, `MouseClick`, then activation (`on_activate`, `clicked`). Window rules see
   each event before the control's subscribers do, and a rule that consumes `Click`
   also withholds activation. After every handler, GUI.Forms checks that the sequence
   is intact: the control is alive, no modal window opened, and capture was not lost.
   If any check fails, the rest of the sequence is dropped.
6. `MouseCaptureChanged` is raised in every case, because the end of capture is a
   physical fact.

Outside dispatch, the host entry then ends in the window's damage-collection step
(`collect_damage` on Windows, `collectDamage` on macOS), and a frame follows if any
mark owes one.

## Coming from Windows Forms

| Windows Forms habit | In GUI.Forms |
|---|---|
| Override `WndProc` and handle raw messages | There are no window messages. Use the raisers (`on_mouse_down`), window rules or host services. |
| `Handle` and `HandleCreated` as readiness | Controls have no handles. A control is ready when it is attached (`on_attached_to_window`, `UserControl::loaded()`); a window is ready at the `ready` callback of `ApplicationWindowOptions`. |
| Logic in `MouseUp` that assumes `Click` already ran | The order is reversed: `MouseUp` runs first. Set `suppress_click` to cancel the click. |
| A `Click` handler that assumes the control is still pressed and capturing | The control is already released, and capture has ended. |
| Focus events that arrive nested inside another handler | Focus events are never nested. A focus change completes inside one dispatch, at a defined step. |
| Code that relies on `Enter` or `GotFocus` on the new control before `Leave` or `Validating` on the old one | The old control validates and loses focus first; then the new control gains it. |
| A `Validating` cancel that leaves a click half-delivered | The press is refused whole. |
| `Application.DoEvents()` in a long handler | No pump call exists. Move the work to a `BackgroundWorker` and post results with `begin_invoke`. |
| `Invalidate(); Update();` for a synchronous repaint | Write the state. A frame follows when the window's damage-collection step next runs. |
| `BeginInvoke` callbacks running inside a modal loop | One drain runs one FIFO snapshot, fixed when the turn starts, and never inside a dispatch. A modal window or host dialog runs a nested loop, and posted work left in the turn runs in that loop's turns, as in Windows Forms. |
| `Application.ThreadException` to keep running after a handler throws | An exception that reaches a native entry stops the program there. Fix the handler. |

## See also

- [Order of events in a GUI.Forms window](order-of-events-in-a-window.md)
- [GUI.Forms input and focus](input-and-focus.md)
- [GUI.Forms mouse events and context requests](mouse-events.md)
- [GUI.Forms window loop](the-window-loop.md)
