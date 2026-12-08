# GUI.Forms bounded memory

JSF AV Rule 206 forbids allocation and deallocation after initialization.
GUI.Forms bounds memory instead: a high-integrity build serves every
allocation from one block of fixed size, each allocation takes a bounded
number of steps, and a measurement build lists every allocation made after
start-up. A normal build allocates after start-up, as a Windows Forms
program does when it creates a control or grows a list. This page names the
build switches and what each enforces. [Memory and the allocator](../user/reliability-memory)
describes the allocator itself.

## One fixed block

A build configured with `GUI_FORMS_HIGH_INTEGRITY=ON` and
`GUI_FORMS_HIGH_INTEGRITY_MEMORY` (`cmake/HighIntegrity.cmake`) serves every
allocation from one block of `GUI_FORMS_HIGH_INTEGRITY_MEMORY_BYTES`
(256 MiB by default), over STXlib's fixed-region backend. The allocator
refuses once the block is full. The option's value says where the block
lives:

| Value | Block |
|---|---|
| `OFF` | no block: the host's address space |
| `static` | in the program image |
| `main` | in `main`'s frame, handed over with `stxlib::give_fixed_region` before the first allocation |
| `reserved` | one host reservation at start-up, never another |

`static` and `main` need STXlib's compact regions, which 64-bit hosts lack,
so 64-bit builds use `reserved`. The configure refuses
`GUI_FORMS_HIGH_INTEGRITY_MEMORY` without `GUI_FORMS_HIGH_INTEGRITY`.
`cmake/CheckObjectSurface.cmake` reads the high-integrity configuration's
binaries and fails on any forbidden symbol they define or import.

## Bounded time

STXlib's allocator files free runs in a two-level segregated index (TLSF),
so each allocation and release takes a fixed number of steps, whatever the
heap's state.

## The measurement

A build configured with `GUI_FORMS_ALLOCATION_SITES=ON` counts every library
allocation and its bytes from the start, keeps the peak of live library
bytes, and records the call site, with a stack trace, of every library
allocation made after `initialization_finished()`
({src}`include/gui_forms/allocation/allocation_sites/allocation_sites.hpp`).
`Application::run` calls `initialization_finished()` when its first window is
ready; a program that runs a window through a host's own run
(`host::run_macos` and its kin) calls it once its first window shows.
`write_allocation_report` writes the sites, most frequent first, with their
counts and bytes, then the peak, to standard error, and the measurement
build also writes the report when the process exits. In any other build
`initialization_finished` only marks the moment and the report is empty.

The site list shows where a program allocates after start-up. The peak
sizes the fixed block.

## Running out

When the interface's own structures cannot get memory, `fail_fast` reports
the site and a stack and stops the program. A content allocation fails with
its named failure ([When something goes wrong](../user/reliability-errors)).

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| Cap the program's memory | the CLR's GC heap hard limit (`GCHeapHardLimit`) | one fixed block (`GUI_FORMS_HIGH_INTEGRITY_MEMORY`) |
| Find allocations after start-up | a memory profiler | `GUI_FORMS_ALLOCATION_SITES` and `write_allocation_report` |
| Bounded allocation time | none: a GC pause has no fixed bound | TLSF: a fixed number of steps per call |
| Out of memory | `OutOfMemoryException` | `fail_fast` for the interface's structures; a named failure for content |
