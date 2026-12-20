(compile-anywhere)=
# GUI.Forms toolchain and cross builds

GUI.Forms builds with one pinned LLVM toolchain on every host and needs no
vendor development kit for Windows or Linux. Because clang is a cross
compiler, the target is a command-line choice, not a different compiler.
This page covers the toolchain, the runtimes, Windows builds and the host
and target pairs that build.

## Hosts and targets

GUI.Forms targets 64-bit platforms only. Intel Macs are not a target.

| Host | Target | State |
|---|---|---|
| macOS arm64 | macOS arm64 | works |
| macOS arm64 | Windows x86_64 | compiles |
| Linux x86_64 | Linux x86_64 | works |
| Linux x86_64 | macOS arm64 | first proof |
| Linux arm64 | Linux arm64 | works |
| Windows x86_64 | Windows x86_64 | works |
| Windows arm64 | Windows arm64 | scheduled |
| Linux x86_64 | FreeBSD arm64 | test host |
| Linux x86_64 | FreeBSD x86_64 | test host |

- **works:** built and tested in CI on every change.
- **scheduled:** built and tested in CI by the daily run and on demand
  (`aarch64-pc-windows-msvc` on STXlib's own runtime); no other job waits
  for it.
- **test host:** cross-compiled in CI on the Linux build host and run on a
  FreeBSD test host over ssh, once the organization turns the jobs on
  ([FreeBSD](#freebsd)).
- **compiles:** the tree builds for the target; running the program needs
  the target system, or Wine for Windows.
- **first proof:** STXlib's mathematics is compiled and linked for the
  target and runs there with the same results as the reference build; the
  whole tree is not yet built this way.

The pairs not listed are not built yet. The measure of done is all
twenty-five pairs of the five hosts (Linux x86_64 and arm64, Windows
x86_64 and arm64, macOS arm64) and the same five targets working alike;
[Anywhere-From-Anywhere C++ compiling Without the Headache](../user/anywhere-from-anywhere.md)
draws the grid.

## One pinned toolchain

Every host builds with one LLVM release, 23.1.7: clang, lld and the LLVM
tools. template_harness pins it, and the configure refuses any compiler
outside LLVM 23.1 ([One toolchain](fast-builds.md#one-toolchain-pinned-and-checked)
lists the three checks). The target is a flag: `-target arm64-apple-macos14`,
`x86_64-pc-windows-msvc`, `aarch64-linux-gnu`, `aarch64-unknown-freebsd15.2`.

## lld everywhere

Every platform links with lld of the pinned release, named by path:
`lld-link` on Windows, `ld64.lld` on macOS and `ld.lld` on Linux.
`cmake/llvm.cmake` finds it beside clang, and `GUI_FORMS_LLD` names
another. The configure stops, naming the linker, when a link would run
anything else. lld runs on every host, so one linker serves every target.

Release links prune what a program does not reach: sources are compiled
with `-ffunction-sections -fdata-sections` and linked with `--gc-sections`
(`-dead_strip` on macOS). The SDK ships plain machine code (link-time
optimization off), and a program turns link-time optimization on for its
own release build (`GUI_FORMS_LTO`). gui_forms_devkit's packager strips the
shipped binaries.

### The patched macOS linker

On macOS every link runs a patched `ld64.lld`: LLVM 23.1.7's, with five
upstream changes that LLVM 23.1.7 lacks:

- the unwind fix,
  [llvm/llvm-project PR #225055](https://github.com/llvm/llvm-project/pull/225055)
  (below);
- three checks on chained fixups
  ([#233911](https://github.com/llvm/llvm-project/pull/233911),
  [#234006](https://github.com/llvm/llvm-project/pull/234006) and
  [#233895](https://github.com/llvm/llvm-project/pull/233895));
- alt entries that coincide with the next atom kept with their own atom
  ([#224466](https://github.com/llvm/llvm-project/pull/224466)).

An upstream change to the ThinLTO vectorizers is left out, because it
changes generated code.

The unwind fix is why the patched linker exists. The unwinder that finds a
function's unwind information during a C++ exception expects each function
offset in `__unwind_info` to appear once. Apple's linker meets that
expectation by never writing an entry for a code section of size zero.
lld 23.1.7 writes one: a "no unwind info" entry at the same offset as the
next real function. When the empty entry sorts last, an exception thrown
through that function finds no unwind information, and the program
terminates. The Mach-O documentation does not forbid the pair; the
unwinder's search depends on there being none. Upstream tracks it as
[#216154](https://github.com/llvm/llvm-project/issues/216154) and
[#224949](https://github.com/llvm/llvm-project/issues/224949).

The patched linker is built once, published as a checksum-pinned release
of the public repository `malkuth-software/toolchain-cache`, and fetched by
the harness's `pinned_lld.py`, which checks its SHA-256 and caches it under
`<workspace>/.toolchain/lld/`, with no fallback to Homebrew's `lld@22`.
`GUI_FORMS_LLD_OVERRIDE` names a local build, which must match the pin
unless `HARNESS_LLD_UNPINNED=1`. macOS CI checks every linked binary and
fails one whose `__unwind_info` lists a function twice, whatever linker
made it (`check_unwind_unique.py`). template_harness's
[The patched macOS linker](https://github.com/malkuth-software/template_harness/blob/main/docs/patched-linker.md)
gives the details.

## The runtimes

Every platform builds against LLVM's libc++ 23.1.7.

- **macOS:** libc++, libc++abi and libunwind of LLVM 23.1.7, built by the
  harness for a macOS 14 minimum and named by `GUI_FORMS_LLVM_RUNTIME`.
  When the pinned runtime tree carries `libc++.a` and `libc++abi.a`, the
  C++ runtime is linked statically (`GUI_FORMS_STATIC_CXX_RUNTIME`);
  otherwise a macOS package bundles the LLVM runtime dylibs and nothing
  else.
- **Linux:** `template_harness/harness/build_linux_runtimes.py` builds
  libc++, libc++abi and libunwind from LLVM 23.1.7 as position-independent,
  hermetic static archives for the host's C library (glibc or musl) into
  `.build/toolchain/llvm-23.1.7-linux-<arch>-<libc>`. Set
  `GUI_FORMS_LLVM_RUNTIME` to that prefix. The runtime is then the same on
  every distribution, and `gui_forms_abi` can carry it (Alpine's own
  `libc++abi.a` is not position independent). The distribution's clang 23
  (the pinned release archive, template_harness `harness/linux_llvm.py`; Alpine's `clang` and `compiler-rt`) is only
  the bootstrap compiler. `cmake/llvm.cmake` refuses to configure without
  the archives, compiles against the runtime's headers, links the archives
  with `-nostdlib++` at the end of every C++ link line, and refuses a tree
  whose C++ library is not libc++ 23. The Clang plugin
  (`GUI_FORMS_LOCALIZABLE_PLUGIN`) is the exception: it is built with the
  distribution's libstdc++, which the compiler it loads into links.
- **FreeBSD:** the same static libc++, libc++abi and libunwind of LLVM
  23.1.7, cross-built for the FreeBSD target against the pinned sysroot by
  template_harness's `harness/build_freebsd_runtimes.py` (the Linux recipe,
  for FreeBSD) into the build host's toolchain volume as
  `llvm-23.1.7-freebsd-aarch64` and `llvm-23.1.7-freebsd-x86_64`, and
  named by `GUI_FORMS_LLVM_RUNTIME`. The base system's libc++ 21 over
  libcxxrt is not used: the configure refuses a tree whose C++ library is
  not libc++ 23.
- **Windows:** libc++ 23.1.7, built static against STXlib's own C library
  and startup, which import `kernel32.dll` only; no image imports a C runtime
  DLL ([Windows builds](windows-builds.md)).

On Linux and Windows each executable and shared library holds its own copy
of libc++, and a program package depends on no C++ runtime library.
gui_forms_devkit's `programs/tools/package_programs.py` refuses a Linux
package in which any binary needs `libc++`, `libc++abi` or `libunwind` as a
shared library.

The macOS and Linux runtime archives are published as checksum-pinned
releases beside the linker and fetched instead of rebuilt.

## Platform code in one place

Every call into a platform's API lives under `src/surface/<platform>/`:
AppKit and CoreGraphics for macOS, Win32, COM and UI Automation for
Windows, X11 for Linux, Emscripten for the web. The rest of the engine is
portable C++ and includes no platform header
(`tools/check_platform_headers.py`). Below it, STXlib stands between
GUI.Forms and the host's C library and behaves the same over each. A new
target needs a new surface and a new STXlib host family, not changes across
the tree.

## Windows builds

Windows builds target `x86_64-pc-windows-msvc` on STXlib's own runtime with
no MinGW, Visual C++ tools or Windows SDK, and every input to them is
MIT-licensed or part of LLVM. [Windows builds](windows-builds.md) covers the
headers, the checks CI runs, building from a Mac, Wine and the license of
the API metadata.

## macOS

GUI.Forms builds macOS programs on a Mac against Apple's SDK. The second
route, for Linux and Windows hosts, goes through STXlib's own macOS
declarations, the way Go's toolchain builds for macOS; it stands at its
first proof ([Hosts and targets](#hosts-and-targets)). It reads no Apple
file on the build host:

- **Declarations.** STXlib's `tools/macos_api` generator runs on a Mac
  against the installed SDK and records facts: constant values, sizes,
  alignments and offsets, enumerator values, symbol spellings per
  architecture, Objective-C classes, selectors and method types, and each
  symbol's library install name. It writes them as STXlib's own headers
  under `src/hosted/macos/api/include`, covering what GUI.Forms, STXlib, stx,
  the devkit and the LLVM runtimes use, with a generation record of the SDK
  version, generator commit and input and output hashes.
- **Linking by name.** Each link writes its own request: one text stub per
  library naming only the symbols the program imports, from the generated
  install-name table (`tools/macos_api/link_by_name.py`). `ld64.lld` records
  each install name in the program, as Go's linker does.
- **Runtimes.** libc++, libc++abi, libunwind and compiler-rt's builtins of
  LLVM 23.1.7 are built static against the generated headers
  (`tools/macos_runtimes` in STXlib).

The toolchain file is STXlib's `cmake/macos-from-linux.cmake` (macOS 14.0
minimum), and the preset `macos-arm64-from-linux` uses it.
`tools/build_macos_from_linux.sh arm64` runs the route: it builds the
native host tools, then the runtimes, STXlib and GUI.Forms installed as an
SDK, the devkit's Gallery app bundle against it, and the facts program.
It needs an STXlib checkout whose generated declarations have been
written on a Mac and committed. The facts program, `facts_check.mm`, is
built both ways and run on a Mac, where it must print the same facts as
the SDK build.

## The web

The web target is WebAssembly (wasm32) through Emscripten, with GUI.Forms'
browser host (`src/surface/web/`) and STXlib's Emscripten host family.
`cmake/emscripten.cmake` pins one emsdk release. It is the one exception to
the single toolchain: Emscripten brings its own clang snapshot, so the emsdk
release is the compiler contract on that target. The program runs on a
worker thread with native WebAssembly exceptions and 128-bit SIMD. CI does
not build the web target.

## FreeBSD

FreeBSD 15.2 on arm64 and x86_64 is cross-compiled on the Linux build host;
there is no FreeBSD build host. `GUI_FORMS_FREEBSD_TARGET=arm64` (or `x64`)
selects `cmake/llvm-freebsd.cmake`, which reads the target's parts from
template_harness's `harness/cmake/llvm-freebsd-target.cmake`: the triple
(`aarch64-unknown-freebsd15.2`, `x86_64-unknown-freebsd15.2`) and the
sysroot. The sysroot is FreeBSD's base headers and libraries from STXlib's
appliance build, pinned by SHA-256 in template_harness's
`harness/toolchain.lock` (`[freebsd_sysroot]`) and unpacked by
`harness/freebsd_sysroot.py` into the build host's toolchain volume
(`$GF_TOOLCHAIN/targets/freebsd-<arch>/sysroot`), or named by
`GUI_FORMS_FREEBSD_SYSROOT`. The build-time tools come from a native Linux
build of the same commit (below), and the Clang plugin passes are off.

    GUI_FORMS_FREEBSD_TARGET=arm64 GUI_FORMS_LLVM_RUNTIME=<llvm-23.1.7-freebsd-aarch64> \
        python3 gui_forms/tools/ci_build.py --compile-only --host-tools <x64 tools> --testhost-job job

The X11 host builds on FreeBSD with the same sources as on Linux: XInput 2
over evdev for pointer and touch, no `xdg-desktop-portal` (the dialogs fall
back as on a Linux desktop without one, and tests that need it skip with
exit code 77), and the accessibility bus where at-spi2 is installed. The
sysroot must carry X11, ATK and GIO. The appliance's base has none, so the
host is built only when `GUI_FORMS_FREEBSD_X11=1` says the sysroot carries
them. Audio uses stxlib::audio's OSS backend (`sound(4)`).

The test hosts are STXlib's FreeBSD appliance set up to run tests: a
Raspberry Pi 4 on the LAN for arm64, and an amd64 VM on the build host for
x86_64. Neither compiles, runs a CI runner or has an X server. The CI jobs
`freebsd-arm64-test` and `freebsd-x86_64` (`native.yml`, turned on by the
organization variable `FREEBSD_TEST_HOSTS=1`) cross-compile, write a run
list, and run it with template_harness's `runner/freebsd-pi/run-job.sh`,
which copies the job over ssh and runs it with STXlib's `stxtest`, each test
under its own timeout of at most a minute. template_harness's
`runner/freebsd-pi/README.md` covers writing the Pi's card, first boot and
the job's ssh setup.

## Cross builds

A cross build cannot run the tools it compiles, so it runs those of a
native build of the same commit: `-DGUI_FORMS_HOST_TOOLS_DIR=<native build
root>` (`cmake/HostTools.cmake`). Each comes in as an imported executable:
the stock icon generator (`gui_forms_stock_icon_generator`), the font packer
(`stx_fontpack`), the form compilers (`gui_forms_form_compiler`,
`gui_forms_form_compiler_lab`), the theme check (`gui_forms_theme_check`)
and, for the manual `gui_forms_light_planes` re-bake only, the lamp baker
(`gui_forms_lamp_keys`).

A native build records their paths in `<build>/gui_forms_host_tools.cmake`.
Without that file they are looked up by name in the folder, its `bin/` and
its `stx-package/stx/bin/`; `GUI_FORMS_HOST_TOOLS_DIR` may list several
folders, searched in order. A tool the build needs and the folder lacks
stops the configure. Their outputs do not depend on the target (text, and a
font pack that is little-endian throughout), but the native build must be
of the same commit and control set. The localizable-literal plugin is built
for the host's compiler, as in a native build, except in a FreeBSD build,
which leaves it off.

The SDK installs the mechanism as `GUIFormsHostTools.cmake`, which
`GUIFormsConfig.cmake` loads, so a consumer's `gui_forms_add_form` runs the
host's form compiler too, and a consumer registers its own tools with
`gui_forms_add_host_tool(<file> <target>...)`.
