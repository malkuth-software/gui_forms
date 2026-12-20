# GUI.Forms roadmap

This page holds what GUI.Forms plans and what it does not. Every other page
states the present; the [release notes](../release/index.md) hold the
history.

## Where GUI.Forms stands

The current release is {{ gf_version }}, of the 1.0 series (`v1.0.N`).
GUI.Forms is a retained toolkit painted on the CPU, with stock controls in
the shape of Windows Forms, installed as a CMake SDK
([About GUI.Forms](../user/about-gui-forms.md)). The plans below build on
this state:

| Area | State |
|---|---|
| Hosts | AppKit on macOS, Win32 on Windows, X11 on Linux, the browser through Emscripten, and a framebuffer host ([Running on a framebuffer](../user/running-on-a-framebuffer.md)); each reports what it supports ([GUI.Forms host capabilities](../user/hosts-and-capabilities.md)) |
| ABI | the C ABI at version {{ gf_c_abi }} with generated C# bindings; the drawing ABI (`gd_*`) at version {{ gf_drawing_abi }} |
| Text | STXlib's own type rasterizer and text engine; interface text uses only the bundled families ([GUI.Forms text engine](../user/text-engine.md)) |
| Arithmetic | reproducible for a given operation and arithmetic mode ([Reproducible floating point](../user/reliability-math.md)) |
| Automation | programs built with MCP offer their interface over MCP to an assistant, a script or a test tool ([Talk to a running program](../user/talk-to-a-program.md)) |
| Touch | touch and pen input collected through the surface root that holds the control ([Touch and pen](../user/mouse-events.md#touch-and-pen)); no shipped theme sizes its parts for touch |
| Accessibility | the semantic tree published through NSAccessibility, UI Automation and MSAA, and AT-SPI |
| High integrity | external services restricted; `GUI_FORMS_HIGH_INTEGRITY_MEMORY` selects a fixed memory region ([GUI.Forms bounded memory](strict_forms.md)) |
| ARINC 661 | DFs read, translated to stock controls and connected in process ([GUI.Forms A661 definition files](../user/a661-definition-files.md)) |

## Compatibility

GUI.Forms does its best not to make breaking changes, it is moving toward a
stable ABI, and there have been few changes since 1.0.

## GUI.Forms 1.0.9, the long-term-support release

After 1.0.9 the 1.0 line is frozen. The 1.0.9 long-term support (LTS)
release covers:

| Area | Plan |
|---|---|
| Surfaces | Sub-surface and content surface become one surface type with two modes: a GUI.Forms control tree or foreign pixels, in process or in its own process. Each mode keeps its input rule (a control tree receives every event and returns what it leaves unhandled; foreign content receives the physical events GUI.Forms leaves unhandled) and its stop rule. A control tree on a surface gets the watchdog, stale frames and abandonment of content surfaces. A surface hosts no other surface. Detached docked panes run on a second persistent thread, made only when a program uses detachable docking. The present forms are on [GUI.Forms surfaces](../user/surfaces.md). |
| Layer order | The layer-order refactor completed ([GUI.Forms layer order](../user/layer-order.md)). |
| High integrity | A strict build meets JSF AV Rule 206 as written, with no allocation after initialization: predefined layouts, members the form generator emits, reserved text capacity and reused display lists. |
| Accessibility standards | Accessibility fitted to the published accessibility standards. |
| Windows and Linux | GUI.Forms builds and runs on Windows and Linux as it does on macOS, Windows on arm64 included. |
| Distribution | One SDK per release tag and platform, with the identity of the toolchain that built it recorded and checked when the SDK is fetched. |

A prebuilt SDK comes from the [devkit](../user/get-started.md), and
[Build and install GUI.Forms from source](../user/install.md) builds one.

## Other planned work

Each item names the present limit it removes.

| Area | Plan | Present limit |
|---|---|---|
| Hosts | input-method composition on X11 | the X11 host reports no `text_composition` |
| Hosts | occlusion notifications on Windows | the Win32 host reports none |
| Hosts | native menu-bar publication | no host publishes one |
| Hosts | a per-monitor DPI policy as a host service | hosts send scale notifications only |
| Windows Forms coverage | every member of the member manifest classified as supported, deferred or excluded ([Members](../controls/generated/members.md)) | many members are unclassified |
| C# | the C# bindings as a NuGet package | the bindings are source projects under `bindings/csharp/` |
| Toolchain | all twenty-five pairs of the five build hosts and five targets built and tested alike ([GUI.Forms toolchain and cross builds](../building/compile-anywhere.md)) | the host and target table there lists the pairs that build |
| Toolchain | RISC-V targets | no RISC-V target is built |
| Packaging | signed and notarized releases with a software bill of materials | release assets carry SHA-256 digests (`SHA256SUMS.txt`) and no signature or bill of materials |
| Documentation | reviewed descriptions for the members the API reference lists by signature only, and the documentation inside the package | those members carry their signature alone |

## Platforms

Native builds target 64-bit processors; the browser host targets wasm32. The
host and target pairs, their state and their commands are on
[GUI.Forms toolchain and cross builds](../building/compile-anywhere.md).

| Platform | Architectures | Host |
|---|---|---|
| macOS 14 and later | arm64 | AppKit, built against the macOS 15 SDK; Intel Macs are not a target |
| Windows 10 and 11 | x86_64, arm64 | Win32, on STXlib's own C library and runtime ([Windows builds](../building/windows-builds.md)) |
| Linux | x86_64, arm64 | X11, on glibc or musl; a Wayland session runs the X11 host through XWayland |
| FreeBSD 15.2 | x86_64, arm64 | cross-compiled on Linux and tested on FreeBSD test hosts |
| Web | wasm32 | the browser host through Emscripten, built by `web.yml` |

## Not planned

- GPU rendering of any kind. The browser host presents the frame GUI.Forms
  composed on the CPU as one WebGL2 texture; nothing renders with it.
- A browser engine or an HTML runtime. Themes use a CSS syntax; nothing
  renders a web page.
- A .NET, Java or Godot dependency in the native runtime.
- Immediate-mode controls or a perpetual redraw loop.
- Host font discovery for control text, font registration by programs for
  interface text, and LCD subpixel text.
- ActiveX, browser hosting, device printing and the obsolete Windows Forms
  families.
- A Wayland-native host: Wayland sessions run the X11 host through XWayland,
  with the same behavior.
- Embedded deployment, the Raspberry Pi as a deployment target, and thin
  clients.

## Long-term goals

[ARINC 661](arinc-661.md) coverage extended by widget family, the nonvisual
services included, over the types GUI.Forms A661 refuses; Part 2 component
import is tracked separately.

[OpenBridge](openbridge.md) supplies a second set of reference interfaces
for instrument drawing, touch targets, display palettes and alert handling;
Pocket Reference shows the specimens of both studies.

## Validation records

[The validation records](../_static/validation-records.txt) keep the
testing scope, proof assumptions and benchmark conditions behind the
reliability pages, page by page.
