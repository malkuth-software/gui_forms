# Run the C ABI conformance kit

The conformance kit checks that the GUI.Forms C ABI (`gui_forms/c/gf_abi.h`)
behaves as its header promises in your process, built with your compiler and
your flags. It is a set of C11 checks of ownership, threads, callbacks,
events, values, the control schema, themes, host services, the control
families and the window run. A product that consumes the C ABI runs it in
its own test suite; GUI.Forms runs the same kit in its tests, which live in
`malkuth-software/gui_forms_tests`.

## What is installed

The SDK installs the kit with the C ABI:

| | |
| --- | --- |
| CMake component | `CAbiConformance` (target `GUIForms::CAbiConformance`) |
| header | `include/gui_forms/c/gf_conformance.h` |
| library | `lib/libgui_forms_abi_conformance_kit.a` (static, C11) |

The target links `GUIForms::CAbi` and the platform's threads library, so
linking it is all a program needs.

## Running it

The kit has one entry point:

```c
uint32_t gf_conformance_run(FILE* out, gf_conformance_flags flags);
```

It runs every check on the calling thread and returns the number of failed
checks. Each failure is one line on `out`, followed by a summary; pass
`NULL` for no output.

Two rules apply to the call:

- **Run it first.** The calling thread becomes the library's UI thread, and
  no GUI.Forms object may exist when the kit starts. Give it a process of its
  own, which is what a test program is, and do not create GUI.Forms objects
  before it in that process.
- **Pick the window flag.** `GF_CONFORMANCE_FLAGS_NONE` runs the checks
  that need no display, for headless CI. `GF_CONFORMANCE_FLAGS_WINDOW` adds
  the window checks, which show a window briefly and need a display.
  `GF_CONFORMANCE_FLAGS_WINDOW_ONLY` runs the window checks alone: run it
  and `GF_CONFORMANCE_FLAGS_NONE` as two test processes to keep each test
  short. A part that takes over five seconds is named on a `SLOW` line.

Without a display the kit checks, on created windows and controls:

- ownership, values, the control schema, callbacks, the thread handover,
  the application (`GF_TABLE_APPLICATION`), events, themes, the control
  families, custom controls and bindings;
- the rules table (`GF_TABLE_RULES`, C ABI 1.1 and later): an interaction trigger
  with set, toggle and callback actions, a negated condition, consume,
  duplicates, refusals, stale rules and freed tokens;
- the data grid table (`GF_TABLE_DATA_GRID`, C ABI 1.2 and later): columns, rows in
  bulk, cells by row ID, the bulk read into caller storage, the current cell,
  the selection, an edit and the change events;
- the list view table (`GF_TABLE_LIST_VIEW`, C ABI 1.5 and later): columns, items
  with sub-items, groups, sorting, the selection, the focus cue, the view,
  activation and header style properties, and its events;
- the docking table (`GF_TABLE_DOCKING`) and the help table
  (`GF_TABLE_HELP`), C ABI 1.2 and later;
- the settings table (`GF_TABLE_SETTINGS`), C ABI 1.8 and later, in folders under
  the working directory: a plan with every item kind and value type, each
  value call and its refusals, window placement, grid and dock layouts,
  recent files and bookmarks, save and reopen, and two settings objects
  over the same files (a conflict and its resolution, reload, a conflict
  copy);
- the class tables (`GF_TABLE_CLASSES`, C ABI 1.3 and later): for each raiser, that
  the entry runs once per raise before the subscribers, that code after
  `base` runs after them, that an entry which skips `base` suppresses them,
  and the refusals after disposal and from another thread;
- the content table (`GF_TABLE_CONTENT`, C ABI 1.4 and later): a content surface's
  channel driven from the caller's own code, a content program on the
  library's thread with its sink and its failure, the content text editor's
  layout handshake, and the hosted-content refusals and every other refusal
  that needs no window;
- in C ABI 1.5 and later: the program identity (`application.set_program_identity`),
  composite controls, the relative pointer and content effect slots of the
  controls table, the
  window outer band and shaping on a window that has not run, the diagnostic
  overlay switch and the failure detail;
- the host services, the diagnostics, and the refusals of the modal-window,
  window-property, focus and splashscreen calls.

With `GF_CONFORMANCE_FLAGS_WINDOW` it also checks the splashscreen, a
window run and its handle, modal windows, the window properties, focus,
binding sources over `windows.run`'s root and a control of its tree made from
the run's ready callback (C ABI 1.1 and later), and a threaded sub-surface
(`GF_TABLE_SUBSURFACES`, C ABI 1.1 and later): its build and posted callbacks on its own
thread, objects owned by the thread that made them, and stale identities once
it stops.

A complete test program, as the SDK's own installed example builds it
({src}`examples/reference/c_abi_conformance.c`):

```c
#include <gui_forms/c/gf_conformance.h>

#include <stdio.h>
#include <string.h>

int main(int argc, char** argv) {
    gf_conformance_flags flags = GF_CONFORMANCE_FLAGS_WINDOW;
    for (int index = 1; index < argc; ++index) {
        if (strcmp(argv[index], "--no-window") == 0) {
            flags = GF_CONFORMANCE_FLAGS_NONE;
        }
    }
    return gf_conformance_run(stdout, flags) == 0u ? 0 : 1;
}
```

```cmake
find_package(GUIForms CONFIG REQUIRED COMPONENTS CAbiConformance)
add_executable(c_abi_conformance c_abi_conformance.c)
set_target_properties(c_abi_conformance PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
target_link_libraries(c_abi_conformance PRIVATE GUIForms::CAbiConformance)
enable_testing()
add_test(NAME c_abi_conformance COMMAND c_abi_conformance --no-window)
set_tests_properties(c_abi_conformance PROPERTIES TIMEOUT 120)
```

Point `CMAKE_PREFIX_PATH` at the SDK, as for any other component
({doc}`consume-the-sdk`). At run time the process must find the C ABI
library (`gui_forms_abi1.dll` beside the program or on `PATH` on Windows,
`libgui_forms_abi.so.1` on Linux, `libgui_forms_abi.1.dylib` on macOS).

## Reading a result

A passing run ends with its summary,
`gf_conformance: <n> checks, 0 failed`, and the program exits 0. Each
failed check is a line naming the check and, for a call that returned the
wrong status, the status it got. Every failure is a defect, either in
GUI.Forms or in how the product builds against it, and is never a flake to
rerun. Report it with the line, the SDK version (`runtime.version` in
`gf_abi.h`, or the SDK's package version) and the compiler.

## Under the sanitizers

Run the kit in your sanitized builds as well. Under AddressSanitizer and
UndefinedBehaviorSanitizer, link the sanitized SDK. A sanitized program
loading an unsanitized C ABI library checks only your side. Under
ThreadSanitizer (Linux and macOS) the kit's thread checks are the useful
part. GUI.Forms runs its own TSan pass with {src}`tools/abi_tsan.py`
([ThreadSanitizer](../building/sanitized-builds.md#threadsanitizer)).

## What the kit does not cover

- Programs compiled with Visual Studio's `cl`: the kit itself is compiled
  by Clang (on Windows for `x86_64-pc-windows-msvc`, its threads Win32
  threads behind POSIX names inside the library,
  {src}`src/abi/conformance/gf_conformance_pthread.h`). GUI.Forms' own
  `gui_forms_abi_msvc_consumer` test compiles the layout probe, the
  reference consumer and the C++ wrappers with `cl`.
- The C++ wrappers (`gui_forms/c/gf_abi.hpp`) and the C# interop have their
  own tests in gui_forms_tests; the kit exercises the C header alone.
