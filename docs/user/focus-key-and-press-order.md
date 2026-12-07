(focus-key-and-press-order)=
# Focus, key and press order in a GUI.Forms window

Companion to [Order of events in a GUI.Forms window](order-of-events-in-a-window.md), which states the rules. This page walks the three sequences a port most often depends on, step by step, and lists the Windows Forms habits they break.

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
