# Why trust GUI.Forms?

An application built with GUI.Forms can be delivered as a general
desktop program, with automation, host services and a choice of themes.
The same toolkit can be used to build a dedicated display with a fixed
presentation, a fixed memory budget and no automation channel.

The two programs share a great deal of code. They make different
promises to their users. A maintainer of the first may have to show
who can take control of a session. A maintainer of the second may
have to show that the means of taking control is absent altogether.

**Assurance is the confidence a reader can place in a particular
promise about a particular program.** GUI.Forms makes several kinds
of evidence available to that reader. Some travel with the source,
some belong to the binary, and some depend on how the program is
installed and used.

## How far does the evidence reach?

A useful distinction is between the **depth** of an argument and its
**coverage**. A mathematical argument about a single allocator page
can account for any number of releases by any number of threads.
A test of a complete application can follow one release all the way
from a closing document to a page being returned to the operating
system. The two investigations answer quite different questions.

The table reads across from a design decision to the strongest
conclusion it supports. A row ends where a reader needs a different
kind of evidence.

| Property | What establishes it | Where the argument ends |
|---|---|---|
| An operation returns a value or an error | STXlib constructs one active alternative and restricts access to it. | The caller still decides how to respond to the error. |
| A control can disappear during an event | The common callback mechanism tracks the caller's lifetime. Destructive handlers exercise the resulting control tree. | Application overrides and notifications a test never reaches need separate examination. |
| A posted operation has a single outcome | Atomic state transitions and a weak-memory model cover competing execution and cancellation. | A request to wake the host assumes a responding event loop. |
| A block has a single owner | A deduction establishes the page invariant across the modeled allocation and release steps. | The mapping of source operations to steps and the surrounding queues have their own obligations. |
| A rotation has a stated maximum error | Exact rational arithmetic bounds the approximation and rounding over a specified domain. | The compiler and floating-point environment must preserve the assumed arithmetic. |
| A restricted program omits selected services | Build configuration fixes the inputs. Symbol inspection examines a linked program. | A different program, a plug-in or a different set of link options changes what must be inspected. |

The [reliability chapter](reliability.md) describes how an
application experiences these properties. Three examples below show
how the arguments are made, and how a reviewer can challenge them.

## Can a handler destroy its caller?

The application programmer sees one simple operation. A button closes
the window that contains it. To establish that this is safe, a reviewer
has to follow control in both directions. The handler may destroy the
window during the outward call. On the way back, the event dispatcher,
the input handler and the native host may all have work left to do.

### Design

In {src}`include/gui_forms/event/call_out/call_out.hpp` the caller
identifies the component, the window or both. A lifetime record can
answer whether the caller's storage survived. Disposal of a component
that is still in storage is observable separately. For a final call
the implementation can dispense with that observation, because there
is no further access to the sender.

### Coverage

The set of callbacks grows as controls are added. A list of the
callbacks present when the mechanism was introduced would gradually
lose its value. {src}`tools/check_call_outs.py` reads the virtual
handler names from the control declarations and looks for direct
invocations that bypass the common mechanism. It also examines
the statement following a final call. The project applies this
analysis to the implementation and public headers.

The opposite direction has its own inventory.
{src}`tools/check_native_boundaries.py` recognizes native entries such
as a Windows window procedure, an AppKit delegate method and a function
registered with GLib. {src}`tools/check_exception_edges.py` examines
the routes by which exceptions can reach an interface, including calls
through function pointers. These tools address different ways in which
control can cross the same window.

### Observing the effect

The [hostile handler suite][hostile] starts each case with a fresh
window. It clears or replaces a collection, detaches a control, drops
the last owning reference or destroys the window from inside a
notification. After the input completes it examines focus, capture,
indices, layout, paint and the semantic tree. A surviving application
with focus on a detached control would fail that test.

The suite reports events its script never raised. For a new control,
those events are a useful starting point for additional tests.
A custom control with a new way of calling application code also needs
a review of that route.

## Can two threads lose a piece of work?

Suppose a background operation finishes as the UI thread is taking
its next batch of work. A queue can be perfectly intact and still
leave the result invisible. The producer believes that a wake-up is
already pending. The consumer believes it has taken the last item.
If neither asks for another turn, the item waits indefinitely.

The GUI.Forms dispatcher couples publication to a flag that records a
request to wake the host. A producer publishes its item and exchanges
the flag for one. The consumer exchanges the flag for zero **before**
taking the queue. The distinction between an exchange and an ordinary
store is essential. The exchange reads the value produced by preceding
operations and participates in their ordering.

There are two cases. Publication caught by the consumer's exchange is
ordered before the take. A later producer either requests a new turn
or observes another producer's request for one. Separately, a pending
item can become running or cancelled. Only the winner of that transition
can determine its fate.

The dispatcher model in {src}`proofs/genmc/gui_forms_dispatch_post.c` tests these interactions under
two memory models, RC11 and IMM. Its deliberately altered versions
include a consumer that clears the flag with a store. Asking the model
checker to find the resulting failure tests whether the experiment can
distinguish the very design choice at issue.

The model bounds the number of operations and assumes that the host
answers a requested wake-up. A window whose UI thread is blocked by
application code lies outside that argument. This is why the
[threading guide](threading.md) still matters to the author
of an otherwise correct application.

## What can be proved about storage?

The [allocator](reliability-memory.md) supplies an example
in which the reasoning extends beyond a bounded set of schedules.
Imagine coloring each block on a page according to who may use it.

| Held by a client | Available to the owner | Awaiting collection | Meaning |
|:---:|:---:|:---:|---|
| ● | | | The application owns the block. |
| | ● | | The page owner can allocate it. |
| | | ● | Another thread has returned it. |

Every block must have exactly one color. The allocator stores the last
two as bitmaps. The first follows from their absence. The page also
has a count and a summary used to find a free word without scanning
every block.

The [page deduction][page] starts with a newly made page. It shows that
taking a block, returning it locally, returning it remotely and
collecting remote returns each preserve the partition, the summary
and the counts. Once every permitted step preserves the relationship,
repeating those steps cannot break it. The number of steps need never
be chosen.

The argument assumes a client releases a block it owns once, the
page owner has the specified exclusive writes, and the queue and
abandoned-page protocols honor their contracts. The deduction treats
the marked steps as atomic. It matches the writes it recognizes in the
source with the steps that account for them. A review of the memory
ordering still has to justify that abstraction.

A second investigation exercises the compiled allocator. A scheduler
can force switches at the step boundaries and explore every ordering
of a bounded scenario. Changing the protocol deliberately provides a
control for that experiment. These tests can reveal an error in the
translation from the argument to the executable, even when the
argument itself is sound.

### Other forms of exhaustive reasoning

The [small Fourier kernels][walk] have fixed dimensions. Their
generator reads the accesses back from the emitted kernels, accounts
for the width of a vector load or store, and verifies that each
output element is written once. A static assertion connects the
assumed lane width to the policy that compiles the kernel.

The [half-turn rotation][half] has a much larger input space. Its
certificate encloses the exact values and the errors of the operations
over intervals. One interval can stand for many representable inputs.
[Reproducible floating point](reliability-math.md) explains
why the arithmetic admits such a tight bound.

In each example the form of the implementation determines which
question can be answered for every case. A generator can enumerate
accesses. An invariant can cover an arbitrary sequence of steps.
An interval can bound the error of a continuous family of arguments.


## Following the evidence in a checkout

Begin with [Checking a build](reliability-evidence.md) for
the configuration and the binary. The [STXC rules](reliability-stxc.md)
identify which obligations belong to the compiler, continuous
integration, a test or a reviewer.

For a behavioral declaration, follow its header annotations,
predicates, generated test cases and proof obligations through
{src}`tools/ic/project.toml`. A proof record names the declaration
and the source files it covers. A change to those inputs can leave
the argument perfectly plausible while withdrawing the automatic
credit for it. Regenerate the comparison for the revision you ship.

[hostile]: https://github.com/malkuth-software/gui_forms_tests/blob/f66f42f424576d1c62c114d2b4337c2b883d7590/tests/hostile_handlers/hostile_handlers_tests.cpp
[page]: https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/proofs/ic/allocator.obligations.json
[walk]: https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/tools/fft/gen_walk_small.py
[half]: https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/proofs/half_turn/PROOF.md
