(anywhere-from-anywhere)=
# Anywhere-From-Anywhere C++ compiling Without the Headache

One Mac, PC or Linux machine compiles C++ for Linux, macOS and Windows, on arm64 and x86-64 now and on new architectures as LLVM adds them. One compiler, clang, does all of it. STXlib supplies what each platform's own kit would otherwise supply.

## One compiler, every target

Clang is a cross compiler by design: the target is a flag, not a different toolchain. GUI.Forms pins one LLVM release on every host, and its linker, lld, writes ELF, Mach-O and PE alike.

```text
-target x86_64-linux-gnu        -target aarch64-linux-gnu
-target arm64-apple-macos14
-target x86_64-pc-windows-msvc  -target aarch64-pc-windows-msvc
```

The compiler was never the hard part of cross-compiling. The hard part is everything a platform's development kit puts around it: headers, import descriptions, a C runtime and the startup code. STXlib carries that part for each platform.

## What STXlib supplies per platform

| Target | Declarations | Runtime | Libraries reached by |
| --- | --- | --- | --- |
| Windows | Generated from Microsoft's published API metadata (MIT) | STXlib's own C runtime over kernel32: no MinGW, no Visual C++ tools, no Windows SDK | import libraries generated from the same metadata |
| macOS | Generated once on a Mac from the platform's facts and committed as STXlib's own source, the way Go builds its darwin port | LLVM's libc++, libc++abi and libunwind; STXlib's own allocator and pure C functions | name: each symbol and its library's install name, written by lld |
| Linux | The C library's own headers | LLVM's runtimes with STXlib inside the membrane | the system's shared libraries |

Above STXlib, GUI.Forms keeps every platform call under one directory per platform. The rest of the engine is portable C++, so a new target needs a new surface and a new STXlib host family, nothing across the tree.

## The macOS facts, as Go does it

Go has built darwin binaries on any host since Go 1.12. Its runtime and syscall package call `libSystem.dylib` by name, its linker writes the Mach-O load and bind commands itself, and its darwin constants and layouts are generated on a Mac and committed as Go source ([x/sys/unix](https://github.com/golang/sys/blob/master/unix/README.md), [Go 1.12](https://go.dev/doc/go1.12)). Apple engineers have advised on that port: Go's linker sets the Mach-O SDK version "On advice from Apple engineers" ([macho.go](https://github.com/golang/go/blob/master/src/cmd/link/internal/ld/macho.go)).

STXlib does the same for C++ and Objective-C++. Its generator, `tools/macos_api`, observes the values, sizes, offsets, symbol spellings, Objective-C classes and selectors, and install names that STXlib and GUI.Forms use, and writes them as STXlib's own declarations with a record of how they were generated. The SDK stays on the Mac; what travels is our source.

## Where it stands

Five hosts and five targets make twenty-five pairs: Linux on x86-64 and
arm64, Windows on x86-64 and arm64, and macOS on Apple silicon, each
compiling for all five. The toolchain is complete when every pair builds
and its programs behave the same.

![A grid of five hosts by five targets. Linux x86-64, Linux arm64, Windows x86-64 and macOS arm64 each build and test for themselves in CI on every change, and Windows arm64 does so in the daily run. macOS arm64 compiles the tree for Windows x86-64. Linux x86-64 has a first proof for macOS arm64. The other eighteen pairs are not built yet.](diagrams/build-matrix.svg)

The first macOS proof is STXlib's mathematics, compiled and linked on
Linux for macOS on Apple silicon: 62 functions (`exp`, `log`, `sin` and
the rest) over 5,144 inputs each, and 46 type layouts. The
executables import nothing from libSystem, rebuild bit for bit, and give
the same results on a Mac as the Linux reference build. The pairs are
listed with their checks in
[GUI.Forms toolchain and cross builds](../building/compile-anywhere.md#hosts-and-targets).
