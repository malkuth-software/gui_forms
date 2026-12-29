(running-in-a-browser)=
# GUI.Forms in a browser

A GUI.Forms program compiled with Emscripten runs in a web page as the same
program a desktop host runs: the same forms, controls, themes and pixels, and
an event loop that blocks as a desktop loop does. The browser host gives it
GUI.Forms' own window manager on one canvas, a presenter thread that owns
that canvas, and a path from the program's raster to the screen that makes
one copy of each changed pixel and none of the rest.

This page describes that path, what it avoids, and what a program can use
from the page. [Build an app for the web](../build-on/web.md) gives the
build.

## A framebuffer presented from its own thread

GUI.Forms draws every window on the CPU, into a framebuffer: premultiplied BGRA8 pixels in
the program's memory, the same bytes on every host. On the web the question is how those
pixels reach the canvas, and the documented routes each pay for it on every frame.

![Three routes from a software framebuffer to the canvas](diagrams/web-routes.svg)

| | The documented routes | GUI.Forms |
|---|---|---|
| Who owns the canvas | the main thread, or one pthread: Emscripten's [proxied WebGL](https://emscripten.org/docs/api_reference/html5.h.html) sends every GL call to the main thread, and `-sOFFSCREENCANVAS_SUPPORT` pins an `OffscreenCanvas` context to the thread that made it ([html5.h](https://emscripten.org/docs/api_reference/html5.h.html)) | a presenter thread of its own, which never runs program code and never blocks; the page transfers the canvas to it itself ([MDN: `transferControlToOffscreen`](https://developer.mozilla.org/en-US/docs/Web/API/HTMLCanvasElement/transferControlToOffscreen)) |
| How a frame is handed over | GL calls in a proxy queue, or, for a software framebuffer, the whole frame copied into an `ImageData` and drawn with `putImageData` on the main thread (Emscripten's SDL and the SDL port do this); an `ImageData` cannot view shared memory, so the copy is required | the damaged rectangles and the moves written into one record in shared memory, and an atomic doorbell the presenter waits on with [`Atomics.waitAsync`](https://developer.mozilla.org/en-US/docs/Web/JavaScript/Reference/Global_Objects/Atomics/waitAsync) |
| What is copied | the whole frame, every frame: `putImageData` of the canvas, or with `-sOFFSCREEN_FRAMEBUFFER` a full-canvas blit at each commit ([settings reference](https://emscripten.org/docs/tools_reference/settings_reference.html): "at the cost of some performance and latency") | only the damaged rectangles, uploaded with `texSubImage2D` straight from a view of the shared memory, which the [WebGL2 IDL](https://registry.khronos.org/webgl/specs/latest/2.0/webgl2.idl) allows (`[AllowShared]`); the browser's copy into GPU memory is the only one |
| A scroll | a repaint and an upload of the viewport | two blits on the GPU and an upload of the exposed band |
| Pacing | `emscripten_set_main_loop` on the page's animation frame, which runs whether or not anything changed | the presenter's own animation frame ([MDN: worker `requestAnimationFrame`](https://developer.mozilla.org/en-US/docs/Web/API/DedicatedWorkerGlobalScope/requestAnimationFrame)), asked for only when there is a frame to show or an animation running |
| What the program waits for | the main thread's turn, or the swap | about one upload; never a display frame |

Each piece is standard: [OffscreenCanvas in a worker](https://web.dev/articles/offscreen-canvas),
shared memory under [cross-origin isolation](https://web.dev/articles/coop-coep),
`Atomics.waitAsync`, and [streaming compilation](https://web.dev/articles/loading-wasm).
What GUI.Forms adds is the arrangement: a canvas owned by a thread that only presents, fed
from the program's own framebuffer through shared memory, with damage and moves instead of
frames.

**On stock Emscripten.** The path runs on the pinned Emscripten release as it ships.
GUI.Forms makes the canvas handoff, the presenter thread and its wake itself, in its
`--js-library`, rather than through Emscripten's `OFFSCREENCANVAS_SUPPORT`, whose explicit
swap is a no-op on a worker-owned canvas (browsers present it when the callback returns).
Skia's raster takes WebAssembly SIMD128 code of its own rather than Emscripten's emulation of
x86 SSE. The serial steps of Emscripten's start, one by one, are taken out by settings and
by the page shell ({src}`tools/emsdk-patches/README.md` lists each). The toolchain
file keys an emsdk by the SHA-256 of {src}`tools/emsdk-patches/`, which holds no patch,
so any patch would be applied and checked the same way on every machine.

**Measured.** On Chrome on a Mac, an idle page draws 0 frames and makes 0 presents; while it
animates, the presenter draws at the display's 60 frames a second, and a published frame is
on the screen within one display frame (at most 16.9 ms). The largest upload in a frame,
about 2 MB, takes 5.8 to 10.5 ms, and the program waits at most 11 ms for the release.
The table under Measured, below, has the rest, with where each figure was taken.

## Three threads over one memory

![The browser host's three threads and the shared memory between them](diagrams/web-threads.svg)

The program is linked with `PROXY_TO_PTHREAD`, so `main` runs on a pthread
(a Web Worker), not on the browser's main thread. All of the program's
threads share one WebAssembly memory, a `SharedArrayBuffer`.

- **The program thread** runs `main`, the window manager, every window's
  raster and the compose. Its event loop, the nested loops of modal windows
  and the waits for a dialog's answer block here, as they do on a desktop.
- **The browser's main thread** holds the DOM, the canvas element, input,
  resize, visibility, the clipboard, the choosers and the page's fetches.
  It never waits on the program: it posts each DOM event as a portable
  input record ({src}`src/host/surface/input/surface_input.hpp`) into the
  window manager's input queue (the `gf_web_post_*` exports), and it
  answers the program's calls (`gf_web_js_*`), which Emscripten proxies to
  it. No wait of any kind runs on it: the event loop's, a nested modal
  loop's, a dialog's answer, a futex and a pool's join all wait on the
  program's thread or the pool's. For the same reason STXlib has no I/O
  backend on the web. A call that only asks for something (a present on the legacy path,
  display frames, a cursor, pointer capture, the text-input caret, full
  screen) is proxied without waiting; one that needs an answer or must run
  inside the user's gesture (`open_url`, a chooser, the clipboard write,
  the title, the locale) waits for the page's return.
- **The presenter thread** is a pthread the host starts at the beginning.
  The page transfers the canvas to it as an `OffscreenCanvas`
  (`transferControlToOffscreen`), and it makes the WebGL2 context there. Its
  start routine returns with the runtime kept alive, so its worker sits in
  the browser's event loop and never blocks: every step it takes is a
  callback, woken by the present record's doorbell or by its own animation
  frame. Its own `gf_web_js_*` calls run on its thread, not the main
  thread's.
- **The shared pool**, STXlib's threads, runs a frame's split raster and
  picture decoding.

The program and the presenter hand frames to each other through one present
record, a fixed block of shared memory with atomic words. No frame travels in
a message.

The canvas is the one surface of GUI.Forms' own window manager
([GUI.Forms' window manager](the-window-manager.md)), the manager the
framebuffer host uses too. `WebSurfaceHost` supplies the surface, the input
queue and the present call; the manager does the windows, frames, states,
focus, modal blocking and compositing.

This section and the next describe the `presenter` variant, the one a
browser with worker-owned WebGL2 canvases gets;
[How the presenter is chosen](#how-the-presenter-is-chosen) gives how the
others differ.

## One frame to the screen

![One frame, from an input event to pixels on the screen](diagrams/web-frame-path.svg)

1. **Input.** A DOM event becomes a portable input record in the window
   manager's queue and wakes the program's turn.
2. **The turn.** The window manager hands the records to their windows, and
   each window settles, lays out and paints what changed, as on every host
   ([The window loop](the-window-loop.md)). A window draws only while the
   surface can take a frame: no present is with the presenter and the
   surface is active. Otherwise its damage and scroll copies collect, and
   the turn that receives the release draws once over all of it.
3. **Raster.** The window paints its damaged rectangles into its raster,
   premultiplied BGRA8 in shared memory. Large frames are split across the
   pool by their estimated work.
4. **Compose.** When one opaque window covers the canvas with nothing drawn
   over it, as a page's frameless window does, the host is handed that
   window's raster itself (`present_from`): no surface is acquired and
   nothing is copied. While a menu, a popup or a dialog is drawn over it, the
   manager composes the damaged rectangles into one surface instead. The
   raster's scroll copies become the present's moves.
5. **Publish.** The host writes the damaged rectangles and the moves into
   the present record, marks it pending and rings the doorbell, an atomic
   counter the presenter waits on. From here to the release the program
   writes no pixel of what it presented, so the presenter reads stable
   pixels without a copy.
6. **Upload.** The presenter applies the moves on its texture, then uploads
   each damaged rectangle with `texSubImage2D` straight from a view of the
   shared memory. The browser's copy into GPU memory is the only copy of a
   pixel.
7. **Release.** The presenter clears the pending word, notifies it and posts
   the release to the program, whose next paint may start. The program waits
   about one upload, never a display frame.
8. **Display.** In the `presenter` variant, the presenter asks for one
   animation frame of its own worker. That callback draws the texture over the canvas as one quad, and
   the frame shows when the callback returns. Each such frame counts the
   record's display word and notifies it; while a window wants display frames
   (a live surface, an animation), it also posts a frame record, so animation
   is paced by the display.
9. **Receipts.** The release acknowledges each window's held receipts, so a
   window's frame counts as shown once the presenter has uploaded it, at most
   one display frame before it is drawn.

## What the path avoids

Each of these is a cost the browser host does not pay.

**A paint thrown away.** A window never paints a frame the surface cannot
take. Damage that arrives while a present is with the presenter waits, and
one paint covers all of it. Timers stay armed while a present is pending, so
scheduled work never stalls.

**Whole frames.** The present carries damaged rectangles, at most 32 by
default, and the window's damage region keeps at most 64; past either, the
damage becomes one bounding rectangle. `ApplicationConfig::damage_limits` sets
both, up to 256 each, for a page whose damage is many small, scattered
rectangles. The whole canvas is uploaded only when its size changes and after a lost
context.

**A second buffer.** With `present_from` the page shows the window's raster
itself, and the host frees its own surface buffer. A surface is 4 bytes per
device pixel: about 12 MB for a 1024 × 768 page at 2×, about 32 MiB for a
full-screen page on a 4K display (3840 × 2160 device pixels).

**A copy in JavaScript.** The upload reads the shared heap directly
(`UNPACK_ROW_LENGTH` set to the row length), with no staging copy. A browser
that refuses a shared view gets a row copy into a scratch buffer, chosen once,
on the first refused upload.

**Uploading what moved.** A scroll by whole device pixels is a copy, not a
repaint ([Painting and damage](painting-and-damage.md)), and on the web the
copy happens on the GPU:

![A scroll step as a move on the texture and an upload of the exposed band](diagrams/web-scroll-move.svg)

The present record carries up to 8 moves, each a source rectangle and an
offset in device pixels. WebGL2 does not blit within one texture, so the
presenter blits the source into a scratch texture and back at the
destination, before the uploads. Only the band the scroll exposed, and any
other damage, is uploaded. Moves past 8 become rectangles to upload.

**Frames nobody sees.** The presenter draws on its own animation frames.
With nothing to draw and no animation it asks for none, so an idle page
draws nothing at all. A hidden page gets no animation frames and its motion
stops; damage that still arrives is painted and uploaded, and drawn when the
page is shown again.

**Waking the whole pool.** A frame's raster is split by its estimated work,
not by its size. Each task carries its pixels times a cost per kind of
drawing, from one table for every host (measured with stx_skia's
`isa_workload`), and each level of a frame takes one pool slot per megapixel
of translucent fill, at most 8. Below two slots' worth it runs on the
program thread and wakes no worker. On the web a wake is a notify across Web
Workers and a scheduling hop, so a split that does not pay for its wakes is
not made.

**Skia's scalar path.** The toolchain file compiles every unit with
`-msimd128` and no x86 flag, and the stx package's Skia selects WebAssembly
SIMD128 code: its raster pipeline, its blend rows, its swizzles and
premultiplies, written as WebAssembly vectors or as portable vectors the
compiler turns into them. GUI.Forms' own 16-byte kernels take their
WebAssembly SIMD128 blocks the same way. The pixels are the same bytes as
on x86-64 and ARM64: the wasm rows are the x86 rows operation for
operation, and the stx package's test corpora compare them byte for byte.

## How the presenter is chosen

![The presenter variants, chosen once from the page's features](diagrams/web-presenter-variants.svg)

The page chooses once, at the start, from what the browser offers, never
from its name.

| Variant | When | How a frame reaches the screen |
|---|---|---|
| `presenter` | the canvas transfers to a worker, WebGL2 runs on an `OffscreenCanvas`, and the worker has animation frames | the presenter uploads and draws on its own animation frame |
| `page-paced` | as `presenter`, but the presenter's worker has no animation frames: the presenter switches itself to this at its start | the page's animation frame rings the presenter, which draws on that ring |
| `bitmap` | the canvas cannot be transferred, and WebGL2 runs on an `OffscreenCanvas` | the presenter draws into a canvas of its own and posts each frame to the page as an `ImageBitmap`; the page shows the newest in a `bitmaprenderer` canvas and closes the older ones |
| `legacy` | WebGL2 does not run on an `OffscreenCanvas`, or there is none | the page's main thread uploads and draws on its own animation frame |

The presenter is woken by `Atomics.waitAsync` on the doorbell where the
browser has it, and otherwise by a call proxied to its thread. A program
whose thread pool has no worker left for the presenter is presented on the
page's main thread, as `legacy`.

For tests, the page's query forces a variant and a wake:
`gf-present=presenter|page-paced|bitmap|legacy` and `gf-wake=notify|proxied`.
In the page's console, `gfFrameStats()` reads the frame measurements in the
present record, `gfFrameRing()` the last 64 presents (when each was handed
over, released and drawn, its rectangles and moves, and the window manager's
host scrolls in that compose), `gfMemory()` the wasm
memory, the break, dlmalloc's heap, the surface and each thread's stack
(`gfMemory(true)` also counts the pages written), and `gfFrameTest('lose', ms)`
loses the WebGL context for `ms`.

**A lost context.** The presenter releases any present it holds unshown and
posts activation 0: the program stops presenting and keeps its damage. On the
restoration it sets up its texture again and posts activation 1, and the
window manager composes and uploads the whole surface.

## The first frame

![The page's start, from the shell to the first frame](diagrams/web-startup.svg)

**The module starts with the page.** The page shell, `shell.js`, compiles the
program's module itself while it downloads
(`WebAssembly.compileStreaming`), and hands it to Emscripten's loader through
`Module.instantiateWasm`. A script tag that names its program
(`data-program="app.js" data-version="..."`) starts that compile and a
preload of the loader the moment `shell.js` runs, in parallel with the
isolation check and `page.json`; the asset packs follow `page.json`. An app's
page can also preload the module from its head
(`<link rel="preload" as="fetch" crossorigin>`), so its download starts with
the page itself. A declared version that differs from `page.json`'s is set
aside, and its download is wasted. A program that links
`-sPTHREAD_POOL_DELAY_LOAD=1` starts `main` as soon as its own worker has the
module, while the rest of the pool loads behind it.

**Themes are compiled at build time.** A program that declares its themes
with `gui_forms_theme_bakes(<target> THEMES ... FIXED_THEME)` gets each
package theme it names compiled by `theme_check --bake` during the build (the
C++ themes need no compiler), read back and compared
before it is written, so a lossy bake fails the build. The program then names
no part of the theme compiler, and the linker leaves it out: the program
starts with its themes ready, and a run-time compile fails with E990
`theme_compiler_left_out`. `gui_forms_add_inline_styles` compiles a program's
inline styles the same way ([Theme compilation](theme-compilation.md)).

**Pictures decode off the program thread.** `SurfaceRoot::load_png_async`
decodes a PNG on the shared pool and loads it at a later turn of the root's
dispatcher. With a `PictureFitTarget` it also resamples the picture once to
its device size and fit, so each paint of it is a 1:1 copy, and it frees the
full-size decode at once. Decodes run one at a time in the order asked, so the
page's memory peak is one decode's.

**The window shows at its first frame.** A window becomes visible when its
first frame has been presented, as on the desktop hosts. If none has been
within its ceiling (300 ms by default), the whole window is painted at once
and shown with that frame, and the host logs `first-frame-slow`; if that
paint presents nothing, the window is shown with its backdrop and the host
logs `first-frame-failed`.

## Memory

WebAssembly memory grows and never shrinks, so a page's memory is set by its
peak. The browser host is built for wasm32: pointers are 4 bytes, and the
present record and the dialog tickets assume it.

- **The allocator.** GUI.Forms, STXlib and the stx package allocate through
  STXlib's allocator. On wasm32 it reserves 16 MiB regions from the top of the
  heap, and a block larger than 14 MiB takes a mapping of its own sized to it.
  Memory above the heap's top is already zero, so a region zeroes only ranges
  that were written and released. C code's `malloc` is Emscripten's own;
  there is no mimalloc on the web.
- **Thread stacks.** STXlib starts each of its threads with a 1 MiB stack on
  wasm32. A thread STXlib does not start, such as the presenter, takes the
  program's `DEFAULT_PTHREAD_STACK_SIZE`.
- **Buffers sized to need.** A paint group's offscreen layer is made at the
  group's device rectangle within the clip and released after a frame that
  does not use it or uses less than half of it; `present_from` frees the
  host's surface; pictures fit to their device size.
- **The ceiling is the program's.** STXlib's web profile allows growth; the
  program links its own `-sMAXIMUM_MEMORY` and `-sINITIAL_MEMORY`. The
  allocator's regions lie below 2 GiB.

## What a program can use from the page

The browser host reports what a page cannot do in `web_capabilities()`
rather than imitating it, and gives a program the page's own services:

- **Links.** `HostServices::open_url` with a `HostUrlPlacement`: `new_view`
  opens a tab (`noopener`), `this_view` replaces the page. It runs inside the
  press that asked for it, so the browser allows it.
- **Files of the site, on demand.** `gui_forms::request_page_file`
  ({src}`include/gui_forms/platform/page_files.hpp`) asks for a file relative
  to the page and never waits; the page's main thread fetches it and retries
  a failure on a timer (250 ms, doubling to 60 s), writing each failure to
  the console. The arrival is stored, then posted to the window manager as a
  font group's is, and every window lays out again
  (`ApplicationResources::relayout_for_arrived_content`), so text that fell
  back is shaped again. `SurfaceRoot::request_page_file` hands the file to
  its control's callback and lays out no window. `await_page_file` waits for
  an arrival before the first window; the wait is on the arrival, not on a
  fetch.
- **Forms to the site.** `post_page_form` posts urlencoded fields to a path of
  the site without waiting, and `page_form_answer` reads the status, the final
  URL and the body.
- **Interface fonts.** The bundled interface fonts are in `/gui_forms/fonts`
  of the program's file system, from the page's required font groups, which
  load before `main`; `GUI_FORMS_FONT_DIR` names another directory. Lazy font
  groups (`"fonts"` in `page.json`) load afterwards, and the program is told
  of each once its sentinel file exists; every window then lays out again. A
  face looked up before its group arrived stays missing for the run: the font
  set keeps the failed lookup.
- **Fonts on demand.** With `GUI_FORMS_WEB_FALLBACK_FONTS_ON_DEMAND` the
  fallback faces stay out of the module: the site carries them in
  `gui_forms/fonts/` (the files `GUI_FORMS_ON_DEMAND_FONT_FILES` lists), and
  the font set asks for one with `request_page_file` the first time text
  needs a character only it covers. The coverage tables are compiled in, so
  nothing is fetched until such text appears. Until the face arrives the
  text draws missing-glyph boxes; the face is checked against the manifest's
  size and SHA-256 before it is used.
- **Files and saving.** Opening uses the browser's chooser or a drop on the
  canvas: chosen files are copied into the program's file system under
  `/web/files/<request>/`, dropped ones under `/web/drops/<n>/`. A save
  returns a path under `/web/save/<request>/`; when the program closes the
  file it wrote there, the page writes it to the file the browser's save
  chooser picked (`showSaveFilePicker`, where the browser offers it), or
  starts a download. A page has no folder chooser, so the folder dialog is
  the window manager's own: a modal window listing the program's file
  system. Message boxes are drawn in the canvas by the host.
  `"persist"` in `page.json` names a directory that is kept in IndexedDB,
  saved every 30 s and when the page hides or closes.
- **The clipboard.** A browser grants no synchronous read, so the page keeps
  the text of every paste event and of the program's own writes. A paste key
  waits for its paste event, so the program reads the pasted text when it
  handles the key. Writes go to `navigator.clipboard.writeText`; where the
  browser refuses, the copy stays within the page.
- **Moving content.** Content that moves on its own clock (a map, a scene,
  an animation) is rendered offscreen and handed in whole, through a
  [content surface](content-surfaces.md), a [live surface](live-surfaces.md)
  or a `PaintFramebuffer` (`SurfaceRoot::create_framebuffer`) patched into a
  registered image with `ImageRegistry::patch_bgra32_premultiplied_in_place`:
  the program damages only what shows the patched rectangle, the renderer
  copies only that rectangle, and the window uploads only what changed.

A page has no accessibility publication, frame capture, sound cues, clipboard
images, tray icons, window materials, window state reports, or splash screen
before the first window.

## Measured

These figures describe the path; each comes with where it was measured.

| What | Measured | Where |
|---|---|---|
| idle page | 0 display frames and 0 presents in 3 s | Chrome on a Mac, `presenter` |
| display frames while animating | 60 a second, the display's rate | the same |
| largest upload in a frame | 5.8 to 10.5 ms, about 2 MB | the same |
| the program's wait for the release | at most 11 ms | the same |
| publish to drawn | at most 16.9 ms, one display frame | the same |
| full-frame upload from the shared view, against a row copy first | 2.98 ms against 3.45 ms | Chrome on a Mac, 2048 × 1536 |
| a scroll step uploaded whole | 6.5 MB | Chrome on a Mac |
| a scroll step with moves | median 1,285 kpx uploaded (the exposed band of merged 100 px steps), 2 to 14 blits a present | headless Chromium with software WebGL, 2× |
| `ImageBitmap` hop (`bitmap`) | 0.95 ms to transfer, 1.13 ms to show | Chrome on a Mac |
| linear gradient over the canvas | 62.1 ms on Skia's scalar path, 5.5 ms with WebAssembly SIMD128 | wasm on a Linux x64 machine, 2048 × 1536 |
| a 4-megapixel image scaled over the canvas | 196.8 ms scalar, 45.6 ms SIMD128 | the same |
| the same with opacity | 257.5 ms scalar, 50.9 ms SIMD128 | the same |
| 200 translucent anti-aliased rounded rectangles | 22.2 ms scalar, 22.1 ms SIMD128 (the time is in coverage) | the same |
| waking the pool for a frame too small to split | 45 to 60 ms a second of OS time, against 1 to 2 ms of work | Chrome on an Apple M4, 1440 × 900 at 2× |
| a theme built at run time, at the first styled control | 832 ms | headless Chromium on a Linux x64 machine |
| first present, themes baked | 249 to 296 ms from navigation | headless Chrome on an Apple M4, 1280 × 900 at 2×, local server |

## Coming from Windows Forms

A Windows Forms program in a browser has no counterpart. In GUI.Forms the
same program compiles for the page: its event loop, its modal dialogs and its
message boxes block on the program's thread as they do on Windows, and the
page never waits on them. What differs is reported in
`web_capabilities()`, and the page's services above stand in for what a
desktop's file system and shell give.

## Where it lives

- {src}`src/host/web/` — the platform-neutral rules: the present record
  ({src}`src/host/web/page/web_present.hpp`), the input values, the dialogs,
  and `WebSurfaceHost` ({src}`src/host/web/application/web_surface_host.hpp`).
- {src}`src/surface/web/application/web_host.cpp` — the program half: the
  surface host, the presenter thread, publish and release.
- {src}`src/surface/web/page/web_host.js` — the page half, an Emscripten
  `--js-library`: the listeners, the proxied calls, the presenter, its
  variants and the console helpers.
- {src}`src/surface/web/page/web_page_exports.cpp` — the `gf_web_post_*`
  exports through which the page posts DOM events to the program.
- {src}`src/host/surface/manager/surface_manager.cpp` — the window manager's
  turn, the draw gate, compose and `present_from`.
- {src}`web/paint/shell.js` — the page shell, Plan Paint's, served at
  malkuthsoft.com/paint.
- {src}`cmake/emscripten.cmake` — the toolchain file.

## See also

- [Build an app for the web](../build-on/web.md)
- [GUI.Forms' window manager](the-window-manager.md)
- [The window loop](the-window-loop.md)
- [Presentation](presentation.md)
- [Painting and damage](painting-and-damage.md)
- [Theme compilation](theme-compilation.md)
