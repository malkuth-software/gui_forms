(running-in-a-browser)=
# Running in a browser

The GUI.Forms browser host runs a program in a web page, built with
Emscripten. GUI.Forms' window manager
([GUI.Forms' window manager](the-window-manager.md)) composes the program's
windows into one surface, and the page shows that surface on a canvas. The
program is the same GUI.Forms program a desktop host runs.

## Shape

- **Threads.** The program runs on a worker. It is linked with
  `PROXY_TO_PTHREAD`, so `main` runs on a pthread. Its event loop blocks
  there as a desktop loop does, and so do the nested loops of modal windows
  and dialogs. The browser's main thread holds the DOM and the canvas, and
  never waits on the program: every blocking wait (the event loop's, a
  nested modal loop's, a dialog's answer, a futex, a pool's join) is on the
  program's worker or the pool's threads. The page half only posts to the
  program and answers its proxied calls.
- **Two halves.** The program half is C++
  ({src}`src/surface/web/application/web_host.cpp`, with the
  platform-neutral rules in `src/host/web/`). The page half,
  {src}`src/surface/web/page/web_host.js`, is an Emscripten `--js-library`.
  - The page posts DOM events to the program through the `gf_web_post_*`
    exports ({src}`src/surface/web/page/web_page_exports.cpp`). They become
    the window manager's portable input records.
  - The program calls `gf_web_js_*`, which Emscripten proxies to the main
    thread.
- **The window manager.** The canvas is the window manager's one surface.
  `WebSurfaceHost` (`src/host/web/application/web_surface_host.hpp`)
  supplies the surface, the input queue and the present call; the manager
  does the windows, frames, states, focus, modal blocking and compositing.
- **Presentation.** The manager composes the damaged part of the scene into
  the surface on the CPU and presents its damaged rectangles in the present
  record (`src/host/web/page/web_present.hpp`). On the next animation frame the page uploads
  those rectangles into the canvas's one texture, draws it, and posts
  `presented`. One present is with the page at a time, and the manager
  writes no pixel of the surface while it is. With a shared heap (a
  threaded build) the page copies each rectangle's rows into a scratch
  buffer before the upload. The program draws nothing through the canvas:
  the texture only shows the surface the window manager composed.
  An `OffscreenCanvas` on the program's thread is not used: a thread that
  blocks in its own loop never commits its frames.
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
  `/gui_forms/fonts`, from the page's required font pack;
  `GUI_FORMS_FONT_DIR` overrides the location. Lazy font groups arrive later
  and are announced to the program. A face that was looked up and missing
  before its group arrived stays missing for the run: the bundled font set
  caches failures.
- **Fallback faces on demand.** With `GUI_FORMS_WEB_FALLBACK_FONTS_ON_DEMAND`
  the Noto fallback faces are not in the module: the site carries them in
  `gui_forms/fonts/` (the files `GUI_FORMS_ON_DEMAND_FONT_FILES` names), and
  the font set requests one with `request_page_file` the first time text
  needs a character only it covers. The coverage tables are compiled in, so
  nothing is fetched until such text appears. Until the face arrives the
  text draws missing-glyph boxes; the face is checked against the
  manifest's size and SHA-256 before it is used.
- **Files on demand.** `gui_forms::request_page_file`
  (`gui_forms/platform/page_files.hpp`) asks for a file of the site,
  relative to the page, and never waits: the page's main thread runs the
  browser's fetch and retries a failure on a timer (250 ms, doubling to
  60 s), writing each failure to the console. The arrival is stored, then
  posted to the window manager like a font group's, and every window lays
  out again (`ApplicationResources::relayout_for_arrived_content`), so text
  that fell back is shaped again with the face. `await_page_file` waits for
  an arrival before a program's first window; the wait is on the event, not
  on a fetch.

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
      -DGUI_FORMS_EMSDK=/path/to/emsdk -DCMAKE_BUILD_TYPE=Release
cmake --build .build/web --target gui_forms_application
```

- The toolchain file (`cmake/emscripten.cmake`) pins the emsdk release it
  accepts and adds `-pthread -msimd128 -fwasm-exceptions` to every unit,
  the stx package's included.
- stx_skia takes its WebAssembly baseline profile: SIMD128 through Skia's
  SSE4.1 paths.
- A program links `GUIForms::Application`. That library carries the host's
  link options (`--js-library`, `PROXY_TO_PTHREAD`, the exports the page
  calls). The program adds its own settings, for example:

  ```text
  -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=512MB -sMAXIMUM_MEMORY=4GB
  -sSTACK_SIZE=8MB -sDEFAULT_PTHREAD_STACK_SIZE=4MB
  ```

- The target is wasm32: no `-sMEMORY64` and no `-m64`. The host's present
  record and dialog tickets assume 32-bit addresses (`web_host.cpp` asserts
  it). The C ABI is not built for the browser (`cmake/CAbi.cmake`:
  `gf_abi.h` is a 64-bit contract).
- The pthread pool's link flags (`PTHREAD_POOL_SIZE`,
  `PTHREAD_POOL_SIZE_STRICT`) belong to STXlib's web profile; GUI.Forms and
  its programs set none of them.
- The allocator is Emscripten's own.
- The emsdk root comes from `GUI_FORMS_EMSDK` (a cache entry or the
  environment) or `EMSDK`; nothing names a path.
- CI builds the web target (`.github/workflows/web.yml`).

## The page

`web/paint/` is a hosted shell:
- `index.html`, `shell.css` and `shell.js`;
- `page.json`, listing the program, its asset packs (file_packager
  `--js-output`) and its font groups;
- `.htaccess`, for COOP/COEP, MIME types, caching and the gzip copies:
  `cmake/web_precompress.cmake` writes `<file>.gz` beside the files a
  program names (the module, the asset packs, the scripts), and a client
  that accepts gzip is sent the copy with `Content-Encoding: gzip`
  (mod_rewrite and mod_headers; without them the files go as they are);
- `coi-serviceworker.js`, the fallback where the front proxy drops the
  isolation headers.

## Tests

- `tests/web_host_rules_tests.cpp` (gui_forms_tests) covers the plain C++
  parts on every platform: the DOM values turned into records, the present
  record, and the dialogs' accept lists and save names.
- The window manager's own tests are listed on
  [GUI.Forms' window manager](the-window-manager.md#where-it-lives).
- The Emscripten parts need a browser.

## See also

- [GUI.Forms host capabilities](hosts-and-capabilities.md)
- [Running on a framebuffer](running-on-a-framebuffer.md)
