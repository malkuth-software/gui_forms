# Build, package and distribute

The tools that configure and build GUI.Forms as CI does, pack its test caches, install and verify the SDK, package programs and restore the Windows toolchain. Commands run from the repository root; each Python script prints its options with `--help`. The shared CI tools are template_harness's ([Repository tools](tools.md)).

## Build, install and packaging

`tools/ci_build.py`
: Builds the toolkit exactly as the native CI job does: builds or reuses
  the stx package (the CPU renderer, the stx libraries and STXlib),
  configures with `cmake/llvm.cmake` for the test cache, builds the whole
  tree, installs into a scratch SDK, checks its notices (and on Windows its
  DLLs' imports), and builds and runs `examples/reference/` against it. It
  runs no test of the library: `--test-cache <dir>` packs the test cache
  that gui_forms_tests builds against. It expects the checkout in a
  directory named `gui_forms` and writes to `.build/native-<host>-<arch>/`
  in the workspace that holds it. `--gallery` also builds the programs;
  `--sanitize` builds the sanitizer tree and packs the sanitize test cache
  ([Contributing](contributing.md)); `--install-only` stops after the SDK
  checks.

  ```sh
  python3 tools/ci_build.py --jobs 4 --test-cache ../caches
  ```

`tools/test_cache.py`
: Packs a configured tree's test cache (`pack`): one archive per commit,
  platform and kind (`gui_forms_test_cache-<platform>[-<kind>].tar.gz`,
  with its `.sha256`) holding the installed SDK, the sources the tests read
  and every target's built file, loaded in gui_forms_tests as imported
  targets of the same names. `publish` uploads an archive to the
  `test-cache-<commit>` pre-release. `ci_build.py --test-cache` calls
  `pack`; the deployment jobs (`release.yml`) pack the `programs` kind.

  ```sh
  python3 -B tools/test_cache.py pack --build-dir <tree> --platform macos-arm64 --kind normal --output ../caches
  ```

`tools/tests_checkout.py`
: Finds the gui_forms_tests checkout for the tools that write or read a
  file of the tests: a tool's `--tests-root`, else `GUI_FORMS_TESTS_ROOT`,
  else a `gui_forms_tests` checkout beside this one. Without one, those
  tools leave the tests' files alone and say so.

`tools/abi_tsan.py`
: Builds the ThreadSanitizer tree for the C ABI's thread promises and the
  event stack; see [ThreadSanitizer](../building/sanitized-builds.md#threadsanitizer).

  ```sh
  python3 -B tools/abi_tsan.py --jobs 4
  ```

`tools/build_sdk.py`, `tools/package_sdk.py`
: The source SDK. `package_sdk.py` archives a release's tree with the stx
  checkout `stx.lock` names as `gui-forms-sdk-<version>-source.tar.gz`;
  `build_sdk.py` builds and installs GUI.Forms from that archive (or this
  tree) for one target, with `--features all` adding the optional
  components. A target other than the host's, or the host's with `--cross`,
  is a [cross build](../building/compile-anywhere.md#an-sdk-for-another-target).

  ```sh
  python3 tools/build_sdk.py --target macos-arm64 --prefix /path/to/sdk
  ```

`tools/verify_install.py`
: Builds an independent consumer against an installed SDK prefix and checks
  that requests for missing CMake components fail. `--native` exercises the
  `Application` component, `--relocate` copies the SDK to a new prefix first,
  and `--toolchain` and `--runner` build the consumer with another CMake
  toolchain and run its tests through an emulator. `--feature-components`
  (with `--native`) also builds and runs gui_forms_tests'
  `tests/installed_feature_consumer/` against a `build_sdk.py --features all`
  prefix, through the `TextMasks` and `AudioLoopTransport` components.
  Without it, those two must be rejected. `--sdk-consumer` (with `--native`)
  builds and runs gui_forms_tests' `tests/sdk_consumer/`, which links every
  public component from the prefix's archives (the
  controls, a composite, an application font family, the drawing raster
  seam, `TextMasks` and the C ABI with `gd_get_api_v0`);
  `--sdk-consumer-text-masks OFF` and `--sdk-consumer-c-abi OFF` describe a
  prefix without those components.

  ```sh
  python3 tools/verify_install.py /path/to/prefix --native
  ```

`tools/sdk_consumer_link.py`
: The SDK-consumer link test, gui_forms_tests' `gui_forms_sdk_consumer_link`:
  installs a build tree into a temporary prefix and builds gui_forms_tests'
  `tests/sdk_consumer/` against that prefix alone, configured as the tree
  was. A symbol the installed archives lack fails the link; a separate
  program links `GUIForms::TextMasks` alone, so an empty interface fails
  too. CI's tree builds the text masks for it
  (`GUI_FORMS_BUILD_TEXT_MASKS=ON`, as `build_sdk.py --features all`); in a
  tree without them, or without the C ABI library, it says what it could not
  check and is reported skipped, not passed. With `--configured TREE` it
  builds only the consumer's directory of a tree configured already
  (gui_forms_tests' `tests/installed_consumers`, which one fixture configures
  for the three installed-consumer tests) and runs its tests.

  ```sh
  python3 tools/sdk_consumer_link.py --build-dir build --scratch build/sdk-consumer-link -- -GNinja
  ```

`tools/package_notices.py`
: The notice and runtime rules this tree's packaging shares:
  `copy_notices` copies `packaging/licenses.json`'s notices for a platform
  (`package_abi_library.py`), and `ci_build.py` checks the installed SDK's
  notices and Windows imports against its rules.

gui_forms_devkit's `programs/tools/package_programs.py`
: Packages the programs listed in its `programs/packaging/programs.json` from a build
  directory: an `.app` zip and `pkg` installer on macOS, a zip and NSIS
  installer on Windows, a `tar.gz` and Debian package on Linux, plus
  `SHA256SUMS.txt` and a `packages-<platform>.json` receipt. A program's
  `launch_arguments` go on the Windows Start menu shortcut and the Linux
  launcher (Explore starts with `--product-only`). `--dry-run` prints the
  plan; `--no-installer` writes archives only.

  ```sh
  python3 programs/tools/package_programs.py --build-dir build --version <version> --out dist
  ```

`tools/build_macos_runtimes.py`
: Builds the pinned LLVM runtimes (libc++ and its dependencies) with a
  macOS 14 arm64 minimum; the result is the prefix `GUI_FORMS_LLVM_RUNTIME`
  names. `tools/audit_macos_minimum.py PATH...` rejects Mach-O images outside
  that arm64 / macOS 14 contract.

  ```sh
  python3 tools/build_macos_runtimes.py --work .build/runtimes-work --prefix .build/llvm-runtime
  ```

`tools/prove_compiler_cache.py`
: Builds a clean source snapshot cold through a fresh compiler cache, then a
  relocated copy through the same cache, writes both timings and cache
  statistics to `receipt.json` in the scratch directory and fails if reuse
  changes the binary. Only copies under the scratch directory are edited.

  ```sh
  python3 tools/prove_compiler_cache.py --source . --scratch .build/cache-proof --jobs 4
  ```

`tools/measure_cache_bootstrap.sh`
: Measures what the compiler caches give a newcomer and an app on macOS or
  Linux, one scenario per run, each in its own workspace under a scratch
  directory: the real bootstrap then the smoke build, a cold build, a build
  seeded from another workspace's cache (another path or a newer revision),
  Plan Paint compiling GUI.Forms in its tree, and Plan Paint linking the
  packed SDK. Prints one line per scenario (exit status, seconds,
  cache hits and misses) and keeps the logs; the header lists a full batch.

  ```sh
  sh tools/measure_cache_bootstrap.sh <scratch> cold stable <commit>
  ```

`tools/cache_blast_radius.py`
: Names the changed inputs that make a newer workspace's objects miss an older
  workspace's cache, from Ninja's recorded dependencies: the objects affected,
  the origins of the inputs and the inputs read by the most objects.

  ```sh
  python3 tools/cache_blast_radius.py <old workspace> <new workspace>
  ```

## Windows and Wine

`tools/windows_toolchain.py`
: Restores the Windows tools template_harness pins in
  `harness/windows_toolchain.json` for the host's architecture: LLVM's own
  `clang+llvm-23.1.7-<arch>-pc-windows-msvc` archive (clang, lld, the LLVM
  tools and clang's resource headers), CMake, Ninja and ccache, each checked
  by size and sha256, and puts them on `PATH`. The steps around them run on
  the runner's Git Bash.

  ```sh
  python tools/windows_toolchain.py restore
  ```

`tools/own_runtime.py`
: Builds the Windows own runtime that `cmake/llvm-windows-msvc.cmake` with
  `GUI_FORMS_MSVC_RUNTIME=OWN` links. It fetches STXlib at the commit stx
  pins and the LLVM 23.1.7 source (sha256-pinned), then builds static libc++
  (`_LIBCPP_NO_VCRUNTIME`) with STXlib's `tools/windows_libcxx/build_libcxx.sh`
  and STXlib's `src/hosted/windows/own_runtime` project. A stamp skips a
  build whose inputs match; on macOS it cross builds. `evidence` proves a
  built tree used only that runtime: its `#include` search list, its link
  maps and its DLLs' imports.

  ```sh
  python tools/own_runtime.py build --out .ci/own-runtime --github-env
  python tools/own_runtime.py evidence --build <tree> --dlls <tree>
  ```

`tools/mcp_client.py`
: A small MCP client over a program's standard input and output: it starts a
  GUI.Forms program with `--mcp-fcfs`, sends `initialize` and calls the
  automation's tools (`snapshot`, `act`, `pointer`, `keyboard`, `capture`,
  ...). gui_forms_tests' contention fuzzer drives programs with it. `close` sends a hard
  `disconnect` before it closes the program's input, which alone ends only
  the stdio session. A program can also run a script
  of the same calls by itself: `--mcp-script <file.jsonl>`.

`tools/check_mcp_launch.py`
: Starts each program it is given with `--mcp-fcfs` and checks that it answers
  `initialize` and `tools/list`, then exits after a hard `disconnect`. One line per
  program; exit status 1 when any fails. gui_forms_devkit's package smoke runs
  it on every packaged program, and `examples/reference` on `collection_gallery`.
  It needs a window server (`xvfb-run` on Linux CI).

  ```sh
  python3 tools/check_mcp_launch.py "<build>/GUI.Forms Controls.app/Contents/MacOS/GUI.Forms Controls"
  ```

`tools/run_windows_wine_smoke.sh`, `tools/run_windows_gallery_text_smoke.sh`, `tools/run_windows_gallery_services_smoke.sh`
: Run Windows builds of GUI.Forms Controls and GUI.Forms Graphics under Wine with an automation script and assert
  on the structured log; see [Windows builds from a Mac and under Wine](../building/windows-builds.md#from-a-mac-and-under-wine).
  They need `wine` (`WINE_BINARY`, default `/opt/homebrew/bin/wine`) and
  `rg`. The plain and text smokes accept `GUI_FORMS_EVIDENCE_DIR` to redirect
  their logs and captures.

  ```sh
  tools/run_windows_wine_smoke.sh build-windows-x64
  ```
