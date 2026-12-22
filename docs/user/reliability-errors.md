# GUI.Forms error handling

In Windows Forms an exception thrown from an event handler reaches
`Application.ThreadException`, and the default dialog lets the user
choose Continue, with whatever state the handler left half-changed. In
native code an exception that unwinds into a C caller or an operating
system callback is undefined behaviour. GUI.Forms decides each case
ahead of time, so a failure has exactly one outcome and the application
knows where to look for it.

The rule is short. An operation that can be refused returns its result:
a C ABI call returns a `gf_status`, and STXlib returns an
`OperationResult`. An exception from an event handler follows the
handler's contract. Where no contract gives the exception somewhere to
go, GUI.Forms records the failure and stops the process.

## What happens at a boundary

An exception gate catches a C++ exception before it can unwind into a
foreign caller, so every entry point has a known outcome. The entry
point tells you which result you receive.

| Boundary | Gate | What happens to an exception |
|---|---|---|
| Every C ABI slot | `call_slot` in {src}`src/abi/stable/registry/abi_registry.hpp`, over STXlib's `call_gate_classified` | recorded; the slot returns a `gf_status` |
| Entries from the operating system: window procedures, COM and UI Automation methods, AT-SPI tables, AppKit selectors, timers | `call_failing_fast` in {src}`src/core/failure/fail_fast.hpp` | recorded; the process fails fast |
| Calls into your code: callbacks, event handlers, delegate targets, class-table entries | STXlib's `invoke_callback_classified` (for handlers and delegates, `call_object_failing_fast` in {src}`include/gui_forms/detail/fail_fast_gate.hpp`) | recorded; the process fails fast, except a `std::exception` where the contract gives it a channel (below) |
| Trampolines, and STXlib's modules where they call the host's C++ library | STXlib's `call_gate` | recorded and returned as a failure result |

## Callbacks with a recovery channel

Some contracts give your code's exception somewhere to go. There
GUI.Forms delivers it and the program keeps running, so it can close its
own connections in order:

- a `Value`'s `validating` handler that throws a `std::exception` rejects
  the write, and the exception reaches the caller of `set`;
- `BackgroundWorker` work that throws fills the completion's `error` and
  `error_message`;
- a binding's `format` or `parse` handler that throws completes the
  binding with its error (`binding_complete` with the exception state,
  and the source's `data_error`);
- `WindowDispatcher::invoke` and `Control::invoke` rethrow the callback's
  exception on the calling thread;
- a client of the C ABI, in C++ or C#, reports a callback's exception
  instead of letting it out, and gets it back from the library call it is
  waiting in ([Exceptions in a client's callbacks](client-exceptions.md)).

Each of these boundaries delivers only exceptions derived from
`std::exception`; anything else is a defect and fails fast. Where there
is no channel (an ordinary event handler, a `changed` handler, a rule
action, a paint callback, an accelerator, a factory or converter), the
exception is a defect: it is reported and the process ends (below).

Code that holds external resources (a database, a file it writes, a
network session) and must close them in order whatever happens belongs
in a hosted content program ([Content surfaces](content-surfaces.md)).
When the application ends, or fails fast, the program's channel ends,
`pump` returns false, and the program returns from its loop through its
own destructors and closing code.

## Handling a refused operation

A file that cannot be opened, a call in the wrong state, a buffer that is
too small: these are results, not exceptions. STXlib's `OperationStatus`
and `OperationResult` hold either a value or a failure, never both, and
are built only through named factories, so a caller cannot read a value
that is not there. At the C ABI every function returns a `gf_status`, and
on failure every output is left unchanged, except that
`GF_STATUS_BUFFER_TOO_SMALL` reports the size needed
({src}`include/gui_forms/c/gf_abi.h`). A failed call is therefore one you
can retry or abandon; there is nothing to repair.

## Diagnosing a process stop

A failure that cannot be carried as a value is a defect: an exception out
of your callback, an exception at an entry from the operating system, a
broken internal invariant. GUI.Forms ends the process abnormally with one
report, so the operating system keeps its crash report or core file. The
report gives the kind, the message, the exception's type, and the logical
stack at the point of the throw.

Stopping is the conservative choice. A process that stops can be
restarted by its supervisor, its window manager or its user in a known
state. A process that continues after a defect can do anything, including
the wrong thing quietly. Failing fast also makes defects visible during
development, where they are cheap to fix, instead of in the field.

Two details keep the stop clean. GUI.Forms' own code never calls `exit`
or `quick_exit`, so no exit-time destructors run over damaged state. And
process termination releases none of STXlib's state, so nothing is freed
twice on the way out.

## Reading a shadow stack

By the time a `catch` block runs, the frames between the throw and the
catch are gone, so an ordinary handler can only name the boundary.
GUI.Forms keeps the throw site visible without hooking the C++ runtime.
Every logical frame (a library call, input dispatch, an event callback, a
layout or paint pass) is opened by a scope object whose destructor runs
on every way out. If it runs while its frame is still open, an unwind is
in progress, and the innermost such frame copies the logical stack, as it
was at the throw, into a fixed-size record for its thread, without
allocating. A development build also takes a native trace there, while
those frames still exist.

## C++ calls and process recovery

An ordinary C++ call can propagate an exception to its C++ caller. A
shadow stack records logical frames; native frames between a throw and
the innermost logical frame may be absent.

A stopped process cannot run a recovery handler. If your application
needs to restart after a fail-fast stop, arrange for another process to
supervise it.

See [Desktop toolkit comparison](design-comparison.md) for the design
tradeoffs.
