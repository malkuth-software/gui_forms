(web-static)=
# The static web build: windows in page elements

The static web build puts a GUI.Forms program into an ordinary HTML page.
The page stays HTML; each window of the program sits in a page element
that names it, at that element's size. The program runs on the page's own
thread, and its memory is one block fixed when it is built.

Use it for the parts of a page that are a program, such as a form, a
picture of a theme or a live viewer. A program that needs threads or memory
that grows, such as an editor, is the threaded web build
({src}`src/host/web/README.md`) in a page or a frame of its own.

## Building

Configure with the Emscripten toolchain and `GUI_FORMS_WEB_STATIC=ON` on
the command line. The toolchain file reads the option before the project
starts:

```sh
cmake -S . -B .build/web-static -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/emscripten.cmake \
      -DGUI_FORMS_EMSDK=/path/to/emsdk-7.0.3 -DCMAKE_BUILD_TYPE=Release \
      -DGUI_FORMS_WEB_STATIC=ON \
      -DGUI_FORMS_WEB_STATIC_MEMORY_BYTES=33554432 \
      -DGUI_FORMS_WEB_STATIC_LINEAR_BYTES=83886080
```

{src}`cmake/WebStatic.cmake` holds the settings.

| Setting | Meaning |
| --- | --- |
| `GUI_FORMS_WEB_STATIC` | One thread and fixed memory. Every unit, the stx package's included, is compiled without `-pthread`. |
| `GUI_FORMS_WEB_STATIC_MEMORY_BYTES` | STXlib's block, a multiple of 4096. Every allocation STXlib's allocator serves comes from it, and it refuses once the block is full. |
| `GUI_FORMS_WEB_STATIC_LINEAR_BYTES` | The module's whole linear memory, a multiple of 65536. `INITIAL_MEMORY` and `MAXIMUM_MEMORY` are both this, and the memory never grows. |
| `GUI_FORMS_WEB_STATIC_STACK_BYTES` | The program's stack. |
| `GUI_FORMS_WEB_STATIC_GROWABLE_BYTES` | The block's growable area, a multiple of 65536 (16 MiB by default): the window rasters' address space, apart from the heap. Each window reserves its raster for its element at the page's scale, and a larger element moves it to a new reservation, so size it at twice the page's rasters. |

STXlib's block lives in the image's static storage
(`STXLIB_MINMALLOCPP_FIXED_REGION=static`). On wasm32 it spans its size
rounded up to whole 16 MiB regions, plus one more region for alignment,
then the growable area for the window rasters. The rows a window draws are
committed there and count against the block's size.
The linear memory holds that span, the rest of the image, the stack and
Emscripten's `malloc`. `malloc` serves the C code and the copies the page
makes for the program, such as a fetched file. The configure refuses a
linear memory that leaves less than 8 MiB beside the block and the stack.

A program that links GUI.Forms takes its own allocations from the block too
when it calls `gui_forms_use_library_allocator(<target>)`.

The module needs no `SharedArrayBuffer`, so its page needs no cross-origin
isolation headers.

## Starting the program

The module is a factory: the build links it with `MODULARIZE`, so its
script defines `GUIFormsStaticProgram`. The page loads the script once and
starts an instance with a `Module` object of its own:

```js
function start() {
  const Module = {
    locateFile: (path) => new URL(path, programFolder).href,
    // A new device pixel ratio: this instance has stopped; start another.
    gfRegionRestart: start,
  };
  GUIFormsStaticProgram(Module);
}
```

- **Scale.** Each window draws at the device pixel ratio, up to 2. Above 2
  its canvas keeps 2 device pixels to the CSS pixel, and the browser
  enlarges it (bilinear). A zoom or a denser screen never needs more memory
  than 2x does.
- **Restart.** When the device pixel ratio changes, through a zoom or by
  moving the window to a screen of another density, the program restarts.
  The page half watches the ratio with a `(resolution: <ratio>dppx)` media
  query, re-armed at each change. Once the changes of one gesture have
  stopped (400 ms after the last), the instance stops:
  - no more turns;
  - its page and window listeners are removed;
  - its text input is removed;
  - its windows' canvases are removed, except that a window in an element
    keeps its last frame there until the new instance's window has drawn.

  It then calls the page's `Module.gfRegionRestart()`, which starts a fresh
  instance with fresh memory at the new scale. The elements and the rest of
  the page stay as they are. What a window held, such as a field's typed
  text, starts afresh. A page without `gfRegionRestart` keeps its instance,
  which lays out again at the new scale.

## Binding windows to elements

A program opens its windows as on any host, one `ApplicationWindow` each,
and names each by its `stable_id`. The page names the element each window
sits in with the same id:

```html
<div class="embed" data-gf-window="orders.form" style="position: relative; height: 480px"></div>
<div class="embed" data-gf-window="orders.summary" style="position: relative; height: 160px"></div>
```

```cpp
std::vector<gui_forms::ApplicationWindow> windows;
windows.push_back({.stable_id = "orders.form", .model = std::move(form)});
windows.push_back({.stable_id = "orders.summary", .owner_id = "orders.form", .model = std::move(summary)});
const gui_forms::ApplicationResult result = application.run(std::move(windows));
```

- **Size.** A window takes its element's box when it opens and again
  whenever the element moves or changes size (a `ResizeObserver` on the
  element and on the document). It lays out once for each new box, at the
  next settle, never per frame. The page decides the size. The window's
  requests for a size or a place are refused.
- **Frames.** A window in an element has no frame, title bar or states.
- **Fallback content.** What the element holds before the window draws stays
  visible until the window's first frame is in its canvas, and is then
  hidden. An element with `data-gf-hold` keeps it until the program releases
  the element: the page's `Module.gfRegionRelease("<stable id>")`. Use this
  for a window whose content arrives after its first frame.
- **Popups and menus.** These and other windows the program opens without an
  element get a canvas of their own above the page, where the program puts
  them.
- **Transparency.** A window declared `non_opaque` that is granted the
  `transparent` backdrop is blended over the page.

## Input

The window manager's desk is the document: its units are the document's CSS
pixels, so a pointer's page coordinates are desk coordinates.

- **Pointer.** A press goes to the window under it, which keeps the pointer
  until the release (pointer capture). A window takes the wheel only where
  its element has `data-gf-wheel`; elsewhere the page scrolls.
- **Keys.** Keys go to the window last pressed. The page has one hidden text
  input, which holds the keyboard while a window has it and is placed at the
  caret. Printable text, copy, cut and paste keep their browser routes, as
  in the threaded build.

## Running in turns

The program's `main` runs on the page's thread. `Application::run` opens the
windows and returns once they are open. From then on the page runs the
window manager in turns ({src}`src/host/surface/manager/surface_host.hpp`,
`start_surface_application` and `turn_surface_application`):

- the page makes a turn on its next animation frame when a record or a wake
  arrives (the input queue's ready hook), when the last turn's wait comes
  due, and on every frame while a window animates;
- a turn handles what has arrived, updates and paints every window with
  damage, uploads each window's damaged rectangles, and returns without
  waiting;
- the page makes no turns while it is hidden.

Keep the `Application` alive for the page's life, for example in static
storage, and do not call `Application::shutdown`. The page ends the
program.

A modal window's or a dialog's nested loop cannot run in turns. It stops
the program with the diagnostic `surface.nested_loop`. The host offers no
host dialogs (`HostCapability::dialogs` is absent), so message boxes and
choosers are not available.

## Presenting

Each window has its own canvas with a WebGL2 context and one texture the
size of the window's raster. A present uploads only the window's damaged
rectangles, straight from the raster in the module's memory
(`texSubImage2D` on a view of it). The memory is neither shared nor ever
grown, so the view is the heap itself. The canvas is drawn once after the
turn, on the page's animation frame. Nothing is composed on the CPU.

## Sizing the memory

Size both numbers from a census of the program's peak, with the same
content the page shows. `gfMemory()` in the page reports:

| Field | Meaning |
| --- | --- |
| `bufferBytes` | `memory.buffer.byteLength`, constant for the page's life |
| `blockMiB`, `blockSpanMiB` | STXlib's block and the address space it spans |
| `blockCommittedMiB`, `blockPeakMiB` | committed now, and the most ever committed at once (`stxlib::fixed_region_usage`) |
| `mallocArenaMiB`, `mallocInUseMiB` | Emscripten `malloc`'s arena and the bytes in use |

Run a session that reaches the program's peak, then take `blockPeakMiB` and
the `malloc` arena. Add a stated margin, and build again with the block and
the linear memory set to those figures. An allocation beyond either stops
the program with a diagnostic. GUI.Forms' own structures fail fast,
`malloc` aborts (`ABORTING_MALLOC`), and the memory is never made larger.

## What a page cannot do here

Everything the threaded build's page lacks (its README's
`web_capabilities()` list), and also:

- host dialogs and nested loops (above);
- dropped files;
- the visible-area insets;
- threads: STXlib's `Thread::start` refuses, and work a thread would do runs
  on the page's thread.

## Tests

- `gui_forms_surface_region_windows_tests` (gui_forms_tests) drives the window
  manager on a region host for 1, 2 and 4 windows, made in turns. Each window
  lays out to its area, draws its own raster and is presented alone, with
  nothing composed. A press reaches only the window under it, and keys only
  the window last pressed. A new area lays out and presents that window
  alone.
- The memory test is the page's own: the module's `memory.buffer.byteLength`
  must stay constant across a scripted session in a browser. The site's
  `site/tools/embed_check.py` is one.
