(reliability)=
# Reliability by design

A GUI.Forms function that can fail returns one object holding either its
value or its error. A record with a value, an error and a success flag
would let every return statement set the three out of agreement; the
alternative type cannot express the disagreement. The same rule runs
through the toolkit: a fact several parts depend on is stored once, and
states that exclude each other are alternatives of one type. Windows Forms
relies on the CLR for memory safety, failure and arithmetic, so a program's
behavior follows the runtime installed on each machine. GUI.Forms carries
its runtime, STXlib, into the program: allocator, threads, locks, files,
I/O, text and mathematics are the same code on every host, and only
windowing, input and accessibility are native.

## What an application can depend on

| Guarantee | What it means | Home |
|---|---|---|
| A failure has one outcome | a refusal is a result (`gf_status`, `OperationResult`); an exception stops at a declared edge; a defect records a report and stops the process | [GUI.Forms error handling](reliability-errors.md) |
| The allocator keeps its own records | releases are validated against bitmaps outside the block, in every build; a stray write into a freed block cannot forge a free-list link | [Memory and the allocator](reliability-memory.md) |
| A handler sees a completed change | a control commits its state before it notifies; the caller learns whether it survived the call | [State and lifecycle](reliability-state.md) |
| A reference means what it meant | weak references, checked borrows and generation-checked handles each say when they stop designating their object | [Ownership, borrowing and reclamation](ownership.md) |
| Threads follow one policy on every host | STXlib threads, waits and locks; one UI thread per window; posted work with fixed bounds | [STXlib threads](reliability-threads.md), [GUI.Forms threading](threading.md) |
| The same inputs draw the same bits | STXlib's elementary functions, no contraction, no fast-math | [Reproducible floating point](reliability-math.md) |
| The shipped program can be inspected | declarations, tests, model checks and symbol checks of the linked binary | [GUI.Forms evidence](why-trust-gui-forms.md) |

## A language, a library and a toolkit

**STXC** is the C++20 subset GUI.Forms and STXlib are written in. It takes
rules from the [published coding standards](reliability-stxc-standards.md)
(JSF AV, MISRA, AUTOSAR, CERT) and expresses many of them as interfaces: a
string lends a view of its characters, and a temporary string's `view()`
does not compile. [STXC rules](reliability-stxc.md) lists every rule with
what enforces it.

**STXlib** supplies the types those rules need. `OperationResult` is the
value-or-error choice. Owners and views separate keeping storage alive from
permission to read it; a view carries its extent, and in a checked build a
borrow carries its owner's generation, so a reordered collection is caught
while its bytes are still mapped.

**GUI.Forms** applies the same rules to a dynamic interface. A binding that
discovers a property's type at run time and C++ code that knows the type
both convert through [`as_type`](properties.md#types-and-conversions-as_type):
a widening conversion returns its value, a conversion the data decides
returns an empty result, and a form loaded from a file converts exactly as
one built in C++. [Reliability in a windowing toolkit](windowing-reliability.md)
follows these rules through a working interface.

## The STXlib membrane

In the figure, follow the two routes from GUI.Forms to the operating
system: portable code goes through STXlib, and the platform hosts call the
window system directly behind fail-fast gates.

```{figure} ../_static/stxlib_shield.svg
:alt: Your program at the top reaches GUI.Forms through gated interfaces. GUI.Forms sits inside STXlib, which wraps it on both sides and underneath and stands between it and the host's C library and operating system. A separate column shows the platform hosts, which call the windowing system directly behind fail-fast gates.
:width: 100%

STXlib wraps GUI.Forms and stands between it and the host's C library and
operating system. Windowing, input and accessibility go through the platform
hosts, behind fail-fast gates.
```

| Service | Supplied by |
|---|---|
| Window system, input devices, accessibility | the platform host, through native entries that {src}`tools/check_native_boundaries.py` requires to fail fast |
| Memory, threads, synchronization, files, I/O, text, mathematics | [STXlib](built-on-stxlib.md), the same code on every host |
| Public types in GUI.Forms signatures | standard C++ types, reflected by the membrane ([The membrane](membrane-string.md)) |

The allocator `stx_minmallocpp` keeps mimalloc's thread heaps and size
classes and records each small block in two bitmaps outside the page: one
for blocks free to the page owner, one for blocks other threads returned.
One 64-bit word describes 64 blocks, and a block's position names the bits
a release must check, so neither allocation nor validation reads a former
object's contents. The [STXlib I/O loop](bounded-io.md) allocates every
stream's window and send lanes when it is created; a slow reader fills
them, and the next producer gets `would_block` instead of a larger buffer.

## Linking an application

An application can bring its own allocator. GUI.Forms decides where each of
its own objects is released.

| Storage | Who supplies it |
|---|---|
| Components, windows and shared objects created through the library | STXlib, through GUI.Forms' allocation routes; the shared control block keeps the allocator |
| Standard containers and strings inside the C ABI library | a module-local `operator new`; on macOS this needs the statically linked C++ runtime |
| Ordinary C++ allocations in a statically linked application | the application's allocator, unless it calls `gui_forms_use_library_allocator`; GUI.Forms' own programs do |
| Allocations in a sanitized build | the host allocator, which the sanitizers intercept |
| C allocations, including image codecs | the program's `malloc` family |

{src}`include/gui_forms/allocation/library_memory/library_memory.hpp`
states the routes. A C caller releases a handle through the C ABI, so the
release reaches the heap that allocated it whatever heap the program uses.

## What the host can supply

| Check | What it enforces |
|---|---|
| STXlib's object-surface check | each listed STXlib component calls only the host functions on its list; the [POSIX allocator's list][imports] covers virtual memory, scheduling, thread-local storage, system configuration and termination |
| STXlib's [outline-atomics check][atomics] | on Linux and FreeBSD arm64, the atomic helpers the compiler inserts come from STXlib, not the toolchain runtime |
| {src}`cmake/CheckSystemImports.cmake` | shipped programs and the C ABI library import system libraries only: no first-party library, C++ runtime or Microsoft C runtime DLL |
| {src}`cmake/Hardening.cmake` | stack protection, control-flow protection and read-only relocations per target ([Check a build](reliability-evidence.md#compiler-and-linker-protection)) |

## Desktop programs and dedicated displays

A desktop program takes its locale and theme from its launch environment
and offers automation. A dedicated display presents the same controls after
every restart. Both use the same memory, event and arithmetic rules. The
display can also be configured with `GUI_FORMS_HIGH_INTEGRITY`, which
compiles out every input the program does not ask for, and can serve all
allocation from a [fixed region](../dev/strict_forms.md).
[Check a build](reliability-evidence.md) lists what the configuration
removes and how to verify it in the linked program.
[High-integrity software engineering](../dev/assurance.md) describes the
rule kinds, the layer order and the verification methods. What a reading
means, which actions a user may take and what happens when the display
fails remain the application's decisions.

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

[imports]: https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/tools/object_surface/stx_minmallocpp.toml
[atomics]: https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/tools/check_outline_atomics.py
