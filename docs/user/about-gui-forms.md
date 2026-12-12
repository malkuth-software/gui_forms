(about-gui-forms)=
# About GUI.Forms

GUI.Forms is a C++20 toolkit for building desktop applications from
a retained tree of controls. You can describe the tree in XML, bind it
to a C++ model and use the same stable IDs to inspect a running window.

If you’re porting an application, start with the
[Windows Forms porting guide](for-windows-forms-developers.md). To build a
small application, follow [Get started](get-started.md).

## A shared renderer across hosts

GUI.Forms draws controls on the CPU. Its text engine uses bundled fonts
for interface text. A window’s scale, available space and selected theme
affect the result. Check those inputs when comparing screenshots across
hosts.

## Failures and defects

Check each operation’s return value before using its output. At a language
boundary, GUI.Forms records a failure and returns it through the channel
defined for that call. Some callback failures stop the process. See
[error handling](reliability-errors.md).

## Checked code

The [STXC rules](reliability-stxc.md) identify which checks apply to
ownership, mutation and control flow. For example, a borrowed view can
become invalid when a handler removes an item. [State and lifecycle](reliability-state.md)
explains how to handle this case.

## Model Context Protocol in desktop programs

Desktop builds include MCP by default. To let a client inspect an open
window with you present, launch the application with `--mcp-shared`.
Use [MCP tools](mcp-tools.md) to find a control by ID, inspect its state
and invoke an action. See [launch options](talk-to-a-program.md#launch)
for unattended runs and scripts.

## Forms and themes

A GUI.Forms form is an XML document with an inline control tree and bindings. Windows
Forms keeps a form in designer-generated code (`InitializeComponent`) that the Visual
Studio designer reads back. The GUI.Forms theme language is a subset of CSS level 3, and a
designer can restyle a program at run time without touching its code. GUI.Forms ships
[familiar themes](themes.md) that recreate Windows and macOS looks.

```xml
<form xmlns="urn:gui-forms:form:1" id="greeter.window"
      text="GUI.Forms - first window" client-size="480 140">
  <panel id="greeter.root">
    <label id="greeter.status" text="Ready."
           bounds="24 24 432 32" classes="status"/>
    <button id="greeter.run" text="Run" bounds="24 72 120 36">
      <bind property="command" to="run"/>
    </button>
  </panel>
</form>
```

```css
:root { ink-on-paper: #1d3557 on #ffffff; }

.status {
  color: role(ink-on-paper);
  font-family: content;
  font-size: 15px;
  font-weight: 600;
}
```

## Accessibility and translation

Stock controls expose their role, name, state and actions through a
semantic tree. Native hosts publish that tree to platform accessibility
services. Check names and keyboard navigation in your application.
For translated text, see [localizable literals](localizable-literals.md).

## Windows Forms vocabulary on every host

Windows Forms developers can reuse concepts such as docking, anchoring,
tab order, validation and default buttons. The
[porting guide](for-windows-forms-developers.md) lists differences and
features without a direct equivalent.

## STXlib

STXlib provides allocation, threading, file and math services alongside
the host C library. See [Built on STXlib](built-on-stxlib.md) and
[allocation routes](reliability-memory.md#allocation-routes).

## Language bindings

- **C**: function tables negotiated through one exported function, fixed-width types and
  a status from every call. A [conformance kit](c-abi-conformance-kit.md) runs the ABI's
  checks in a program's own tests.
- **C++20**: the library itself, as static archives through CMake.
- **C#**: `GuiForms.Interop`, and `GuiForms.Forms` with Windows Forms' protected `On*`
  hooks as virtuals.
- **Python**: [PyGUIForms](https://github.com/malkuth-software/pyguiforms), pure Python
  over the C ABI, CPython 3.10 or later.

GUI.Forms does its best not to make breaking changes. It is moving toward a stable ABI,
and there have been few changes since 1.0.

## Binary size

Static archives let the linker omit unused sections. The final size
depends on your entry points, build options and linked dependencies.
See [Consume the SDK](consume-the-sdk.md) for linker settings.

## License

GUI.Forms, STXlib and PyGUIForms are MIT licensed. Parts of the renderer and the glyph
hinter extend designs from Skia and FreeType, so their notices stay with that code: Skia's
BSD license and the FreeType license. Portsmouth is MIT licensed. The other bundled faces keep their SIL Open Font Licenses and the C++ library its LLVM
Apache license. All are listed in {src}`THIRD_PARTY_NOTICES.md`.

## Where the designs come from

The design draws on Rocklyte Systems’ Athena DML and Pandora engine,
Windows Forms and other desktop toolkits. Windows Forms developers will
recognize the vocabulary of controls and events. The retained tree,
rendering model and agent interface have their own architecture.
See [Desktop toolkit comparison](design-comparison.md).

The CPU renderer extends Skia's. The font
reader follows ttf-parser and Skrifa, and the hinter extends Skrifa's auto-hinter, itself
after FreeType's. The allocator is derived from mimalloc, with TLSF for its free runs.
