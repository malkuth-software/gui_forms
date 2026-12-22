# Exceptions in a client's callbacks

A program that uses GUI.Forms through its C ABI has its own compiler and its
own C++ or .NET runtime. No exception crosses the library: an exception that
a callback lets out ends the process with a report. A C++ or C# client has a
way around the library instead. The callback's edge catches the exception and
gives it to the library as an opaque address, the callback returns, and the
library call the client is waiting in gives it back, where it is thrown
again. C# does this by itself. A C++ client uses
{src}`include/gui_forms/c/gf_callback_guard.hpp`. A C client uses the
functions below directly. All of it needs C ABI 1.11.

A static C++ program, which links GUI.Forms' C++ library, does not have this
boundary: there an exception out of an event handler is a defect, and the
process stops ([Errors and reliability](reliability-errors.md)).

## Where the exception comes out

| The callback runs | The exception comes out of | What ends |
|---|---|---|
| under an ordinary call: setting a property, `run_pending`, `release` | that call, after its work is done | nothing |
| under the event loop | `windows.run` | the run: its windows close |
| under a modal window's loop | `windows.show_modal` | the modal window. Uncaught there, the exception goes on to the callback that opened it, and so to the next call out |
| on a sub-surface's thread | the UI thread's next call about its host | that sub-surface |
| on a content program's thread | the next call about its surface | that program |
| on an audio stream's thread | the next call about the stream | the stream, with a silent block |
| in a model tool or an inspect section on another thread | the call that unregisters it | nothing: the model gets an error reply |

While a loop ends for this reason, a `closing` callback is not asked and
cannot keep the window open; `closed` still runs. When content on another
thread fails and its control is then destroyed, `windows.run` returns the
failure.

The library ignores what a failed callback answered and goes on as after a
refusal: a class entry's base does not run, an event's cancel does not count,
a custom control draws its last good frame, and a binding provider's write is
refused and its rows are read again.

A call keeps its first failure and drops later ones. A call that fails for a
reason of its own keeps its own status, and the exception is given back with
it.

## C++

```cpp
#include "gui_forms/c/gf_callback_guard.hpp"

using gui_forms::abi::CallbackGuard;
using gui_forms::abi::GuardedCallback;
using gui_forms::abi::Uncaught;

struct SaveHandler {
    Document* document;
    void operator()(gf_event*) const { (*document).save(); }  // may throw
};

CallbackGuard guard;
if (CallbackGuard::negotiate(guard) != GF_STATUS_OK) {
    return 1;
}
const gf_callback clicked = GuardedCallback<SaveHandler>::make(guard, SaveHandler{&document});
const gf_status subscribed = guard.settle(events.subscribe(button, name, &clicked, &subscription));
if (subscribed != GF_STATUS_OK) {
    GuardedCallback<SaveHandler>::discard(clicked);  // refused: the library never releases it
}

try {
    guard.settle(windows.run(root, &options), Uncaught::write_report);
} catch (const SaveError& error) {
    // The handler's own exception. The windows have closed.
}
```

- `settle` takes the status of a library call and throws the exception that a
  callback of the call parked. Pass it every status of a call that can run
  callbacks, before any other library call on the thread: the next call drops
  an exception nobody took.
- `run(body)` and `answer(failed, body)` put any other callback behind the
  guard: a paint callback, a provider's functions, an audio stream's
  `process`. The callback returns at once after them.
- When `settle` throws, the call has done its work and has taken what it was
  given. That includes a callback passed to it.
- `Uncaught::write_report` writes the library's report to standard error when
  nothing catches the exception, before the program's terminate handler runs.
- With a library older than C ABI 1.11, `carries_failures()` is false, and an
  exception out of a callback ends the process with the library's report.

An exception goes back only to the module that threw it. When two shared
libraries of one program both use GUI.Forms, `settle` in one returns
`GF_STATUS_CALLBACK_FAILED` for an exception of the other and leaves it for
that module's `settle`.

Parking an exception allocates once, on the thread that threw it, an audio
thread included. When there is no memory for it, the exception goes on and
the process ends.

## C#

`Abi.check` throws the callback's exception as a `CallbackFailure`, whose
`InnerException` is the original. A failure that would end an event loop, or
content on another thread, is first offered to `CallbackFailure.unhandled`,
as Windows Forms offers one to `Application.ThreadException`. When no handler
sets `handled`, `CallbackFailure.unhandled_policy` decides:

| Policy | Effect |
|---|---|
| `end_run` (the default) | the loop ends and its call throws the failure |
| `fail_fast` | the process ends at once |
| `continue_running` | the failure is dropped and the loop goes on |

### A bound list's exceptions

`BindingListProvider.data_error` is Windows Forms' `DataGridView.DataError` for
a list bound in place. It carries the exception, the operation, the row and
the property, and is raised on the UI thread:

| What threw | With a handler | Without one |
|---|---|---|
| an edit: a setter, an insert, a removal | refused | refused |
| a read, a sort, a filter | goes no further | a callback failure, as above |
| a bug, in either | a callback failure; no `data_error` | the same |

- A refused write shows the exception's message in the cell. No dialog opens.
- A handler that sets `throw_exception` sends the exception on as a callback
  failure.
- A bug is what Windows Forms does not pass to `DataError` either:
  `NullReferenceException`, `IndexOutOfRangeException`, `OutOfMemoryException`,
  `AccessViolationException`, `StackOverflowException` and
  `ThreadAbortException`.
- `last_failure` keeps the last exception of either kind.

### A model tool's exceptions

An exception out of a `ModelTools` tool or inspect section never ends the
program. `ModelTools.failed` gets it, on the thread the handler ran on;
without a handler it is written to standard error. The model is told only
that the tool failed, since an exception's text can hold a path or a
credential. A tool that has something to tell the model calls `reply.fail`.

When a call throws a `CallbackFailure`, the library has taken what the call
gave it; `Abi.accepted(status)` says so for code that owns something until
then.

## The functions

A callback reports with `gf_dispatch_table.callback_failed`: the exception's
address, a function that drops it, and an address only the reporting module
has. The library call returns `GF_STATUS_CALLBACK_FAILED`, and
`take_callback_failure` gives the exception back to a caller with the same
module address. `failure_route` tells, inside a callback, whether a call, an
event loop or an object on another thread would return a failure.
`write_failure_report` writes the report of a failure: the exception's type
and message, the control and event of the callback, and the stack at the
callback's edge. The stack does not reach the throw itself, which the
client's runtime has unwound by then.
