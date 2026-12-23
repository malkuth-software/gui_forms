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
| macOS arm64 | macOS arm64 | builds on a Mac |
| macOS arm64 | Windows x86_64 | compiles |
| Linux x86_64 | Linux x86_64 | works |
| Linux x86_64 | macOS arm64 | works, run on a Mac |
| Linux arm64 | Linux arm64 | works |
| Windows x86_64 | Windows x86_64 | works |
| Windows arm64 | Windows arm64 | on main |
| Linux x86_64 | FreeBSD arm64 | test host |
| Linux x86_64 | FreeBSD x86_64 | test host |
| Linux x86_64 | Haiku x86_64 | the framebuffer panel builds and runs on the Haiku desktop |

- **works:** built and tested in CI on every change.
- **on main:** built and tested in CI on every push to `main`, on checkpoint pull
  requests and on demand
  (`aarch64-pc-windows-msvc` on STXlib's own runtime); no other job waits
  for it.
- **works, run on a Mac:** CI builds every macOS target on the Linux build
  host, from STXlib's declarations, and GitHub's hosted macOS 15 runner runs
  what it built and compiles nothing ([macOS](#macos)). What ships, the SDK,
  the caches applications inherit and the runtime, is that build.
- **builds on a Mac:** a Mac builds against Apple's SDK with `cmake/llvm.cmake`.
  CI's only macOS builds on a Mac are the ones that test that path itself:
  template_harness's `bootstrap.yml` and its macOS host row. Those stay on
  GitHub's macOS runners, because building on a Mac is what they prove.
- **test host:** cross-compiled in CI on the Linux build host and run on a
  FreeBSD test host over ssh; the organization variable `FREEBSD_TEST_HOSTS=1`
  turns the jobs on ([FreeBSD](#freebsd)).
- **compiles:** the tree builds for the target; running the program needs
  the target system, or Wine for Windows.
- **first proof:** STXlib's mathematics is compiled and linked for the
  target and runs there with the same results as the reference build. The
  rest of the tree is not built for the pair.

A pair not listed is not built. The toolchain is complete when all
twenty-five pairs of the five hosts (Linux x86_64 and arm64, Windows
x86_64 and arm64, macOS arm64) and the same five targets build alike;
[Anywhere-From-Anywhere C++ compiling Without the Headache](../user/anywhere-from-anywhere.md)
explains why the hosts are the measure and draws the grid.

## Build from your host

Every host starts the same way: put the pinned toolchain and runtime in place for the
workspace, load the build environment, and build natively. A cross build then adds the
target's toolchain file, its runtime prefix and the native build's tools
([Cross builds](#cross-builds)).

```sh
python3 template_harness/harness/restore_local.py toolchain --platform <platform>
python3 template_harness/harness/restore_local.py runtime --platform <platform>
python3 template_harness/harness/restore_local.py env --platform <platform>
. .ci/local-build-env.sh
```

`<platform>` is `macos-arm64`, `linux-x64`, `linux-arm64`, `windows-x64` or
`windows-arm64`. The bootstrap (`template_harness/bootstrap.sh --workspace DIR --project
gui_forms`) runs these steps for a fresh workspace. `tools/ci_build.py` configures exactly as
CI does and is the command for a build whose result must match CI's.

| Target | Triple | Toolchain file | Runtime prefix (`GUI_FORMS_LLVM_RUNTIME` unless noted) |
|---|---|---|---|
| Linux | `x86_64-linux-gnu`, `aarch64-linux-gnu` | `cmake/llvm.cmake` | `llvm-23.1.7-linux-<arch>-<libc>` |
| macOS, on a Mac | `arm64-apple-macos14` | `cmake/llvm.cmake` | `llvm-23.1.7-macos14` |
| macOS, off a Mac | `arm64-apple-macos14` | STXlib's `cmake/macos-from-linux.cmake` | built by STXlib's `tools/macos_runtimes` |
| Windows | `x86_64-pc-windows-msvc`, `aarch64-pc-windows-msvc` | `cmake/llvm-windows-msvc.cmake`, `GUI_FORMS_MSVC_RUNTIME=OWN` | `GUI_FORMS_OWN_RUNTIME_SOURCE`, `_PREFIX` and `GUI_FORMS_LIBCXX_PREFIX`, from `tools/own_runtime.py build` |
| FreeBSD 15.2 | `aarch64-unknown-freebsd15.2`, `x86_64-unknown-freebsd15.2` | `cmake/llvm-freebsd.cmake`, `GUI_FORMS_FREEBSD_TARGET=arm64` or `x64` | `llvm-23.1.7-freebsd-<processor>`; sysroot `GUI_FORMS_FREEBSD_SYSROOT` |
| Haiku R1 | `x86_64-unknown-haiku` | `cmake/llvm-haiku.cmake` | Haiku's own libstdc++; sysroot `GUI_FORMS_HAIKU_SYSROOT` |
| The web | `wasm32-unknown-emscripten` | `cmake/emscripten.cmake` | Emscripten's |

### On Linux

The compiler is LLVM's 23.1.7 release archive, installed as `/usr/lib/llvm-23` by
template_harness's `harness/linux_llvm.py`; `restore_local.py toolchain` prints the package
installation, which needs sudo. The runtime is the static libc++ that
`harness/build_linux_runtimes.py` builds for the host's C library.

```sh
export CC=clang CXX=clang++ OBJCXX=clang++
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE=cmake/llvm.cmake \
    -DCMAKE_INSTALL_PREFIX="$PWD/sdk" -DGUI_FORMS_ENABLE_LINUX_HOST=ON
cmake --build build && cmake --install build
```

From Linux:

- **macOS.** `tools/build_macos_from_linux.sh arm64`, with `STXLIB_SOURCE` (an STXlib
  checkout whose macOS declarations were generated on a Mac and committed),
  `DEVKIT_SOURCE` and `LLVM_SRC` (llvm-project 23.1.7 source) set. It builds the native host
  tools, the runtimes, STXlib and GUI.Forms installed as an SDK, the devkit's
  GUI.Forms Controls and GUI.Forms Graphics bundles against that SDK, and the facts program a Mac runs ([macOS](#macos)).
- **FreeBSD.** On the build host, with the target's runtime from its toolchain volume:

  ```sh
  GUI_FORMS_FREEBSD_TARGET=arm64 GUI_FORMS_LLVM_RUNTIME=<llvm-23.1.7-freebsd-aarch64> \
      python3 gui_forms/tools/ci_build.py --compile-only --host-tools <native build> --testhost-job job
  ```

  ([FreeBSD](#freebsd)).
- **Haiku.** The toolchain file reads the sysroot, a copy of a Haiku installation's
  `/boot/system/develop` and `/boot/system/lib`, from `GUI_FORMS_HAIKU_SYSROOT`, and takes the
  triple and find rules from template_harness's `harness/cmake/llvm-haiku-target.cmake`.
  The C++ runtime is Haiku's shared libstdc++, which its Application Kit is built against,
  so the libc++ 23 rule does not apply; every object is position-independent.

### On a Mac

The compiler is template_harness's `llvm-23.1.7-gf1-macos-arm64` package
(`harness/pinned_toolchain.py`), the linker the patched `ld64.lld` (`harness/pinned_lld.py`),
and the runtime libc++, libc++abi and libunwind for macOS 14. The build uses the macOS 15
SDK of the Command Line Tools or the selected Xcode (`HARNESS_MACOS_SDK` names another).

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE=cmake/llvm.cmake -DCMAKE_INSTALL_PREFIX="$PWD/sdk"
```

From a Mac:

- **Windows.** `tools/own_runtime.py build --out <dir>` builds the Windows runtime with
  Homebrew's `llvm@23` and `lld@23`. A toolchain file names the system before the Windows
  file:

  ```cmake
  # windows-from-mac.cmake
  set(CMAKE_SYSTEM_NAME Windows)
  include(<gui_forms>/cmake/llvm-windows-msvc.cmake)
  ```

  Configure as on Windows (below) with `-DCMAKE_TOOLCHAIN_FILE=windows-from-mac.cmake`.
  The program runs under Wine as it is ([Windows builds](windows-builds.md#from-a-mac-and-under-wine)).

### On Windows

`restore_local.py toolchain --platform windows-x64` extracts LLVM's own
`clang+llvm-23.1.7-<arch>-pc-windows-msvc` archive, CMake, Ninja and ccache under the
workspace (`harness/windows_toolchain.json` pins them). `tools/own_runtime.py build --out <dir>`
builds the own runtime once.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE=cmake/llvm-windows-msvc.cmake \
    -DGUI_FORMS_MSVC_RUNTIME=OWN \
    -DGUI_FORMS_OWN_RUNTIME_SOURCE=<dir>/stxlib \
    -DGUI_FORMS_OWN_RUNTIME_PREFIX=<dir>/own-runtime \
    -DGUI_FORMS_LIBCXX_PREFIX=<dir>/libcxx \
    -DGUI_FORMS_ENABLE_WINDOWS_HOST=ON
```

`tools/build_macos_from_linux.sh` runs on Windows as on Linux.

### An SDK for another target

`tools/build_sdk.py` installs the SDK for any target of the table above except FreeBSD, Haiku
and the web. A cross build runs build-time tools of the same commit, so the host's tools are
built first, once:

```sh
python3 tools/build_sdk.py --part tools --target <this host> --prefix <tools> --stxlib <stxlib>
python3 tools/build_sdk.py --target linux-arm64 --features all --prefix <sdk> --llvm-bin <llvm>/bin \
    --host-tools <tools> --stxlib <stxlib> --sysroot <sysroot> --runtime <runtime>
```

| Target | Toolchain file | Also needs |
|---|---|---|
| Linux | `cmake/llvm-linux.cmake` | `--sysroot` (template_harness `harness/linux_sysroot.py`), `--runtime` (`harness/build_linux_runtimes.py`) |
| macOS | STXlib's `cmake/macos-from-linux.cmake` | its C++ runtime: `--target-runtime`, or LLVM's source to build it |
| Windows | `cmake/llvm-windows-msvc.cmake` | its C++ runtime: `--target-runtime`, or LLVM's source to build it |

LLVM's source is the release archive: `GUI_FORMS_LLVM_SOURCE_ARCHIVE` names a kept copy, which is
checked against the pinned SHA-256, and without it `own_runtime.py` downloads it. `--cross` uses
these files for the host's own platform too, which makes the results of two hosts comparable. A
Windows host builds every target but Linux. A Linux host without the desktop's development
packages builds its tools from a sysroot: give `--part tools` the same `--sysroot`.

`tools/cross_runtime.py` builds the C++ runtime of a macOS or Windows target by itself, and
`--target-runtime` links the result. It depends on LLVM's source, the compiler, STXlib, and in
this repository on `tools/cross_runtime.py`, `tools/own_runtime.py` and the
`cmake/llvm-windows-msvc*.cmake` files alone, so one build serves every commit that leaves those
as they are:

```sh
python3 tools/cross_runtime.py --target macos-arm64 --llvm-bin <llvm>/bin --stxlib <stxlib> --prefix <work>/runtime
```

Kept in the SDK build's `--work` directory, its paths stay out of the SDK's libraries.

Without `--target-runtime`, a cross build leaves `runtime/` (macOS and Windows) in `--work`. It
always leaves `generated.json` there, which
lists the SHA-256 of every header, icon and font pack the host's tools wrote, which must be the
same on every host.

### An application

An application cross-builds against a GUI.Forms SDK installed for its target, with the same
toolchain file: `-DCMAKE_TOOLCHAIN_FILE=<the target's file>`,
`-DCMAKE_PREFIX_PATH=<target SDK>` and `-DGUI_FORMS_HOST_TOOLS_DIR=<native SDK>`.
`tools/build_macos_from_linux.sh` builds the devkit's GUI.Forms Controls and GUI.Forms Graphics this way.

### How a pair's output is checked

| Check | What it proves | Where |
|---|---|---|
| The configure's refusals | the compiler, linker and C++ library are the pinned ones | `cmake/llvm.cmake`, `CMakeLists.txt` |
| `own_runtime.py evidence` | a Windows build searched only the own runtime's include directories, linked `stxlib_libc.lib`, never `ucrtbase.lib`, and every image imports system DLLs only | CI, every Windows build |
| `check_unwind_unique.py` | no macOS image lists a function twice in `__unwind_info` | CI, every macOS link |
| `facts_check` | STXlib's macOS declarations match the SDK: the facts program built both ways prints the same facts on a Mac | STXlib `tools/macos_api/facts_check.sh` |
| The FreeBSD test hosts | a FreeBSD cross build's tests pass on FreeBSD | `freebsd-arm64-test`, `freebsd-x86_64` |
| The Wine smoke scripts | a Windows build from a Mac opens GUI.Forms Controls, takes six clicks by stable ID and closes through `WM_CLOSE` | `tools/run_windows_wine_smoke.sh` |

### When a pair fails

| The configure or build says | Cause | Fix |
|---|---|---|
| a compiler other than Clang 23.1 | another clang on `PATH`, or a CMake cache from another compiler | load `.ci/local-build-env.sh`; use a fresh build tree |
| `No ld.lld beside <clang>`, or `GUI_FORMS_LLD is ...` | lld missing from the compiler's release, or another linker named | install LLVM 23.1.7 whole; clear `GUI_FORMS_LLD` |
| `Set GUI_FORMS_LLVM_RUNTIME to the LLVM 23.1.7 ... runtime prefix` | no runtime for the target | `restore_local.py runtime`, or the target's `build_*_runtimes.py` |
| `GUI_FORMS_LLVM_RUNTIME ... is not a FreeBSD runtime` | the Linux runtime given to a FreeBSD build | name `llvm-23.1.7-freebsd-<processor>` |
| `This build runs <tool> ... at build time and cannot run the one it builds` | a cross build without host tools | build natively at the same commit; pass `GUI_FORMS_HOST_TOOLS_DIR` |
| `A FreeBSD build reads the target from template_harness's ...`, or Haiku's | no template_harness beside the checkout | check it out beside `gui_forms/` at `harness.lock`'s commit |
| macOS: no macOS 15 SDK | no Command Line Tools or Xcode with SDK 15 | install them, or name one with `HARNESS_MACOS_SDK` |
| macOS: not the patched `ld64.lld` | Homebrew's lld found first | `pinned_lld.py`, or `GUI_FORMS_LLD_OVERRIDE` with a build of the pin |
| Windows evidence names a path outside the own runtime | a MinGW, Visual C++ or Windows SDK directory reached the build | remove it from `INCLUDE`, `LIB` and `PATH`; rebuild the runtime |

A pair that builds but fails its check is a defect of the pair: record the host, target,
commit and check, and fix the cause. A check is never loosened to pass.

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

- **macOS:** libc++, libc++abi and libunwind of LLVM 23.1.7 for a macOS 14
  minimum, named by `GUI_FORMS_LLVM_RUNTIME`. In CI and in what ships they
  are STXlib's, built static against its generated declarations on the
  Linux build host (`tools/macos_cross.py prepare`), with compiler-rt's
  builtins and its asan, ubsan and tsan runtimes. On a Mac the harness
  builds them against the SDK.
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

GUI.Forms builds macOS programs in two ways: on a Mac against Apple's SDK,
and on Linux and Windows hosts through STXlib's own macOS declarations, the
way Go's toolchain builds for macOS. CI takes the second route for every
macOS target. The Linux build host compiles and links, and a hosted Mac runs
the result ([Hosts and targets](#hosts-and-targets)). The second route reads
no Apple file on the build host:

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
SDK, the devkit's GUI.Forms Controls and GUI.Forms Graphics bundles against it, and the facts program.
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
worker thread with native WebAssembly exceptions and 128-bit SIMD. CI builds
the web target (`.github/workflows/web.yml`).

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
