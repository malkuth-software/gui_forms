(reliability)=
# Reliability by design

A trading terminal, a desktop browser and an engine room console have
very different obligations to the people who use them. There is little
reason, though, for the browser to have a less dependable allocator
than the console. Or for a calculation to change its last digit when
the terminal moves to a different processor.

GUI.Forms brings a discipline more familiar in flight software to the
ordinary desktop. It begins with a question about the design of the
program itself. **If two parts of a program must always agree, why
give them the freedom to disagree?**

Consider a function that can succeed or fail. Give it a value, an
error and a flag to say which to read, and the author of every return
statement has to keep three things in agreement. Give it a choice
between a value and an error, and the choice itself tells the caller
which one is present. A whole class of mistakes disappears from every
function that uses the type.

GUI.Forms applies that idea at the scale of a graphical system.
It extends from the way a programmer writes C++ to the way two
threads share memory. It reaches as far as the composition of the
executable. If a dedicated display must never accept a command from
an automation client, the display can be built without the service
that would receive it.

## What an application can depend on

1. **A failure has a defined outcome.** An operation that can be
   refused gives its caller a way to handle the refusal. An exception
   stops at the interface to a foreign caller. Where continued execution
   would have no defined meaning, GUI.Forms records the failure and
   stops the process. See [Error handling](reliability-errors.md).
2. **The allocator keeps custody of its own records.** A stray write
   into a released block cannot forge a link to the next free block.
   The allocator validates a release from records it keeps separately,
   even in a production build.
   See [Memory and the allocator](reliability-memory.md).
3. **A handler sees a completed change.** It can undo the change,
   replace its source or close the window. The caller can determine
   whether the object it would return to still exists.
   See [State and lifecycle](reliability-state.md).
4. **A change of host preserves the rules.** The toolkit takes its
   [thread and lock policies](reliability-threads.md), its text
   engine and its arithmetic with it. For the operations covered by
   the [floating-point contract](reliability-math.md), agreement
   extends to the bits of the result.
5. **The design can be examined in the program that ships.**
   Declarations describe the permitted operations. Tests exercise
   their consequences. For selected properties a proof covers every
   case within its assumptions. Inspection of the linked program
   establishes which services it actually imports.
   See [Why trust GUI.Forms?](why-trust-gui-forms.md).

## A language, a library and a toolkit

A graphical interface has to be unusually free to change. An application
can construct an entire form from a document, replace a branch of it
during an event and let another program operate it while it runs.
The more freedom the application has, the more valuable it becomes to
settle the rules of ownership, conversion and failure once.

**STXC** is the dialect of C++20 in which GUI.Forms and STXlib are
written. It draws on [coding standards](reliability-stxc-standards.md)
including the Joint Strike Fighter air vehicle rules, MISRA, AUTOSAR
and CERT. Its most useful restrictions often take the form of a
better interface. A string can lend a view of its characters. A
temporary string cannot lend a view that would survive the statement
that created it. The compiler knows the difference.

**STXlib** supplies the types and services that make those rules
practical. Its `OperationResult` is the choice between a value and
an error described above. Its owners and views distinguish keeping
storage alive from having permission to read it. A view carries
the extent of the region it describes. In a checked build a borrow
can also identify the version of its owner. This catches a subtle
error in which the bytes are still accessible but the collection
they once described has changed shape.

**GUI.Forms** gives the application the same precision in a dynamic
interface. A binding can discover the type of a property at run time.
A C++ programmer who already knows the type can ask for a conversion
directly. Both use [`as_type`](properties.md#types-and-conversions-as_type).
A supported widening conversion returns its value directly. A request
whose validity depends on the data can return an empty result.
A form loaded from a file and a form built in C++ agree on what a
conversion means.

The same division of responsibility governs an object's entire life.
[Reliability in a windowing toolkit](windowing-reliability.md) follows
it through a working interface, from the declaration of a property
to the destruction of its window.

## The STXlib membrane

A conventional port of a native toolkit may inherit a new allocator,
thread stack, math library and set of file operations each time it
acquires a new host. Even a small difference in rounding can become
visible when a curve crosses a pixel boundary.

GUI.Forms ports the parts that have to be native. It carries the
rest with it. In the figure, follow the two routes from the toolkit
to the operating system.

```{figure} ../_static/stxlib_shield.svg
:alt: Your program at the top reaches GUI.Forms through gated interfaces. GUI.Forms sits inside STXlib, which wraps it on both sides and underneath and stands between it and the host's C library and operating system. A separate column shows the platform hosts, which call the windowing system directly behind fail-fast gates.
:width: 100%

STXlib wraps GUI.Forms and stands between it and the host's C library and
operating system. Windowing, input and accessibility go through the platform
hosts, behind fail-fast gates.
```

The platform hosts speak directly to the window system, input devices
and accessibility services. The project [inventories native entry
points][native] so that a callback into C++ has a defined failure
policy. The much larger body of portable code uses [STXlib](built-on-stxlib.md)
for memory, threads, synchronization, files, I/O, text and mathematics.
Its [public types](membrane-string.md) let an application continue to
use familiar C++ strings, paths and containers.

### The economy of a good representation

Keeping a second set of records for safety would be expensive in a
memory allocator. STXlib uses the records that make allocation fast
to establish whether a release is valid.

Its allocator, `stx_minmallocpp`, retains the thread heaps and size
classes of mimalloc. On a small-object page, two maps record blocks
available to the owner and blocks returned by other threads. One
machine word can describe 64 candidates for allocation. The position
of a single bit also identifies the block whose release is in question.
Neither operation needs to follow a pointer through the contents of
a former object. This protects the allocator's records from a stray
write into that object. Application data in reused storage can still
be damaged by such a write.

The [I/O system](bounded-io.md) makes a similar bargain. A producer
reserves room for a message and writes it where the transport will
find it. Several producers can prepare messages concurrently. A single
write can carry several messages in order. A slow reader eventually
occupies all the available space, at which point the next producer
can defer its work. **The space reserved for the transfer is also
the limit on how far ahead the producers can run.**

In both designs, a natural limit on the operation makes the common
case simpler. The same principle appears in the [generation of
numerical kernels](fourier.md), where knowing the shape of a transform
in advance lets the generator determine both the order of the work
and the bounds of every access in a small kernel.

## What changes when you link an application

The distinction between the toolkit and the program that uses it
matters most when they share an address space. An application can
bring its own runtime and allocator. GUI.Forms still needs to know
where each of its objects will be released.

| Storage | Who supplies it |
|---|---|
| Components, windows and shared objects created through the library | GUI.Forms routes allocation and release through STXlib. The shared control block retains the allocator. |
| Standard C++ containers and strings inside the C ABI library | The module uses a local replacement for `operator new`. On macOS this requires a statically linked C++ runtime to keep the replacement local. |
| Ordinary C++ allocations in a statically linked application | The application keeps its allocator unless it opts in with `gui_forms_use_library_allocator`. GUI.Forms' own programs opt in. |
| Allocations under a memory sanitizer | The toolchain retains the allocation paths it needs to observe. |
| C allocations, including those in image codecs | The program retains its `malloc` family. |

The [allocation interfaces][allocation] keep the decision with the
owner. For example, a C caller releases a handle through the library
even if the program and the library use different heaps.

### Which parts of the host can affect the program?

For selected components STXlib examines the compiled object and
compares every external reference with a list of permitted imports.
The POSIX allocator's [list][imports] is small enough to read in
one sitting. It covers virtual memory, scheduling, thread-local
storage, system configuration and termination. On Arm64 Linux and
FreeBSD, even the atomic helpers that the compiler can insert are
[supplied and verified][atomics] by STXlib.

The distribution build links a pinned C++ library into the programs
and C ABI module it ships. Its [import policy][system] limits the
remaining dependencies to system libraries. [Build hardening][hardening]
adds stack protection and, where the target supports them, fortified
library operations, x86 control-flow enforcement, Arm pointer
authentication and branch protection, Windows Control Flow Guard
or read-only relocations on Linux.

## One toolkit, different operating conditions

A browser may welcome a change of locale or theme at startup. A
dedicated console may have to present exactly the same controls
after every restart. Both inherit the same rules for memory, events
and arithmetic. The console can go further by excluding selected
sources of input when the program is built. It can independently
reserve a [fixed region of memory](../dev/strict_forms.md).

[Checking a build](reliability-evidence.md) describes what the
high-integrity option removes, what remains available by explicit
request and how to tell the difference in a finished program.

An application still determines what a reading means, which actions
a user may take and what should happen if the display goes away.
[High-integrity software engineering](../dev/assurance.md) describes
the language restrictions, dependency structure and resource limits
that govern the implementation.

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

[native]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/tools/check_native_boundaries.py
[allocation]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/include/gui_forms/allocation/library_memory/library_memory.hpp
[imports]: https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/tools/object_surface/stx_minmallocpp.toml
[atomics]: https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/tools/check_outline_atomics.py
[system]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/cmake/CheckSystemImports.cmake
[hardening]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/cmake/Hardening.cmake
