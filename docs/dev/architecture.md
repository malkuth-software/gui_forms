# Architecture and extension model

GUI.Forms is one native retained engine with thin layers around it. The
engine owns identity, state, layout, painting, input, accessibility
publication and disposal. A host adapter translates one platform's windows
and events into the portable host protocol, and a private CPU renderer turns
`Painter` commands into pixels. This page describes how those pieces are
split into libraries, which objects you extend, and the rules every
extension follows. All of it is pre-1.0; see
[Compatibility and versioning](#compatibility-and-versioning).

## Library layers

The installed CMake package exposes six main components (`Threading`,
`Core`, `Drawing`, `Controls`, `Application` and `Audio`), the C ABI
(`CAbi`, with `CAbiConformance` for its conformance kit) in a build with a
native host, `HostedClient` (the library a program started as hosted
content links; see [Content surfaces](../user/content-surfaces)), and
optional components that a build must enable (`TextMasks`,
`AudioLoopTransport`, `GalleryModel`, `Lab`, `DemoControls`, and `Module`,
the C++20 named module `import gui_forms;`, with
`GUI_FORMS_BUILD_MODULE`). Their link-time use and the one linking rule are in
[Consume the SDK](../user/consume-the-sdk); this is how the main ones stack:

```text
your C++ application         one executable: everything below is linked into it
  └─ GUIForms::Application   static; one native host per build
       contains the public layers
         Controls ─┬─ Core ── Threading (static)
                   └─ Drawing
       and, privately,
         host adapter       src/surface/macos | windows | linux
                            (platform API calls; src/host keeps the
                            platform-neutral host logic)
         CPU renderer       src/render/skia on every host (Windows presents its
                            frames from DIB sections, src/surface/windows/raster)
         text engine        STXlib: stxlib::glyphs (fonts, shaping, hinting),
                            stxlib::textlayout (bidi, line breaks, scripts)

renderer-free code (tests, models, automation)
  └─ GUIForms::Controls ── Core, Drawing

audio adapters
  └─ GUIForms::Audio ── Threading

your C or C# program
  └─ GUIForms::CAbi          the one shared library: gui_forms_abi, self-contained
       its own copy of Application's engine, the drawing ABI and raster,
       and on Windows the Win32 compatibility shim's exports
```

A program is one module (owner decision, 2026-11-15): it holds one copy of
any routine. A C++ program links GUI.Forms statically and ships no GUI.Forms
library; a C or C# program loads the C ABI library and nothing else from
GUI.Forms, and never also links the C++ engine.

`Drawing` depends on nothing else in the toolkit, `Core` depends only on
`Threading`, and `Controls` adds the stock controls over `Core` and
`Drawing`. `Application`
exists only in a build with a native host enabled and already contains the
retained set, which is why an application links it and nothing else from
that set.

Some build targets are never installed. The headless host
(`src/host/headless/`) is the deterministic reference adapter the tests
link; it reaches them through the test cache this tree packs, since the
tests live in their own repository, `malkuth-software/gui_forms_tests`. The
drawing C ABI (`gd_*`, `src/abi/drawing_c_api.cpp`) is sealed and has no
library of its own: its objects ship inside the C ABI library, which
exports `gd_get_api_v0` beside the `gf_` entry points. The sealed C ABI (`gui_forms_abi`, installed as
`GUIForms::CAbi`) is GUI.Forms' one C surface; the experimental 0.x C ABI
was retired before it. The development text services refuse
to install: configuring with them enabled makes `cmake --install` stop.

### Boundaries the build enforces

The layering is checked, not only described. These scripts inspect
symbols, imports and sources; the build tree runs them as audit targets,
and the tests repository runs them as boundary tests against the test
cache:

- `cmake/check_renderer_boundaries.cmake`: no Skia, CoreGraphics, CoreText,
  AppKit, Metal or OpenGL symbol in the renderer-free core, and, through
  `cmake/check_public_header_tokens.cmake`, no such type named in the code
  of a public header (comments may name them).
- `cmake/check_windows_boundaries.cmake`: Win32 and COM types stay out of
  portable sources, and the Windows Gallery imports no GPU or managed
  runtime.
- `cmake/CheckCAbiExports.cmake`: the C ABI library exports exactly its
  entry points, the `gf_` allowlist and `gd_get_api_v0`.
- `cmake/CheckSystemImports.cmake`: a shipped module (a program or the C
  ABI library) imports no library but the system's: no GUI.Forms or
  STXlib library and no C++ runtime.
- `tools/check_platform_headers.py`: only files under `src/surface/`
  include a platform header.

One Apple-framework file is compiled into the private renderer:
`src/surface/macos/fonts/core_text_font_bytes.cpp` recovers a named face's
bytes for the drawing C API so the shared text engine can load it. It lives
under `src/surface/macos/`, as every file that includes a platform header does
(`tools/check_platform_headers.py`). Nothing it does crosses the portable
contract.

### Inside Core

`Core` is ranked too. Its areas, lowest first, are the presentation values
and the theme, the display recording and the dispatcher, the tracker, the
control tree, the surface root, the window and the style resolver
(`manifests/layers.toml`, `core_order`). `tools/check_layers.py check` fails
when a reference points up the table beyond its baseline, and holds
eleven pairs to no reference at all: the dispatcher, the tracker and the
theme name no control, surface root or window, and the tracker and the
theme name no resolver. The theme's public declarations that take a
control are the one exception (E7): declarations only, their definitions
live with the control.

- **The tracker** keeps each control's record, in sections: its link in the
  tree, its root's facts, layout, the states and geometry reports it
  published, what its parent grants, its style, what was authored, and the
  slots the resolver, the specification and the presenter own. A surface's
  segment holds the records and the marks. Each section is reached only
  from the areas `manifests/tracker_sections.toml` names.
- **The control** marks what a write changed and, in describe, writes its
  specification. It reads its look from the resolved product
  (`gui_forms::product`), never from the theme.
- **The surface root and the window.** The surface root keeps the tree,
  its marks and its bits. The window runs the frame as one sequence
  (`detail::FrameSequence`, `src/core/window/frame/`), which a
  sub-surface's `SubSurface` runs too: the settle, the resolve engine,
  layout and the kept draw order, the describe and present engines (the
  backplane plane first, then the window's backplane image, then the
  rest), the plan, and collect. The host's `take_damage` runs it; `paint`
  runs it again and then draws. Each engine
  walks a bitset of its segment by index, so no tree is walked to find the
  work. The describe engine records each chunk from its specification and
  paints the parts through the theme's engine
  ([Who walks the parts](parts-walkers.md)). The draw scans the kept draw
  order into the frame batch and hands it to the host painter in one call.
- **The resolver** comes last: it renews the product from the theme and the
  tree, and nothing below it calls it.

### The frame's structure

**Who owns which state.** One owner each:

| State | Owner | Written | Read |
|---|---|---|---|
| The segment's bitsets: `describe_owed`, `describe_deferred`, `describe_next`, `resolve_owed`, `present_owed`; `hidden`, `out_of_view` | the surface root, in the window's segment | the settle, layout, the draw order's build, the engines | the engines, by index |
| A control's record: published facts, specification (parts slot), display chunk, presenter slot | the control's tracker record | the settle (facts), the describe and present engines (specification, chunk) | the engines, the draw, inspection |
| The kept draw order: per paint plane a hot row array (kind, box grown out a pixel, skip) and a cold array (frame, visual bounds, clip, outsets, reach, slot) | the surface root | its build after layout (whole, or one subtree rewritten in place) | the draw's scan (hot rows only until an entry is drawn), collect, the cover search |
| The frame batch: items, the chunks they hold, effects, rectangles | the surface root, reused frame to frame | the draw's scan | the host painter during `draw_frame` |
| A chunk's commands and its state chain table | the chunk | its recording | replay, extent, equality, the plan |
| Kept products (memos) in a command's `RetainedDrawCache` | the command | the painter's `prepare_commands` only | the painter's draws, through a const pointer |
| `stx_skia`'s prepared objects (clip, shader, stroke, blur, image) | their caller | their prepare functions, which make every object and the only resource-cache lookups | the kernels, const |

**Which code may run when.**

- Settle and layout run the control's sampling and layout functions.
- Describe runs one control's paint routines at a time. While it describes
  one control nothing of another control runs; a mark made then is owed to
  the next frame.
- Present, collect and draw run no function of any control. While drawing,
  no theme engine runs and no cache is looked up: everything a command
  draws was produced at describe and travels with it.
- `prepare_commands` runs after a chunk is recorded, on the window's
  thread; it is the only writer of a kept product.

**One clip model.** A command's clip is its state chain's `clip_rect`
rectangles, in recorded order, plus the shaped clips of the scopes it lies
in. The draw item's `clip` bounds a chunk in window coordinates. The Skia
raster resolves each command's clip once, into a device
rectangle or a prepared clip built from the same clip calls the canvas
would receive, in their order; its integer compositor reads the same clip
for text, part rasters and group images.

**Kernels beneath.** `stx_skia`'s drawing kernels
(`stx_skia/draw_kernels.hpp`) each take the target pixels, a device map (scale and translation), a clip
(a device rectangle or a prepared clip) and plain arguments, run the
canvas's quick reject and the same draw core and blitters the canvas would,
and hold no state of their own. Several threads may run them on one target
when their clips are disjoint device rectangles. Kept products use the
header's prepared objects (shaders, blurs); Generate draws through the
blit and generator kernels (below).

**The window's plan and hidden items.** Beside the kept draw order the
window keeps its plan (`detail::FramePlan`, `src/core/display/frame_plan/`):
per paint plane a flat list of plan items, one per paint item of each
entry's paint list (none for an empty list, and one item that draws
nothing for a control holding no chunk, so the draw's hole check reaches
it), placed in device pixels on a grid of 64-pixel cells. The draw order's
triggers (a whole rebuild, a subtree rewritten, a chunk changed) mark the
entries placed again; the settle then links each group's ends, fills the
grid and computes each item's level (items of one level reach no common
whole device pixel), its order key within the level, and its hidden mark:
an item whose box lies inside the covers of a later item in the same
innermost group is hidden. A frame that does not take the transaction
gathers: it reads only the plan's grid cells under the paint's rectangles,
skips and counts the hidden items, and hands the rest to the painter as
paint items (`FrameBatchItemKind::paint_item`). Group effects stay on the
window's thread, in batch order. A picture that draws a live surface is
kept whole and drawn where the batch reaches it, from the surface's newest
frame; glass replays the backplane subtree without the hidden marks. The counts are in
`FrameDrawCounts` and on the diagnostics card.

**Generate on the CPU raster.** The Skia raster's `draw_frame` draws a
batch's paint items with `stx_skia`'s blit and generator kernels
(`src/render/frame/frame_generate.cpp`), level by level. One table
(`src/render/frame/frame_routes.hpp`) sends each of its fifteen route
kinds to a kernel; a painter draws what a kernel declines for a given
item (`frame_kernel_takes`) and every group effect. A level of at least 256K device pixels runs on the thread
pool, one scratch per worker; a store or copy item of more than 128K pixels
is cut into bands of rows. Everything else goes through the default.

**The reference adapter.** The raster's ordinary calls through the default
`draw_frame` are the exact reference: the painter route of an item, and the
whole frame when it takes the transaction (recorded frame-wide, then
replayed), which only the blend study does
(`SurfaceRoot::frame_takes_transaction`). A live surface is one item of
the batch either way. [GUI.Forms Generation](../user/generation.md)
describes Gather and Generate for users.

**Test switches.**

| Switch | Proves |
|---|---|
| `GUI_FORMS_PUBLISHED_CHECKING=1` | Every published sample, remembered variant, kept resolution, localized claim and part entry equals a fresh answer; no control is drawn without a current description. |
| `GUI_FORMS_IMMEDIATE_PRESENTING` | The retained frame issues the calls and pixels of the reference path, which runs routines as its walk reaches them. |
| `detail::set_item_pieces(false)` | Kept rows draw what drawing them again draws. |
| `GUI_FORMS_PARTIAL_PAINT_CHECK=1` (tests) | The collected region covers every pixel a frame changed: a whole repaint into a scratch raster equals the partial paint. |

The thread rule is checked at the handover points:
`manifests/handover_points.toml` lists the public entries that call
`require_root_thread` once on behalf of everything they reach, and
`check_layers.py` fails a call in any other function and a listed entry
that no longer calls it.

## Extension objects

There are several ways to put your own behaviour into a window. Pick the
smallest one that does the job, after checking that no stock control does it
([Custom controls](../user/custom-controls) has the search, the rules a
control of your own follows, and a tested example).

| You need | Use | You implement |
|---|---|---|
| Custom drawing in one region, with no input of its own | `DrawingSurface` | `set_paint_callback`, called as `(Painter&, Rect bounds, Rect local_damage)`; optionally a semantic role, hit-test visibility and background |
| An application-owned bitmap shown with zoom and pan | `RasterCanvas` | own and edit a `gui_drawing::Bitmap`; the control handles sampling, transparency and local damage |
| A producer that writes whole frames (video, visualizer, game board) | `LiveSurface` | publish complete frames through a write lease from any thread; a control draws it with `Painter::draw_live_surface` |
| Stock controls composed into a reusable unit | `UserControl` | build children and handle their events; `loaded()` fires once, `attachment_count()` counts presentations |
| Your own layout, paint, input or semantics | a `Control` subclass | the overrides below |
| Nonvisual behaviour: handler owners, providers | a `Component` subclass, held by a `ComponentContainer` | `on_dispose`; observe events with `on(event, owner, &Owner::method)` |

A `Control` subclass participates fully. The hooks are `measure` and
`arrange` (with the protected `arrange_self` and `set_child_layout` for
custom containers, see [Layout](../user/layout)); `on_paint(Painter&, Rect)`,
`on_paint_overlay`, `visual_outsets` and `child_viewport_rectangle`
(published: an answer changes only together with a mark);
`hit_test_local`; the preview,
target and bubble pointer, key and drag hooks plus `on_text_input`;
`semantic_descriptor`,
`semantic_virtual_children` and `on_semantic_action`; and the attachment
hooks. A setter on a subclass declares what it dirties with
`invalidate_declared` ([Update scopes and dirtiness](../user/update-scopes-and-dirtiness)).

Two rules hold for every extension. It sees only the renderer-neutral
`Painter`: no extension can acquire the private renderer, a native window or
a platform drawing context. And it publishes meaning through the semantic
tree: a custom control returns a descriptor and, for parts that are not
controls, virtual children, so it is reachable by accessibility and
automation without authored metadata. Extender providers (`ToolTip`,
`ErrorProvider`, `HelpProvider`) enrich the final descriptor of any control,
stock or custom.

## Ownership and thread rules

The details are in [Retained tree](../user/retained-tree),
[Lifecycle](../user/lifecycle) and [Threading](../user/threading). In short:

- A parent owns its attached children strongly; a child refers to its parent
  weakly. Detaching a control does not destroy it while you hold a pointer.
- Nonvisual components belong to a `ComponentContainer` or to you, never to
  the visual tree.
- Subscriptions are tokens owned by a `Component`. Disposing the owner
  revokes them and its owned dispatcher work synchronously.
- Attached state changes only on the window's UI thread. A wrong-thread
  setter throws and is counted; it never partially applies. Other threads
  post with `begin_invoke` or block with `invoke`. The check runs once, at
  the public entry (a handover point), for everything that entry reaches.
- Real problems fail fast; housekeeping is not a fault. Every native entry
  (window procedure, COM method, ATK or X11 callback, AppKit delegate) and
  every application callback the scheduler, motion clock or host session
  runs goes through one boundary, `call_failing_fast`, which reports the
  site, the exception text and a stack, then ends the process
  (`tools/check_native_boundaries.py` flags an unrouted entry). Scheduler
  wakes, paint ticks, the motion clock, damage collection and live-surface
  drains catch nothing: they keep counters against named expectations
  (a wake on time, a paint within budget, a drain that keeps up, damage
  that stays bounded), and a missed one adds to `MetricsSnapshot` and
  prints a rate-limited `gui-forms-telemetry=expectation|...` record. A
  throwing paint callback still restores the previous chunks before the
  exception goes on, a dispatched callback's exception stays on its
  operation, and the C ABI turns exceptions into error results.

## Host-owned appearance

Controls supply content and semantic intent; the window's theme decides how
it looks. A `Theme` is an immutable record of named visual roles (window,
panel, card, button, accent and command buttons, choice, editor, menu item,
selection, progress), each with recipes per surface state and a high-contrast
set. `Window::set_theme` replaces the theme in one transaction;
`Control::set_theme_override` scopes a different one to a subtree.

A custom control reads its look from the resolved product
(`gui_forms::product::part_recipe(*this, role, context)` and its siblings,
[Custom controls](../user/custom-controls.md#reading-your-look)) rather than
hard-code colours or ask the theme. Neither the toolkit nor its hosts read
platform theme handles, system colours or OS appearance settings. The
default theme is GUI.Forms' own, `gui-forms`, after the design-language
specification; the Windows-familiar themes (`windows-professional` and the
familiar themes) are written in the toolkit's own materials and are not
skins of any operating system. Composite controls such as
`CommandBar`, `ChoiceGroup` and `ExpandableSections` expose their parts
through `part(name, index)` so a recipe can address them without
subclassing. Text uses only the bundled faces; see
[Text engine](../user/text-engine).

## Compatibility and versioning

The package version is {{ gf_version }}. `find_package(GUIForms <version>)`
accepts any installation with the same major and minor version and rejects
other minor versions. The C++ libraries are static archives; the one shared
library, the C ABI library, carries the ABI's major version as its
`SOVERSION` (`libgui_forms_abi.so.<major>`). Within that range there is still no binary promise: object
layouts change between releases, so rebuild your application against each
new SDK ([Consume the SDK](../user/consume-the-sdk)).

Contracts are versioned separately rather than under one number. The host
protocol reports its own `protocol_version` in `HostCapabilities`
([Hosts and capabilities](../user/hosts-and-capabilities)), now version
{{ gf_host_protocol }}. The C ABI carries its own version, now
{{ gf_c_abi }}: 1.1 is the seal, and each later minor version only adds,
which a blocking breaking-change audit checks. The drawing ABI (`gd_*`) is
sealed too, now at version {{ gf_drawing_abi }}; its table only grows at
its end, and a version not yet released is marked provisional.

GUI.Forms is Forms-shaped, not a reimplementation of all of Windows Forms.
ActiveX, browser hosting, device printing, obsolete control families and
window-handle or message emulation are outside its scope. MDI is planned
with the docking work. The decisions
behind these boundaries, event order and the lifecycle contract are in
[Architecture decisions](decisions); what has to be true before 1.0 is on the
[Roadmap](roadmap).
