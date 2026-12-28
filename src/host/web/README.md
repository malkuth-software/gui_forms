# The browser host

The user documentation is docs/user/running-in-a-browser.md; this file keeps
the host's rules for its maintainers.

GUI.Forms in a web page, built with Emscripten (owner decisions, 2026-11-15).
The first program is Plan Paint, at malkuthsoft.com/paint.

There are two builds. This README describes the threaded one: the program
on a worker, one canvas, memory that grows. The static build
(`GUI_FORMS_WEB_STATIC`, `docs/user/web-static.md`) runs the program on the
page's thread with memory fixed at build time, and puts each window in a
page element of its own (`application/web_region_host.hpp`,
`src/surface/web/application/web_region_host.cpp`,
`src/surface/web/page/web_region_host.js`). It is linked `MODULARIZE`
(`GUIFormsStaticProgram`). It draws at the device pixel ratio up to 2. When
the ratio changes it stops and asks the page for a fresh instance
(`Module.gfRegionRestart`).

## Shape

- **Threads.** The program runs on a worker. It is linked with
  `PROXY_TO_PTHREAD`, so `main` runs on a pthread. Its event loop blocks there
  as a desktop loop does, and so do the nested loops of modal windows and
  dialogs. The browser's main thread holds the DOM, the canvas element, the
  input and the visibility. It never waits on the program. The presenter, a
  thread the host starts, holds the canvas as an `OffscreenCanvas` and its
  WebGL2 context; it never blocks either (Presentation, below).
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
    thread, except the presenter's own, which run on its thread.
- **The window manager.** The canvas is the one surface of GUI.Forms' own
  window manager (`../surface/`, shared with the planned framebuffer
  appliance). `WebSurfaceHost` (`application/web_surface_host.hpp`)
  supplies the surface, the input queue and the present call. The manager
  does the windows, frames, states, focus, modal blocking and compositing.
- **Presentation (WebGL2 only).** The manager composes the damaged part of
  the scene into the surface on the CPU and presents its damaged
  rectangles. The host hands them over in the present record
  (`page/web_present.hpp`) and rings the presenter.
  - **The presenter.** At the start the host starts one more thread, and the
    page transfers the canvas to it as an `OffscreenCanvas`. Its start
    routine returns with the runtime kept alive, so its worker sits in the
    browser's event loop: every step it takes is a callback. It waits on the
    record's doorbell with `Atomics.waitAsync`, or, where a browser lacks it,
    is woken by a call proxied to its thread.
  - **One buffer.** The page is one frameless window covering the canvas,
    so the host presents that window's raster itself (`present_from`) and
    keeps no surface of its own; the manager composes into a surface again
    only while something is drawn over the window.
  - **Upload at once.** On the ring the presenter applies the present's
    moves on its texture, uploads each damaged rectangle with
    `texSubImage2D` straight from a view of the shared memory (the browser's
    copy into GPU memory is the only one; a browser that refuses a shared
    view gets a row copy), releases the surface and posts `presented`. The
    program waits about one upload before it writes the surface again, never
    a display frame. The manager writes no pixel of the surface while a
    present is with the presenter, so it reads stable pixels without a copy.
  - **Display frames.** After an upload the presenter asks for one animation
    frame of its own worker; that callback draws the texture over the
    canvas, and the frame shows when the callback returns. Each such frame
    counts the record's display word up and notifies it, and posts a frame
    record while a live surface animates. With nothing to draw and no
    animation it asks for no further frame. A hidden page gets none.
  - **Fallbacks, chosen once at the start by the page's features.** Where a
    worker has no animation frames, the page's animation frame paces the
    presenter, which draws on that ring. Where a canvas cannot be handed to
    a worker but WebGL2 runs on an `OffscreenCanvas`, the presenter draws
    into one of its own and posts each frame to the page as an `ImageBitmap`,
    which the page shows in a `bitmaprenderer` canvas (the newest wins).
    Where there is no `OffscreenCanvas`, the page's main thread uploads and
    draws on its own animation frame.
  - **Context loss.** A lost context releases any present held and posts
    activation 0; on its restoration the presenter sets up its texture
    again and posts activation 1, and the manager composes and uploads the
    whole surface.
  - `gf-present=presenter|page-paced|bitmap|legacy` and
    `gf-wake=notify|proxied` in the page's query force a variant for tests;
    `gfFrameStats()` in the page's console reads the frame measurements in
    the record, `gfFrameRing()` the last 64 presents (when each was handed
    over, released and drawn, its damaged rectangles and moves, and the
    window manager's host scrolls in that compose), and
    `gfFrameTest('lose', ms)` loses the context for `ms`.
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
- stx_skia takes its WebAssembly profile: `-msimd128` is the only SIMD flag,
  and Skia selects its WebAssembly SIMD128 code (no x86 path).
- A program links `GUIForms::Application`. That library carries the host's
  link options (`--js-library`, `PROXY_TO_PTHREAD`, the exports the page
  calls). The program adds its own settings, for example:

```text
-sINITIAL_MEMORY=256MB -sMAXIMUM_MEMORY=2GB
-sDEFAULT_PTHREAD_STACK_SIZE=256KB
```

- The target is wasm32: no `-sMEMORY64` and no `-m64`. The host's
  present record and dialog tickets assume 32-bit addresses
  (`src/surface/web/application/web_host.cpp` asserts it). The C ABI is not built for the browser
  (`cmake/CAbi.cmake`: `gf_abi.h` is a 64-bit contract).
- The pthread pool's link flags (`PTHREAD_POOL_SIZE=8`,
  `PTHREAD_POOL_SIZE_STRICT=2`) belong to STXlib's web profile. GUI.Forms
  sets none of them; a program may resize the pool (The page, below).
  GUI.Forms keeps `PROXY_TO_PTHREAD`.
- GUI.Forms, STXlib and stx allocate through STXlib's allocator, in 16 MiB
  regions on wasm32; C code's `malloc` is Emscripten's.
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
  pool links its own `-sPTHREAD_POOL_SIZE=<threads>`, counting the host's
  presenter as one (a strict pool with no worker left gives no presenter,
  and the page's main thread presents instead), and may add
  `-sPTHREAD_POOL_DELAY_LOAD=1`, so main need not wait for every worker.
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
