# Windows builds

Windows builds target `x86_64-pc-windows-msvc` on STXlib's own runtime,
with no MinGW, Visual C++ tools or Windows SDK. Their inputs:

- clang and `lld-link`;
- STXlib's C library and its headers, the headers written clean-room from
  Microsoft's public documentation, the library over `kernel32.dll` with
  llvm-libc's portable core (string, math, conversions, the printf, scanf
  and strftime cores, sorting) compiled in;
- STXlib's Windows API headers, generated from Microsoft's Win32 API
  metadata (below), with one export list per system DLL, from which
  `llvm-dlltool` makes the import libraries;
- libc++ built against those headers.

Windows on arm64 builds `aarch64-pc-windows-msvc` on the same runtime, on
every push to `main`, on checkpoint pull requests and on demand
([Hosts and targets](compile-anywhere.md#hosts-and-targets)).

[Installation](../user/install) gives the steps: `tools/own_runtime.py build`
makes the runtime (STXlib at the commit stx pins, libc++ 23.1.7 static with
`_LIBCPP_NO_VCRUNTIME`), and `cmake/llvm-windows-msvc.cmake` with
`GUI_FORMS_MSVC_RUNTIME=OWN` builds against it. The include order is libc++,
clang's resource headers, STXlib's C library headers and STXlib's Windows
API headers, behind `-nostdinc`. Every link passes `-nostdlib` and
`/NODEFAULTLIB` and names the runtime's archives and import libraries.
Windows builds target the Windows 10 API level (`_WIN32_WINNT=0x0A00`).

Every Windows executable and DLL links libc++ and STXlib's startup and C++
runtime and C library statically and imports Windows system DLLs only:
never `ucrtbase.dll` or an `api-ms-win-crt-*` forwarder. A program is one module
([One module per program](../dev/architecture.md#one-module-per-program)).
gui_forms_devkit's packager fails a package whose binaries import any other
DLL: a GUI.Forms, STXlib or bundled library, a Microsoft C or C++ runtime
(msvcrt, ucrtbase, vcruntime, msvcp, the api-ms-win-crt forwarders), or a GCC or LLVM
runtime.

CI checks every Windows build (`tools/own_runtime.py evidence`):

- the compiler's `#include` search list (`clang -v`) is exactly the four
  directories above;
- no link map names a MinGW, Visual C++ or Windows SDK file
  (`GUI_FORMS_LINK_MAP`, on in CI, writes lld-link's `/lldmap` beside every
  image, naming every input by its path);
- every link names `stxlib_libc.lib` and none names `ucrtbase.lib`;
- every program and DLL the tree built, the C ABI library among them,
  imports only system DLLs: no C or C++ runtime DLL (TC-5).

## From a Mac, and under Wine

`tools/own_runtime.py build` cross builds the runtime on a Mac with
Homebrew's `llvm@23` and `lld@23`. A configure with a toolchain file that sets
`CMAKE_SYSTEM_NAME` to `Windows` before including
`cmake/llvm-windows-msvc.cmake` compiles the tree for the target. Running
a program needs Windows or Wine. A Windows program loads no DLL of its own
and no runtime DLL, so a copied build directory runs under Wine as it is.

The Wine smoke scripts take a build directory that holds
`GUI.Forms Controls.exe` and, for the services script,
`GUI.Forms Graphics.exe` (a gui_forms_devkit Windows build) and need `wine`
(`WINE_BINARY` overrides it) and `rg`:

- `tools/run_windows_wine_smoke.sh <build-dir>` runs GUI.Forms Controls with an
  automation script (`--mcp-script`) that clicks three page rows and three
  controls by stable ID and captures the window. The run closes through the
  real `WM_CLOSE` path, and the script checks the log: six clicks, the
  capture, the Win32 DIB renderer with bundled fonts, no rejected host
  events, exactly one close request, and a closed, shut-down host. The log
  and capture (`wine-gallery-smoke.jsonl`,
  `wine-gallery-smoke-script.jsonl.1.png`) go to the build directory or
  `GUI_FORMS_EVIDENCE_DIR`.
- `tools/run_windows_gallery_text_smoke.sh` runs the Windows text test
  program (`gui_forms_windows_text_tests.exe`, built by gui_forms_tests and
  copied into the build directory) before it drives the text page.
- `tools/run_windows_gallery_services_smoke.sh` drives the animation
  page of GUI.Forms Graphics, then the dispatcher and host-service pages of
  GUI.Forms Controls.

No CI job runs them. CI checks on every platform that each packaged program
and each windowed installed example answers `--mcp-fcfs`
(`tools/check_mcp_launch.py`).

## The metadata and its license

Microsoft describes the Win32 API as metadata: every function, structure,
constant and COM interface, with its layout. Where that metadata comes from
decides its license:

- The source repository on GitHub, `microsoft/win32metadata`, is
  MIT-licensed.
- The NuGet package it publishes, `Microsoft.Windows.SDK.Win32Metadata`,
  which holds the compiled `Windows.Win32.winmd`, is under the Windows SDK
  license terms, not MIT. GUI.Forms does not use it.
- Microsoft's `windows-rs` repository carries the same Win32 metadata as
  text, one file per SDK header, under the MIT license or the Apache
  License 2.0, at the user's choice, copyright Microsoft Corporation.

STXlib takes the `windows-rs` metadata under the MIT license, at a pinned
commit, and generates its Windows API headers from it. Its notice file
(`src/hosted/windows/api/NOTICE` in STXlib) reproduces that license and
states that no Windows SDK, Visual C++, MinGW-w64, Wine or ReactOS header,
and no file of the NuGet package, was read or used. The hand-written parts,
and the C library headers, cite Microsoft's public documentation.

Every input to a Windows build is either MIT-licensed (GUI.Forms, STXlib
and the headers generated from the metadata) or part of LLVM, whose clang,
lld and libc++ are under the Apache License 2.0 with LLVM exceptions. None
of them carries a Windows development kit's license terms, and none is tied
to Windows as a build host.
