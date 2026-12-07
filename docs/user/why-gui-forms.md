(why-gui-forms)=
# Why GUI.Forms

This page sets out what GUI.Forms is designed to do, and how each design differs from
the toolkits a reader knows. [Get started](get-started.md) shows how to build a program.

## One rendering on every host

Every GUI.Forms window is one retained tree, painted on the CPU by GUI.Forms' own
renderer and text engine. Fonts, shaping and hinting are GUI.Forms' own, so a window lays
out and draws the same pixels on macOS, Windows and Linux.

Qt and GTK rasterize text through each platform's font system, and Qt Quick, GTK 4 and
Avalonia draw through the graphics driver. A dialog there can wrap differently on another
machine, and a fault can belong to one driver. A GUI.Forms window tested on one machine
shows the same layout on every host, and a user's screenshot of it is a faithful bug
report.

## Failures and defects

An expected failure returns as a value and leaves the program as it was. A defect stops
the process where it began, and its report carries the frames that led there. Nothing
continues half changed.

An exception may cross between languages. One raised in native code and reaching a C#
caller arrives as a `NativeException` whose stack trace holds the native frames it came
through. Qt documents an exception thrown from a slot as unsupported; .NET turns a native
exception into a crash or a bare `SEHException`; a C library cannot pass one on at all.

Because a defect stops the program, an event handler can clear a list, detach its control
or close the window without regard for what the control was doing.
[GUI.Forms error handling](reliability-errors.md) states the rules.

## Checked code

GUI.Forms is written in one house style: an explicitly spelled subset of C++20 in which
types, ownership, mutation and execution order are visible where they are used.
Clang-based tools read the code with full type information, apply the style semantically
and hold the codebase to STXlib's vocabulary types. Further checks hold lifetimes, state
machines and storage boundaries to the same rules. [STXC rules](reliability-stxc.md) lists the
rules and what enforces each.

Every stateful part declares its contract once. Its entry checks, fuzzing and proof
obligations are generated from that declaration. A program built in the high-integrity
configuration holds only what it uses, and a reviewer can show that from the symbols in
the finished binary.

## Model Context Protocol in every program

The Model Context Protocol (MCP) is part of the toolkit, so every program built on it
serves MCP from its first build, with no code of its own. A model has direct access to the
controls, commands and states the program uses, so automation, testing and assistance keep
working as the program changes.

Without that, a model reaches a desktop program through an MCP server written for that one
program, or by reading screenshots and accessibility trees and inferring where to click.
[Talk to a running program](talk-to-a-program.md) describes the GUI.Forms MCP model.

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

Every stock control publishes its role, name, state and actions through one semantic
tree, served to NSAccessibility, UI Automation and AT-SPI. A Clang plugin finds every
string a program writes to a localizable property, in code as well as in forms
([GUI.Forms localizable literals](localizable-literals.md)). Right-to-left layout mirrors as in
Windows Forms. A program is accessible and ready to translate with the defaults; the
developer's work starts where the defaults are not enough.

## Windows Forms vocabulary on every host

GUI.Forms keeps Windows Forms' control families, `Dock` and `Anchor`, tab order,
mnemonics, validation, accept and cancel buttons, `Invoke` and `BindingSource`. Every
Windows Forms type is mapped to its counterpart, and
[the porting guide](for-windows-forms-developers.md) names each place where behavior
differs and why. The program runs on macOS and Linux as well as Windows.

## STXlib

STXlib stands between GUI.Forms and everything outside it: the host's C library, the C++
runtime, threads, files, math and the allocator. It runs over glibc, musl, FreeBSD's libc
and the Windows UCRT and behaves the same over each. It supplies the atomic helpers a
compiler would otherwise take from its runtime, and its math gives the same bits on every
processor. PNG and zlib are GUI.Forms' own. A program may use STXlib or its own libraries.
[Built on STXlib](built-on-stxlib.md) has the details.

## Allocator and threads

GUI.Forms allocates through STXlib's allocator, derived from mimalloc v3 with TLSF for its
free runs, and runs its threads on STXlib's thread layer. What is proved about each, and
the allocator's measured cost against the host `malloc` and mimalloc with their
conditions, are in [Memory and the allocator](reliability-memory.md) and [Threads](reliability-threads.md).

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

- GUI.Forms links statically, from archives built with every function and datum in a
  section of its own.
- The linker keeps only what the program reaches, with link-time optimization and dead
  stripping on every platform.
- The C++ runtime is linked in and pinned, so nothing is installed beside the program.
- A feature the program never calls is not in the binary.

## License

GUI.Forms, STXlib and PyGUIForms are MIT licensed. Parts of the renderer and the glyph
hinter extend designs from Skia and FreeType, so their notices stay with that code: Skia's
BSD license and the FreeType license. The fonts keep their OFL and the C++ library its LLVM
Apache license. All are listed in {src}`THIRD_PARTY_NOTICES.md`.

## Where the designs come from

The programming model follows Windows Forms. The CPU renderer extends Skia's. The font
reader follows ttf-parser and Skrifa, and the hinter extends Skrifa's auto-hinter, itself
after FreeType's. The allocator is derived from mimalloc, with TLSF for its free runs.
