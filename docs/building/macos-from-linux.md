(macos-from-linux)=
# A tentative path to cross-compiling without the Apple SDK or an Apple device

GUI.Forms applications for macOS can be compiled and linked on Linux or Windows with LLVM's tools. The developer needs no Mac and no Apple SDK. The method is the one the Go toolchain has used for its darwin port since Go 1.12: facts about the platform are recorded once as source code, and system libraries are bound by name.

## What runs where

```text
Our Mac, once per SDK release
  our generator + the installed SDK
        |  observes facts: values, sizes, offsets, symbol spellings,
        |  class and selector names, library install names
        v
  STXlib's own darwin declarations (our source, with a generation record)
        |
        |  committed to STXlib like any other source
        v
Any Linux or Windows host
  application + GUI.Forms + STXlib sources
  + STXlib's darwin declarations
  + LLVM: clang, ld64.lld, libc++
        |
        v
  macOS application, arm64 and x86_64, macOS 14 and later
```

## The three pieces

| Piece | What it is | Where it comes from |
| --- | --- | --- |
| Platform facts | The constant values, type sizes, field offsets, symbol spellings, Objective-C classes and selectors, and install names that GUI.Forms and STXlib use | STXlib's generator, `tools/macos_api`, run on our Mac against the installed SDK. It writes our own declarations; no header text is copied |
| Binding | Each call into libSystem, libobjc or a framework names its symbol and its library | A link request written from our own objects' undefined symbols, mapped to install names. `ld64.lld` writes the load and bind commands; no stub file is used |
| Tools and runtimes | Compiler, linker, C++ runtime | LLVM's release: clang, ld64.lld, libc++, libc++abi and libunwind, built for macOS on Linux |

What stays on the Mac: the SDK, its headers and stubs, its module data, and any object compiled against it. What leaves it is source code we wrote and the record of how it was generated.

## The precedent

Go builds darwin binaries on any host by the same division:

- **Binding by name.** Since Go 1.11 the runtime calls `libSystem.dylib` instead of the kernel, and since [Go 1.12](https://go.dev/doc/go1.12) the syscall package does too. Each function is named with its library, as in `//go:cgo_import_dynamic libc_getgroups getgroups "/usr/lib/libSystem.B.dylib"` ([zsyscall_darwin_arm64.go](https://github.com/golang/go/blob/master/src/syscall/zsyscall_darwin_arm64.go)). Go's linker writes the Mach-O load and bind commands itself ([macho.go](https://github.com/golang/go/blob/master/src/cmd/link/internal/ld/macho.go)).
- **Facts generated on a Mac.** Go's darwin constants, layouts and call numbers (`zerrors_darwin_*`, `ztypes_darwin_*`, `zsysnum_darwin_*`) are generated with `cgo -godefs` and `mkerrors.sh` on a Mac and committed as Go source under Go's BSD licence. The [x/sys/unix README](https://github.com/golang/sys/blob/master/unix/README.md) describes the procedure.
- **Work with Apple.** Go's macOS linker sets the Mach-O SDK version "On advice from Apple engineers" (macho.go), and Go's runtime changes have been reviewed with Apple engineers (commit [76d39ae](https://github.com/golang/go/commit/76d39ae3499238ac7efb731f4f4cd47b1b3288ab)).

GUI.Forms follows the same division for a C++ and Objective-C++ code base.

## Where it stands

- **Proved:** STXlib's mathematics compiled and linked on Linux for macOS arm64 and x86_64. The executables import nothing from libSystem, rebuild bit for bit, and give the same results on macOS as the Linux reference build.
- **In progress:** the generator (`tools/macos_api`), libc++, libc++abi and libunwind for macOS built on Linux, and GUI.Forms with its AppKit host and the Gallery, compiled and linked on the Linux build host.
- **Reference platform:** macOS 14.0 (23A344) on native arm64 and native x86_64. Later releases and Rosetta are recorded separately.

The supported macOS build today runs on a Mac against the SDK ([macOS](compile-anywhere.md#macos)).
