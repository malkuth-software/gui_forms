# GUI.Forms library layers

GUI.Forms is one native retained engine with thin layers around it. The
engine owns identity, state, layout, painting, input, accessibility
publication and disposal. A host adapter translates one platform's windows
and events into the portable host protocol, and a private CPU renderer turns
`Painter` commands into pixels. A Windows Forms application loads the .NET
runtime and many shared libraries; a GUI.Forms program is one module that
holds its whole toolkit. This page covers how the libraries stack, the
one-module rule, the boundaries the build checks and the objects a program
extends. [GUI.Forms frame internals](frame-internals.md) covers the inside
of `Core`.

## Components

The installed CMake package exposes six main components (`Threading`,
`Core`, `Drawing`, `Controls`, `Application` and `Audio`); the C ABI
(`CAbi`, with `CAbiConformance` for its conformance kit) in a build with a
native host; `HostedClient`, the library a program started as hosted
content links ([Content surfaces](../user/content-surfaces)); and optional
components a build must enable (`TextMasks`, `AudioLoopTransport`,
`GalleryModel`, `Lab`, `DemoControls`, and `Module`, the C++20 named module
`import gui_forms;`, with `GUI_FORMS_BUILD_MODULE`). Their link-time use is
in [Consume the SDK](../user/consume-the-sdk). The main ones stack like
this:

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

`Drawing` depends on nothing else in the toolkit, `Core` depends only on
`Threading`, and `Controls` adds the stock controls over `Core` and
`Drawing`. `Application` exists only in a build with a native host enabled
and contains the retained set, so an application links it and nothing else
from that set.

Some build targets are never installed. The headless host
(`src/host/headless/`) is the deterministic reference adapter the tests
link, through the test cache this tree packs
([Tests](../building/index.md#tests)). The drawing C ABI (`gd_*`,
`src/abi/drawing_c_api.cpp`) has no library of its own: its objects ship
inside the C ABI library, which exports `gd_get_api_v0` beside the `gf_`
entry points. The C ABI (`gui_forms_abi`, installed as `GUIForms::CAbi`) is
GUI.Forms' one C surface.

## One module per program

Each independently delivered program holds exactly one copy of any routine,
so no routine exists twice in a process.

- **C++ programs.** A C++ program links `Threading`, `Application` (the
  engine, its renderer and the host), STXlib's state and the text stack
  statically. `otool -L`, `ldd` or the PE imports show only system
  libraries, and the program ships no GUI.Forms library.
- **C and C# programs.** A C or C# program loads one library, the C ABI
  library (`gui_forms_abi<major>.dll` on Windows, `libgui_forms_abi.so.<major>`
  on Linux, `libgui_forms_abi.<major>.dylib` on macOS, where `<major>` is the
  C ABI's major version). It holds its own engine with the drawing ABI and
  its raster folded in, imports only system libraries, and exports exactly
  its allowlisted `gf_*` entry points and `gd_get_api_v0` (the raster is
  installed through the drawing table's `raster_initialize`). On Windows it
  also exports the Win32 compatibility shim's user32 and gdi32 names
  (`IsWindow`, `GetDC`, `BitBlt` and the rest of
  `src/surface/windows/win32_compat_shim.def`), which the import libraries
  leave out.

A process uses one or the other, never both. `cmake/CheckCAbiExports.cmake`
and `cmake/CheckSystemImports.cmake` check both statements. The
localizable-literal plugin is a Clang plugin loaded by the compiler and
never ships in a program.

## Boundaries the build enforces

The layering is checked, not only described. These scripts inspect symbols,
imports and sources. The build tree runs them as audit targets, and
gui_forms_tests runs them, with its header audits, as boundary tests against
the test cache, so a change that breaks a boundary fails before review.
[Contributing](contributing.md#boundaries-that-are-not-negotiable) states
the boundaries themselves.

| Check | Fails on |
|---|---|
| `cmake/check_renderer_boundaries.cmake` (`gui_forms_renderer_boundary_audit`) | a Skia, CoreGraphics, CoreText, AppKit, Metal or OpenGL symbol in the renderer-free core; a GPU framework in the renderer benchmark's dependencies; and, through `cmake/check_public_header_tokens.cmake`, such a type named in the code of a public header (comments may name them) |
| `cmake/check_windows_boundaries.cmake` (`gui_forms_windows_boundary_audit`) | Win32 and COM types in portable sources; a Windows Gallery executable that imports a GPU or managed runtime DLL, or lacks `GDI32.dll` and `USER32.dll` |
| `cmake/CheckCAbiExports.cmake` | a C ABI library export outside the `gf_` allowlist and `gd_get_api_v0` |
| `cmake/CheckSystemImports.cmake` | a shipped module (a program or the C ABI library) that imports any library but the system's: a GUI.Forms or STXlib library, or a C++ runtime |
| `cmake/CheckObjectSurface.cmake` | a forbidden symbol defined or imported by the high-integrity configuration's binaries |
| `tools/check_platform_headers.py` | a platform header included outside `src/surface/` |

One Apple-framework file is compiled into the private renderer:
`src/surface/macos/fonts/core_text_font_bytes.cpp` recovers a named face's
bytes for the drawing C API so the shared text engine can load it. It lives
under `src/surface/macos/`, as every file that includes a platform header
does. Nothing it does crosses the portable contract.

Inside `Core`, the areas are ranked too, and `tools/check_layers.py` fails a
reference that points up the order. [GUI.Forms layer order](../user/layer-order)
gives the areas, the exceptions and the check.

## Extension objects

Pick the smallest extension object that does the job, after checking that
no stock control does it. [Custom controls](../user/custom-controls) has the
search, the rules a control of your own follows, and a tested example.

| You need | Use | You implement |
|---|---|---|
| Custom drawing in one region, with no input of its own | `DrawingSurface` | `set_paint_callback`, called as `(Painter&, Rect bounds, Rect local_damage)`; optionally a semantic role, hit-test visibility and background |
| An application-owned bitmap shown with zoom and pan | `RasterCanvas` | own and edit a `gui_drawing::Bitmap`; the control handles sampling, transparency and local damage |
| A producer that writes whole frames (video, visualizer, game board) | `LiveSurface` | publish complete frames through a write lease from any thread; a control draws it with `Painter::draw_live_surface` |
| Stock controls composed into a reusable unit | `UserControl` | build children and handle their events; `loaded()` fires once, `attachment_count()` counts presentations |
| Your own layout, paint, input or semantics | a `Control` subclass | the hooks in [Custom controls](../user/custom-controls) |
| Nonvisual behavior: handler owners, providers | a `Component` subclass, held by a `ComponentContainer` | `on_dispose`; observe events with `on(event, owner, &Owner::method)` |

Two rules hold for every extension. It sees only the renderer-neutral
`Painter`: no extension can acquire the private renderer, a native window or
a platform drawing context. And it publishes meaning through the semantic
tree: a custom control returns a descriptor and, for parts that are not
controls, virtual children, so accessibility and automation reach it without
authored metadata. Extender providers (`ToolTip`, `ErrorProvider`,
`HelpProvider`) enrich the final descriptor of any control, stock or custom.

Ownership, threads and failure are on their own pages:
[Retained tree](../user/retained-tree), [Lifecycle](../user/lifecycle),
[Threading](../user/threading) and [Errors](../user/reliability-errors).
Appearance is the theme's: [Themes](../user/themes).

## Versions and compatibility

GUI.Forms does its best not to make breaking changes. It is moving toward a
stable ABI, and there have been few changes since 1.0.

`find_package(GUIForms <version>)` accepts an installation with the same
major and minor version and rejects other minor versions. The C++ libraries
are static archives, so a C++ program is rebuilt against each SDK
([Consume the SDK](../user/consume-the-sdk)). The one shared library, the
C ABI library, carries the C ABI's major version as its `SOVERSION`.

Each contract carries its own version:

| Contract | Version | Where it is reported |
|---|---|---|
| C ABI | {{ gf_c_abi }} | `gf_abi.h`; 1.1 is the sealed base, and later minor versions add |
| Drawing ABI (`gd_*`) | {{ gf_drawing_abi }} | the drawing table, which grows only at its end; an unreleased version is marked provisional |
| Host protocol | {{ gf_host_protocol }} | `protocol_version` in `HostCapabilities` ([Hosts and capabilities](../user/hosts-and-capabilities)) |

GUI.Forms is shaped like Windows Forms, not a reimplementation of all of it.
ActiveX, browser hosting, device printing, obsolete control families and
window-handle or message emulation are outside its scope. The multiple
document interface is a presentation of the docking document area
(`Window::is_mdi_container`). The design rules behind these limits are in
[Design decisions](decisions).
