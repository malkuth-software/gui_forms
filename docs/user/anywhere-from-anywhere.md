(anywhere-from-anywhere)=
# Anywhere-From-Anywhere C++ compiling Without the Headache

The premise is that any machine builds a C++ program for any platform. A developer on a
Linux laptop produces the Windows, macOS and Linux programs a release needs. A build farm
runs on whatever hardware is cheapest. Two machines building one commit produce the same
files. Go developers work this way. Most C++ developers cannot, and the reason is not the
compiler.

This page is about that premise: why C++ cross-compiling is hard, what it takes in
general to make it ordinary, and how GUI.Forms and STXlib meet each requirement.

## The kit is the hard part

A compiler has never been the obstacle to cross-compiling. Clang takes the target as a
flag (`-target x86_64-pc-windows-msvc`, `-target arm64-apple-macos14`), and lld writes ELF,
Mach-O and PE from any host. What does not travel is the kit around the compiler:

| Kit part | What it gives a build | What ties it to the vendor's machine |
|---|---|---|
| Platform headers | the declarations of every system call, structure and constant | shipped inside the SDK, under its licence |
| Import descriptions | import libraries (Windows) or text stubs (macOS) that tell the linker where each symbol lives | made by the vendor's tools from the vendor's binaries |
| C runtime and startup | the caller of `main`, the C library, exception and thread-local support | one install per platform, tied to one compiler |
| C++ runtime | the standard library and the exception ABI | the vendor's own, at the vendor's version |
| The vendor's tools | Visual Studio, the Windows SDK, MinGW, Xcode | each installs on its own operating system |

A project that depends on these kits needs a machine of each kind to build at all, and a CI
farm of each kind to build every change. The kits' versions drift between machines, so two
builds of one commit differ in ways nobody chose.

## What it takes

Making the kit portable comes down to three requirements, whatever the project:

- **One pinned compiler on every host.** The same compiler release, with its own linker,
  builds every target, and the build refuses any other. A build is then reproducible from the
  commit and the target, never from whatever a machine happens to have installed.
- **A platform layer the project owns as source.** The declarations, import descriptions,
  C runtime and C++ runtime for each target are part of the project, generated or written
  once and kept in version control, instead of installed per machine from the vendor.
- **Outputs that depend on nothing but their inputs.** No host path, timestamp or
  host-installed library enters a build. Two hosts building one commit for one target then
  produce the same bytes, and that sameness is the proof that the first two requirements
  hold.

## How GUI.Forms meets them

GUI.Forms pins one compiler and owns one platform layer.

- **One compiler.** Every host builds with clang, lld and the LLVM tools of release 23.1.7.
  The configure refuses any other compiler, any linker but lld of the same release named by
  its path, and any C++ library but libc++ 23, so a build uses the pinned toolchain or does
  not start. template_harness pins each download by SHA-256.
- **One platform layer.** STXlib stands between GUI.Forms and the host. It supplies the
  kit's parts for each target as its own source and libraries. Above it the engine is
  portable C++ that includes no platform header, and every call into a platform's API lives
  in one directory per platform, `src/surface/<platform>/`, which
  `tools/check_platform_headers.py` enforces.

Together they make a build a function of the commit and the target. The host contributes
the compiler binary, which is the same everywhere, and nothing else.

### How STXlib carries the kit

| Target | Declarations | Import descriptions | Runtimes |
|---|---|---|---|
| Windows | STXlib's Windows API headers, generated from Microsoft's Win32 API metadata (MIT) | import libraries made by `llvm-dlltool` from STXlib's export lists | STXlib's own C runtime and startup over `kernel32.dll`; libc++ 23 built against them, static |
| macOS | STXlib's macOS declarations, generated on a Mac from observed facts and committed | each symbol bound by name to its library's install name | libc++, libc++abi, libunwind and compiler-rt built against the generated headers |
| Linux, FreeBSD | the C library's own headers, which are the platform's ABI | the system's shared libraries | libc++ 23, static, so every distribution runs the same C++ runtime |

No Windows build reads a MinGW, Visual C++ or Windows SDK file. CI proves it on every
Windows build by checking the include search list, every link input and every image's
imports against the own runtime ([Windows builds](../building/windows-builds.md)). A
Windows program imports system DLLs only, so a copied build directory runs as it is.

#### The membrane

STXlib's membrane takes the C library and C++ runtime a host has and puts one interface in
front of them. GUI.Forms calls STXlib, never the host's `std` or libc directly. What the
host provides becomes STXlib's to manage, behind STXlib's own rules.

A target therefore costs a host layer and nothing across the tree. Haiku shows it. Its C
library, libroot, is also its kernel interface and cannot be replaced, and its Application
Kit is built against Haiku's libstdc++, whose classes GUI.Forms' window derives from. Both
sit under the membrane. STXlib has a Haiku host family, GUI.Forms has a Haiku surface, and
the engine above them is the same source as on every other target.

#### macOS, the way Go builds darwin

Go has built darwin binaries on any host since Go 1.12. Its runtime calls `libSystem.dylib`
by name, its linker writes the Mach-O load and bind commands itself, and its darwin
constants and layouts are generated on a Mac and committed as Go source
([x/sys/unix](https://github.com/golang/sys/blob/master/unix/README.md),
[Go 1.12](https://go.dev/doc/go1.12)). Apple's engineers have advised on that port: Go's
linker sets the Mach-O SDK version "On advice from Apple engineers"
([macho.go](https://github.com/golang/go/blob/master/src/cmd/link/internal/ld/macho.go)).

STXlib applies the same method to C++ and Objective-C++:

- its generator, `tools/macos_api`, runs on a Mac against the installed SDK and records the
  values, sizes, offsets, symbol spellings, Objective-C classes and selectors, and install
  names that STXlib and GUI.Forms use;
- it writes them as STXlib's own headers, with a record of the SDK version, the generator's
  commit and the hashes of what it read and wrote;
- each link names only the symbols the program imports, library by library, and lld writes
  the install names into the program.

The SDK stays on the Mac, and what travels is STXlib's source. A Mac is needed to generate
the facts and to run a macOS program, not to build one, so a build farm of Linux machines
produces macOS programs.

## Hosts matter; targets are outputs

A host is where a developer or a build machine is. A target is a file the build writes.
A cross toolchain is worth what it frees, and it frees hosts: every machine a team already
owns becomes a build machine for every target. So a toolchain is measured by its hosts.
GUI.Forms measures its own by the five kinds of machine developers and CI
use, each building the same five targets.

![A grid of five hosts by five targets. Linux x86-64, Linux arm64, Windows x86-64 and macOS arm64 each build and test for themselves on every change, and Windows arm64 does so on every push to main. macOS arm64 compiles the tree for Windows x86-64. Linux x86-64 has a first proof for macOS arm64. The other eighteen pairs are not built.](diagrams/build-matrix.svg)

The matrix is complete when three things hold for all twenty-five pairs:

- every host builds every target from one pinned LLVM, with GUI.Forms' own headers and
  runtimes and no host path or timestamp in the output;
- each target's builds from different hosts are the same byte for byte;
- each passes its tests on its target.

Byte-identical output proves that the host adds nothing of its own. A CI runner on any of
the five hosts is then interchangeable with any other, and where a job runs is a question
of price and capacity.

| Pair | State |
|---|---|
| each host for its own platform | builds and tests in CI; Windows arm64 on every push to `main` and checkpoint pull request |
| macOS arm64 for Windows x86-64 | the tree compiles |
| Linux x86-64 for macOS arm64 | STXlib's mathematics builds, runs on a Mac and matches the Linux build bit for bit |
| the other 18 pairs | not built |

FreeBSD, Haiku and the web are targets, outside the matrix. A target adds a host layer and a
column of outputs; it adds no build machine.

## What it buys

- **One kind of build machine.** Linux build hosts build every target. macOS and Windows
  machines run programs, which only they can do.
- **One toolchain to trust.** One compiler release, one linker and one C++ runtime version,
  checked by the configure on every host.
- **Reproducible outputs.** The same commit gives the same program wherever it is built.
- **No vendor kit on a build machine.** No Visual Studio, Windows SDK or Xcode licence
  decides where a build may run.

## See also

- [GUI.Forms toolchain and cross builds](../building/compile-anywhere.md): the commands,
  toolchain files, triples and variables, by the host you build on.
- [Windows builds](../building/windows-builds.md): the own runtime, its evidence and the API
  metadata.
