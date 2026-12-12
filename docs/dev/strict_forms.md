# GUI.Forms bounded memory

Use a fixed region when you need to cap the memory available to the
STXlib allocator. GUI.Forms can still allocate and release objects as
the user opens windows, adds rows or changes text.

## One fixed block

Set both options in a fresh build directory. For example, on a 64-bit host
with a configured toolchain, reserve 256 MiB at startup.

```sh
cmake -S . -B build/bounded -DGUI_FORMS_HIGH_INTEGRITY=ON \
  -DGUI_FORMS_HIGH_INTEGRITY_MEMORY=reserved \
  -DGUI_FORMS_HIGH_INTEGRITY_MEMORY_BYTES=268435456
```

`GUI_FORMS_HIGH_INTEGRITY` restricts which services the program can use.
The separate `GUI_FORMS_HIGH_INTEGRITY_MEMORY` option selects storage.
It defaults to `OFF`. If you enable a fixed region without high-integrity
mode, {src}`cmake/HighIntegrity.cmake` rejects the configuration.

| Value | Block |
|---|---|
| `OFF` | no block: the host's address space |
| `static` | in the program image |
| `main` | in `main`'s frame, handed over with `stxlib::give_fixed_region` before the first allocation |
| `reserved` | one host reservation at start-up, never another |

`static` and `main` need STXlib's compact regions, which 64-bit hosts lack,
so 64-bit builds use `reserved`.

The limit applies to allocations routed through STXlib. Account separately
for memory that the host and other libraries allocate.

## Allocation time

STXlib uses a two-level segregated index to find free runs of slices.
The index bounds the search work. Time spent waiting for another thread
or a host call also contributes to the duration of an allocation.

## Measure a workload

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

The site list shows where a program allocates after start-up. Use the peak as a starting point. Retest with the chosen cap, including
large documents and several open windows.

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
