(compile-anywhere)=
# GUI.Forms toolchain and cross builds

GUI.Forms builds with one pinned LLVM toolchain on every host and needs no
vendor development kit for Windows or Linux. Because clang is a cross
compiler, the target is a command-line choice, not a different compiler.
This page covers the toolchain, the runtimes, Windows builds and the host
and target pairs that build.

## Hosts and targets

GUI.Forms targets 64-bit platforms only. Intel Macs (macOS x86_64) are
built for from Linux and Windows hosts ([macOS](#macos)).

| Host | Target | State |
|---|---|---|
| macOS arm64 | macOS arm64 | works |
| macOS arm64 | Windows x86_64 | compiles |
| Linux x86_64 | Linux x86_64 | works |
| Linux x86_64 | macOS arm64 | compiles |
| Linux x86_64 | macOS x86_64 | compiles |
| Linux arm64 | Linux arm64 | works |
| Windows x86_64 | Windows x86_64 | works |
| Windows arm64 | Windows arm64 | scheduled |

- **works:** built and tested in CI on every change.
- **scheduled:** built and tested in CI by the daily run and on demand
  (`aarch64-pc-windows-msvc` on STXlib's own runtime); no other job waits
  for it.
- **compiles:** the tree builds for the target; running the program needs
  the target system, or Wine for Windows.

## One pinned toolchain

Every host builds with one LLVM release, 23.1.7: clang, lld and the LLVM
tools. template_harness pins it, and the configure refuses any compiler
outside LLVM 23.1 ([One toolchain](fast-builds.md#one-toolchain-pinned-and-checked)
lists the three checks). The target is a flag: `-target arm64-apple-macos14`,
`x86_64-pc-windows-msvc`, `aarch64-linux-gnu`.

## lld everywhere

Every platform links with lld of the pinned release, named by path:
`lld-link` on Windows, `ld64.lld` on macOS and `ld.lld` on Linux.
`cmake/llvm22.cmake` finds it beside clang, and `GUI_FORMS_LLD` names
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

Every platform builds against LLVM's libc++ 22.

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
- **Windows:** libc++ 23.1.7, built static against STXlib's own C runtime
  and startup, over `ucrtbase.dll`, the C library every Windows 10 and 11
  installation carries ([Windows builds](windows-builds.md)).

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

GUI.Forms builds macOS programs on a Mac against Apple's SDK, and on Linux
and Windows hosts through STXlib's own macOS declarations, the way Go's
toolchain builds for macOS. The second route reads no Apple file on the build
host:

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

The toolchain file is STXlib's `cmake/macos-from-linux.cmake`
(`STXMAC_ARCH` arm64 or x86_64, macOS 14.0 minimum); the presets
`macos-arm64-from-linux` and `macos-x86_64-from-linux` use it, and
`tools/build_macos_from_linux.sh` builds STXlib, GUI.Forms and the devkit's
Gallery app bundle for both architectures. A program built this way is
compared with the SDK on a Mac: `facts_check.mm`, built on both sides,
prints the same facts.

## The web

The web target is WebAssembly (wasm32) through Emscripten, with GUI.Forms'
browser host (`src/surface/web/`) and STXlib's Emscripten host family.
`cmake/emscripten.cmake` pins one emsdk release. It is the one exception to
the single toolchain: Emscripten brings its own clang snapshot, so the emsdk
release is the compiler contract on that target. The program runs on a
worker thread with native WebAssembly exceptions and 128-bit SIMD. CI does
not build the web target.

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
for the host's compiler, as in a native build.

The SDK installs the mechanism as `GUIFormsHostTools.cmake`, which
`GUIFormsConfig.cmake` loads, so a consumer's `gui_forms_add_form` runs the
host's form compiler too, and a consumer registers its own tools with
`gui_forms_add_host_tool(<file> <target>...)`.
