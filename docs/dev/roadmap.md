# GUI.Forms roadmap

Use this page to distinguish shipping features from release plans. See the
[release notes](../release/index.md) for changes in each release.

## Where GUI.Forms stands

GUI.Forms 1.0 is released, and its releases are numbered 1.0.x. It is a
retained toolkit painted on the CPU, with stock controls in the shape of
Windows Forms, installed as a CMake SDK.
[Why GUI.Forms](../user/why-gui-forms.md) describes it. The plan below builds
on these facts:

- **Hosts.** Native hosts for macOS (AppKit), Windows (Win32) and Linux
  (X11), each reporting what it supports
  ([GUI.Forms host capabilities](../user/hosts-and-capabilities.md)).
- **ABI.** The C ABI is at version {{ gf_c_abi }}, with generated C#
  bindings, and the drawing ABI (`gd_*`) at version {{ gf_drawing_abi }}.
- **Text.** GUI.Forms has its own type rasterizer and text engine, in
  STXlib, and interface text uses only the bundled families
  ([GUI.Forms text engine](../user/text-engine.md)).
- **Arithmetic.** STXlib defines reproducible arithmetic for a given
  operation and arithmetic mode
  ([Reproducible floating point](../user/reliability-math.md)).
- **Automation.** Desktop programs built with MCP can offer their interface to an assistant, a
  script or a test tool over MCP
  ([Talk to a running program](../user/talk-to-a-program.md)).
- **Touch.** Touch and pen input is tested. Touches and gestures are
  collected through the surface root that holds the control, like every
  other input ([Touch and pen](../user/mouse-events.md#touch-and-pen)). No
  shipped theme sizes its parts for touch.
- **Accessibility.** Each host publishes the semantic tree through its
  platform's accessibility API: NSAccessibility, UI Automation and MSAA,
  and AT-SPI.
- **High integrity.** High-integrity builds restrict external services.
  Set `GUI_FORMS_HIGH_INTEGRITY_MEMORY` to opt into a fixed memory region
  ([GUI.Forms bounded memory](strict_forms.md)).

## Compatibility

GUI.Forms does its best not to make breaking changes. It is moving toward a
stable ABI, and there have been few changes since 1.0.

## GUI.Forms 1.0.9, the long-term-support release

The 1.0.9 long-term support (LTS) plan covers five areas.

- **Surfaces.** A sub-surface and a content surface become one surface type
  with two modes: a surface holds either a GUI.Forms control tree or foreign
  pixels, in process or in its own process. Each mode keeps its own input
  rule (a control tree receives every event and returns what it leaves
  unhandled; foreign content receives the physical events GUI.Forms leaves
  unhandled) and its own stop rule. A control tree on a surface gets the
  watchdog, stale frames and abandonment that content surfaces have. A
  surface hosts no other surface. Detached docked panes run on a second persistent
  thread, made only when a program uses detachable docking. The present
  forms are in [GUI.Forms surfaces](../user/surfaces.md).
- **Layer order.** The layer-order refactor is completed
  ([GUI.Forms layer order](../user/layer-order.md)).
- **High integrity.** The high-integrity work is completed. A strict build
  meets JSF AV Rule 206 as written, with no allocation after
  initialization: predefined layouts, members the form generator emits,
  reserved text capacity and reused display lists.
- **Accessibility standards.** GUI.Forms' accessibility is fitted to the
  published accessibility standards.
- **Windows and Linux.** GUI.Forms builds and runs on Windows and Linux as
  it does on macOS. Windows on arm64 is a target of this release (see
  [Platforms](#platforms)).

The distribution plan for 1.0.9 calls for one SDK per release tag and platform, with
the identity of the toolchain that built it recorded and checked when the
SDK is fetched. For a prebuilt SDK, use the [devkit](../user/get-started.md). You can also
build the SDK from source ([Consume the SDK](../user/consume-the-sdk.md)).

## After the LTS

After 1.0.9 the 1.0 line is frozen.

## Other planned work

Each item is stated against the present limit it removes.

Hosts
: Input-method composition on X11 (the X11 host reports no
  `text_composition`); occlusion notifications on Windows; native menu-bar
  publication, which no host offers; a per-monitor DPI policy as a host
  service beyond scale notifications.

Windows Forms coverage
: Every member of the member manifest classified as supported, deferred or
  excluded ([Members](../controls/generated/members.md)). Many are
  unclassified.

C#
: The C# bindings as a NuGet package.

Toolchain
: Cross builds from any host to any target, a Windows build on a Linux host
  among them; macOS builds off a Mac once its declarations have a settled
  source; the web target built in CI; RISC-V targets; the move to LLVM 23,
  which retires the patched macOS linker
  ([GUI.Forms toolchain and cross builds](../building/compile-anywhere.md)).

Packaging
: Signed and notarized releases with a software bill of materials.

Documentation
: Reviewed descriptions for the members the API reference lists by
  signature only, and the documentation inside the package.

## Platforms

Native builds target 64-bit processors. The browser host targets wasm32.

| Platform | Architectures | Host and notes |
|---|---|---|
| macOS | arm64 | AppKit. Built on a Mac against the macOS 15.x SDK. Intel Macs are not a target |
| Windows 10 and 11 | x86_64, arm64 | Win32, on STXlib's own C library, which imports `kernel32.dll` only ([Windows builds](../building/windows-builds.md)) |
| Linux | x86_64, arm64 | X11, on glibc or musl. A Wayland session runs the X11 host through XWayland |
| Web | wasm32 | GUI.Forms' browser host through Emscripten. CI does not build it |

Windows on arm64 is a target before 1.0.9. It builds with a native arm64
LLVM toolchain and GUI.Forms' own headers and runtime, for armv8-a like the
other arm64 targets. Windows arm64 builds are cross-compiled from x64 hosts
before that toolchain is in place.

Linux has one host, for X11. No Wayland-native host is planned: Wayland
sessions run GUI.Forms through XWayland, with the same behavior.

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
- A Wayland-native host.
- Embedded deployment, the Raspberry Pi and thin clients.

## Long-term goal

[ARINC 661](arinc-661.md) is a long-term interoperability goal. The first
milestone is to import one display layer and exchange typed updates and
events with a reference application. Extend coverage by widget family,
including nonvisual services. Track Part 2 component import separately.

[OpenBridge](openbridge.md) provides a second set of reference interfaces
for instrument drawing, touch targets, display palettes and alert handling.
Use Pocket Reference to display the specimens from both studies.


## Validation records

[Review testing scope, proof assumptions and benchmark results](../_static/validation-records.txt)
