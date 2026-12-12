# State and lifecycle

A window can finish running while the application still holds its
handle. The C interface lets the caller ask two separate questions.
Does this handle still identify the same object? If it does, what can
the application do with that object now?

## The lifetime of a window

For a window returned by `gf_windows_table.create`, the `lifecycle`
query reports one of three states. The figure follows window B.
The caller first tries to run B from a callback on window A.
Follow the two paths back to `created`. In both cases the handle
still owns B.

![A competing run or failed setup leaves B in the created state. Once B is running, cancelling a close returns to running. A normal close or host failure leads to ended. After final release, the handle is stale.](diagrams/window-ownership.svg)

The `run` operation has a different result in each state.

| Current state | Meaning of `run` | Result |
|---|---|---|
| `created` | The first run may start. | A successful run leaves the window in `ended` when it returns. |
| `running` | A run is already in progress. | `GF_STATUS_INVALID_STATE` |
| `ended` | The window has completed its run. | `GF_STATUS_DISPOSED` |

The implementation derives the answer from the handle's ownership,
its reference to a running window and whether it is still active.
Disposing a handle can also end its lifecycle without a run.
See `window_lifecycle_of` in {src}`src/abi/stable/tables/abi_windows.cpp`.

### When a run consumes the window

While A is running, the registry refuses the second run before taking
ownership of B. The handle still owns the window. Once A's run
returns, the application can try again with the same handle.

Even after the registry admits B, preparation can fail. The registry
releases the reservation and the handle keeps its window. The transfer
occurs when `WindowHandle::take_for_run` moves the window out of the
handle. See {src}`src/abi/stable/windows/abi_window_handle.cpp`.

During the run, the application can cancel a close request from its
`closing` callback. The window continues running. A host failure has a
different consequence. The run consumes the window. Both a normal
return and an exception after the transfer detach the engine and end
the run. Retrying then requires a new window. The order of these
operations in {src}`src/abi/stable/tables/abi_windows.cpp` determines
what a caller still owns.

## The lifetime of a handle

After the last reference is released, the registry can reuse the
slot. A new object at the same position receives a different generation.
In the figure, the saved handle for B still contains slot 12 in its
low 32 bits and generation 7 in its high 32 bits. Follow the two
fields down to the registry after window C takes the slot.

![Slot 12 identifies B at generation 7. The final release advances its generation to 8. A request carrying B's handle is stale both while the slot is free and after C occupies it.](diagrams/handle-generation.svg)

The caller receives `GF_STATUS_STALE_HANDLE` before the window
operation begins. This is why `ended` is a lifecycle state and
`stale` is a lookup failure. The registry in
{src}`src/abi/stable/registry/abi_registry.cpp` also retires a slot when its generation can no longer advance.

## One declaration, several uses

{src}`include/gui_forms/c/gf_abi_windows.ic.toml` supplies the states,
permitted calls and refusal values. The generator derives header
annotations, argument predicates and test sequences
from the declaration. The registry and the window implementation
enforce the transfer of ownership.

(entry)=
## Entry and reentry

A lifecycle rule decides whether an operation can begin. The order in
which a control publishes its effects matters just as much. A selection
handler can remove the selected item before the selection routine
returns. Publishing an index before its collection is consistent would
give the handler an impossible view of the list.

GUI.Forms follows a commit-then-notify rule. The control establishes
the state the event describes before it invokes application code. After
the callback, any operation that needs the current selection reads it
again. Retaining the control protects its lifetime. It cannot preserve
a row the handler deliberately deleted.

## Closing a document during an event

A command in a document window can destroy the window that dispatched
it. The first obligation is to finish the change the command observes.
The second is to decide whether anything remains to receive the rest
of the event.

{src}`include/gui_forms/event/call_out/call_out.hpp` provides two forms
of transfer to application code. The ordinary form retains a lifetime
record independent of the caller and returns whether the caller's
storage survived. The final form applies when control returns directly
out of the operation. It has no need to inspect the sender afterwards.

Follow the return from the selection handler to `survived()`. The first
piece of information the caller needs comes from the saved record.
Only after that record confirms the sender still exists can the caller
ask the sender about its current state.

![After the handler returns, the caller consults the saved record. A destroyed sender ends the operation. A disposed sender cannot perform active work. An active sender can report its current selection.](diagrams/callback-return.svg)

A component can be disposed while a reference still keeps it in
storage. Operations that require an active component also consult
`is_alive()`. A delayed operation on a particular row needs the
identity of that row as well. An old position in a newly sorted list
may name a perfectly valid but different row.

## How the interface specifies a refusal

A client can ask for a count from an ended window and supply a null
output pointer in the same call. Which error should the binding report?
For `mdi_child_count` the declaration gives the output pointer priority.

| Window | Writable output | Null output |
|---|---|---|
| Running MDI container | Child count | `GF_STATUS_INVALID_ARGUMENT` |
| Ended window | `GF_STATUS_DISPOSED` | `GF_STATUS_INVALID_ARGUMENT` |

The lower right cell distinguishes implementations that would agree
on every single-error test. The window declaration supplies the order,
{src}`src/abi/stable/tables/abi_window_mdi.cpp` applies the generated
predicate from {src}`src/abi/stable/ic/abi_windows_ic_checks.hpp`
before looking up the window. {src}`tools/test_ic_abi_fuzz.py`
examines the competing outcomes in the generated test.

The [test driver][driver] uses legal sequences to reach a state and
deliberately invalid calls to exercise refusals. Where a state query
is available, it compares the reported state with the predicted
one. A state query can detect a transition. It cannot reveal every
change to an object's contents. That takes observations specific to
the operation.

[driver]: https://github.com/malkuth-software/gui_forms_tests/blob/f66f42f424576d1c62c114d2b4337c2b883d7590/tests/ic/gf_abi_ic_fuzz.cpp
