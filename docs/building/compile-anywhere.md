(compile-anywhere)=
# Compile anywhere

The goal: compile for any target, from any host. One developer on one
workstation, a Linux machine in Paris, say, builds the same program for
Windows, macOS and Linux, on arm64 and x86_64, and one day on RISC-V, with
one toolchain and no vendor's development kit.

This is a work in progress. Some of it works today and is used on every
build; some is written and not yet exercised; some is the next step. This
page says where each piece stands.

## Where it stands

Hosts down the side, targets across the top.

| Host | macOS arm64 | Windows x86_64 | Windows arm64 | Linux x86_64 | Linux arm64 | Web (wasm32) | RISC-V |
|---|---|---|---|---|---|---|---|
| macOS arm64 | works | compiles | next | next | next | in progress | future |
| Linux x86_64 | next | in progress | next | works | next | next | future |
| Linux arm64 | next | in progress | next | next | works | next | future |
| Windows x86_64 | next | works | next | next | next | next | future |

- **works:** built and tested in CI on every change.
- **compiles:** the tree builds for the target; running the program needs
  the target system (or Wine, for Windows).
- **in progress:** the parts exist and need no vendor kit; the build has
  not yet been run there in CI.
- **next:** the toolchain can target it; the missing piece is named below.
- **future:** not started.

Only 64-bit targets are planned. Intel Macs are not a target.

## One pinned toolchain

Every host builds with one LLVM release, 22.1.8: clang, lld and the LLVM
tools. template_harness pins it, and the configure refuses any compiler
outside LLVM 22.1. Because clang is a cross compiler by design, the target is a
command-line choice (`-target arm64-apple-macos14`,
`x86_64-pc-windows-msvc`, `aarch64-linux-gnu`), not a different compiler.

The move to LLVM 23 is planned for later, after the current refactoring
and before a long-term-support release. LLVM 23.1.7 already has one of the
linker changes below (the unwind entries for functions without a symbol);
the other five, the unwind fix among them, are not in it, so the move will
still carry them.

## lld everywhere

Every platform links with lld of the pinned release, named by path:
`lld-link` on Windows, `ld64.lld` on macOS and `ld.lld` on Linux. The
configure stops when a link would run anything else. One linker means one
set of behaviours to learn, and a linker that runs on every host. The SDK
ships plain machine code (link-time optimisation off), and a program turns
link-time optimisation on for its own release build.

### The patched macOS linker

On macOS, every link runs a patched `ld64.lld`: LLVM 22.1.8's, with six
upstream changes that are not in LLVM 22.1.8:

- the unwind fix,
  [llvm/llvm-project PR #225055](https://github.com/llvm/llvm-project/pull/225055)
  (below);
- three checks on chained fixups
  ([#233911](https://github.com/llvm/llvm-project/pull/233911),
  [#234006](https://github.com/llvm/llvm-project/pull/234006) and
  [#233895](https://github.com/llvm/llvm-project/pull/233895));
- unwind entries for functions without a symbol
  ([#180009](https://github.com/llvm/llvm-project/pull/180009));
- alt entries that coincide with the next atom kept with their own atom
  ([#224466](https://github.com/llvm/llvm-project/pull/224466)).

An upstream change to the ThinLTO vectorizers is left out, because it
changes generated code.

The unwind fix is why the patched linker exists. It concerns a rule the
Mach-O format never writes down. The unwinder that finds a function's unwind information during a C++ exception expects
each function offset in `__unwind_info` to appear once. Apple's own linker
meets that expectation by never writing an entry for a code section of
size zero. lld 22.1.8 did write one: a "no unwind info" entry at the same
offset as the next real function. When the empty entry sorted last, an
exception thrown through that function found no unwind information, and
the program terminated. The format's documentation does not forbid the
pair; the unwinder's search depends on there being none. Upstream tracks
it as [#216154](https://github.com/llvm/llvm-project/issues/216154) and
[#224949](https://github.com/llvm/llvm-project/issues/224949).

The patched linker is built once, published as a checksum-pinned release
of the public repository `malkuth-software/toolchain-cache`, and fetched
and verified by the harness, with no fallback to another linker. macOS CI
also checks every linked binary and fails one whose `__unwind_info` lists a
function twice, whatever linker made it. template_harness's
[The patched macOS linker](https://github.com/malkuth-software/template_harness/blob/main/docs/patched-linker.md)
gives the details. The patched build goes away once a pinned LLVM release carries
these fixes.

## The runtimes

On Linux and Windows a program links its C++ runtime statically, so
nothing has to be installed beside it. On macOS it is linked statically
when the pinned runtime carries the static archives; until then a macOS
package bundles LLVM's runtime libraries and nothing else.

- **macOS and Linux:** libc++, libc++abi and libunwind of LLVM 22.1.8,
  built by the harness as static, hermetic archives: for a macOS 14
  minimum on macOS, and position independent for the host's C library on
  Linux. They are published as checksum-pinned releases beside the linker
  and fetched instead of rebuilt.
- **Windows:** libc++ 22.1.8, built static against STXlib's own C runtime
  and startup, over the C library every Windows 10 and 11 installation
  carries, `ucrtbase.dll`.

## Platform code in one place

Every call into a platform's API lives under `src/surface/<platform>/`:
AppKit and CoreGraphics for macOS, Win32, COM and UI Automation for
Windows, X11 for Linux, Emscripten for the web. The rest of the engine is
portable C++ and includes no platform header. Below it, STXlib stands
between GUI.Forms and the host's C library, and behaves the same over each.
A new target therefore means a new surface and a new STXlib host family,
not changes across the tree. After 1.0 the surface folder moves into
STXlib.

## Windows without a Windows kit

Windows builds use no MinGW, no Visual C++ tools and no Windows SDK. They
target `x86_64-pc-windows-msvc` with:

- clang and `lld-link`;
- STXlib's C library headers, written clean-room from Microsoft's public
  documentation, and an import list for `ucrtbase.dll`;
- STXlib's Windows API headers, generated from Microsoft's Win32 API
  metadata (below), with one export list per system DLL, from which
  `llvm-dlltool` makes the import libraries;
- libc++ built against those headers.

CI checks every Windows build: the compiler's include search path is
exactly those directories, no link map names a MinGW, Visual C++ or Windows
SDK file, and every DLL imports only Windows system DLLs. The same build
already compiles from a Mac, and [Build from source](index.md) shows how.

### The metadata, and the licensing path it opens

Microsoft describes the Win32 API as metadata: every function, structure,
constant and COM interface, with its layout. Where that metadata comes from
decides its licence, and the difference matters:

- The source repository on GitHub, `microsoft/win32metadata`, is
  MIT-licensed.
- The NuGet package it publishes, `Microsoft.Windows.SDK.Win32Metadata`,
  which holds the compiled `Windows.Win32.winmd`, is licensed under the
  Windows SDK licence terms, not MIT. GUI.Forms does not use it.
- Microsoft's `windows-rs` repository carries the same Win32 metadata as
  text, one file per SDK header, under the MIT licence or the Apache
  Licence 2.0, at the user's choice, copyright Microsoft Corporation.

STXlib takes the `windows-rs` metadata under the MIT licence, at a pinned
commit, and generates its Windows API headers from it. Its notice file
(`src/hosted/windows/api/NOTICE` in STXlib) reproduces that licence and
states that no Windows SDK, Visual C++, MinGW-w64, Wine or ReactOS header,
and no file of the NuGet package, was read or used. The hand-written parts,
and the C library headers, cite Microsoft's public documentation.

What that gives: every input to a Windows build is either MIT-licensed
(GUI.Forms, STXlib and the headers generated from the metadata) or part of
LLVM, whose clang, lld and libc++ are under the Apache Licence 2.0 with LLVM
exceptions. None of them comes with a Windows development kit's licence
terms. Since none of them is tied to Windows either, the same build can run
on a Linux machine. That build is in progress: the inputs are all there, and
the build has not yet been run on Linux in CI.

This page describes the licences of the sources GUI.Forms uses. It is not
legal advice.

## The macOS SDK dilemma

Windows has a published, openly licensed description of its API. macOS
does not. The declarations a macOS build needs (the AppKit and
CoreGraphics headers, the C library and kernel headers, and the link
stubs) come from Apple's SDK, which ships with Xcode under Apple's licence
terms.

Today GUI.Forms builds macOS programs on a Mac, against the SDK. That
works, and it covers macOS. It is also why every macOS cell in the table
above, other than a Mac building for itself, reads "next".

What a build off a Mac would need, from the study behind this page:

- **Framework declarations.** The objc2 project generates Rust bindings
  for Apple's frameworks from the SDK, and most of what GUI.Forms uses can
  be turned back into C and Objective-C declarations from them. objc2's own
  licence file notes that its bindings are derived from Apple's SDKs and
  that it is unclear whether distributing such derived works is allowed.
  That is the dilemma: the declarations are interface information, but
  their only complete source is the SDK.
- **Link stubs.** A `.tbd` stub needs only an install name, versions,
  targets and the symbols a program imports. These can be written from the
  imports of GUI.Forms' own binaries, with no Apple file.
- **The C library layer** (libc, pthread, mach, dyld) is the larger half,
  and nothing like objc2 covers it. The candidates are Apple's open-source
  Libc and xnu headers (under the Apple Public Source License, which would
  need review), the data in Rust's `libc` crate (MIT or Apache 2.0), or
  declarations owned by STXlib's platform layer.
- **Bundles and signing.** Bundle layout, `Info.plist` and archives need no
  Apple tool. `rcodesign` (MPL-2.0) signs and notarizes off a Mac, with a
  Developer ID certificate and an App Store Connect key, which Apple
  issues. A run on a Mac stays the final check.

None of this is switched on. For now macOS is built on Macs.

## The web

The web target is WebAssembly (wasm32) through Emscripten, with GUI.Forms'
browser host (`src/surface/web/`) and STXlib's Emscripten host family.
`cmake/emscripten.cmake` pins one emsdk release. It is the one exception to
the single toolchain: Emscripten brings its own clang snapshot, so the emsdk
release is the compiler contract on that target. The program runs on a
worker thread with native WebAssembly exceptions and 128-bit SIMD. The host
and the toolchain file exist; a web build is not yet in CI. A newer
Emscripten is planned to arrive with the move to LLVM 23.

## Next

- Run the Windows build on a Linux host in CI.
- Windows on arm64: the API headers and runtime for `aarch64-pc-windows-msvc`.
- Cross builds between Linux architectures, and Linux from a Mac.
- A web build in CI.
- macOS off a Mac, once the declarations and the C library layer have a
  source that settles the dilemma.
- RISC-V, after the above.

A cross build runs the build-time tools of a native build of the same
commit; [Cross builds](index.md#cross-builds) explains how.
