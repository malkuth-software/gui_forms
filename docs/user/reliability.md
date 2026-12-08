(reliability)=
# Reliability by design

GUI.Forms is built to glitch less, fail less, and, when an error does
happen, not take the rest of the program with it. There is no separate
high-integrity edition: one toolkit, with one build option that compiles
out whatever could read outside input unasked.

This section explains how. Each page takes one way that interface
software usually goes wrong, says how the common approach handles it and
where that breaks in practice, then shows what GUI.Forms and STXlib, its
interfacing library, do instead, why that holds, and where to check it in
the code, the tests and the proofs. Where something is proved, the page
names what the proof assumes; where it is only tested, the page says so.
None of it is a certification, or a formal proof of the whole toolkit.

## What you get, in order of importance

1. **A failure stops where it happens.** An error inside GUI.Forms, inside
   your handler or inside the operating system's callback never unwinds
   through code that was not written for it, and never leaves a window
   half-changed and running. An expected failure comes back as a value; a
   defect ends the process at once with a record of what happened and
   where. See [GUI.Forms error handling](reliability-errors).
2. **A memory error in the program cannot corrupt the allocator.**
   STXlib's allocator keeps all of its bookkeeping outside the memory it
   hands out, checks every release in every build, and refuses a bad one
   without touching the address. Its page protocol is proved, relative to
   stated premises, for any number of threads. See [Memory and the allocator](reliability-memory).
3. **Handlers cannot pull the floor out.** A control finishes its state
   change before it tells your code, so a handler that clears the list,
   detaches the control or destroys the window leaves a consistent
   program. A test does exactly that to every stock control, in the
   sanitizer build. See [State and lifecycle](reliability-state).
4. **The same behavior on every host.** Threads get the same stack and
   the same lock rules on every platform, and the math gives the same bits
   on every processor and compiler, so neither changes with the machine a
   program happens to run on. See [Threads](reliability-threads) and
   [Reproducible floating point](reliability-math).
5. **Claims you can check.** Sanitizer runs that fail on any report, tests
   that try every ordering of the allocator's steps, proofs that list their
   premises, checks on the compiled objects, and a build that leaves out
   whatever could read outside input unasked. See
   [GUI.Forms evidence](reliability-evidence). The rules the code is held to,
   and what enforces each, are in [STXC rules](reliability-stxc).

## The shield

```{figure} ../_static/stxlib_shield.svg
:alt: Your program at the top reaches GUI.Forms through gated interfaces. GUI.Forms sits inside STXlib, which wraps it on both sides and underneath and stands between it and the host's C library and operating system. A separate column shows the platform hosts, which call the windowing system directly behind fail-fast gates.
:width: 100%

STXlib wraps GUI.Forms and stands between it and the host's C library and
operating system. Windowing, input and accessibility go through the platform
hosts, behind fail-fast gates.
```

A Windows Forms application takes its threads, its math and its native
calls from the .NET runtime and the operating system under it; .NET's
`Math.Sin`, for example, calls the C runtime, and its documentation says the
result may differ between operating systems and architectures. Native
toolkits such as Qt and GTK sit the same way on the machine's C library
allocator, threads, math library and C++ runtime. Each of those makes its
own choices about accuracy, limits and what to do with a mistake, and the
choices differ between glibc, musl, macOS and Windows.

GUI.Forms treats every interface outside itself as foreign, and STXlib
owns what can be owned. That has four consequences.

**What the code can reach is listed and checked.** Only STXlib's interface
modules may call the operating system. For the components that matter
most, a check reads the compiled objects and fails on any undefined symbol
outside a short list, each entry with its reason (STXlib
`tools/check_object_surface.py`). The allocator's list on POSIX hosts is
ten entries long: `mmap`, `mprotect`, `munmap`, `sched_yield`, `sysconf`,
three `pthread` key calls, `abort` and the thread-local access routine.
Where the compiler would call its runtime's helpers for atomic operations
(64-bit Arm Linux and FreeBSD), STXlib defines all 100 of them itself, and
a check confirms that the linked programs use STXlib's.

**Programs do not depend on the machine's C++ library.** Each shipped
program, and the C ABI library, is one module that imports only the
operating system's libraries ({src}`cmake/CheckSystemImports.cmake`
refuses anything else). The C++ library is a pinned copy linked in, so an
update on the machine cannot change its behavior. The shipped libraries are
compiled hardened ({src}`cmake/Hardening.cmake`, `GUI_FORMS_HARDENING`):
stack canaries, `_FORTIFY_SOURCE=2`, CET on x86-64, PAC and BTI on Linux
arm64, Control Flow Guard on Windows, and full RELRO on Linux.

**Errors stop at gates.** At the C ABI, at every entry from the operating
system and at every call into your code, a failure crosses as a record
GUI.Forms owns, never as an unwinding exception.

**Behavior is the same on every host.** Text is shaped and drawn by one
engine; threads, locks, files and math come from STXlib; promised
floating-point results are compared bit for bit across hosts and processor
tiers.

### What the shield does not cover

Two routes do not pass through STXlib, and the figure shows both.

- **The platform hosts** call the windowing system, input and
  accessibility interfaces directly, since that is their job. Every
  callback the system makes into GUI.Forms enters through a fail-fast gate,
  and {src}`tools/check_native_boundaries.py` keeps that true for every
  native entry point.
- **The C++ standard library** provides GUI.Forms' containers, strings
  and file paths (`std::filesystem::path`). It is the pinned copy, so its
  behavior does not depend on the machine. Where its allocations end up depends on the route:
  - The C ABI library replaces operator new with STXlib's allocator inside
    its own module, so its containers and strings get the allocator's
    checks described on the memory page. On macOS it does so only when the
    C++ runtime is linked statically, since otherwise the replacement would
    apply to the whole process.
  - GUI.Forms' own types always come from STXlib's allocator.
  - A program that links GUI.Forms statically keeps its own operator new
    unless it opts in with `gui_forms_use_library_allocator`. GUI.Forms'
    own programs opt in.
  - A sanitizer build keeps the toolchain's operator new, so the sanitizer
    sees every allocation.
  - The `malloc` family, which C code such as the image codecs uses, is
    never replaced.

## The pages

```{toctree}
:maxdepth: 1

reliability-errors
reliability-memory
reliability-state
reliability-threads
reliability-math
reliability-evidence
reliability-stxc
reliability-stxc-standards
```
