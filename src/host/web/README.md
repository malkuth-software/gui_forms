# The browser host

GUI.Forms in a web page, built with Emscripten (owner decisions, 2026-11-15).
The first program is Plan Paint, at malkuthsoft.com/paint.

## Shape

- **Threads.** The program runs on a worker. It is linked with
  `PROXY_TO_PTHREAD`, so `main` runs on a pthread. Its event loop blocks there
  as a desktop loop does, and so do the nested loops of modal windows and
  dialogs. The browser's main thread holds the DOM, the canvas and WebGL2. It
  never waits on the program.
  - No waiter ever runs on the browser's main thread (owner ruling, web I/O
    study, 2026-12-06): every blocking wait (the event loop's, a nested
    modal loop's, a dialog's answer, a futex, a pool's join) is on the
    program's worker or the pool's threads. The page half only posts to the
    program and answers its proxied calls; STXlib keeps no I/O backend on
    the web for the same reason (its docs/dev/io_layer.md, section 4).
- **Two halves.** The program half (`application/`) is C++. The page half
  (`src/surface/web/page/web_host.js`, an Emscripten `--js-library`) is
  JavaScript. The Emscripten calls live in `src/surface/web/`
  (`application/web_host.cpp` and `page/web_page_exports.cpp`); this folder
  keeps the platform-neutral rules.
  - The page posts DOM events to the program through the `gf_web_post_*`
    exports (`src/surface/web/page/web_page_exports.cpp`). They become the window manager's
    portable input records (`../surface/input/surface_input.hpp`).
  - The program calls `gf_web_js_*`, which Emscripten proxies to the main
    thread.
- **The window manager.** The canvas is the one surface of GUI.Forms' own
  window manager (`../surface/`, shared with the planned framebuffer
  appliance). `WebSurfaceHost` (`application/web_surface_host.hpp`)
  supplies the surface, the input queue and the present call. The manager
  does the windows, frames, states, focus, modal blocking and compositing.
- **Presentation (WebGL2 only).** The manager composes the damaged part of
  the scene into the surface on the CPU and presents its damaged
  rectangles. The host hands them over in the present record
  (`page/web_present.hpp`). On the next animation frame the page uploads
  those rectangles into its one texture, draws it, and posts `presented`.
  The manager writes no pixel of the surface while a present is with the
  page, so the page reads stable pixels without a copy. The windows keep
  painting into their own rasters meanwhile.
  - An `OffscreenCanvas` on the program's thread was not used: a thread that
    blocks in its own loop never commits its frames.
  - This is the one written exception to "no GPU" in `docs/dev/contributing.md`.
- **Files.**
  - Opening uses the browser's file chooser, or a drop on the canvas. The
    chosen files are copied into the program's file system under
    `/web/files/<request>/` (drops under `/web/drops/<n>/`).
  - Saving returns a path under `/web/save/<request>/`. When the program
    closes the file it wrote there, the page writes it to the file the
    browser's save chooser picked (`showSaveFilePicker`, where offered), or
    starts a download.
  - The folder dialog is the window manager's own (a page has no folder
    chooser): a modal window listing the program's file system.
  - Message boxes are drawn by the host.
- **Clipboard.** A browser grants no synchronous read. The page keeps the
  text of every paste event and of the program's own writes. A paste key
  waits for its paste event, so the program reads the pasted text when it
  handles the key. Writes go to `navigator.clipboard.writeText`.
- **Fonts.** The program's bundled interface fonts live in
  `/gui_forms/fonts`, from the page's required font pack. `GUI_FORMS_FONT_DIR`
  overrides the location. Lazy font groups arrive later and are announced to
  the program. A face that was looked up and missing before its group
  arrived stays missing for the run: the bundled font set caches failures.
  This is an open decision (see the queue entry).
- **Fallback faces on demand.** With `GUI_FORMS_WEB_FALLBACK_FONTS_ON_DEMAND`
  the Noto fallback faces are not in the module: the site carries them in
  `gui_forms/fonts/` (the files `GUI_FORMS_ON_DEMAND_FONT_FILES` names), and
  the font set requests one with `request_page_file` the first time text needs
  a character only it covers. The coverage tables are compiled in, so nothing
  is fetched until such text appears. Until the face arrives the text draws
  missing-glyph boxes; the face is checked against the manifest's size and
  SHA-256 before it is used.
- **Files on demand.** `gui_forms::request_page_file` (`gui_forms/platform/page_files.hpp`)
  asks for a file of the site, relative to the page, and never waits: the
  page's main thread runs the browser's fetch and retries a failure on a timer
  (250 ms, doubling to 60 s), writing each failure to the console. The
  arrival is stored, then posted to the window manager like a font group's,
  and every window lays out again (`ApplicationResources::relayout_for_arrived_content`),
  so text that fell back is shaped again with the face. `await_page_file`
  waits for an arrival before a program's first window (Plan Paint's chosen
  translation); the wait is on the event, not on a fetch.

What a page cannot do is reported in `web_capabilities()`, not imitated:
- accessibility publication;
- frame capture;
- sound cues;
- clipboard images;
- tray icons;
- window materials;
- window state reports;
- the splash screen before the first window.

## Building

```sh
cmake -S . -B .build/web -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/emscripten.cmake \
      -DGUI_FORMS_EMSDK=/path/to/emsdk-7.0.3 -DCMAKE_BUILD_TYPE=Release
cmake --build .build/web --target gui_forms_application
```

- The toolchain file pins emsdk 7.0.3 (clang 24.0.0git, libc++ 23.1.3).
- It adds `-pthread -msimd128 -fwasm-exceptions` to every unit, the stx
  package's included.
- stx_skia takes its WebAssembly baseline profile: SIMD128 through Skia's
  SSE4.1 paths.
- A program links `GUIForms::Application`. That library carries the host's
  link options (`--js-library`, `PROXY_TO_PTHREAD`, the exports the page
  calls). The program adds its own settings, for example:

```text
-sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=512MB -sMAXIMUM_MEMORY=4GB
-sSTACK_SIZE=8MB -sDEFAULT_PTHREAD_STACK_SIZE=4MB
```

- The target is wasm32: no `-sMEMORY64` and no `-m64`. The host's
  present record and dialog tickets assume 32-bit addresses
  (`src/surface/web/application/web_host.cpp` asserts it). The C ABI is not built for the browser
  (`cmake/CAbi.cmake`: `gf_abi.h` is a 64-bit contract).
- The pthread pool's link flags (`PTHREAD_POOL_SIZE=8`,
  `PTHREAD_POOL_SIZE_STRICT=2`) belong to STXlib's web profile. GUI.Forms
  sets none of them; a program may resize the pool (The page, below).
  GUI.Forms keeps `PROXY_TO_PTHREAD`.
- The allocator is Emscripten's own (no mimalloc on the web).
- The emsdk root comes from `GUI_FORMS_EMSDK` (a cache entry or the
  environment) or `EMSDK`; nothing names a path. On the M4, STXlib's
  integrator installs emsdk 7.0.3 once and supplies its root.

## The page

`web/paint/` is the hosted shell:
- `index.html`, `shell.css` and `shell.js`;
- `page.json`, listing the program, its asset packs (file_packager
  `--js-output`) and its font groups;
- the module's start: `shell.js` compiles the program's module itself
  (`WebAssembly.compileStreaming`) and hands it to the loader through
  `Module.instantiateWasm`. A page whose script tag names its program
  (`data-program="plan_paint.js" data-version="<page.json's version>"`)
  starts that compile, and a preload of the loader, the moment `shell.js`
  runs, in parallel with the isolation check, `page.json` and the packs.
  Otherwise both start as soon as `page.json` arrives. A page whose head
  also preloads the module (`<link rel="preload" as="fetch" crossorigin>`,
  the same versioned URL) starts its download with the page itself. A
  declared version that differs from `page.json`'s is set aside, and its
  download is wasted;
- the pthread pool: a program that runs more threads than the profile's
  pool links its own `-sPTHREAD_POOL_SIZE=<threads>` (and may add
  `-sPTHREAD_POOL_DELAY_LOAD=1`, so main need not wait for every worker).
  It gives them as link items (`target_link_libraries`), because emcc
  keeps a setting's last value and STXlib's profile comes in the link
  options, which precede the items;
- `tools/emsdk-patches/`, GUI.Forms' patches to the pinned emsdk, which
  `tools/web_ci.sh emsdk` applies (README there);
- `.htaccess`, for COOP/COEP, MIME types, caching and the gzip copies:
  `cmake/web_precompress.cmake` writes `<file>.gz` beside the files a
  program names (the module, the asset packs, the scripts), and a client
  that accepts gzip is sent the copy with `Content-Encoding: gzip`
  (mod_rewrite and mod_headers; without them the files go as they are);
- `coi-serviceworker.js`, the fallback where the front proxy drops the
  isolation headers.

## Tests

- `tests/web_host_rules_tests.cpp` covers the plain C++ parts on every
  platform: the DOM values turned into records, the present record, and the
  dialogs' accept lists and save names.
- The window manager's own tests are listed in `../surface/README.md`.
- The Emscripten parts need a browser.
