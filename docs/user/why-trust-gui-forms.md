# GUI.Forms evidence

A desktop program built with GUI.Forms offers automation, host services and
user themes; a dedicated display built from the same code has a fixed
presentation, a fixed memory budget and no automation channel. The first
has to show who can take control of a session; the second has to show that
the channel does not exist. GUI.Forms supplies evidence of three kinds for
such claims: evidence that travels with the source (types, declarations,
proofs), evidence that belongs to the linked binary (symbol checks), and
evidence that depends on the deployment (configuration and installation).
Each kind has a reach, and each result below states where it ends.

## Depth and coverage

A proof about one allocator page covers any number of releases by any
number of threads. A test of a whole application follows one release from
a closing document to a page returned to the operating system. The first
has depth, the second coverage; neither replaces the other.

| Property | What establishes it | Where the argument ends |
|---|---|---|
| An operation returns a value or an error | `OperationResult` constructs one alternative and exposes only that one | the caller decides how to answer the error |
| A control can disappear during an event | the call-out primitive tracks the caller's lifetime; the hostile handler suite exercises the tree | overrides and notifications no test reaches need review |
| A posted operation has one outcome | atomic transitions, model-checked under RC11 and IMM with cancellation | the host answers a requested wake |
| A block has one owner | an inductive proof of the page invariant over the modeled steps | the mapping from source to steps, and the queues around the page |
| A rotation has a stated maximum error | exact rational arithmetic bounds approximation and rounding over a stated domain | the compiler and floating-point environment preserve the assumed arithmetic |
| A restricted program omits a service | the configuration fixes the inputs; a symbol check inspects the linked program | another program, a plug-in or other link options must be inspected again |

## A handler that destroys its caller

A button that closes its own window destroys the window during the outward
call; on the way back the event dispatch, the input handler and the native
host each have work left.

**Design.** In {src}`include/gui_forms/event/call_out/call_out.hpp` the
caller names a component, a window or both, and a lifetime record outside
the object answers whether the caller's storage survived. Disposal of a
component still in storage is a separate query. A tail call needs no record,
because the caller touches nothing of itself afterwards.

**Coverage.** {src}`tools/check_call_outs.py` reads the virtual handler
names from the control declarations, so a control added later is covered
without a hand-kept list. It fails a direct invocation that bypasses the
call-out and checks the statement after a tail call. In the other
direction, {src}`tools/check_native_boundaries.py` finds native entries (a
Windows window procedure, an AppKit delegate method, a function registered
with GLib) and requires each to fail fast, and
{src}`tools/check_exception_edges.py` traces the routes, function pointers
included, by which an exception can reach an interface.

**Observation.** The [hostile handler suite][hostile] starts each case with
a fresh window and, from inside a notification, clears or replaces a
collection, detaches a control, drops the last owning reference or destroys
the window. After the input completes it checks focus, capture, indices,
layout, paint and the semantic tree; focus left on a detached control fails
the case. The suite also lists events its script never raised, which is
where the tests of an added control start. A custom control that adds a route into
application code needs a review of that route.

## Work lost between two threads

A queue can be intact and still strand an item: the producer believes a
wake is pending, the consumer believes it took the last item, and neither
asks for another turn. The GUI.Forms dispatcher ties publication to a wake
flag. A producer publishes its item, then exchanges the flag for 1 and
asks the host for a wake only if the old value was 0. The consumer
exchanges the flag for 0 before it takes the queue. An exchange, unlike a
plain store, reads the value the preceding operations left and joins their
order, so a publication is either taken by this turn or followed by another
wake request. A pending item becomes running or cancelled by one
compare-exchange; only the winner decides its fate.

The model in {src}`proofs/genmc/gui_forms_dispatch_post.c` checks these
interactions under RC11 and IMM. Its broken variants include a consumer
that clears the flag with a store; the model checker must find each
failure, which shows the experiment can tell the design from its
alternative. The model bounds the number of operations and assumes the host
answers a wake. A UI thread blocked by application code is outside it
([GUI.Forms threading](threading.md)).

## Storage with one owner per block

Every block on an [allocator](reliability-memory.md) page is in exactly one
state:

| Held by a client | Free to the owner | Returned remotely | Meaning |
|:---:|:---:|:---:|---|
| ● | | | the application owns the block |
| | ● | | the page owner can allocate it |
| | | ● | another thread has returned it |

The allocator stores the last two as bitmaps; the first is their absence.
The page also keeps a live count and a summary of words with free space.
The [page deduction][page] starts from a freshly made page and shows that taking a
block, returning it locally, returning it remotely and collecting remote
returns each preserve the partition, the summary and the count. A
relationship every step preserves holds after any number of steps, so the
proof chooses no bound.

The premises: a client releases a block it owns once, the page owner has
the specified exclusive writes, the queue and abandoned-page protocols keep
their contracts, and the marked steps are atomic. The deduction matches the
writes it finds in the source to the steps; the memory ordering that
justifies treating them as atomic is a separate review. A scheduler test of
the compiled allocator forces switches at the step boundaries, explores
every ordering of bounded scenarios and must detect deliberately broken
protocols, so a translation error between proof and code shows even when
the proof is sound.

## Other exhaustive results

| Result | Form of the argument |
|---|---|
| [Small Fourier kernels][walk] | the generator reads the accesses back from the emitted kernels, accounts for vector width, and checks each output element is written once; a static assertion ties the lane width to the compile policy |
| [Half-turn rotation][half] | an interval certificate encloses exact values and operation errors; one interval stands for many inputs ([Reproducible floating point](reliability-math.md)) |
| Window lifecycle | a declaration enumerates states, calls and refusal precedence; the generator derives predicates and test sequences ([State and lifecycle](reliability-state.md)) |

## Following the evidence in a checkout

[Check a build](reliability-evidence.md) covers the configuration and the
binary. [STXC rules](reliability-stxc.md) assign each obligation to the
compiler, a CI gate, a test, a proof or a review. A behavioral declaration
leads through its header annotations, predicates, generated tests and proof
obligations in {src}`tools/ic/project.toml`. A proof record names its
declaration and source files and keeps their hashes: a change to any input
withdraws the record's credit, however plausible
the argument still looks, and regenerating the record restores it. Regenerate it for the revision you ship.

[hostile]: https://github.com/malkuth-software/gui_forms_tests/blob/f66f42f424576d1c62c114d2b4337c2b883d7590/tests/hostile_handlers/hostile_handlers_tests.cpp
[page]: https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/proofs/ic/allocator.obligations.json
[walk]: https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/tools/fft/gen_walk_small.py
[half]: https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/proofs/half_turn/PROOF.md
