# Build an app for the web

A GUI.Forms program runs in a browser through the GUI.Forms browser host, built with
Emscripten ([GUI.Forms in a browser](../user/running-in-a-browser.md) gives the host's
threads, its path to the screen and what a program can use from the page). The route on this page builds GUI.Forms from source together with
the app, in the steps of {src}`tools/web_ci.sh`, which GUI.Forms' CI and Plan Paint's CI
run. It needs an app that takes GUI.Forms as source and has a site target and a page
shell, as Plan Paint does.

There are two builds. The threaded one, which this page builds, runs the program on a
worker with one canvas and memory that grows. The static build (`GUI_FORMS_WEB_STATIC`,
[the static web build](../user/web-static.md)) runs the program on the page's thread with
memory fixed at build time, and puts each window in a page element of its own
({src}`src/surface/web/application/web_region_host.cpp`,
{src}`src/surface/web/page/web_region_host.js`). It is linked `MODULARIZE`
(`GUIFormsStaticProgram`) and draws at the device pixel ratio up to 2; when the ratio
changes it stops and asks the page for a fresh instance (`Module.gfRegionRestart`).

A web build is a cross build. Emscripten compiles the program, and GUI.Forms' build-time
tools run on the build machine as a native build of the same GUI.Forms checkout, which the
cross build takes through `GUI_FORMS_HOST_TOOLS_DIR`. They are the tools
{src}`cmake/HostTools.cmake` registers, among them the form compiler, the theme check and
the stock icon generator, and the stx package's `stx_fontpack_tool` and `stx_svg_pack`.

## What the app needs

- **GUI.Forms as source.** A cache path `RAINSTAR_TOOLKIT_SOURCE_DIR` and
  `add_subdirectory("${RAINSTAR_TOOLKIT_SOURCE_DIR}" toolkit EXCLUDE_FROM_ALL)`, as Plan
  Paint's `cmake/GUIFormsFrontend.cmake` does.
- **A site target.** Under `if(EMSCRIPTEN)`, a custom target that copies the program's
  `.js` and `.wasm`, copies the page shell, writes `page.json`, packs the program's files
  with Emscripten's `file_packager.py --js-output`, and runs
  {src}`cmake/web_precompress.cmake` on what the page downloads. Plan Paint's is
  `paint-web-site`, which writes `<build>/site`. Every path in its site is relative, so the
  folder serves from any directory of any host.
- **A page shell.** {src}`web/paint/` holds `index.html`, `shell.css`, `shell.js`,
  `coi-serviceworker.js` and `.htaccess`. It is Plan Paint's shell: its title and error
  messages name Plan Paint, and another app copies and edits it. `page.json` names the
  program, its version, its asset packs and its font groups (the header of `shell.js` lists
  the fields).

GUI.Forms' release builds the prebuilt SDK for macOS, Windows and Linux only
({src}`.github/workflows/release.yml`). A program built on the prebuilt SDK has no web
route.

## What the build machine needs

The route as CI runs it, on a Linux x64 machine (the CI jobs run on `ubuntu-24.04`):

- A workspace folder holding the GUI.Forms checkout as `gui_forms/`, and
  `template_harness/` at the commit {src}`harness.lock` names, for the native tools.
- git, CMake, Ninja and `patch`; ccache where the build uses it as the compiler launcher,
  as the CI jobs do.
- Python 3.10 or later for emsdk, which `EMSDK_PYTHON` may name (GUI.Forms' CI sets
  `/usr/bin/python3`).
- LLVM 23.1.7: `clang`, `clang++` and the same release's `ld.lld` beside `clang`
  ({src}`cmake/llvm.cmake` stops without that `ld.lld`, and on an `lld` of another
  release). On `ubuntu-24.04`, the harness's `harness/install_linux_ci_packages.sh`
  installs LLVM's release archive as `/usr/lib/llvm-23`.
- The static LLVM runtime the native tools link, named by the environment variable
  `GUI_FORMS_LLVM_RUNTIME` and built by the harness:
  `python3 template_harness/harness/build_linux_runtimes.py --work <dir> --prefix <dir>`.
- What the app itself adds: Plan Paint's image formats also take meson
  (`cmake/ImportFormats.cmake`).

## The steps

From the workspace folder, with `BUILD_JOBS` (default 4) for the parallel jobs:

| Step | What it does |
|---|---|
| `emsdk <dir>` | clones emsdk, installs and activates the release {src}`cmake/emscripten.cmake` pins (7.0.3), and applies the patches in {src}`tools/emsdk-patches/`, keyed by their SHA-256 (the folder holds none, and the key is `none`); does nothing when that release with that key is there |
| `host-tools <build>` | builds `gui_forms_host_tools`, then checks that every tool the build recorded and the stx package's two tools exist |
| `pack <host-tools> <archive.tar>` | packs those tools relative to the working directory, for a later job that unpacks them at the same paths |
| `web <emsdk> <host-tools> <build>` | GUI.Forms' own `gui_forms_application` for the browser |
| `stxlib <emsdk> <work>` | STXlib at the commit stx's `stxlib.lock` names, built, then every test under Node with a 60 s timeout |
| `paint <emsdk> <host-tools> <plan-paint> <build>` | Plan Paint's `paint-web-site`, then a check of the site |

```sh
sh gui_forms/tools/web_ci.sh emsdk "$PWD/emsdk"
sh gui_forms/tools/web_ci.sh host-tools "$PWD/.build/web-host-tools"
sh gui_forms/tools/web_ci.sh paint "$PWD/emsdk" "$PWD/.build/web-host-tools" path/to/plan-paint "$PWD/.build/web"
```

- **The emsdk key.** `web`, `stxlib` and `paint`, and the toolchain file's configure,
  refuse an emsdk whose recorded patch key differs from the checkout's; `emsdk` reverses
  the recorded patches, applies the checkout's and clears Emscripten's cache.
- **`EMSDK_PYTHON`.** `web_ci.sh` resolves a bare name through `PATH`; a configure run
  directly takes a full path or no value.
- **The environment.** `web_ci.sh` and the toolchain file need only `GUI_FORMS_EMSDK` (or
  `EMSDK`); do not source `emsdk_env.sh`, which resets `EM_CACHE` to the emsdk's own cache
  folder. `use_emsdk` takes `EM_CACHE` from the environment, or `<emsdk>/cache` when it is
  unset; that folder must be writable by the user who builds. ctest runs each test under
  the Node that was on `PATH` when the tree was configured.
- **A complete site.** `paint` fails unless `<build>/site` holds a non-empty `index.html`,
  `shell.js`, `page.json`, `plan_paint.js`, `plan_paint.wasm`, `assets.js` and
  `assets.data`.

`paint` names Plan Paint's target and files. Another app runs `emsdk` and `host-tools`,
then configures itself as `paint` configures Plan Paint, and builds its own site target:

```sh
cmake -S path/to/app -B .build/web -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/gui_forms/cmake/emscripten.cmake" -DGUI_FORMS_EMSDK="$PWD/emsdk" \
  -DRAINSTAR_TOOLKIT_SOURCE_DIR="$PWD/gui_forms" -DGUI_FORMS_ENABLE_WEB_HOST=ON \
  -DGUI_FORMS_HOST_TOOLS_DIR="$PWD/.build/web-host-tools"
cmake --build .build/web --target my-app-web-site
```

Plan Paint also passes `-DRAINSTAR_SYSTEM_CODECS=OFF`, an option of its own.

GUI.Forms' {src}`.github/workflows/web.yml` runs `host-tools`, `pack`, `emsdk`, `web` and
`stxlib`, on the self-hosted runner `vars.LINUX_X64_RUNNER` names for events from the
repository itself and on `ubuntu-24.04` otherwise. Plan Paint's `web.yml` runs
`host-tools`, `emsdk` and `paint` from its pinned GUI.Forms checkout on `ubuntu-24.04`, and
uploads the site as the artifact `plan-paint-web-site`.

## Serve the site

- **Cross-origin isolation.** The program runs on threads over shared memory, which a
  browser allows only on a page served with `Cross-Origin-Opener-Policy: same-origin` and
  `Cross-Origin-Embedder-Policy: require-corp`. The shell's `.htaccess` sets both on an
  Apache host that applies it, with mod_headers. Where the host does not,
  `coi-serviceworker.js` adds them after one reload, in a secure context only (HTTPS, or
  `localhost`).
- **`application/wasm`.** `shell.js` compiles the module while it downloads only when it
  arrives with that type, and compiles it whole otherwise. `.htaccess` sets it.
- **Precompressed copies.** `web_precompress.cmake` writes a brotli copy, `<file>.br`
  (quality 11, a 16 MiB window), beside each file a site target names, with the emsdk's
  Node (`GUI_FORMS_WEB_NODE`), and rewrites it only when the file is newer. A `page.json`
  with `"compression": "br"` has `shell.js` ask for each file's copy by its URL
  (`<file>.br?v=<version>`), the module, the packs and the files the program fetches
  alike, so a cache that keeps files by their URL keeps them. With mod_headers,
  `.htaccess` sends each copy with the file's own type and `Content-Encoding: br`, which
  every current browser decodes over HTTPS; without mod_headers the client receives the
  compressed bytes with no `Content-Encoding`, and the page does not start.
- **Plain files at mode 644.** wasm-ld writes the module as an executable file, and the
  site target's copy keeps the mode. No file of the site needs to be executable: publish
  every file at 644.

A local server must send the two headers too:

```sh
python3 -c 'import functools,http.server as h
class H(h.SimpleHTTPRequestHandler):
    extensions_map = {**h.SimpleHTTPRequestHandler.extensions_map, ".wasm": "application/wasm"}
    def end_headers(self):
        self.send_header("Cross-Origin-Opener-Policy","same-origin")
        self.send_header("Cross-Origin-Embedder-Policy","require-corp")
        super().end_headers()
h.ThreadingHTTPServer(("127.0.0.1",8765),functools.partial(H,directory="SITE")).serve_forever()'
```

Replace `SITE` with the site folder and open `http://localhost:8765/`. A browser treats
`localhost` as a secure context; from another machine, forward the port over SSH.

## Warm builds

{src}`tools/web_warm.sh` builds an app's site from a kept tree, so a second build
compiles only what changed:

```sh
sh gui_forms/tools/web_warm.sh path/to/app [site-target]
```

- The tree is `WEB_WARM_ROOT` (default `$HOME/webwarm`). It keeps emsdk at the pinned
  release with its system-library cache, the native tools under `host-tools/<key>`, the
  app's build folder under `apps/<app>/<key>`, one ccache both builds share, and the LLVM
  runtime the native tools link.
- `<key>` is the GUI.Forms checkout's commit, with the stx commit appended when
  `WEB_CI_STX_SOURCE` replaces the pinned stx. A checkout with uncommitted changes is
  refused, because the tree is keyed by commit.
- ccache hashes paths under the root relative to the build folder, so build folders of
  the same depth share their hits.
- Where the machine's clang is not LLVM 23.1.7, the native tools are built in a container
  image that has it (`WEB_WARM_IMAGE`, with `WEB_WARM_CPUS` CPUs).
- The site's path is the last line printed. The target defaults to `paint-web-site`.

## The toolchain file

{src}`cmake/emscripten.cmake` is the toolchain file for GUI.Forms and for every consumer
that builds with it.

- **The emsdk.** It pins emsdk 7.0.3 and finds it through `GUI_FORMS_EMSDK` (a cache
  entry or the environment) or `EMSDK` (set by `emsdk_env.sh`); no path is written in the
  file. Emscripten's clang is its own snapshot, so on this target the emsdk release, not
  LLVM 23.1, is the compiler contract.
- **The flags.** Every unit, the stx package's included, takes `-pthread -msimd128
  -fwasm-exceptions -sSUPPORT_LONGJMP=wasm`. `-msimd128` is the only SIMD flag: no target
  passes `-msse*`, so no x86 intrinsic path or Emscripten's SSE emulation is compiled.
  Exceptions and `longjmp` are native WebAssembly ones, with no JavaScript emulation and no
  Asyncify.
- **wasm32.** The target is wasm32: no `-sMEMORY64` and no `-m64`. The host's present
  record and dialog tickets assume 4-byte addresses, and
  {src}`src/surface/web/application/web_host.cpp` asserts it. The C ABI is not built for
  the browser ({src}`cmake/CAbi.cmake`): `gf_abi.h` is a 64-bit contract.
- **`malloc`.** C code's `malloc` is Emscripten's own; there is no mimalloc on the web.

## Memory and the thread pool

`GUIForms::Application` carries the host's link options (`--js-library`,
`PROXY_TO_PTHREAD`, the exports the page calls). Memory belongs to the program. STXlib's web
profile links `PTHREAD_POOL_SIZE=8`, `PTHREAD_POOL_SIZE_STRICT=2`, `ABORTING_MALLOC=0`,
`ALLOW_MEMORY_GROWTH=1` and a 4 MiB main stack; STXlib starts each of its own threads with
a 1 MiB stack on wasm32. The program sets its ceiling and the stacks of the threads STXlib
does not start, such as the presenter:

```cmake
if(EMSCRIPTEN)
  set_target_properties(my-app PROPERTIES OUTPUT_NAME my_app SUFFIX ".js")
  target_link_libraries(my-app PRIVATE
    -sINITIAL_MEMORY=256MB -sMAXIMUM_MEMORY=2GB -sDEFAULT_PTHREAD_STACK_SIZE=256KB)
endif()
```

- **The ceiling.** STXlib's allocator keeps its regions below 2 GiB, so a ceiling above
  2 GiB gains nothing for GUI.Forms' own allocations.
- **The pool.** A program that runs more threads than the profile's pool links its own
  `-sPTHREAD_POOL_SIZE=<threads>`, counting the host's presenter as one; with a strict pool
  and no worker left, there is no presenter, and the page's main thread presents. A
  program may add `-sPTHREAD_POOL_DELAY_LOAD=1`, so `main` does not wait for every worker
  to load the module.
- **Link items, not link options.** emcc keeps a setting's last value, and STXlib's profile
  comes in the link options, which precede the link items. A program's own settings go in
  `target_link_libraries`, as above.

## Debugging

- **A program that stops.** Relink with `-sASSERTIONS=1 --profiling-funcs` added to the
  program's `target_link_options`. `ASSERTIONS` is off at `-O1` and above, and turns on
  `EXCEPTION_STACK_TRACES`; `--profiling-funcs` keeps the function names. The build relinks
  the program without recompiling its sources. The shell writes the program's output to
  the console (`console.log`, and `console.error` for errors) and shows the abort reason on
  the page.
- **Pixel counts.** The blend and opaque study
  ({src}`include/gui_forms/diagnostics/blend_study/blend_study.hpp`) counts in GUI.Forms'
  frame sequence, so it counts on the web as on the desktop. The shell sets no environment
  variables: a program calls
  `gui_forms::set_blend_study_default(gui_forms::BlendStudyMode::counters)`, reads a
  window's `SurfaceRoot::blend_study_snapshot()`, and writes it with
  `blend_frame_counters_json`. The heat map modes count too, but only the macOS host
  composites a heat map; GUI.Forms' window manager, which the browser host presents
  through, draws none.

## When a web build fails

| Message | Cause and remedy |
|---|---|
| `No ld.lld beside <clang>` | `clang` on `PATH` has no `ld.lld` of its release beside it; install LLVM 23.1.7's release archive, or name its `ld.lld` with `GUI_FORMS_LLD` |
| `Set GUI_FORMS_LLVM_RUNTIME to the LLVM 23.1.7 Linux runtime prefix` | build the runtime with `build_linux_runtimes.py` and name its prefix |
| `does not hold this checkout's emsdk patches`, `carries emsdk patches <key>, not this checkout's` | the emsdk folder records another patch key; run `web_ci.sh emsdk <dir>` |
| `GUI.Forms' web host needs emsdk <version>` | `GUI_FORMS_EMSDK` names another release |
| `EMSDK_PYTHON is ...; give its full path` | the variable is relative; give the full path or unset it |
| `emcc cannot build a threaded program:` | the toolchain files skip CMake's compiler checks, so a broken emcc shows first as threads not found; the log printed after the message is emcc's own error |
| `web_ci: the site lacks <file>` | the site target did not produce one of the seven files `paint` checks |
| `GUI.Forms' browser target requires cmake/emscripten.cmake as the toolchain file` | the tree was configured with `emcmake` or Emscripten's own toolchain file; configure with `-DCMAKE_TOOLCHAIN_FILE=<gui_forms>/cmake/emscripten.cmake -DGUI_FORMS_EMSDK=<emsdk>`, in a fresh build folder |
| `cache directory "<dir>" is not writable`, then `Could NOT find Threads` | Emscripten's cache belongs to another user (an emsdk installed by a container or another account); set `EM_CACHE` to a folder you can write |
| every test `***Not Run`, or `ended (permission denied)` | no Node was on `PATH` when the tree was configured, so CMake set no emulator and ctest runs each `.js` file directly; put the emsdk's `node/<version>/bin` on `PATH` and configure a fresh tree |
