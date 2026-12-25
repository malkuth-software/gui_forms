(running-in-a-browser)=
# Running in a browser

The GUI.Forms browser host runs a program in a web page, built with Emscripten for
wasm32. The program is the same GUI.Forms program a desktop host runs. Its `main` runs on
a worker thread and its event loop blocks there, as a Windows Forms message loop blocks
on its UI thread; the browser's main thread keeps the DOM and the canvas.
[GUI.Forms' window manager](the-window-manager.md) composes every window of the run into
one surface on the CPU, and the page shows that surface on a canvas. Where a Windows Forms
program has one native window per form, a browser program has one canvas for all of them.

## What a web build is for

- **Programs in a page.** Plan Paint is built for the browser with the page shell in
  `web/paint/`, and runs from the GUI.Forms website with nothing installed.
- **Pages that are programs.** A page's content can be a GUI.Forms program, built and
  served the same way: the page shell starts it on its canvas.

## Threads

- **The program's thread.** The host links `-sPROXY_TO_PTHREAD`, so `main` runs on a
  pthread. The event loop, the nested loops of modal windows and dialogs, and every wait
  of the program (a dialog's answer, a futex, a pool's join) run on that thread or the
  pool's threads. `run_web_application` called on the browser's main thread returns 3
  and runs nothing.
- **The page's thread.** The page half, {src}`src/surface/web/page/web_host.js`, is an
  Emscripten `--js-library` and runs only on the browser's main thread. The program calls
  it through `gf_web_js_*`, which Emscripten proxies there:
  - synchronous calls (`attach`, `set_title`, `write_clipboard`, `open_url`, the file and
    color choosers, `locale`) block the program's thread for as long as the page runs
    them;
  - asynchronous calls (`request_present`, `want_frames`, `set_cursor`,
    `pointer_capture`, `place_input`, `full_screen`) block neither thread.
- **Records back.** The page posts DOM events, the end of each present and the choosers'
  answers through the `gf_web_post_*` exports
  ({src}`src/surface/web/page/web_page_exports.cpp`). Each one posts a record into the
  window manager's input queue (`src/host/surface/input/surface_input.hpp`). The queue
  holds up to 4,096 records for wheel turns and pointer moves, and up to 16,384 for every
  other record. Past its bound, a record that carries a level (presented, focus,
  visibility, activation, resize and the like) replaces the oldest queued record of its
  kind, or, with none queued, is added past the bound; any other record is dropped.
- **No waiter on the page's thread.** GUI.Forms runs no wait for the program on the
  browser's main thread: the page posts records and answers proxied calls. It takes
  short locks the program's thread also takes, and waits while that thread holds one: the
  input queue's mutex for each post, the page-file and page-form tables' locks when a
  fetch ends, and the allocator's lock for each string and buffer it hands over.
- **Cross-origin isolation.** Threads need a `SharedArrayBuffer` heap, which a browser
  gives only to a cross-origin isolated page. The server sends
  `Cross-Origin-Opener-Policy: same-origin` and `Cross-Origin-Embedder-Policy:
  require-corp` (`web/paint/.htaccess`). Where a proxy drops them, `coi-serviceworker.js`
  adds them and the page reloads once.

## Presentation to the page

The window manager composes the damage into the surface, premultiplied BGRA8 pixels the
host keeps in the program's memory, and hands it over in the present record
({src}`src/host/web/page/web_present.hpp`): the surface's address and size, up to 8
moves and up to 32 rectangles, in device pixels. The host stores 1 in the record's
`pending` word and asks for an animation frame. On that frame the page:

1. resizes the canvas and its texture when the surface's size changed, and then uploads
   the whole surface;
2. otherwise applies each move to the texture it shows, in order, then uploads each
   rectangle;
3. draws the texture over the canvas;
4. stores 0 in `pending` and posts the `presented` record.

A move is a window's scroll copy: the page moves what it already shows, so only the
exposed band and the damage are uploaded. The surface buffer is kept across presents and
cleared only when its size changes.

The `presented` record carries the time the page drew: the page posts the age of its
draw, and the export stamps the program's steady clock less that age. The window manager
gives that time to every window (`SurfaceRoot::note_presentation_completed`), so
animation follows the frames the page drew. Before the first `presented` record with a
time, the arrival of the page's display-frame records times the windows. "Shown" on the
web means the page has issued its uploads and its draw; the browser composites the canvas
afterwards.

Two costs stay on every present:
- A threaded build's heap is shared memory, so the page copies each uploaded rectangle's
  rows into an ordinary buffer before the upload.
- The page draws the whole texture, whatever the rectangles.

## One frame in flight

One present is with the page at a time. While it is, the window manager writes no pixel
of the surface and no window draws: timers still fire and posted work still runs, and
their damage waits for the turn that takes the `presented` record, which draws once over
all of it and composes. The page posts no display-frame record while a frame is in
flight. A window's paint receipt is acknowledged at the `presented` record. The rules are
on [GUI.Forms' window manager](the-window-manager.md#one-frame-in-flight).

## Hidden and covered pages

- At attach the page posts its starting visibility before any other record, and
  `visibilitychange` posts each change. The window manager dispatches
  `HostOcclusionEvent` to every shown window.
- While `document.hidden` is set, the page presents from a zero-delay timer, as a
  browser runs no animation frames for a hidden page. A frame waiting when the page
  becomes hidden is presented at once. Later presents run at the rate the browser runs a
  hidden page's timers, and the windows draw at that rate.
- The page reads only `document.hidden`. A page covered by another window that still
  reports itself visible gets animation frames at the rate the browser throttles them
  to, and the program presents at that rate. Nothing tells the program it is covered.

## Context loss

When the browser loses the canvas's drawing context, the page posts activation 0. The
window manager gives the surface up: it waits for no present, drops the receipts it held
(a first frame stays owed), and the windows' damage collects. When the context is
restored, the page sets its drawing up again and posts activation 1; the window manager
composes the whole surface, and the page uploads it whole.

## The first frame

Until a window's first frame is drawn, the manager composes what lies beneath its layer:
other windows, or the theme's background. On the window manager the first-show ceiling is
fixed at 300 ms: `ApplicationWindowOptions::first_frame_show_ceiling` is not read there.
The order and the logs are in
[GUI.Forms' window manager](the-window-manager.md#the-first-show).

## Pictures off the program's thread

`SurfaceRoot::load_png_async(encoded, loaded)` loads a PNG without decoding it on the
root's thread, as `PictureBox.LoadAsync` loads without blocking a Windows Forms UI thread.
The file is validated against the root's image limits and decoded to premultiplied BGRA
on the process's shared pool, in turn behind a frame's batch. Its pixels are loaded into
the root's image registry at a later dispatcher turn, where `loaded` runs with the
`ImageLoadResult` (an error as `load_png` reports it). The owned form,
`load_png_async(owner, encoded, loaded)`, loads and calls nothing when `owner` is disposed
or has left the root before the result arrives; a null owner throws
`std::invalid_argument`. Where the process cannot start the decode thread, the decode runs
at the next dispatcher turn on the root's thread. Both forms are root-thread only, and
exist on every host.

## Themes fixed at build time

A program that shows only built-in package themes can declare `FIXED_THEME`
(`gui_forms_theme_bakes(my_app THEMES gui-theme FIXED_THEME)`). The build bakes each
theme with `GUIForms::theme_check --bake`, and the program reads the bakes with no theme
compiler and no theme sheets in its module; `gui_forms_add_inline_styles` compiles inline
styles at build time the same way. The build refuses a source that calls for a run-time compile,
and a compile it cannot see is refused at run time with `E990 theme_compiler_left_out`.
The rules are in
[Theme compilation: themes compiled at build time](theme-compilation.md#themes-compiled-at-build-time).

## Page services

- **Addresses.** `HostServices::open_url(url, placement)` with
  `HostUrlPlacement::this_view` replaces the page with the address, as a link without a
  target does; `new_view`, which `open_url(url)` means, opens it in another tab, as
  `target="_blank" rel="noopener"` does. Only `https://`, `http://` and `mailto:`
  addresses of at most 8 KiB pass. A browser opens a tab only within a user activation, so
  call it from the handler of the press or key that asks for it: the call is proxied
  synchronously and runs on the page within that activation.
- **Files on demand.** `gui_forms::request_page_file`
  ({src}`include/gui_forms/platform/page_files.hpp`) asks for a file of the site of at most
  64 MiB, relative to the page, and never waits: the page's thread fetches it and retries
  a failure after 250 ms, doubling to 60 s, writing each failure to the console. The
  arrival is stored and
  posted to the window manager, and every window lays out again
  (`ApplicationResources::relayout_for_arrived_content`), so text that fell back is shaped
  again with an arrived face. `await_page_file` waits for an arrival before a program's
  first window; the wait is on the arrival event, not on a fetch.
  `report_unusable_page_file` refuses what arrived and fetches it again after 2 s,
  doubling to 60 s.
- **Form posts.** `post_page_form(path, fields)` posts fields to a path of the page's own
  site, relative to the page or from the site's root, never another site, encoded as
  `application/x-www-form-urlencoded` as an HTML form with `method="post"` sends them. It
  returns a `PageFormTicket` at once, or 0, posting nothing, for an unusable path, more
  than 256 fields, more than 1 MiB encoded, a field name or value that is not valid
  UTF-8, 16 posts kept and all still pending, and on any host but the browser. The answer arrives later, and the windows
  lay out again as at a page file's arrival; `page_form_answer(ticket)` hands it over
  once: the
  HTTP status after redirects, whether the site redirected, the address and the first
  64 KiB of the body. A post is never retried. `encode_page_form` gives the encoding.
- **Files.** Opening uses the browser's file chooser, or a drop on the canvas; the chosen
  files are copied into the program's file system under `/web/files/<request>/` (drops
  under `/web/drops/<n>/`). Saving returns a path under `/web/save/<request>/`. When the
  program closes the file it wrote there, the page writes it to the file the browser's
  save chooser picked (`showSaveFilePicker`, where offered), or starts a download. The
  folder dialog is the window manager's own, a modal window listing the program's file
  system. Message boxes are drawn by the window manager.
- **Clipboard.** A browser grants no synchronous read. The page keeps the text of every
  paste event and of the program's own writes. A paste key waits for its paste event, so
  the program reads the pasted text when it handles the key. Writes go to
  `navigator.clipboard.writeText`.
- **Fonts.** The bundled interface fonts live in `/gui_forms/fonts`, from the page's
  required font pack; `GUI_FORMS_FONT_DIR` overrides the location. Lazy font groups
  arrive later and are announced to the program. A face looked up and missing before its
  group arrived stays missing for the run: the bundled font set caches failures. With
  `GUI_FORMS_WEB_FALLBACK_FONTS_ON_DEMAND` the Noto fallback faces stay out of the
  module: the site carries them in `gui_forms/fonts/`, and the font set requests one with
  `request_page_file` the first time text needs a character only it covers. Before the
  face arrives the text draws missing-glyph boxes; the face is checked against the
  manifest's size and SHA-256 before it is used.

What a page cannot do is reported in `web_capabilities()`, not imitated: accessibility
publication, frame capture, sound cues, clipboard images, tray icons, window materials,
window state reports and the splash screen before the first window.

## Limits

| Limit | Value | Past it |
|---|---|---|
| Rectangles in one present record | 32 | the last slot holds the bounds of the rest |
| Moves in one present record | 8 | each further move's destination is uploaded as a rectangle |
| Device rectangles of one compose | 32 | collapsed to their bounds |
| Rectangles in a window's damage (`DamageRegion::maximum_rectangles`) | 64 | collapsed to their bounds |
| Scroll copies in one frame | 16 | the viewport is repainted |
| Surface side | 32,768 device pixels | no surface is acquired |

## Building

A web build compiles GUI.Forms from source with the program: the program adds GUI.Forms
as a source tree, as Plan Paint does. The prebuilt SDK carries no web build.
[Build an app for the web](../build-on/web.md) builds one from source on a Linux machine.

```sh
cmake -S . -B .build/web -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/emscripten.cmake \
      -DGUI_FORMS_EMSDK=/path/to/emsdk -DCMAKE_BUILD_TYPE=Release
cmake --build .build/web --target gui_forms_application
```

- The toolchain file (`cmake/emscripten.cmake`) refuses any emsdk release but the one it
  pins (`GUI_FORMS_EMSDK_VERSION`). It adds `-pthread -msimd128 -fwasm-exceptions
  -sSUPPORT_LONGJMP=wasm` to every unit, the stx package's included.
- The emsdk root comes from `GUI_FORMS_EMSDK` (a cache entry or the environment) or
  `EMSDK`. `tools/emsdk-patches/` holds GUI.Forms' patches to the pinned release.
- stx_skia takes its WebAssembly baseline profile: SIMD128 through Skia's SSE4.1 paths.
- A program links `GUIForms::Application`, which carries the host's link options
  (`--js-library`, `PROXY_TO_PTHREAD`, the exports the page calls). Memory and the thread
  pool belong to the program and STXlib's web profile.
- The target is wasm32: no `-sMEMORY64` and no `-m64`. The present record and the dialog
  tickets assume 32-bit addresses (`web_host.cpp` asserts it). The C ABI is not built for
  the browser (`cmake/CAbi.cmake`: `gf_abi.h` is a 64-bit contract).
- `operator new` is Emscripten's allocator unless the program calls
  `gui_forms_use_library_allocator`, as on the other hosts.
- CI builds the web target (`.github/workflows/web.yml`).

The emsdk patches' key, `EMSDK_PYTHON`, the gzip copies, memory and the thread pool are on
[Build an app for the web](../build-on/web.md).

## The page

`web/paint/` is a hosted shell:
- `index.html`, `shell.css` and `shell.js`;
- `page.json`, listing the program, its version, its asset packs (file_packager
  `--js-output`) and its font groups;
- `.htaccess`, for the isolation headers, MIME types, caching and the gzip copies that
  `cmake/web_precompress.cmake` writes;
- `coi-serviceworker.js`, the isolation fallback.

`shell.js` compiles the program's module itself (`WebAssembly.compileStreaming`, or a
whole compile when the server does not send `application/wasm`) and hands it to the
loader through `Module.instantiateWasm`. A script tag that names its program
(`data-program="plan_paint.js" data-version="<page.json's version>"`) starts that compile,
and a preload of the loader, as soon as `shell.js` runs, beside the isolation check,
`page.json` and the packs; otherwise both start when `page.json` arrives. A page whose
head also preloads the module (`<link rel="preload" as="fetch" crossorigin>`, the same
versioned address) starts its download with the page. A declared version that differs
from `page.json`'s is set aside, and its download is wasted. The shell passes no status
callback, so Emscripten's start sets no status timers.

## Measured

A scroll of 20 wheel steps of 100 px, 50 ms apart, over a long page of text and pictures
built as a GUI.Forms program:

| Measured | Value |
|---|---|
| Presents for the 20 steps | 10-12 |
| Pixels uploaded per present, median | 1,285 kpx |
| Exposed band of the steps one present merges (2-3 steps of 200 device px across 2,048 px) | 0.8-1.2 Mpx |
| The whole canvas | 3.1 Mpx |

Several steps merge into one present, and what a present uploads is their exposed band:
the moves carry the rest of the viewport. Conditions: headless Chromium with software
WebGL (SwiftShader), not a GPU, on a Linux build host running other jobs; a device scale
of 2; the emsdk release `cmake/emscripten.cmake` pins, a Release build; a copy of the page
with every animation still and every picture loaded.

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms in a browser |
|---|---|---|
| Run the UI | `Application.Run` on the UI thread | the program's `main` on a worker; `run_web_application` |
| One window per form | an `HWND` each | a layer each, in one canvas, by GUI.Forms' window manager |
| Open a link | `Process.Start` with `UseShellExecute` | `HostServices::open_url(url, placement)`, from the press's handler |
| Load a picture without blocking | `PictureBox.LoadAsync` | `SurfaceRoot::load_png_async` |
| Post a form to a server | `HttpClient.PostAsync` with `FormUrlEncodedContent` | `post_page_form`, then `page_form_answer` |
| Read a file shipped beside the program | a file beside the executable | `request_page_file`, answered on arrival |

## Where it lives

- {src}`src/surface/web/application/web_host.cpp`: `WebSurfaceHost`, the program half.
- {src}`src/surface/web/page/web_host.js`: the page half.
- {src}`src/surface/web/page/web_page_exports.cpp`: the `gf_web_post_*` exports.
- {src}`src/host/web/page/web_present.hpp`: the present record.
- {src}`include/gui_forms/platform/web_host.hpp` and
  {src}`include/gui_forms/platform/page_files.hpp`: the public entries.
- `web/paint/`: the page shell. `tools/emsdk-patches/`: the emsdk patches.
- Tests: `tests/web_host_rules_tests.cpp` (gui_forms_tests) covers the plain C++ parts on
  every platform: the DOM values turned into records, the present record, and the
  dialogs' accept lists and save names. The window manager's tests are listed on
  [GUI.Forms' window manager](the-window-manager.md#where-it-lives). The Emscripten parts
  need a browser.

## See also

- [GUI.Forms' window manager](the-window-manager.md)
- [GUI.Forms presentation](presentation.md)
- [GUI.Forms host capabilities](hosts-and-capabilities.md)
- [Build an app for the web](../build-on/web.md)
- [Running on a framebuffer](running-on-a-framebuffer.md)
