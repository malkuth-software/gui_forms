(reliability)=
# Reliability by design

A trading terminal, a desktop browser and an engine-room console make different
promises to their users, and none of them is better served by an allocator that a
stray write can corrupt, or by a calculation whose last digit changes on another
processor. GUI.Forms builds a desktop toolkit to the discipline of flight software:
every operation has a defined outcome, every resource a stated bound, and every
property below is enforced by the build or checked in the shipped program. A
Windows Forms, Qt or GTK application gets these guarantees from its own code, if at
all. A GUI.Forms application starts with them.

## Failures with a defined outcome

An operation that can be refused returns its refusal as a value: STXlib's
`OperationResult` holds a value or an error, never both, so no caller reads a
result that a failure left half-written. An exception stops at the interface to a
foreign caller: the C ABI, an operating-system callback or a thread entry. Where continuing would have no defined
meaning, GUI.Forms records the failure with its logical stack and stops the
process. A Windows Forms handler's unhandled exception lands in
`Application.ThreadException` with the window in whatever state it reached; here
the outcome is decided by the operation that failed.
[Error handling](reliability-errors.md) gives the policy at each boundary.

## An allocator that keeps its own records

STXlib's allocator, `stx_minmallocpp`, extends mimalloc's thread heaps and size
classes. Where mimalloc and glibc keep a free list inside freed blocks, it records each small page's free blocks in two bitmaps outside the page,
one for the owner and one for releases by other threads. One machine word
describes 64 blocks, and the position of a bit names the block. A release is
validated against those records, in production builds too, without reading
through the address. A stray write into a freed object can still damage
application data, but it cannot forge the allocator's next allocation, because
there is no link in the object to forge.
[Memory and the allocator](reliability-memory.md) gives the invariant and its
proof.

## Handlers see a finished change

A control commits the change an event describes before it notifies, so a
handler reads a consistent control and may undo the change, replace its source
or close the window. Every call into application code (events, overridable
methods, layout, painting, C callbacks) is a point at which ownership may change,
and a caller that continues afterwards learns from a small lifetime record whether
it survived, without touching its former storage. Closing a document from its own
Close button is the ordinary case, not a crash. [State and
lifecycle](reliability-state.md) describes the rules, and [Reliability in a
windowing toolkit](windowing-reliability.md) follows them through a working
interface.

## The same rules on every host

A conventional native toolkit inherits a new allocator, thread stack, math
library and file layer with each host it is ported to, and a difference in the
last rounding bit becomes visible where a curve crosses a pixel. GUI.Forms ports
only what must be native and carries the rest.

```{figure} ../_static/stxlib_shield.svg
:alt: Your program at the top reaches GUI.Forms through gated interfaces. GUI.Forms sits inside STXlib, which wraps it on both sides and underneath and stands between it and the host's C library and operating system. A separate column shows the platform hosts, which call the windowing system directly behind fail-fast gates.
:width: 100%

STXlib wraps GUI.Forms and stands between it and the host's C library and
operating system. Windowing, input and accessibility go through the platform
hosts, behind fail-fast gates.
```

The platform hosts speak to the window system, input devices and accessibility
services, and every native entry point is inventoried so that a callback into C++
has a defined failure policy. Everything else goes through [STXlib](built-on-stxlib.md):
memory, threads, synchronization, files, I/O, text and mathematics. Its
[thread and lock policies](reliability-threads.md) are the same on every host, and
for the operations its [floating-point contract](reliability-math.md) covers,
results agree to the bit: STXlib's mathematics built on Linux for macOS gives the
Linux build's results on a Mac.

## I/O that never makes the program allocate

STXlib's [I/O loop](bounded-io.md) allocates all of its memory when it is created:
a table of streams, one receive window per stream and a fixed set of send lanes.
A producer claims a lane with one compare-exchange and encodes its message in
place, where the transport sends it from; one gathered write carries up to 16
messages in order. A slow or stalled reader fills that memory and then the next
send defers. The program does not grow. Qt's `QAbstractSocket` buffers without
limit unless the program sets one, and .NET's `System.IO.Pipelines` pauses the
writer's flush at byte thresholds, which bound flushing, not memory.

The loop does this without costing latency. On an Apple M4 Mac mini (Apple clang,
`-O3`, STXlib's `stxlib_io_bench`, a 200-byte request and a 1,024-byte reply over a
local socket, 20,000 round trips, the machine under a load of about 10, median of
three runs), a round trip takes 3.75 µs at p50 and 10.9 µs at p99, against
2.1 µs and 13.3 µs for a pair of blocking pipes on dedicated threads. It does so
with one wakeup per hundred messages, where the blocking pipe takes one per
message. GUI.Forms serves MCP and its hosted-content channels on this loop.

## A program whose dependencies are checked

STXlib checks selected compiled objects against a list of the external symbols
they may import. The POSIX allocator's list is short enough to read in one
sitting: virtual memory, scheduling, thread-local storage, system configuration
and termination. On arm64 Linux and FreeBSD, even the atomic helpers a compiler
can insert are supplied and verified by STXlib. The distribution links a pinned
C++ library into every program and the C ABI module, and its import policy
leaves only system libraries. Every first-party library and program is built with
a stack protector, CET on x86-64 or PAC and BTI on arm64 Linux, Control Flow
Guard on Windows and full RELRO on Linux.

## Built for where it runs

A browser welcomes a locale or theme change at startup; a dedicated console
presents exactly the same controls after every restart. Both get the same rules
for memory, events and arithmetic. The console goes further with the
high-integrity build, which removes automatic requests for a user locale or
theme, external drops, frame capture, automation and audio from the program, and
with a [fixed memory region](../dev/strict_forms.md) the allocator serves from.
[Check a build](reliability-evidence.md) shows how to tell, in a finished program,
what was removed.

## Checked, not only tested

Declarations describe each interface's permitted operations and its refusals,
generated tests exercise them, model checks cover the concurrent publication of
pixels and the allocator, and a proof establishes the allocator page invariant
over unboundedly many operations. [GUI.Forms evidence](why-trust-gui-forms.md)
gives each result with its scope, and [High-integrity software
engineering](../dev/assurance.md) describes the practice behind them.

## Linking an application

GUI.Forms and the program that uses it share an address space, so GUI.Forms has
to know where each of its objects is released.

| Storage | Who supplies it |
|---|---|
| Components, windows and shared objects created through the library | GUI.Forms, through STXlib; the shared control block keeps the allocator |
| C++ containers and strings inside the C ABI library | the module's own `operator new`, kept local; on macOS that needs the statically linked C++ runtime |
| Ordinary C++ allocations in a statically linked application | the application's allocator, unless it calls `gui_forms_use_library_allocator`; GUI.Forms' own programs do |
| Allocations under a memory sanitizer | the sanitizer's allocator, which it needs to observe them |
| C allocations, image codecs included | the program's `malloc` family |

A C caller releases a handle through the library, even when the program and the
library use different heaps.

## Further reading

```{toctree}
:maxdepth: 1

windowing-reliability
why-trust-gui-forms
reliability-errors
reliability-memory
ownership
reliability-state
reliability-threads
reliability-math
fourier
reliability-evidence
bounded-io
design-comparison
```
