# Sanitized builds

Every build tree keeps a sanitized tree beside its ordinary one, on every
platform that has the sanitizers. The tests run against it from
gui_forms_tests, and any report fails its test. This page is the home of
the sanitized tree, its suppressions and the ThreadSanitizer run.

## The sanitized tree

```sh
python3 -B tools/ci_build.py --sanitize --test-cache <dir>
```

It builds `.build/native-<host>-<arch>/gui-forms-sanitize` with CI's flags
and packs the sanitize test cache into `<dir>`: AddressSanitizer and
UndefinedBehaviorSanitizer everywhere, LeakSanitizer on Linux and macOS,
every report stopping its test, with borrowed views checked
(`GUI_FORMS_CHECKED_BORROWS`). The tests then run against that cache from a
gui_forms_tests checkout:

```sh
python3 tools/ci_tests.py --kind sanitize --archive <dir>/<archive> --unpinned
```

Run it over the tests your change touches before pushing C++, and over the
whole suite before a pull request that changes host or threading code. In
gui_forms_tests, `ci_tests.py --tests REGEX` narrows the run to the
matching tests (a `ctest -R` pattern), and `--changed BASE` to the tests
whose own sources changed there. CI builds the sanitized tree on Linux
only, so the macOS host is sanitized only by these local trees.

The sanitized objects carry `-fdebug-compilation-dir=.`, so checkouts in the
CI layout share them through one `ccache`
([One layout](fast-builds.md#one-layout)); a second checkout of the same
sources compiles almost nothing.

### Flags and the pinned libc++

On macOS the sanitizer flags reach CMake through `CFLAGS`, `CXXFLAGS`,
`OBJCXXFLAGS` and `LDFLAGS`, not `-DCMAKE_<LANG>_FLAGS`. `cmake/llvm.cmake`
puts the pinned libc++ headers and runtime link flags in
`CMAKE_<LANG>_FLAGS_INIT`, which a command-line `-DCMAKE_<LANG>_FLAGS`
replaces. The tree would then compile against the compiler's own libc++ headers,
which lack declarations the pinned SDK uses, and leave the Objective-C++
host uninstrumented. CMake reads those variables only when it first
configures a tree, so a macOS tree configured with `-DCMAKE_<LANG>_FLAGS`
must be deleted and configured again.

On Linux the flags arrive as `-DCMAKE_<LANG>_FLAGS`, and `cmake/llvm.cmake`
appends the libc++ flags to that value. The sanitized tree builds against
libc++ 23.1.7 like the plain one: LeakSanitizer sees libc++'s allocations, and
AddressSanitizer checks libc++'s container annotations.

### Debug information

Sanitized trees carry line tables, not full debug information, by default
(`--debug-info lines`, `-gline-tables-only`). Every report frame keeps its
file, line and column, and objects and compiles are smaller and faster than
with `-g`. Frames of GUI.Forms code lose their namespaces and parameter
types, and a debugger loses locals. While hunting a defect, build with full
`-g` (`ci_build.py --sanitize --debug-info full`, or
`GUI_FORMS_SANITIZER_DEBUG_INFO=full` in the environment) and switch back
afterward. A tree rebuilds when the mode changes. In CI the sanitizer job
uses `full` when the head commit's message contains `[sanitizer-full-g]`,
and keys its cache by the mode. LeakSanitizer suppressions therefore name
functions without a namespace where the name allows.

## LeakSanitizer on macOS

On macOS LeakSanitizer reports blocks that Apple's frameworks keep for the
life of the process: caches, per-thread state, class initialization, XPC
connections, and work still queued in libdispatch at exit, whose queue
pointers are signed on arm64e so LeakSanitizer cannot follow them. On an
Apple M4 with macOS 26.5 and Xcode 26.5, the seven macOS host tests produce
between 23 and about 900 such reports per test, none allocated directly by
GUI.Forms code.

`tools/sanitizer/lsan.supp` carries a macOS baseline for them, under one
rule. A suppression matches any frame of a leak's allocation stack, and
AppKit, CoreFoundation, Foundation, CoreGraphics, QuartzCore, HIToolbox,
libdispatch and the Objective-C runtime call into GUI.Forms (event
dispatch, drawing, timers), so those libraries are never named whole: only
their internal allocation sites are. Whole libraries are listed only where
they never call into GUI.Forms (ColorSync, vImage, CoreUI, SwiftUICore, the
XPC and service frameworks and similar). Two application start-up sites are
suppressed: `_NSInitializeAppContext` (the HIToolbox application object
that `-[NSApplication init]` makes) and `aeInitializeFromHIToolbox`
(AppleEvents setup on the first event fetch).

Deliberate leaks are reported under the baseline: in `main`, in a
dispatch callback inside the AppKit run loop, in `-[GUIFormsView drawRect:]`
during a Core Animation commit, and a leaked Objective-C object and CF
string. One category is knowingly hidden: what a GUI.Forms work item still
queued in libdispatch at exit owns. When a macOS release adds reports, name
the internal allocation site that holds them, never a library that calls
into GUI.Forms or a function on the path from it, and check that the
deliberate leaks above are still reported.

The tests named in these runs, and the notes on running them under the
sanitizers, belong to gui_forms_tests.

## Windows

Windows builds no sanitized tree. The sanitizer runtimes for
x86_64-pc-windows-msvc (compiler-rt's `clang_rt.asan_dynamic` and the rest)
are built for, and import, Microsoft's C and C++ runtime DLLs, which the own
runtime replaces, and the target has no LeakSanitizer or ThreadSanitizer.
The sanitized runs are Linux's and macOS's over the same sources; the
Windows-only code (`src/surface/windows/`, `src/host/windows/`) runs under
the Windows suite without them.

## ThreadSanitizer

The C ABI promises release from any thread, deferred destruction on the UI
thread, `begin_invoke` from any thread and a thread handover before the
first window (`gf_abi.h`, "Threads"). ThreadSanitizer checks those promises
on Linux and macOS.

```sh
python3 -B tools/abi_tsan.py [--tests-checkout DIR] [--jobs N] [--tests REGEX]
```

The run has two halves. This tool configures
`.build/native-<host>-<arch>/gui-forms-tsan` with the toolkit's usual
options for the test cache and `-fsanitize=thread -fno-omit-frame-pointer`
(Release at `-O1 -gline-tables-only`, no link-time optimization), builds it
whole and packs it as a `tsan` test cache into
`.build/native-<host>-<arch>/gui-forms-tsan-cache`. It then runs
gui_forms_tests' `tools/abi_tsan.py --archive <that cache>` from the
checkout beside this one (`--tests-checkout` names another; `--pack-only`
stops after packing and prints the command). That tool configures
`.build/<platform>-tsan` in the tests checkout against the cache, builds
only the programs that the tests labeled `c_abi` and `tsan` run, and runs
them with `TSAN_OPTIONS=halt_on_error=1`, so any report fails its test. The
`c_abi` set is the same as `ctest -L c_abi`, which includes the conformance
kit's thread checks. Two tests are left out: `gui_forms_abi_csharp`,
because the .NET host is not instrumented and TSan's runtime must load at
process start, and the Windows-only `gui_forms_abi_msvc_consumer`.

The flags reach CMake through `CFLAGS`, `CXXFLAGS`, `OBJCXXFLAGS` and
`LDFLAGS` at the tree's first configure, as for the macOS sanitized tree.
The tool refuses a `gui-forms-tsan` tree whose cache lacks
`-fsanitize=thread`; delete that tree and run again.

gui_forms_tests' `tools/sanitizer/tsan.supp` holds the suppressions. Like
`lsan.supp`, it may name frames inside system libraries only, each with the
host and the report it answers. A race in GUI.Forms code is a defect to
fix, never a suppression. To report a run, attach the tool's output and the
host (OS version, architecture, `clang --version`) to the pull request.

## In CI

| Job | Builds | Runs when | Then |
|---|---|---|---|
| `sanitizers` (`native.yml`) | the sanitized tree on Linux, with the pinned clang and libc++ 23.1.7, and its test cache | `workflow_dispatch` with `run_sanitizers` | gui_forms_tests' `sanitizers` job runs the whole suite against it |
| `Thread sanitizer (Linux, TSan)` | the instrumented tree (`tools/abi_tsan.py`) and the tsan test cache | `workflow_dispatch` with `run_thread_sanitizer` | gui_forms_tests' `thread-sanitizer` job (dispatch input `thread_sanitizer`) runs the whole suite in eight shards |
| `address` (`sanitizers.yml`) | as `sanitizers`, for the head of the newest `checkpoint/*` branch, on the self-hosted Linux runner | daily at 08:23 UTC, or `workflow_dispatch`; skipped when that head's test cache already has the sanitize kind | as `sanitizers` |
| `thread` (`sanitizers.yml`) | as `Thread sanitizer`, for the same head, on the self-hosted Linux runner | daily at 09:23 UTC, or `workflow_dispatch`; skipped when the tsan kind is there | as `Thread sanitizer` |

None of these jobs is a required check, and none blocks a merge. `sanitizers.yml` runs on the self-hosted Linux runner, so the CI freeze (`CI_FREEZE=1`) does not stop it; each kind is its own run, inside the 30-minute budget when its compiler cache is warm. Each
ThreadSanitizer shard reports the tests that failed and those over a
minute. How the sanitizer job's compiler cache crosses branches is in
[Reusing CI caches](reusing-ci-caches.md#the-sanitizer-jobs-cache).
