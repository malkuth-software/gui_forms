# Reliability in a windowing toolkit

The text on screen, the position of a slider and the value the program
reads describe the same thing at every moment the user can act, because
GUI.Forms stores each of them once. A desktop interface also changes while
it runs: a panel is built from a document, a branch is replaced during an
event, an agent operates the window, and a handler removes the control
that called it. GUI.Forms keeps that freedom by limiting what its own code
can express: one owner per value, mutually exclusive states as
alternatives of one type, and a defined answer to "did the caller survive"
after every call into application code. Windows Forms keeps a control's
`Text` in the control and copies it to and from the native window, and a
handler that disposes its sender leaves the caller to discover
`ObjectDisposedException`.

## One value, one owner

A [property](properties.md) belongs to the object that maintains its
meaning. `TextBox::text` is a view of the text box's editing engine, not a
second string: a keystroke, an undo, a binding and an assignment all change
the engine, and reading `text` reads it. A `Label` keeps its text in a
property cell. The application writes both the same way:

```cpp
(*name_box).text = "Ada";
(*name_label).text = "Ada";
```

The [retained tree](retained-tree.md) applies the rule to space. Layout
decides where a control is; painting and pointer hit testing use the
geometry the control keeps, so a control cannot be drawn in one place and
hit in another.

## Conversions split by validity

`as_type` has two forms. Given a target type the compiler knows, it
returns a value and accepts only conversions that cannot fail:

```cpp
const std::string caption = (*button).visible.as_type(gui_forms::types::string);
```

A Boolean always has a string form, so the result is a `std::string`. A
property editor that learns the target type at run time uses the other
form, whose result is empty when the data has no conversion; an empty
string stays free to mean what the user typed. A form loaded from a file,
a binding and C++ code use the same conversion rules
([Properties](properties.md#types-and-conversions-as_type)).

## A range change is one transition

`RangeControl` (track bar, scroll bar, progress bar and the other
[range controls](../api/generated/gui_forms.RangeControl.rst)) keeps its
value inside `minimum` and `maximum` at every notification.
`set_range(minimum, maximum)` runs in this order:

1. Clamp the current value into the requested range.
2. Ask a bound `Value` to accept the clamped value; a refusal throws with
   the old value and limits still in place.
3. Store the minimum, maximum and value together, and invalidate paint and
   semantics.
4. Raise the range notification, then `value_changed` if the value moved.

A slider at 80 on a 0 to 100 scale that receives `set_range(0.0, 60.0)`
reads 60 when the first notification arrives; no handler ever sees a
maximum of 60 with a value of 80. The property description places `value`
between the properties named `minimum` and `maximum`, so a test can read
the limits and exercise both ends.

## Calls into application code

Every call into application code goes through the GUI.Forms call-out
primitive in {src}`include/gui_forms/event/call_out/call_out.hpp`: event
handlers, overridable control methods, paint routines, layout callbacks
and C ABI callbacks. The caller names itself (a component, a window or
both), and the call returns whether the caller's storage survived. A
component's lifetime cell and a window's `WindowLifetime` live apart from
the object, so the answer needs no read of the object's former storage.

| Form | Use | What the caller may do afterwards |
|---|---|---|
| `call_out`, `call_out_to`, `call_out_for` | the caller continues after the call | read its own state only when the result is `true` |
| `call_out_delivering` | the handler's `std::exception` belongs to the caller | rethrown to the caller, which survived |
| `call_out_last`, `call_out_last_to` | the call is the caller's last act | nothing of itself; the next statement ends the function |

{src}`tools/check_call_outs.py` fails a raw invocation of application code
anywhere else, and checks that the statement after a tail form uses
nothing the caller owns. A caller that survived can still be disposed: an
operation that needs an active component also checks `is_alive()`.

A control commits the state an event describes before it notifies
([State and lifecycle](reliability-state.md#entry-and-reentry)). After the call, code
that needs the current selection reads it again: keeping a control alive
does not keep its rows in place.

## Failure inside a handler

A handler that throws after other observers have acted on a change leaves
no state to roll back to: restoring the old value would contradict what
those observers did. Where a handler's contract gives the exception no
channel, GUI.Forms reports the defect with its logical stack and stops the
process ([GUI.Forms error handling](reliability-errors.md)).

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| Text of an edit control | `TextBox.Text`, synchronized with the native control | `TextBox::text`, a view of the editing engine |
| Convert a property value | `TypeConverter`, failure by exception | `as_type`: compile-time form returns a value, run-time form an empty result |
| Change a scroll range | `Minimum`, `Maximum`, `Value` set one by one; `Value` throws outside the range | `set_range` clamps, validates and stores in one transition |
| Close the form from its own button | the form is disposed under the handler; later access throws `ObjectDisposedException` | the call-out reports that the caller did not survive |
| Exception in a handler | `Application.ThreadException`, Continue offered | reported, process stops, unless the contract gives a channel |

## Where it lives

- Call-out primitive: {src}`include/gui_forms/event/call_out/call_out.hpp`,
  checked by {src}`tools/check_call_outs.py`.
- Range transition: {src}`src/controls/range_control/range_control.cpp`.
- Text views: `TextBox::read_view` in
  {src}`src/controls/panel/text_box/text_box.cpp`.

## See also

- [Reliability by design](reliability.md)
- [Ownership, borrowing and reclamation](ownership.md)
- [Memory and the allocator](reliability-memory.md)
- [Check a build](reliability-evidence.md)
