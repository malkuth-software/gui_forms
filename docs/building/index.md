# Build from source

This section builds GUI.Forms itself. An application builds against the
prebuilt SDK the GUI.Forms devkit fetches and compiles none of this tree
([Get started](../user/get-started)).

[Installation](../user/install) gives the shortest route to an installed
SDK. This page covers the full build of this repository: its options, its
third-party packages, the test cache the tests build against and the
installed layout. All commands run from the repository root. The toolchain
and builds for other targets are on
[GUI.Forms toolchain and cross builds](compile-anywhere.md) and
[Windows builds](windows-builds.md); sanitizer and
ThreadSanitizer builds are on [Sanitized builds](sanitized-builds.md).

## Standard native build

Configure for your platform as [Installation](../user/install.md#configure-build-install)
describes, then build:

```sh
cmake --build build --parallel
```

Every platform builds with one pinned LLVM release against LLVM's libc++,
and links the C++ runtime statically
([The runtimes](compile-anywhere.md#the-runtimes)). On Linux the X11 host
must be enabled (`-DGUI_FORMS_ENABLE_LINUX_HOST=ON`). The CPU renderer,
`stx_skia` from the stx package, is linked on every platform.

The build produces the libraries, the C ABI library, the form compiler and
the Gallery model. The two Gallery programs, the demonstrators and Explore are
built and packaged in [gui_forms_devkit](https://github.com/malkuth-software/gui_forms_devkit)
against the installed SDK.

## Options

| Option | Default | Effect |
|---|---|---|
| `GUI_FORMS_TEST_CACHE` | OFF | Describe the tree for the test cache (`cmake/TestCache.cmake`); `tools/test_cache.py pack` packs it for [gui_forms_tests](https://github.com/malkuth-software/gui_forms_tests), and `tools/ci_build.py` turns it on |
| `GUI_FORMS_ENABLE_SKIA` | ON | Link the private CPU-only renderer (`stx_skia`), the renderer on every host |
| `GUI_FORMS_ENABLE_MACOS_HOST` | ON on macOS | Build the AppKit host and `GUIForms::Application` |
| `GUI_FORMS_ENABLE_WINDOWS_HOST` | ON on Windows | Build the Win32 DIB host |
| `GUI_FORMS_ENABLE_LINUX_HOST` | OFF | Build the X11 host; requires Linux and Skia |
| `GUI_FORMS_BUILD_AUDIO` | OFF | Build `GUIForms::Audio` |
| `GUI_FORMS_INSTALL_FALLBACK_FONTS` | ON | Embed the nine Noto fallback faces in the font pack, and install their OFL texts as the `fallback_fonts` component ([Fallback fonts](#fallback-fonts)) |
| `GUI_FORMS_DEVELOPMENT_FONT_DIRECTORY` | OFF | Development builds only: read the bundled faces from `GUI_FORMS_FONT_DIR`, or else this checkout's `assets/fonts`, before the embedded pack ([Embedded font pack](#embedded-font-pack)) |
| `GUI_FORMS_HOST_TOOLS_DIR` | empty | The root of a native build of the same commit whose build-time tools a cross build runs; required when cross-compiling ([Cross builds](compile-anywhere.md#cross-builds)) |
| `GUI_FORMS_BUILD_C_ABI` | ON | Build the C ABI library, `gui_forms_abi` (`cmake/CAbi.cmake`) |
| `GUI_FORMS_BUILD_MODULE` | OFF | Build and install the `gui_forms` C++20 module (`import gui_forms;`, `GUIForms::Module`); needs CMake 3.28 or later with Ninja or a Visual Studio generator (`cmake/Module.cmake`) |
| `GUI_FORMS_REFERENCE_ARITHMETIC` | OFF | No floating-point contraction in first-party code, so every CPU gives the same pixels; `tools/ci_build.py` turns it on for the tree the tests build against, and deployment builds leave it off |
| `GUI_FORMS_LTO` | OFF | Link Release builds with ThinLTO (lld of the pinned LLVM reads its bitcode on every platform). Off in the SDK and the CI caches, which carry plain machine code; a program turns it on for its own final release build, and the high-integrity configuration turns it on |
| `GUI_FORMS_HARDENING` | ON | Stack protector, CET or branch protection, Control Flow Guard on Windows, and full RELRO on Linux, for every first-party library and program |
| `GUI_FORMS_WARNINGS` | ON | Compile first-party code with `-Wall -Wextra`; `tools/warning_baseline.py` holds the count of warning sites per directory and fails a build that raises one |
| `GUI_FORMS_WARNINGS_AS_ERRORS` | OFF | Fail the build on any compiler warning in the library and its programs; `tools/ci_build.py`, and so every CI build, turns it on |
| `GUI_FORMS_CHECKED_BORROWS` | OFF | Check borrowed views against their owners; the sanitized tree turns it on. It changes the borrowed types, so a program and its consumers are built one way |
| `GUI_FORMS_BUILD_FORM_COMPILER` | ON (OFF when cross-compiling) | Build and install the form compiler; a cross build runs the host's from `GUI_FORMS_HOST_TOOLS_DIR` either way |
| `GUI_FORMS_BUILD_GALLERY_MODEL` | ON when top level or for the test cache (OFF when cross-compiling without `GUI_FORMS_HOST_TOOLS_DIR`) | Build the Gallery model (the control specimen catalog and the graphics pages), which the tests read and the SDK installs |
| `GUI_FORMS_INSTALL_GALLERY_MODEL`, `GUI_FORMS_INSTALL_LAB` | as `GUI_FORMS_BUILD_GALLERY_MODEL` | Install the Gallery model and the lab controls (`GalleryControls`, `GalleryGraphics`, `Lab`, `DemoControls` components), from which gui_forms_devkit builds GUI.Forms Controls, GUI.Forms Graphics and the demonstrators; `tools/build_sdk.py` and `tools/ci_build.py` set them |
| `GUI_FORMS_LOCALIZABLE_PLUGIN`, `GUI_FORMS_EFFECT_VERIFY` | ON | Build the Clang plugin that records localizable literals and verifies effect programs; without it effects build unverified, with a warning |
| `GUI_FORMS_EFFECT_VERIFY_REQUIRED` | OFF | Fail the configure when effect programs cannot be verified, instead of building them unverified; Linux CI sets it |
| `GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB` | OFF | Bounded transactional DIB frames in the Windows host (development) |
| `GUI_FORMS_MCP` | ON | Build the automation and MCP capability; a launch with `--mcp-shared` or `--mcp-fcfs` (or `GUI_FORMS_MCP=shared|fcfs`) serves MCP on standard input and output, the command folder and the socket, and `--mcp-script <file.jsonl>` runs an automation script; without a flag nothing is served. The transport needs STXlib's `stxlib::mcp`; without it the launch says so. Off in a high-integrity build |
| `GUI_FORMS_MCP_TEST_CONTROLS` | ON in Debug, else OFF | Build the automation's test controls (`control suspend_input`); never in a shipped program |

The `GUI_FORMS_BUILD_TEXT_*` and `GUI_FORMS_BUILD_TEXT_MASKS` options build
development-only text services and probes. They are not installed: a configure with them enabled makes
`cmake --install` stop.

## Third-party dependencies

Dependencies are pinned. This repository carries no third-party sources:
they come from the stx repository at the commit `stx.lock` names, built
once into the stx package (`cmake/Stx.cmake`, `cmake/stx_package/`), which
the build links and never compiles. Configuring builds the package into
`<build>/stx-package` (or `GUI_FORMS_STX_PACKAGE_DIR`) when none is there or
its stamp (the stx commit, the recipe, the compilers, flags and choices)
differs, and reuses it otherwise. `GUI_FORMS_STX_PREFIX` links a package
built elsewhere as it is, and `FETCHCONTENT_SOURCE_DIR_GUI_FORMS_STX` names
a local stx checkout, whose edits each build brings into the package. The
package holds:

| stx path | Contents |
|---|---|
| `stx_skia/` | the CPU renderer, a pruned CPU Skia derivative, with its contract tests in stx's own CI |
| `third_party/unicode/` | the Unicode data |
| `stx_zlib/`, `stx_png/`, `stx_rtf2md/`, `stx_vorbis/` | the first-party compression, PNG, rich-text and Ogg Vorbis libraries |
| `stx_raster3d/` | the first-party 3D rasterizer behind `Plot3DView` |
| `stx_fontpack/` | the font pack: the loader of the embedded fonts and the tool that packs them (FPK3, checked with STXlib's CRC-32C) |
| `stx_json/` | the JSON reader and writer: the one reader of the toolkit's JSON (theme manifests, MCP and tool arguments), and the reader programs use for their own tools' arguments |
| STXlib | built by stx at the commit its own `stxlib.lock` names and installed beside the other packages: the text stack (`stxlib::glyphs`, `stxlib::textlayout`, `stxlib::markdown`), the shared state (`stxlib::state`, a static archive) and the algorithms (`stxlib::algorithms`) |

`stx.lock` is the only pin for both stx and STXlib; audio needs nothing
else (`stxlib::audio` and stx_vorbis are in the stx package). No package
manager is consulted at configure time.

## Tests

The tests live in their own repository,
[gui_forms_tests](https://github.com/malkuth-software/gui_forms_tests). They
never compile GUI.Forms: they build against a **test cache**, one archive
per commit and platform that `tools/ci_build.py --test-cache <dir>` packs
(`tools/test_cache.py`). It holds the installed SDK, this tree's sources and
headers, and every library, object library and program it built, each
loaded there as an imported target of the same name. CI publishes the
caches of every push to `main` as the prerelease `test-cache-<commit>`, and
gui_forms_tests' `gui_forms.lock` names the commit it builds against.
Editing a test recompiles that test. A change here reaches the tests when
they move their pin to it, so a change and its test land as a pair.

This tree's own check is the installed SDK's: its notices, its imports on
Windows, and the installed reference examples (`examples/reference`), which
`ci_build.py` builds and runs against it.

To run the tests against a tree of your own, pack its cache and point
gui_forms_tests at it:

```sh
python3 -B tools/ci_build.py --test-cache ../caches
cd ../gui_forms_tests
python3 tools/ci_tests.py --archive ../caches/gui_forms_test_cache-<platform>.tar.gz --unpinned
```

`ci_build.py --install-only` stops after the SDK checks and packs nothing,
for a consumer's smoke build at a commit that GUI.Forms CI has built.

Three of `ci_build.py`'s checks run only in CI (`GITHUB_ACTIONS=true`): the CERT
clang-tidy gate and the STXC passes' clang gates, on the plain Linux x64 tree, and, on
Linux, the requirement that the effect-verification plugin builds
(`-DGUI_FORMS_EFFECT_VERIFY_REQUIRED=ON`). A local run skips them. To run them on a Linux
build host, set `GITHUB_ACTIONS=true` in the build's environment; the host needs LLVM 23's
development packages and `clang-tidy-23`, as the CI image has.

## Install prefix and SDK layout

`cmake --install build` installs headers, libraries, the CMake package and
the font licenses under `CMAKE_INSTALL_PREFIX`.
[Installation](../user/install.md#what-gets-installed) lists the contents.
CI installs into a scratch prefix and then builds `examples/reference/`
against it, so the installed package is tested on every platform, not only
the build tree.

Calls between GUI.Forms' exported functions bind directly on every
platform (`-fno-semantic-interposition` on the ELF C ABI library), and
interposing GUI.Forms' symbols is unsupported.

### Embedded font pack

GUI.Forms reads its bundled faces from one font pack compiled into `Core`,
never from files beside the program. The build packs every face listed in
`assets/fonts/bundled-fonts.sha256` with the `stx_fontpack` tool, in the
groups of `assets/fonts/font-pack.manifest` (`cmake/FontPack.cmake`). The
`gui_forms_font_pack_round_trip` test in gui_forms_tests checks the built
pack against the files. GUI.Drawing's raster C API reads the same pack. No
face file is installed, copied beside a module, put in a program's bundle
or folder, or packaged by gui_forms_devkit: only the licenses and the
attribution are. [The factory bundle](../user/factory-bundle) describes the
faces and the run-time checks.

At run time the interface group (every Portsmouth face and Carlito) is
decoded as the application starts: `Application::create` publishes its
decode to the core worker pool and returns, so it overlaps the theme compile
and the windows' construction, and text waits for a face only while that
face's group is still decoding. Without the application library (tests,
headless use) it is decoded on the first request for any face. Every other
group is decoded on the first request for one of its faces, on the core
worker pool. Each face is checked against the CRC-32 the pack stores for
it; a refused group is reported once on stderr and by
`bundled_font_pack_refusal()`, and its faces draw as missing.

A build configured with `-DGUI_FORMS_DEVELOPMENT_FONT_DIRECTORY=ON` reads
the directory `GUI_FORMS_FONT_DIR` names, or else this checkout's
`assets/fonts`, and falls back to the pack. Shipped builds leave it off.

### Fallback fonts

The nine Noto fallback faces are about 5.7 MB of font bytes.
`tools/fallback_font_subsets.py` cuts the subsets from the upstream files
and documents each character set. The install has two license components:
`fonts` holds the other faces' licenses and the attribution, and
`fallback_fonts` the Noto OFL texts (`OFL-Noto.txt`, `OFL-NotoSansCJKjp.txt`,
`OFL-NotoEmoji.txt`).

- **SDK install.** `GUI_FORMS_INSTALL_FALLBACK_FONTS` is ON by default, so
  the pack embeds the faces and `cmake --install build` installs their
  licenses. Configure with `-DGUI_FORMS_INSTALL_FALLBACK_FONTS=OFF` to
  leave the faces out, or install the components one at a time with
  `cmake --install build --component fonts` and `--component fallback_fonts`.
  The installed package sets `GUIForms_FALLBACK_FONTS` to the producer's
  choice.
- **App packages.** A program packaged by gui_forms_devkit
  (`programs/tools/package_programs.py`, from
  `programs/packaging/programs.json`) sets `"fallback_fonts": true` or
  `false`, which must match the build's `GUI_FORMS_INSTALL_FALLBACK_FONTS`,
  and the packager stages the Noto licenses to match. A package carries no
  face file.
- **Without them.** With `GUI_FORMS_INSTALL_FALLBACK_FONTS=OFF` the pack
  leaves the faces out (`assets/fonts/font-pack-without-fallback.manifest`).
  Text that only they cover draws as missing glyphs, as for any missing
  face. `bundled_font_diagnostics()` reports `fallback_faces_found` out of
  `fallback_faces_expected` for the most recent lookup, and
  `bundled_font_notice()` names the absent faces. The notice is recorded,
  not written to standard error, because leaving the faces out is a
  deliberate choice.

## See also

- [GUI.Forms library layers](../dev/architecture.md): the components, the
  one-module rule and the boundary checks the build runs.
- [Fast, reproducible builds](fast-builds) and
  [Reusing CI caches](reusing-ci-caches): the compiler cache CI publishes
  per platform, and how to restore it.
- [GUI.Forms builds through template_harness](template-harness): the pinned
  CI tools.

```{toctree}
:hidden:

../user/install
compile-anywhere
windows-builds
sanitized-builds
fast-builds
reusing-ci-caches
template-harness
```
