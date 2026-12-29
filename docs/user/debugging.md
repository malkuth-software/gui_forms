# Debugging

This page covers four tools: the invalidation overlay and its counters card
for redraws, the failure snapshot for native exceptions that reach a
binding, the allocation counters, and the rules for which allocator
GUI.Forms' memory comes from. It ends with the one list of every launch
option and environment variable GUI.Forms reads.

## Redraws: the invalidation overlay

When a window shows stale pixels, flickers, or redraws more than it
needs to, the first question is what the window presented again, and
why. The invalidation overlay answers it on screen: every area a window
presents again is outlined for 300 ms, in a style that names the cause, with
a legend in the bottom-right corner.

### Turning it on

The overlay is switchable while the program runs; nothing is rebuilt.

| Where | How |
|---|---|
| Environment | Set `GUI_FORMS_DIAGNOSTICS=invalidation-overlay` before the program starts. |
| Whole program (C++) | `Application::set_invalidation_overlay(true)`. Every window and popup window that has no setting of its own shows it, including windows opened later, until it is turned off or the program ends. The free function `set_invalidation_overlay_default(bool)` is the same switch without an `Application`. |
| One window (C++) | `Window::set_invalidation_overlay(stxlib::Optional<bool>::of(true))`, `::of(false)`, or `stxlib::Optional<bool>::none()` to follow the program's switch again. A window's own setting wins over the program's. |
| C ABI | `gf_diagnostics_table.set_invalidation_overlay(1)` (C ABI 1.2 and later); `invalidation_overlay(&enabled)` reads it. Any thread. |
| GUI.Forms Controls and GUI.Forms Graphics | Hold **D** and double-click the blue check mark with the secondary mouse button. Repeat to turn off live redraws. **Diagnostics → Show invalidation** controls the same switch. |

A window applies a change from its next damage or paint. While the overlay is
off it costs one relaxed atomic load per damage record and per paint, and
the window keeps no overlay storage.

A primary click on the check mark opens [the business card](business-card.md).
On the card itself, hold **D** and right-click the vendor name **once**.
Escape closes the card and leaves the overlay in its new state. A Gallery
window that follows the program switch continues to follow it. If a host
has explicitly set a window override, the badge and the checkbox change
that window's override.

**Show layout outlines** is independent. It shows allocated bounds even
when nothing changes. The invalidation overlay shows what the host has
presented again.

### Reading the outlines

Each outline marks a rectangle the window presented again, in window
coordinates, and fades out over `invalidation_outline_lifetime` (300 ms).
Where the cause is a control, its stable ID is drawn in a small label inside
the outline's top-left corner.

| Cause | Style | Meaning |
|---|---|---|
| control | red, solid | A control invalidated its paint or structure: a property write, a state change, an added or removed child. |
| layout | orange, dashed | A layout change moved or resized something, including a window resize. |
| expose | blue, dotted | The host asked for pixels nothing in the program damaged: an uncovered area, a restore, a theme or scale change at the host. |
| scroll copy | green, long dashes | A scroll moved pixels by copying instead of repainting them; the outline is the copied clip. |
| live surface | magenta, double line | A live surface or sub-surface presented a new frame. |
| external | cyan, double dashed line | External double-buffered content was presented through a compatibility paint endpoint (child-window or GDI drawing, such as the Win32 compatibility shim). |

Typical findings:

- A red outline much larger than the control that changed means its
  `visual_outsets` or its parent's paint dependency is too wide.
- Red outlines that keep appearing while nothing changes mean a control
  invalidates itself every frame (an animation that never stops, or a
  property written with the same value through a path that does not compare).
- Blue outlines on every frame mean the host keeps exposing: the window is
  being covered, or a native child invalidates its parent.
- Glitches inside an area that has no outline mean changed pixels were not
  presented: the damage never reached the window.

### How it works

The window records which cause asked for each damaged rectangle. When a
paint succeeds, the painted rectangles are attributed to those causes; a
painted rectangle no damage asked for is a host expose. Live surfaces and
compatibility paint endpoints report their presentations to the window
directly.

The overlay never draws into the window's raster. The host composites it at
present time onto a copy of the presented frame and presents only the areas
it draws on, so the overlay causes no damage of its own and its fading
repaints are never reported. When an outline fades, the host presents that
area again from the raster, so nothing is left behind. The fade steps every
33 ms (a timer on Windows and macOS, the event loop's wait
on Linux) and stops with the last outline. On macOS a fade step asks AppKit
to draw the outlined areas; with nothing owed that draw copies the raster and
paints nothing.

### The counters card

The diagnostic overlay is the invalidation overlay with a counters card at
each window's top left: the renderer, the controls and stable IDs, measure
and arrange passes, paints and damage rectangles, input and focus, wakes and
timer ticks, presents and the worst present, the figures the Gallery's
Diagnostics panel shows. It is the same process switch as the invalidation
overlay, so whenever the outlines are on for the program, the card shows
too. It draws nothing into the program's controls and takes no input; a
window shows a change at its next present, and the card's figures are those
of the last paint.

| Where | How |
|---|---|
| C++ | `set_diagnostic_overlay(bool)`, `diagnostic_overlay()` and `toggle_diagnostic_overlay()`, which returns the new state ({src}`include/gui_forms/components/business_card/business_card.hpp`). Any thread. |
| C ABI | `gf_diagnostics_table.set_diagnostic_overlay(enabled)` and `toggle_diagnostic_overlay(&enabled)` (C ABI 1.5 and later). Any thread. |
| Gesture | Hold D and press the secondary button on the business card's vendor name ([GUI.Forms business card](business-card.md)); the same gesture turns it off, and the program keeps running. |

The card's lines are bounded in number and length
(`maximum_overlay_counter_lines`, `maximum_overlay_counter_characters` in
{src}`include/gui_forms/diagnostics/invalidation_overlay/invalidation_overlay.hpp`). Its label font
has letters (shown upper case), digits and the punctuation
`. - _ : / ( ) # [ ] , ?`; any other character shows as `?`.

## The invalidation trace

The same marks as text: set `GUI_FORMS_DIAGNOSTICS=invalidation` before the
program starts. Every mark the overlay would draw then writes one line to
standard error, whether or not the overlay is on:

```text
gui-forms-invalidation frame=412 kind=control control=capsule.cmd.new rect=96.0,6.0,88.0,30.0 site=settle_touch
```

| Field | Meaning |
|---|---|
| `frame` | The window's display generation when the mark was made. |
| `kind` | `control`, `layout`, `expose`, `scroll copy`, `live surface` or `external`, as in the table above. |
| `control` | The stable id of the control the mark is for; empty for an expose. |
| `rect` | The damaged rectangle, in window coordinates. |
| `site` | The GUI.Forms function that made the mark (`settle_touch`, `damage_resized`, `note_live_surface_presented`, `host paint`, ...). |

A layout mark also writes its `gui-forms-layout-dirty` line, with the dirty
flags. The window keeps its newest 256 lines: `Window::invalidation_trace()`
returns them, and the MCP `inspect` tool shows them in its `invalidation`
section. The switch is read once per run; with it off, a mark costs one
cached test. A high-integrity build reads no environment variable and never
traces.

## The draw trace

The invalidation trace says what GUI.Forms marked. The draw trace says what
each frame handed the host and what the platform drew. A connected model
turns it on for its session with the MCP `inspect` tool: `draw: "on"` keeps
the last 64 frames, a number keeps that many (at most 1024), and `"off"`
drops the trace. The trace also ends with the session. It is read in the
`draw` section:

```text
host macos: invalidations reported, draws reported, draw rects reported, durations reported
the draw trace keeps the last 64 frames; 2 kept
frame 41 +0 ms, presented
  overlay: 14,14 104x34
  content: none
  band: none
  invalidated: 14,14 104x34
  drawn: platform paint +3.1 ms, bounds 14,14 104x34, rects 14,14 104x34, 0.42 ms
```

| Line | Meaning |
|---|---|
| `overlay`, `content` | The damage `take_damage` handed the host. `overlay` is the overlay plane; `content` is the backplane and control planes. |
| `band` | The band's strips and the focus ring's pieces `take_band_presentation` handed the host. |
| `invalidated` | What the host asked the platform to invalidate, after aligning to device pixels. |
| `drawn` | Each draw: `platform paint` (macOS `drawRect:` with `getRectsBeingDrawn:count:`, Windows `WM_PAINT` with its update region), `host present` (an X11 image put, a Windows band blit, the macOS band's and focus ring's layers) or `platform expose` (an X11 `Expose`), with its bounds, its rectangles and its duration. |

A frame starts with the first damage handed out after the previous frame
was drawn or presented. It reads `presented` once its paint was presented
(`notify_presented`) or one of its draws reached the screen; a change of
the band alone has no paint, so its draw marks it. A host that cannot report a part shows `n/a`. X11
asks the server to invalidate nothing. The headless host reports only the
window's own parts. While the trace is off, each host note costs one
pointer test. In C++, `SurfaceRoot::set_draw_trace` and `read_draw_trace`
control and read the same trace (`gui_forms/surface_root/draw_trace/draw_trace.hpp`).

## Native exceptions in a binding

An exception inside the library that reaches a C ABI function refuses the
call. In C ABI 1.2 and later the refusing thread also keeps a failure snapshot: the
exception's text, the function, and the shadow frames it was thrown under
(the library calls, events, posted callbacks, layout and paint passes it
unwound). `gf_diagnostics_table.failure_snapshot` copies it out after the
call has returned; `clear_failure_snapshot` forgets it.

A development build of the library also keeps the exception's C++ type and
the native return addresses at the throw (C ABI 1.5 and later):
`gf_diagnostics_table.failure_detail` copies them out for the same failure.
In C#, `GuiFormsException.native_detail` carries them (`exception_type`,
`trace`), also as the `native_exception_type` and `native_trace` entries of
the exception's `Data`; a release build keeps neither, and the property is
null.

| Where | How |
|---|---|
| C ABI | `set_exception_reflection(1)` turns reflection on for the process (it starts off). An exception the library has no status for is then `GF_STATUS_NATIVE_EXCEPTION` instead of `GF_STATUS_INTERNAL`. `raise_native_exception(message)` throws one on purpose, so a binding can test its handling. |
| C# | `NativeException.reflection = true`. `Abi.check` then throws a `NativeException` whose `frames` are the snapshot's frames. It is thrown through one named method per frame (`NativeFrames.library_call`, `NativeFrames.posted_callback`, and so on), so the stack trace lists the library's frames between your call and the throw. |

An exception of your own, thrown in a callback of a C ABI client, takes
another way: it comes back from the library call that ran the callback, with a
report of its own ([Exceptions in a client's callbacks](client-exceptions.md)).

A native callback entry, such as a window procedure or an AppKit method,
ends the process when an exception reaches it, because its caller is
foreign code that takes no status. Its report on stderr prints the
snapshot's frames before the native stack.

## Counting allocations

GUI.Forms counts the allocations of its own counted paths, so a program can
check how much a frame, a scroll or a setup step allocates. The
counters are in {src}`include/gui_forms/allocation.hpp`.

What is counted is GUI.Forms' counted paths and nothing else, each named by
an `AllocationSubsystem`:

| Subsystem | What it counts |
|---|---|
| `image_resources` | the bytes an image registry holds for each image |
| `image_atlas` | an `ImageAtlas`'s tables and staging storage |
| `effects` | an effect instance's state storage |
| `display_chunks` | the command lists of retained display chunks and of the recording painter |
| `damage_lists` | damage rectangles and pending localized paint marks |
| `text_layout` | the paragraph layout's reused storage and the bundled engine's shaping workspace |

Nothing else is counted: the program's own allocations, GUI.Forms' other
allocations, and those of Skia, of the rest of STXlib (apart from the glyph
faces' bytes, under `text_layout`) and of the host toolkits. A figure here
is never the process total; read that from the platform.

```cpp
#include <gui_forms/allocation.hpp>
#include <gui_forms/window.hpp>

#include <cstdint>

namespace gf = gui_forms;

// The display-chunk allocations the calling thread made in one workload.
std::uint64_t chunk_allocations_during(gf::Window& window) {
    const gf::AllocationScope scope{};
    window.perform_layout();   // the workload under test
    const gf::AllocationStatistics counted = scope.counted();
    return counted.of(gf::AllocationSubsystem::display_chunks).allocations;
}
```

- `AllocationScope` counts what its constructing thread allocates and
  releases through the counted paths from its construction until
  `counted()` is read; scopes nest. `counted()` on another thread throws
  `std::logic_error`.
- `allocation_statistics()` reads the process-wide counters (every thread,
  from process start) and `thread_allocation_statistics()` the
  calling thread's. Neither is ever reset.
- `AllocationCounts` holds allocations, releases, allocated bytes and
  released bytes. `AllocationStatistics::to_json()` names every subsystem,
  and its `scope` member says that the record covers the counted paths only.

## Which allocator GUI.Forms uses

GUI.Forms' own code allocates from STXlib's allocator (stx_minmallocpp, or
the host's C library in a sanitizer build), whatever your program's
`operator new` is, and it replaces nothing global: your program's own
allocations stay with your allocator. The header is
{src}`include/gui_forms/allocation/library_memory/library_memory.hpp`.

- Every control, component and window takes its storage from GUI.Forms'
  allocator, however you create it: `new`, `std::make_unique`, a subclass
  of your own. Deleting it, or letting its `std::unique_ptr` go, releases it
  there.
- `make_control` and the library's other shared objects carry GUI.Forms'
  allocator in their control block, so the last `std::shared_ptr`, yours
  included, releases to it. An object you make with `std::make_shared`
  yourself is yours, on your allocator.
- The C ABI's objects are handles: create and release run in the library,
  and the C# wrappers hold those handles, so no side frees the other's
  memory. Text comes back in buffers you supply.
- Which allocator the standard containers and strings inside GUI.Forms
  use depends on the route (the C ABI library, a statically linked C++
  program, a sanitizer build), as
  [Reliability by design](reliability.md) states under the shield's limits.

A program may opt in to the same allocator: a container with
`gui_forms::LibraryAllocator<T>`, or the whole program with
`gui_forms_use_library_allocator(<target>)` in CMake, which compiles a
replacement of the global `operator new` and `delete` into that program
(left out under a sanitizer). The opt-in is off by default, and the CMake
function stops the configure for any target that is not an executable, so
a shared library or plugin cannot replace `operator new`.
`std::vector<bool>` cannot name `LibraryAllocator` where the standard
library is libstdc++, whose `vector<bool>` needs an allocator that converts
implicitly.

When the C ABI library is unloaded, or the process ends, its static
destructors never see `std::bad_alloc`. On Windows they run at the DLL's
detach, where STXlib's allocator can refuse a new block once the process's
other threads have stopped; a refused block then comes from a 256 KiB
reserve inside the library, and a destructor that needs more than the
reserve holds ends the process with an `out_of_memory` record named
`gf.allocation.teardown_reserve`, which is a defect to report. Releasing
memory always succeeds then. On Linux and macOS nothing is stopped at exit
or `dlclose`, so the allocator serves the destructors as usual.


## Launch options and environment variables

GUI.Forms reads its launch options and the environment in one place,
{src}`include/gui_forms/detail/environment.hpp`, and nowhere else: each
variable below is declared there once, with how it is read. Most are read
once, when the program first asks for one; the locale, the presentation
policy, `HOME`, `TMPDIR` and `PATH` are read at each use. A guest build
(`GUIForms::Guest`) and a high-integrity build read none of them.

### Options

| Option | What it does |
|---|---|
| `--theme <name>`, `--theme built-in`, `--theme <sheet.css>` | A user theme for this run, under the program's `UserThemePolicy` ([User themes](user-themes.md)). |
| `--export-themes [folder]` | Writes the program's packages as user themes and exits. |
| `--gui-forms-locale=builtin` | Starts with the built-in strings when a locale file stops the start. |
| `--mcp-shared`, `--mcp-fcfs`, `--mcp-script <file>`, `--mcp-files <folder>`, `--mcp`, `--mcp-help [path]`, `--mcp-socket`, `--mcp-diagnostics` | The automation ([Talk to a running program](talk-to-a-program.md)). |
| `--help` | Prints the GUI.Forms options and exits. |
| `--` | Ends GUI.Forms' options. Every argument after it is the program's, so `prog -- --help` hands the program a file named `--help`, and `--` is never taken as an option's value. |

### Diagnostics

Every debug and trace switch is a word of one variable,
`GUI_FORMS_DIAGNOSTICS`, separated by commas or spaces:
`GUI_FORMS_DIAGNOSTICS=invalidation,press`. A word GUI.Forms does not know is
named on standard error and ignored. No word ends a program or changes what
it does for its user beyond the drawing and checking the word names.

| Word | What it turns on |
|---|---|
| `functions` | STXlib's function tracing |
| `press` | Each primary press's route, on standard error |
| `dispose` | Each control's disposal, on standard error |
| `invalidation` | [The invalidation trace](#the-invalidation-trace) |
| `invalidation-overlay` | [The invalidation overlay](#redraws-the-invalidation-overlay) on every window |
| `drop` | The formats of each drag and drop (Windows) |
| `win32-input` | Raw Win32 input messages (Windows) |
| `gdi-shim` | The Win32 compatibility shim's calls (Windows) |
| `fonts` | GUI.Drawing's font resolution |
| `native-surfaces` | GUI.Drawing's native surfaces |
| `no-borrow` | GUI.Drawing never borrows a native surface |
| `image-content`, `direct-gdi-ownership` | GUI.Drawing's image content and GDI handle ownership, in the C# bridge |
| `mcp` | The automation's diagnostics sections in a release build, as `--mcp-diagnostics` |
| `allocator` | One line at the run's start: `GUI.Forms: allocator: library` when `operator new` is STXlib's, else `GUI.Forms: allocator: program (...)` |
| `blend`, `blend=depth`, `blend=blend` | The blend study's counters; `depth` and `blend` also show its heat map |
| `published-checking` | Published values checked against a fresh answer ([Painting and damage](painting-and-damage.md)) |
| `no-item-pieces` | Item pieces off: every row is drawn whole |
| `immediate-presenting` | Every window presents immediately, the reference path |

### Variables

| Variable | Read | Meaning |
|---|---|---|
| `GUI_FORMS_DIAGNOSTICS` | once | The words above |
| `GUI_FORMS_TELEMETRY` | once | `counts`: expectation misses are kept as counts and write no line |
| `GUI_FORMS_THEME_SHEET` | once | A user theme for a program started without `--theme`, as `--theme` |
| `GUI_FORMS_MCP` | once | `shared` or `fcfs`: the MCP launch, as `--mcp-shared` or `--mcp-fcfs` |
| `GUI_FORMS_MCP_ATTACH` | once | `0`: an MCP launch opens no socket or command folder |
| `GUI_FORMS_BLEND_STUDY_LOG` | once | A file the blend study appends each frame's counters to |
| `GUI_FORMS_FONT_DIR` | once | A folder of bundled faces, in a development build |
| `GUI_FORMS_PRESENT` | each use | The presentation policy ([Presentation](presentation.md)) |
| `GUI_FORMS_WINDOWS_SCALE` | once | `1` to `4`: a fixed device scale (Windows) |
| `GUI_FORMS_DIRECT_MANIPULATION` | once | `0`: no DirectManipulation (Windows) |
| `GUI_FORMS_HOST`, `GUI_FORMS_FRAMEBUFFER_ORDER`, `GUI_FORMS_FRAMEBUFFER_PAGE_FLIP`, `GUI_FORMS_FRAMEBUFFER_SWITCH_KEYS`, `GUI_FORMS_FRAMEBUFFER_SCALE` | once | The framebuffer host |
| `APPDATA`, `XDG_CONFIG_HOME`, `HOME` | once, `HOME` at each use | The per-user theme folder's base and the folder dialogs' start |
| `XDG_RUNTIME_DIR` | once | The attach socket's folder (Linux, BSD) |
| `AT_SPI_BUS_ADDRESS` | once | The accessibility bus (Linux, BSD) |
| `TMPDIR`, `PATH` | each use | Printing's spool file and its `lp` or `lpr` (Linux, BSD) |
| `LC_ALL`, `LC_MESSAGES`, `LC_TIME`, `LANG`, `LANGUAGE` | each use | The locale (Linux, BSD) |
