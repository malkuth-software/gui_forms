# Check a build

A framework-dependent Windows Forms application takes its services from
the installed .NET runtime, so what it can reach is decided on a machine
its author never sees. A GUI.Forms program links GUI.Forms statically, and
the delivered executable is the thing to check. Check three things in
order, because each narrows the next: what the configuration compiled,
what the linker kept, and what the running program does. A service the
configuration compiled out needs no symbol inspection; a symbol the linker
removed cannot run.

## Configure the high-integrity build

`GUI_FORMS_HIGH_INTEGRITY=ON` ({src}`cmake/HighIntegrity.cmake`) leaves out
of the libraries, the public headers and the C ABI tables every entry that
takes bytes from outside the program or reaches outside it without the
program asking. Two presets in {src}`CMakePresets.json` configure it with
the pinned LLVM toolchain:

```sh
cmake --preset high-integrity
cmake --build --preset high-integrity
```

`high-integrity-without-c-abi` does the same without building the C ABI
library. `python3 tools/ci_build.py --high-integrity` builds the same tree
the way CI does, in `gui-forms-high-integrity`.

The option fixes these settings. A cache entry that holds another value,
whether given with `-D` or left by an earlier configure, stops the
configure with a message naming the setting, the value it needs and why.

| Setting | Value | Reason |
|---|---|---|
| `CMAKE_BUILD_TYPE` | `Release` | the linker's dead-code removal is Release's |
| `GUI_FORMS_STATIC_CXX_RUNTIME` | not `OFF` | every program is one module |
| `GUI_FORMS_LTO` | `ON` | ThinLTO prunes across modules |
| `GUI_FORMS_HARDENING` | `ON` | the flags below |
| `GUI_FORMS_MCP`, `GUI_FORMS_MCP_TEST_CONTROLS` | `OFF` | no automation channel |
| `GUI_FORMS_BUILD_AUDIO`, `GUI_FORMS_BUILD_AUDIO_LOOP_TRANSPORT` | `OFF` | the audio service decodes outside files |
| `GUI_FORMS_BUILD_PREPARED_TEXT`, `GUI_FORMS_BUILD_TEXT_MASKS` | `OFF` | development services |
| `GUI_FORMS_DEVELOPMENT_FONT_DIRECTORY` | `OFF` | faces come from the embedded font pack only |
| `GUI_FORMS_BUILD_GALLERY_MODEL`, `GUI_FORMS_INSTALL_GALLERY_MODEL` | `OFF` | the Gallery calls removed entries |
| `STXLIB_MATH_DISPATCH`, `STXLIB_CRC32C_DISPATCH` | `OFF` | one code path, chosen at build time |
| `STXLIB_XML_BOUNDED_ONLY` | `ON` | XML is read and written only in storage set up at startup |
| `STXLIB_ALLOCATOR` | `stx_minmallocpp` | STXlib's own allocator; a sanitized tree keeps the host allocator |

## What the build removes

| Facility | In a high-integrity build |
|---|---|
| Environment variables and the user's locale | compiled out; the program sets its own formats |
| Theme request from `--theme` and `GUI_FORMS_THEME_SHEET` | compiled out of `Application::create`, the first window and the C ABI engine |
| Opening addresses, clipboard images and files, auto-complete, desktop notifications | compiled out of `HostServices` |
| Drag and drop with other programs, frame capture to a file | compiled out |
| Motion | always suppressed: `MotionClock::suppressed()` is always true |
| XML that grows its own memory (`read_xml`, `write_xml`) | compiled out; readers and writers use fixed storage |
| C ABI entries of removed services | null slots at their assigned positions |
| Application fonts, hosted content, user themes, inline styles | compiled, and pruned from a program that never calls them |

The last row is weaker than the others. A compiled-out entry is absent
whatever the program does. A pruned entry returns as soon as the program
adds a call to it, so the symbol check below has to run on the program you
ship, not on an example.

`GUI_FORMS_HIGH_INTEGRITY_ALLOW_CLIPBOARD_TEXT=ON` keeps
`HostServices::read_clipboard_text` and `write_clipboard_text` and their
two C ABI slots; it is the only allowance. The XML capacities
(`GUI_FORMS_HIGH_INTEGRITY_XML_FORM_NODES` and 14 others) take positive
counts; a document past a capacity gets that reader's named refusal.
`GUI_FORMS_HIGH_INTEGRITY_MEMORY` serves every allocation from one block,
described on [bounded memory](../dev/strict_forms.md). Size a memory budget
for the peak, including the time a replacement and its predecessor are
both alive.

A program can read the profile it was linked with from
`gui_forms::build_profile()` in {src}`include/gui_forms/build_profile/build_profile.hpp`.
Every unit that includes a header whose declarations differ between the
modes references a link marker that only a library of the same mode
defines, so a unit compiled in the other mode fails to link.

## Inspect the executable

{src}`cmake/CheckSystemImports.cmake` lists the libraries a program
imports and refuses first-party libraries, any C++ runtime, the Microsoft C
runtime DLLs and the text stack. Given `FORBIDDEN`, it also runs
{src}`cmake/CheckObjectSurface.cmake`, which fails when the program
defines or imports a symbol matching any line of the list. Build the list
from {src}`manifests/high_integrity/absent_symbols.txt`, adding
`absent_clipboard_text.txt` unless the build keeps the clipboard allowance:

```sh
cat manifests/high_integrity/absent_symbols.txt \
    manifests/high_integrity/absent_clipboard_text.txt > absent.txt
cmake -DTOOL_NM=llvm-nm -DTOOL_OBJDUMP=llvm-objdump \
      -DBINARIES=build/my_display \
      -DFORBIDDEN=absent.txt \
      -P cmake/CheckSystemImports.cmake
```

`BINARIES` separates several files with `|`. `TOOL_NM` must demangle and
read every format given; LLVM's `llvm-nm` reads Mach-O, ELF, COFF and LLVM
bitcode. The test suite runs the same check as the test
`gui_forms_high_integrity_surface` on its high-integrity example program.

A symbol check finds what the program contains and imports. It cannot
name the destination of an indirect call the application supplies, or the
data a program passes to a permitted service; review those with the
application.

## Compiler and linker protection

`GUI_FORMS_HARDENING` (default `ON`, {src}`cmake/Hardening.cmake`)
compiles and links first-party code with:

| Target | Compile | Link |
|---|---|---|
| Every Clang or GCC target | `-fstack-protector-strong` | |
| x86-64 | `-fcf-protection=full` | |
| Linux and FreeBSD arm64 | `-mbranch-protection=standard` | |
| Windows, MinGW | `-mguard=cf` | `--guard-cf` |
| Windows, MSVC target | `-Xclang -cfguard` | `/guard:cf` |
| Linux and FreeBSD | | `-z relro -z now` |

GUI.Forms does not define `_FORTIFY_SOURCE`. The loader and processor
decide which protections are active, so check them on the target machine.

## Inspect the C interface

`python3 tools/abi_audit.py check` applies the ABI rules to
{src}`include/gui_forms/c/gf_abi.h` and compares it with
{src}`manifests/abi/gf_abi.json`; `exports` compares a built library's
exported symbols with the allowlist. A client obtains each table through
`gf_abi_get_table`, checks the negotiated size before reading a later slot,
and checks a slot for null before calling an optional service. The
[C ABI conformance kit](c-abi-conformance-kit.md) runs a client against a
built library. What an operation does on failure is in its
[behavioral declaration](reliability-state.md), not in the layout.

## Inspect a running program

| Question | Build |
|---|---|
| Does a view still refer to the collection it was lent from? | `GUI_FORMS_CHECKED_BORROWS=ON` |
| Does a run touch released storage or perform undefined arithmetic? | `python3 tools/ci_build.py --sanitize`: AddressSanitizer and UndefinedBehaviorSanitizer (LeakSanitizer on Linux and macOS), with checked borrows |
| Do two threads race on the C ABI or the event stack? | `python3 tools/abi_tsan.py`: ThreadSanitizer on Linux and macOS |
| Does the release module use its intended allocator? | the release binary itself; see [allocation routes](reliability-memory.md#allocation-routes) |

None of these builds is the binary you ship. Record which tests ran: a
sanitizer build proves nothing about paths it did not run. For a visual
difference between machines, fix the fonts, scale, theme and drawing
inputs first; {src}`assets/fonts/bundled-fonts.sha256` identifies the faces,
and [reproducible floating point](reliability-math.md) covers the
arithmetic.

## Runtime diagnostics

GUI.Forms counts refusals in
{src}`include/gui_forms/metrics/metrics/metrics.hpp`. A repeating refusal,
such as an arrangement outside its slot or a stale image identity, prints
one diagnostic line when its count reaches a power of two (1, 2, 4, 8 and
on), so a fault that repeats every frame stays visible without a line per
frame.
