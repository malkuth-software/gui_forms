# State and lifecycle

A Win32 `HWND` answers one question badly: after `DestroyWindow`, the
same value can be handed to another window, and `IsWindow` cannot tell the
caller that its handle names something else. Windows Forms hides the
handle but leaves the second question, what the program may do with a
window that has finished, to `ObjectDisposedException` at the point of
use.

GUI.Forms' C interface separates the two questions, so a client can
answer each one before acting: whether the handle still identifies the same
object, and what the application can do with that object in its present state.
The first is a lookup that fails with `GF_STATUS_STALE_HANDLE`. The
second is a lifecycle state with a declared result for every call.

## The lifetime of a window

For a window returned by `gf_windows_table.create`, the `lifecycle`
query reports one of three states. The figure follows window B. The
caller first tries to run B from a callback on window A. Follow the two
paths back to `created`: in both, the handle still owns B, so the
application can retry without rebuilding the window.

![A competing run or failed setup leaves B in the created state. Once B is running, cancelling a close returns to running. A normal close or host failure leads to ended. After final release, the handle is stale.](diagrams/window-ownership.svg)

The `run` operation has a different result in each state.

| Current state | Meaning of `run` | Result |
|---|---|---|
| `created` | The first run may start. | A successful run leaves the window in `ended` when it returns. |
| `running` | A run is already in progress. | `GF_STATUS_INVALID_STATE` |
| `ended` | The window has completed its run. | `GF_STATUS_DISPOSED` |

`window_lifecycle_of` in {src}`src/abi/stable/tables/abi_windows.cpp`
derives the state from the handle's ownership, its reference to a
running window and whether that window is still active. Disposing a
handle can also end its lifecycle without a run.

### When a run consumes the window

The question a caller needs answered after a failed run is whether it
still owns the window. GUI.Forms makes the answer depend on one point,
the transfer, so it never has to guess.

While A is running, GUI.Forms' C ABI registry refuses the second run
before taking ownership of B. The handle still owns the window, and once
A's run returns the application can try again with the same handle. Even
after the registry admits B, preparation can fail; the registry releases
the reservation and the handle keeps its window. The transfer occurs when
`WindowHandle::take_for_run` moves the window out of the handle. See
{src}`src/abi/stable/windows/abi_window_handle.cpp`.

After the transfer the run owns the window. The application can cancel a
close request from its `closing` callback, and the window continues
running. A host failure has a different consequence: the run consumes the
window. A normal return and an exception after the transfer both detach
the engine and end the run, so a retry requires another window. The order
of these operations in {src}`src/abi/stable/tables/abi_windows.cpp`
determines what a caller still owns.

## The lifetime of a handle

A `gf_object` carries a slot in its low 32 bits and a generation in its
high 32 bits. After the last reference is released, GUI.Forms' registry
can reuse the slot, and another object at that position receives a
different generation. This is the property an `HWND` lacks: reuse of the
storage never makes an old handle valid again. In the figure, the saved
handle for B still holds slot 12 and generation 7. Follow the two fields
down to the registry after window C takes the slot.

![Slot 12 identifies B at generation 7. The final release advances its generation to 8. A request carrying B's handle is stale both while the slot is free and after C occupies it.](diagrams/handle-generation.svg)

The caller receives `GF_STATUS_STALE_HANDLE` before the window operation
begins. That is why `ended` is a lifecycle state and `stale` is a lookup
failure: an ended window is still B, while a stale handle names nothing.
The registry in {src}`src/abi/stable/registry/abi_registry.cpp` also
retires a slot when its generation cannot advance further, so a
generation never wraps back to an old value.

## One declaration, several uses

{src}`include/gui_forms/c/gf_abi_windows.ic.toml` supplies the states,
permitted calls and refusal values. The generator derives header
annotations, argument predicates and test sequences from that
declaration, so the header, the checks and the tests cannot describe
different machines. The registry and the window implementation
enforce the transfer of ownership.

(entry)=
## Entry and reentry

A lifecycle rule decides whether an operation can begin. The order in
which a control publishes its effects matters as much. A selection
handler can remove the selected item before the selection routine
returns, so publishing an index before its collection is consistent
would give the handler an impossible view of the list.

GUI.Forms follows a commit-then-notify rule: a control establishes the
state the event describes before it invokes application code. After the
callback, any operation that needs the current selection reads it again.
Retaining the control protects its lifetime. It cannot preserve a row
the handler deliberately deleted.

## Closing a document during an event

In Windows Forms, a menu command that closes its own form returns into a
disposed form, and the code after the call must know not to touch it. A
GUI.Forms command can likewise destroy the window that dispatched it.
The first obligation is to finish the change the command observes. The
second is to decide whether anything remains to receive the rest of the
event.

{src}`include/gui_forms/event/call_out/call_out.hpp` provides two forms
of transfer to application code. The ordinary form retains a lifetime
record independent of the caller and returns whether the caller's
storage survived. The final form applies when control returns directly
out of the operation; it has no need to inspect the sender afterwards.

Follow the return from the selection handler to `survived()`. The first
piece of information the caller needs comes from the saved record. Only
after that record confirms the sender still exists can the caller ask
the sender about its current state.

![After the handler returns, the caller consults the saved record. A destroyed sender ends the operation. A disposed sender cannot perform active work. An active sender can report its current selection.](diagrams/callback-return.svg)

A component can be disposed while a reference still keeps it in storage,
so operations that require an active component also consult `is_alive()`.
A delayed operation on a particular row needs the identity of that row
as well: an old position in a newly sorted list may name a perfectly
valid but different row.

## How the interface specifies a refusal

A client can ask for a count from an ended window and supply a null
output pointer in the same call, which breaks two rules at once.
Two implementations that agree on every single-error test can still
disagree on which error to report, so GUI.Forms declares the order. For `mdi_child_count`
the output pointer has priority.

| Window | Writable output | Null output |
|---|---|---|
| Running MDI container | Child count | `GF_STATUS_INVALID_ARGUMENT` |
| Ended window | `GF_STATUS_DISPOSED` | `GF_STATUS_INVALID_ARGUMENT` |

The lower right cell is the one that separates implementations. The
window declaration supplies the order;
{src}`src/abi/stable/tables/abi_window_mdi.cpp` applies the generated
predicate from {src}`src/abi/stable/ic/abi_windows_ic_checks.hpp` before
looking up the window; {src}`tools/test_ic_abi_fuzz.py` examines the
competing outcomes in the generated test.

The [test driver][driver] uses legal sequences to reach a state and
deliberately invalid calls to exercise refusals. Where a state query is
available, it compares the reported state with the predicted one. A
state query can detect a transition. It cannot reveal every change to an
object's contents; that takes observations specific to the operation.

[driver]: https://github.com/malkuth-software/gui_forms_tests/blob/f66f42f424576d1c62c114d2b4337c2b883d7590/tests/ic/gf_abi_ic_fuzz.cpp
