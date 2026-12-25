# Build an app for the web

A GUI.Forms app runs in a browser through the web host (`src/host/web/README.md`),
built with Emscripten. `tools/web_warm.sh` builds an app's web site from a kept tree, the
same way every time:

- emsdk at the pinned release;
- the native build-time tools;
- the app's own build folder.

Only the first build of a GUI.Forms commit compiles GUI.Forms. A later build compiles
only what changed.

## One command

On the build host (`ssh linux_build`), from a folder that holds `gui_forms/` checked out
at the commit the app builds with:

```sh
sh gui_forms/tools/web_warm.sh path/to/plan-paint
```

The last line it prints is the site folder:

```text
web_warm: key 0c880f45c1ce; tools 0 s, app 69 s
~/webwarm/apps/plan-paint/0c880f45c1ce/site
```

That folder is the whole site: `index.html`, the shell, `page.json`, the module
(`<app>.wasm`, `<app>.js`), its asset packs, and a `.gz` copy beside each large file.
The second argument names a site target other than Plan Paint's `paint-web-site`:

```sh
sh gui_forms/tools/web_warm.sh path/to/app app-web-site
```

The app takes GUI.Forms through `RAINSTAR_TOOLKIT_SOURCE_DIR` and adds it with
`add_subdirectory(... EXCLUDE_FROM_ALL)`, as Plan Paint's `cmake/GUIFormsFrontend.cmake`
does; the script configures it with the Emscripten toolchain file
(`cmake/emscripten.cmake`) and `GUI_FORMS_ENABLE_WEB_HOST=ON`.

## The kept tree

`WEB_WARM_ROOT` (default `$HOME/webwarm`) holds:

| Folder | What it is | Made |
|---|---|---|
| `emsdk-<version>/` | emsdk at the release `cmake/emscripten.cmake` pins, with Emscripten's system-library cache | once per release |
| `host-tools/<key>/` | the native build-time tools (`tools/web_ci.sh host-tools`) | once per key |
| `apps/<app>/<key>/` | the app's Emscripten build folder; `site/` inside it | once per key, then rebuilt in place |
| `ccache/` | the compiler cache of both builds | grows; `CCACHE_MAXSIZE` caps it (default 30G) |
| `llvm-runtime/` | the static LLVM runtime the native tools link | once |

`<key>` is the GUI.Forms commit (12 digits). With `WEB_CI_STX_SOURCE`, which builds
against a local stx checkout in place of the one `stx.lock` names, the stx commit is
appended. When the app's GUI.Forms pin moves, the next run makes new `host-tools/` and
`apps/` folders for the new key. The compiler cache is keyed by file content and path
relative to the root, so the first build of a new key compiles only the files that
differ. A key no app uses any longer can be deleted with its two folders.

The script refuses a GUI.Forms checkout with uncommitted changes, since the key would not
name what was built.

## How long it takes

Measured on the build host (8 threads, `BUILD_JOBS=4`, other jobs running), Plan Paint
against one GUI.Forms commit:

| Build | Time |
|---|---|
| native tools, empty cache | 43 min |
| app, empty cache (GUI.Forms, stx and the app for Emscripten) | 20 min |
| app again, nothing changed | 0.5 s |
| app again, one app source file changed | 68 s (one compile, the link and the gzip copies) |

## What the native tools need

A web build runs GUI.Forms' code generators (the form compiler, the theme check, the
stock icon generator, the stx package's font and SVG packers) on the build machine. They are a native build of the same commit with LLVM 23.1.7
(`cmake/llvm.cmake`), and they link the static LLVM runtime in `llvm-runtime/`
(`GUI_FORMS_LLVM_RUNTIME`; `template_harness/harness/build_linux_runtimes.py` builds it).

On the build host the host's own clang is another release, so the script builds the tools
in the build image `localhost/gf-dev:24.04` with podman, with 4 CPUs
(`WEB_WARM_IMAGE`, `WEB_WARM_CPUS`), mounting the root and the checkouts at their own
paths. Where `clang` on `PATH` is 23.1.7, the tools are built directly.

## On the M4

The M4 (`ssh m4mini`, trees on `/Volumes/Storage`) runs the same script without
podman, with:

- LLVM 23.1.7 first on `PATH`
  ([Installing](https://github.com/malkuth-software/gui_forms_devkit/blob/main/docs/installing.md));
- the macOS static runtime, named with `WEB_WARM_LLVM_RUNTIME`;
- the kept tree on the storage volume.

```sh
export WEB_WARM_ROOT=/Volumes/Storage/webwarm
export WEB_WARM_LLVM_RUNTIME=/Volumes/Storage/webwarm/llvm-runtime/llvm-23.1.7-macos14
sh gui_forms/tools/web_warm.sh path/to/plan-paint
```

The first run installs emsdk into the root. The site folder is the same as on the build
host.

## Look at the site

A threaded Emscripten program needs cross-origin isolation (`Cross-Origin-Opener-Policy:
same-origin`, `Cross-Origin-Embedder-Policy: require-corp`). The site's `.htaccess` sets
both on the web host; any local server must send them too, from `localhost`:

```sh
python3 -c 'import functools,http.server as h
class H(h.SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header("Cross-Origin-Opener-Policy","same-origin")
        self.send_header("Cross-Origin-Embedder-Policy","require-corp")
        super().end_headers()
h.ThreadingHTTPServer(("127.0.0.1",8765),functools.partial(H,directory="SITE")).serve_forever()'
```

Replace `SITE` with the site folder. From a laptop, forward the port
(`ssh -L 8765:127.0.0.1:8765 linux_build`) and open `http://localhost:8765/`.

## The steps one by one

`tools/web_ci.sh` holds each step on its own, as CI runs them:

| Step | What it does |
|---|---|
| `emsdk <dir>` | installs and activates the pinned emsdk in `<dir>` |
| `host-tools <build>` | the native tools a cross build runs |
| `web <emsdk> <host-tools> <build>` | GUI.Forms' own `gui_forms_application` for the browser |
| `stxlib <emsdk> <work>` | STXlib's Emscripten build and its tests under Node |
| `paint <emsdk> <host-tools> <plan-paint> <build>` | Plan Paint's site |

GUI.Forms' `.github/workflows/web.yml` and Plan Paint's run these steps on the build host.

## When a web build fails

- **`EMSDK_PYTHON` is a full path or unset.** Emscripten makes the value absolute
  against each emcc's working directory. A bare `python3` then names a file in the build
  folder, and the emcc that fills an empty system-library cache fails. `web_ci.sh`
  resolves a bare name through `PATH`; the toolchain file refuses a relative one.
- **Every compile check fails.** When a dependency's configure reports
  `Performing Test C_FLAG_Wall - Failed` and headers `not found`, the compiler did not run
  at all, and the configure stops later at something unrelated (libtiff's `CMath`). The
  compiler's own message is in `<build>/CMakeFiles/CMakeConfigureLog.yaml`, under the
  first failed check.
- **A host tool is missing.** `This build runs <tool> ... GUI_FORMS_HOST_TOOLS_DIR has
  none` means the host-tools build is of another commit, or older than the tool. Delete
  `host-tools/<key>/` and run again.
- **CMake 4.2 warns about shared libraries.** Emscripten's platform file warns under
  CMake 4.2.0 to 4.2.5 and 4.3.0 to 4.3.2. GUI.Forms links statically, and the warning
  changes nothing.
