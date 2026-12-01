To the Holy One, blessed be He, from whom all good things come. We dedicate this work in gratitude for the nourishment that sustains human life, the energy that powers our tools, and the opportunity to weave information into works of use and beauty.

# GUI.Forms

GUI.Forms is a C++20 toolkit for macOS, Windows and Linux. It includes a
superset of Windows Forms' model of controls, properties and events, draws
every control on the CPU, and opens to C, C# and Python through a C ABI.

[![CI](https://github.com/malkuth-software/gui_forms/actions/workflows/native.yml/badge.svg)](https://github.com/malkuth-software/gui_forms/actions/workflows/native.yml) [![Docs](https://app.readthedocs.org/projects/gui-forms/badge/?version=latest)](https://gui-forms.readthedocs.io/) [![Release](https://img.shields.io/github/v/release/malkuth-software/gui_forms?display_name=tag)](https://github.com/malkuth-software/gui_forms/releases) [![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE) ![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C.svg) ![Platforms](https://img.shields.io/badge/platforms-macOS%20%7C%20Windows%20%7C%20Linux-lightgrey.svg)

![The GUI.Forms Gallery on its Control spectrum page: buttons in four styles, check boxes, radio buttons and typography roles, with the page list on the left](docs/images/gallery-macos.png)

<!-- numbers:start -->
**Version:** the package version is 1.0 (C ABI 1.7, host protocol 16,
drawing ABI 1.0). See the
[release notes](https://gui-forms.readthedocs.io/en/latest/release/index.html)
and [what 1.0 promises](https://gui-forms.readthedocs.io/en/latest/dev/roadmap.html#conditions-for-10).
<!-- numbers:end -->

## Design

### Consistent by design

Every GUI.Forms window is one retained tree painted consistently across all
hosts by our own rasterizing and rendering engines. There is little if any
platform variation.

Conversely, Qt and GTK hand text to each platform's font system, and Qt
Quick, GTK 4 and Avalonia draw through the graphics driver, so a dialog can
wrap differently on a customer's screen and a fault can belong to one driver
alone.

What you lay out and test on one machine is what every user sees, and a
screenshot from any of your users with a GUI.Forms window is a faithful bug
report.

### Gracefully stateless fault control

An expected failure returns as a value and leaves the program as it was. A
defect stops the process where it began, and its report carries the frames
that led there. Nothing carries on half changed.

An exception is allowed to unfold across languages. One raised in native
code and reaching a C# caller arrives as a `NativeException` whose stack
trace holds the native frames it came through. Elsewhere an exception that
meets a native boundary is undefined behaviour: Qt says so of its slots,
.NET turns one into a crash or a bare `SEHException`, and a C library has no
way to pass one on at all.

Your program is either right or stopped, its reports name where the fault
began on both sides of the boundary, and an event handler can clear a list,
detach its control or close the window without regard for what the control
was doing.

### Speed

Most code is slow because it keeps asking questions it already knows the
answers to. Ours stopped asking. Every tight loop and core mechanism was
stripped until nothing inside it decides anything; it only computes. Then
the next wave stripped it again. Not one result changed along the way.

STXlib's FFT was built the same way. Where size matters, it beats FFTW.

You will never wait on GUI.Forms. You will forget it is there.

### Trustworthy by design

GUI.Forms is written in one house style: an orthodox, explicitly spelled
subset of C++20 in which types, ownership, mutation and execution order are
visible where they are used. Code written that way can be checked, and it
is. Clang-based tools read it with full type information, applying the style
semantically and carrying the whole codebase onto STXlib's own vocabulary
types; further checks hold lifetimes, state machines and storage boundaries
to the same rules.

The work continues toward formal verification. Every stateful part declares
its contract once, and its entry checks, its fuzzing and its proof
obligations are generated from that declaration, with a deducer discharging
what it can. The allocator's page protocol is proved for any number of
threads, and STXlib's core routines carry machine-checked proofs. A program
built in the high-integrity configuration holds only what it uses, and a
reviewer can show that from the symbols in the finished binary.

Other toolkits ask to be trusted. GUI.Forms is built so that its
trustworthiness can be checked.

### Model Context Protocol from the first version

In recent years, since general machine intelligence proliferated, operating
system and application providers have begun to proliferate MCP servers;
control toolkits, however, mainly predated AI. In GUI.Forms it is part of
the toolkit, so every program built on it speaks MCP from its first build,
and needs no code of its own to achieve the minimum in instrumentation,
accelerating development and use.

Often, in other approaches, a model reaches a desktop program in one of two
ways: someone writes and maintains an MCP server for that one program, or
the model reads screenshots and accessibility trees and guesses where to
click. Both have issues with brittle representation and a fragmented
approach.

A GUI.Forms program arrives with a coherent MCP stack. The model has
first-order access to the controls, commands and states the program uses, so
automation, testing and assistance come with every program and keep working
as it changes.

### Easy to theme

Unlike Visual Studio's form editor contracts, GUI.Forms form specifications
are easy to work with and straightforward, using XML with inline control
trees and bindings, with an accompanying theme language that uses a subset
of CSS level 3. Designers can restyle a program without touching its code,
on the fly, and GUI.Forms comes with a handful of classic themes that are
familiar to most users.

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

### Accessible and translatable

Every stock control publishes its role, name, state and actions by default,
through one semantic tree served to NSAccessibility, UI Automation and
AT-SPI. A compiler plugin finds every string a program writes to a
localizable property, in code as well as in forms, and right-to-left layout
mirrors as Windows Forms' does.

A GUI.Forms based program is accessible and ready to translate without extra
work; the developer's effort starts only where the defaults are not enough.

### WinForms compatible, Windows optional

The vocabulary and design gently deviate from and supersede the familiar,
professionally articulated design language that is Windows Forms. It keeps
the control families, Dock and Anchor, tab order, mnemonics, validation,
accept and cancel buttons, `Invoke`, `BindingSource`. Every Forms type is
mapped to its counterpart, and where behaviour differs on purpose the guide
says so.

Windows Forms developers are at home on the first day, and their programs
run on macOS and Linux too.

### Dependency-free and adaptable

STXlib, a standard library extending framework and wrapper, is a code
membrane that stands between GUI.Forms and everything outside it: the host's
C library, the C++ runtime, threads, files, math and the allocator. It runs
beside glibc, musl, FreeBSD's libc and the Windows UCRT and behaves the same
over each; it supplies the atomic helpers a compiler would otherwise take
from its runtime, and its own math gives the same bits on every processor.
Fonts, shaping, hinting, PNG and zlib are first-party.

Programs written on GUI.Forms can make use of it or use their own libraries
without friction. The contribution from GUI.Forms, conversely, is guaranteed
to run on the machines you intend, and depends only on its own stack, which
is formulated from best-practice components like Clang.

### Strong ABI support

- **C**: function tables negotiated through one exported function,
  fixed-width types, a status from every call. Within a major version a
  table only grows at its end, and an audit rejects any break. A conformance
  kit runs the ABI's checks in your own tests.
- **C++20**: the library itself, as static archives through CMake.
- **C#**: `GuiForms.Interop`, and `GuiForms.Forms` with Windows Forms'
  protected `On*` hooks as virtuals.
- **Python**: [PyGUIForms](https://github.com/malkuth-software/pyguiforms),
  pure Python over the C ABI, CPython 3.10 or later.

### Compact by design

- GUI.Forms links statically, from archives built with every function and
  datum in a section of its own.
- The linker keeps only what the program reaches, with link-time
  optimisation and dead stripping on every platform.
- The C++ runtime is linked in and pinned, so nothing has to be installed
  beside the program.
- A feature the program never calls is not in the binary.

### Allocators and threading, the GUI.Forms way

We considered the speed and reliability of threading and allocator methods
to be the most important part of any framework that purports to offer
reliability. We set out to achieve this without leaning on the 21st-century
crutch that has become "convert everything to Rust". We followed by adapting
best principles and sourcing the best work we could find. We deviated from
designs we considered good, but imperfect, to approach perfection and
excellence. Our motto is *sic semper eximius*.

We took inspiration from only the brightest and greatest engineers, and
rather than simply copy their work, adapted the lessons from it and put the
work into proving our results correct, in everything we did.

Our designs eliminate unrequited ceremony, redundant accounting and
epistemically deficient paradigms. At the same time, we unlock performance
gains by tight coding, atomic behaviour and principled staging. Our
allocator is faster than mimalloc. It is also correct. To the best of our
ability, we developed methodologies to prove its threading model and design
error-free, directed-graph style. Short of rewriting it in another language,
we believe we have a high-integrity allocator. Our atomic threader is fast
and tight, and inherits from the best designs in the world.

Your code may have bugs in it, and bugs that will remain hidden for decades.
We got tired of the number of bugs hidden in Windows. This is part of our
motivation for doing it this way: because computers should be allowed to be
correct. By design, your bugs will not become ours.

### Wholly MIT by design

GUI.Forms 1.0, STXlib and PyGUIForms are MIT licensed. Parts of the renderer
and the glyph hinter extend designs from Skia and FreeType, so their notices
stay with that code: Skia's BSD licence and the FreeType licence. The fonts
keep their OFL and the C++ library its LLVM Apache licence. All are listed in
[THIRD_PARTY_NOTICES.md](https://github.com/malkuth-software/gui_forms/blob/main/THIRD_PARTY_NOTICES.md).

### Where the designs come from

The programming model is inspired by Windows Forms. The CPU renderer extends
Skia's. The font reader is inspired by ttf-parser and Skrifa, and the hinter
extends Skrifa's auto-hinter, itself after FreeType's. The allocator is
inspired by mimalloc, with TLSF for its free runs. Each has an ancestry in
the named libraries but does not resemble them, is faster than the
frameworks it derives from, and by design is less likely to facilitate bugs
of any kind in use.
## Quick start

You build GUI.Forms applications with the devkit,
[gui_forms_devkit](https://github.com/malkuth-software/gui_forms_devkit).
It fetches a prebuilt GUI.Forms SDK and builds only your code: GUI.Forms
itself is never compiled.
[Get started](https://gui-forms.readthedocs.io/en/latest/user/get-started.html)
walks through each step.

macOS and Linux:

```sh
git clone https://github.com/malkuth-software/gui_forms_devkit
sh gui_forms_devkit/harness/bootstrap.sh new-app hello_forms --license mit
cd hello_forms
python3 build.py --jobs 4
```

Windows (PowerShell):

```powershell
git clone https://github.com/malkuth-software/gui_forms_devkit
powershell -File gui_forms_devkit\harness\bootstrap.ps1 new-app hello_forms --license mit
cd hello_forms
python build.py --jobs 4
```

`new-app` makes the app from the devkit's template, with `git init` and a
first commit; it pushes nothing. `build.py` fetches the prebuilt SDK,
builds and runs the tests. The program is then at
`.build/native-<platform>/hello_forms` (`hello_forms.app` on macOS,
`hello_forms.exe` on Windows).

If the build stops with "devkit build guard: likely misconfiguration
preventing efficient incremental building", it would have compiled
GUI.Forms or missed the SDK or the cache; each finding under that line says
what to fix
([The build guard](https://gui-forms.readthedocs.io/en/latest/user/get-started.html#the-build-guard)).

Then:

- [Your first window](https://gui-forms.readthedocs.io/en/latest/user/first-window.html):
  a form document that generates a typed window class, a model it binds, a
  theme and an event handler.
- [Custom controls](https://gui-forms.readthedocs.io/en/latest/user/custom-controls.html):
  the tutorial for a retained control of your own.
- [Mockups](https://gui-forms.readthedocs.io/en/latest/user/mockups.html):
  try a form and a theme from files alone, without compiling.
- [Talk to a running program](https://gui-forms.readthedocs.io/en/latest/user/talk-to-a-program.html):
  every GUI.Forms program speaks MCP.

The Gallery, Explore, Correspondence and the other demonstrators are built
and released by the devkit too. Builds are not code-signed: see
[Download](https://gui-forms.readthedocs.io/en/latest/user/download.html)
for opening them on each platform.

## Other languages

| Language | How | Where |
|---|---|---|
| C | The C ABI library, `GUIForms::CAbi` (`gui_forms_abi1.dll`, `libgui_forms_abi.so.1`, `libgui_forms_abi.1.dylib`), self-contained, with the drawing ABI | [`include/gui_forms/c/`](include/gui_forms/c/) |
| C# | `GuiForms.Interop` over the C ABI, and `GuiForms.Forms`, whose classes expose Windows Forms' protected `On*` hooks as virtuals; .NET 10 | [`bindings/csharp/`](bindings/csharp/) |
| Python | [PyGUIForms](https://github.com/malkuth-software/pyguiforms): pure Python over the C ABI with `ctypes`, CPython 3.10 or later, one wheel per platform built from this repository's CI artifacts (not yet on PyPI) | [malkuth-software/pyguiforms](https://github.com/malkuth-software/pyguiforms) |

A process uses either the C ABI library or the statically linked C++
engine, never both.

## Platforms

| Platform | Host | Notes |
|---|---|---|
| macOS 14+ | AppKit | Apple silicon (arm64) |
| Windows 10+ | Win32 | x64 (x86_64-pc-windows-msvc); LLVM 22 with STXlib's own runtime, no MinGW |
| Linux | X11 | x64 and arm64; also runs under XWayland. Enable with `-DGUI_FORMS_ENABLE_LINUX_HOST=ON` |

Only 64-bit targets are supported. There is no Wayland-native host; Wayland
sessions run the X11 host through XWayland. What each host can and cannot
do is reported at run time and listed in
[Hosts and capabilities](https://gui-forms.readthedocs.io/en/latest/user/hosts-and-capabilities.html).

## Built with GUI.Forms

- [Plan Paint](https://github.com/malkuth-software/plan-paint): a paint
  program with the Windows 7 and 10 Paint ribbon.
- [PlaySuite](https://github.com/malkuth-software/games): a collection of
  games in one application, each game a folder.
- [SwiftEdit](https://github.com/malkuth-software/swiftedit): a plain-text
  editor with traditional menus and its own dialogs.
- [Pocket Library](https://github.com/falseywinchnet/books): a reading
  room of 746 books, built on the same shell as PlaySuite.
- [gui_forms_devkit](https://github.com/malkuth-software/gui_forms_devkit):
  the Gallery, Explore, Correspondence and the demonstrators. This repository
  keeps the Gallery model ([`demo/`](demo/)), which the SDK installs.

## Build GUI.Forms from source (contributors)

You do not need this to build an application; the devkit's prebuilt SDK
covers that. To work on GUI.Forms itself you need CMake 3.25+, Ninja, LLVM
22.1 and Python 3.12+ (on Windows, LLVM 22's clang and lld;
`tools/own_runtime.py` builds the C and C++ runtime).
[Install](https://gui-forms.readthedocs.io/en/latest/user/install.html)
covers each platform's preparation. Then:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/llvm22.cmake
cmake --build build --parallel
cmake --install build --prefix ~/gui-forms-sdk
```

On Linux add `-DGUI_FORMS_ENABLE_LINUX_HOST=ON`. Every release also carries
the source SDK, `gui-forms-sdk-<version>-source.tar.gz`, with
`SHA256SUMS.txt`. The tests live in
[gui_forms_tests](https://github.com/malkuth-software/gui_forms_tests),
which builds them against the test cache this repository's CI publishes for
each commit, so a test change never recompiles the toolkit.

## Learn more

- **Documentation:** [gui-forms.readthedocs.io](https://gui-forms.readthedocs.io/),
  with the user guide, the controls by function and the API reference.
- **Examples:** [`examples/reference/`](examples/reference/) is a complete
  consumer, built against the installed SDK in CI.

<details>
<summary>Stock controls</summary>

<!-- controls:start -->
| Control | Function | Description |
|---|---|---|
| [`Button`](https://gui-forms.readthedocs.io/api/generated/gui_forms.Button.html) | Commands | Push button with accept/cancel dialog results, default-button state, and four visual policies. |
| [`ButtonBase`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ButtonBase.html) |  | Shared retained command state machine for pointer, keyboard, mnemonic, semantic, and dialog activation that Button, CheckBox, RadioButton, and LinkLabel specialize. |
| [`CommandBar`](https://gui-forms.readthedocs.io/api/generated/gui_forms.CommandBar.html) |  | Horizontal row of retained item buttons built from a replaceable CommandItem list that raises one group notification per replacement. |
| [`DropDownButton`](https://gui-forms.readthedocs.io/api/generated/gui_forms.DropDownButton.html) |  | Command button with an explicit disclosure actuator that either routes the whole button to an owned overlay menu or keeps a primary click region beside a trailing split region. |
| [`LinkLabel`](https://gui-forms.readthedocs.io/api/generated/gui_forms.LinkLabel.html) |  | Command presented as underlined link text with retained visited state and link semantics. |
| [`WindowCapsule`](https://gui-forms.readthedocs.io/api/generated/gui_forms.WindowCapsule.html) |  | A window's controls as one capsule worked by gestures: double click or drag down the left half to maximise or minimise, the question mark for help, drag the right half to move, three clicks to close; the surface window manager's title bar controls and a program's own corner controls. |
| [`ButtonTextBox`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ButtonTextBox.html) | Text editing | Text field with buttons in its frame at either end (ellipsis, drop-down, close, search or caption): an inner TextBox, buttons kept by stable ID raising button_clicked on click, F4 or Alt+Down; a text box with button children to assistive technology. |
| [`MaskedTextBox`](https://gui-forms.readthedocs.io/api/generated/gui_forms.MaskedTextBox.html) |  | Text box that takes input through a mask (digits, letters, literals, case shifts, culture separators); refused input is reported with its position and reason. |
| [`RichTextBox`](https://gui-forms.readthedocs.io/api/generated/gui_forms.RichTextBox.html) |  | Rich text field whose document is markdown, shown styled in place with its markup dimmed, edited like a multiline text box, formatted from a control bar, and read and written as RTF. |
| [`SearchField`](https://gui-forms.readthedocs.io/api/generated/gui_forms.SearchField.html) |  | Query field: a search mark, an inner TextBox, a clear mark and a busy strip; raises search_requested after typing pauses or on Enter; a search box to assistive technology. |
| [`TextBox`](https://gui-forms.readthedocs.io/api/generated/gui_forms.TextBox.html) |  | Single- or multiline Unicode editor with directional selection, clipboard and history commands, password projection, bounded input length, suggest and append auto-complete, and ordered text/selection events. |
| [`TextBoxBase`](https://gui-forms.readthedocs.io/api/generated/gui_forms.TextBoxBase.html) |  | Abstract base of the text-editing controls (TextBox, MaskedTextBox, RichTextBox), as Windows Forms names it; it adds nothing to Panel until a member is common to all three. |
| [`TokenBox`](https://gui-forms.readthedocs.io/api/generated/gui_forms.TokenBox.html) |  | Text entry whose accepted entries (Enter, a delimiter or an accepted completion) become removable tokens with stable identities, with keyboard selection and removal, a close glyph per token and suggestions from auto-complete. |
| [`Badge`](https://gui-forms.readthedocs.io/api/generated/gui_forms.Badge.html) | Information display | Small count or dot: the count, or its maximum and + past it, in an accent pill; a zero count hides unless show_zero; dot mode marks something new without a number. |
| [`EmptyState`](https://gui-forms.readthedocs.io/api/generated/gui_forms.EmptyState.html) |  | What a list, page or search shows when it has nothing: a picture, a title, a description and an optional action in a centred column; a group to assistive technology. |
| [`GaugeBase`](https://gui-forms.readthedocs.io/api/generated/gui_forms.GaugeBase.html) |  | Shared read-only gauge authority from the instruments package: a RangeControl value with scale marks, units, decimals and low and high alarm limits, a meter to assistive technology, that LinearGauge and RadialGauge draw. |
| [`HelpBook`](https://gui-forms.readthedocs.io/api/generated/gui_forms.HelpBook.html) |  | Paper pane showing one help page: title, markdown body with callouts and collapsible sections, topic, popup and external links, keyboard link stops, and a print layout. |
| [`HelpBookViewer`](https://gui-forms.readthedocs.io/api/generated/gui_forms.HelpBookViewer.html) |  | Three-pane help viewer: toolbar, Contents, Index, Search and Bookmarks tabs and a HelpBook, with history and contents sync, over one compiled helpbook section. |
| [`IndicatorLamp`](https://gui-forms.readthedocs.io/api/generated/gui_forms.IndicatorLamp.html) |  | Round lens in a bezel showing off, on or error, with an optional legend; warms up and cools down (at once under reduced motion), lights only its own lens and is never clickable; every theme can show it. |
| [`InfoBanner`](https://gui-forms.readthedocs.io/api/generated/gui_forms.InfoBanner.html) |  | Message strip across a form or page: a severity icon and keyline, a title and a message, an optional action and a close actuator; a live region to assistive technology. |
| [`Label`](https://gui-forms.readthedocs.io/api/generated/gui_forms.Label.html) |  | Noninteractive text primitive with inherited typography roles, alignment, word wrapping, a bounded line count, and mnemonics. |
| [`LcdGauge`](https://gui-forms.readthedocs.io/api/generated/gui_forms.LcdGauge.html) |  | Needle gauge on an LCD's pearly film: a smooth liquid-crystal scale with its close shadow and a full pressure-gauge needle casting tight and long shadows, under scattered window glass; its lamp adds light on the film (off, on, timed, slow blink, flash; reduced motion steadies it), all numbers the theme's. |
| [`LcdPane`](https://gui-forms.readthedocs.io/api/generated/gui_forms.LcdPane.html) |  | Reflective dot-matrix LCD pane, as on a pager: text set onto a dot grid in Portsmouth Mono by the over-half rule, icon and bar dots under it, dots shadowing a pearly film behind glass; its lamp adds light on the film (off, on, timed, slow blink, flash; reduced motion steadies it), all numbers the theme's. |
| [`LinearGauge`](https://gui-forms.readthedocs.io/api/generated/gui_forms.LinearGauge.html) |  | Bar gauge from the instruments package: the value filling a horizontal or vertical scale with marks, alarm segments along it and the value as text at its end. |
| [`PictureBox`](https://gui-forms.readthedocs.io/api/generated/gui_forms.PictureBox.html) |  | Noninteractive image presenter over Window-owned generational image resources with the five PictureBoxSizeMode policies and bounded opacity. |
| [`PieChart`](https://gui-forms.readthedocs.io/api/generated/gui_forms.PieChart.html) |  | Pie and doughnut chart from the plots package: slices kept by stable ID in theme series colours, share labels inside or outside, a legend, selection by click or keyboard and a list for accessibility. |
| [`Plot3DView`](https://gui-forms.readthedocs.io/api/generated/gui_forms.Plot3DView.html) |  | Retained 3D plot from the plots package: surfaces (CONV-interpolated or as gridded), lines and scatters in a box with back panes, grid, ticks and themed overlay labels, drawn on the CPU by stx_raster3d with a per-pixel depth; turntable rotation, zoom and pan by pointer, wheel and keyboard, and exact per-pixel picking with a coordinate readout. |
| [`PlotAnnotationItem`](https://gui-forms.readthedocs.io/api/generated/gui_forms.PlotAnnotationItem.html) |  | Item child of a PlotView declaring a text label anchored at a data point. |
| [`PlotAxisItem`](https://gui-forms.readthedocs.io/api/generated/gui_forms.PlotAxisItem.html) |  | Item child of a PlotView declaring one axis: direction, scale, initial range, title, fitting and following. |
| [`PlotSeriesItem`](https://gui-forms.readthedocs.io/api/generated/gui_forms.PlotSeriesItem.html) |  | Item child of a PlotView declaring one series: its kind, legend label, axes and data (copied, a ring, borrowed views, a signal program or a producer's ring channel). |
| [`PlotView`](https://gui-forms.readthedocs.io/api/generated/gui_forms.PlotView.html) |  | Retained declarative plot from the plots package: axes, series and annotations declared as item children, with pan, zoom, box zoom, query and point picking, a keyboard point cursor, a figure node with a summary and a table view, and an optional live sub-surface. |
| [`ProgressBar`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ProgressBar.html) |  | Noninteractive range visualization with continuous, segmented, and marquee modes whose motion follows the Window frame scheduler and reduced-motion policy. |
| [`ProgressRing`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ProgressRing.html) |  | Circular progress indicator of forty dots: lit in proportion to value over maximum, or a turning run while indeterminate, on the window's frame clock with reduced motion honoured. |
| [`RadialGauge`](https://gui-forms.readthedocs.io/api/generated/gui_forms.RadialGauge.html) |  | Dial gauge from the instruments package: the value lighting a 270-degree scale arc with marks, alarm segments and a needle, the value as text below the centre. |
| [`SevenSegmentDisplay`](https://gui-forms.readthedocs.io/api/generated/gui_forms.SevenSegmentDisplay.html) |  | Read-only seven-segment readout from the instruments package: digits, hexadecimal and the letters a cell can form, decimal points and colons, right-aligned in a fixed or fitted number of cells, unlit segments drawn faintly. |
| [`Sparkline`](https://gui-forms.readthedocs.io/api/generated/gui_forms.Sparkline.html) |  | Read-only word-sized trend line from the instruments package: the newest values of a ring drawn through the plot primitives, with an optional shaded band and a dot on the newest value. |
| [`Spinner`](https://gui-forms.readthedocs.io/api/generated/gui_forms.Spinner.html) |  | Indeterminate busy indicator: a ring of twelve dots, three lit, turning while active on the window's frame clock; still under reduced motion; busy to assistive technology. |
| [`StepIndicator`](https://gui-forms.readthedocs.io/api/generated/gui_forms.StepIndicator.html) |  | Row of numbered steps joined by connectors, completed steps checked and the current step highlighted, a press on a completed step reported for going back. |
| [`SweepScope`](https://gui-forms.readthedocs.io/api/generated/gui_forms.SweepScope.html) |  | Read-only level scope from the instruments package: the level drawn as a trace on a graticule, crossed by a sweep line that is a verified effect program on the window's motion clock. |
| [`TextBlock`](https://gui-forms.readthedocs.io/api/generated/gui_forms.TextBlock.html) |  | CSS text leaf for the layout panels: white space collapsing, UAX #14 line breaking, line-height: normal or a set line height, text-align in both directions, no inset, and first and last baselines for flex, grid and block alignment. |
| [`Toast`](https://gui-forms.readthedocs.io/api/generated/gui_forms.Toast.html) |  | Brief notice above the bottom of a window: a severity mark, a message, an optional action and a close mark, shown by Window::show_toast for a while; a live region to assistive technology. |
| [`BreadcrumbTrail`](https://gui-forms.readthedocs.io/api/generated/gui_forms.BreadcrumbTrail.html) | Selection from a list | Location instrument whose logical path segments are virtual semantic children and whose exact-path TextBox occupies the row only while editing. |
| [`CheckedComboBox`](https://gui-forms.readthedocs.io/api/generated/gui_forms.CheckedComboBox.html) |  | Drop-down field whose list has a tick box on each item: items kept by stable ID, the checked items' texts joined in the field, each change applied at once; a combo box over a check list to assistive technology. |
| [`CheckedListBox`](https://gui-forms.readthedocs.io/api/generated/gui_forms.CheckedListBox.html) |  | ListBox with an independently retained three-state check model, cancellable pre-change events, and optional check-on-click. |
| [`ChoiceGroup`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ChoiceGroup.html) |  | Row of retained item buttons that selects exactly one ChoiceItem and exposes the selection as a bindable Value. |
| [`ComboBox`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ComboBox.html) |  | Choice field, noneditable or with an editor (drop_down style), with placeholder projection, keyboard cycling, a transient ListBox overlay, and auto-complete from its items or a custom list. |
| [`DataGridView`](https://gui-forms.readthedocs.io/api/generated/gui_forms.DataGridView.html) |  | Grid of text, check box, combo box, button, image and link columns over unbound, virtual or BindingSource rows identified by stable row IDs, with cell or row selection kept by ID, in-place editing and only visible rows realized. |
| [`ListBox`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ListBox.html) |  | Virtual-row selector with single, multi-simple, and multi-extended selection policies, stable item identities, and scroll-window projection. |
| [`ListControl`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ListControl.html) |  | Abstract base of the list controls (ListBox, CheckedListBox, ComboBox), as Windows Forms names it; it adds nothing to Panel until a member is common to them. |
| [`ListView`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ListView.html) |  | Item list with details, list, small-icon and large-icon views, check boxes, column headers that report clicks and resize, and a virtual mode that realizes only visible items. |
| [`LookupComboBox`](https://gui-forms.readthedocs.io/api/generated/gui_forms.LookupComboBox.html) |  | Multi-column lookup: a drop-down field choosing a row by key and showing one of its cells, with a headed list of every column filtered by typing. |
| [`ObjectView`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ObjectView.html) |  | Stable-ID virtual object collection with icon and details projections that owns no per-item controls. |
| [`PopupContainerBox`](https://gui-forms.readthedocs.io/api/generated/gui_forms.PopupContainerBox.html) |  | Drop-down field whose popup is any control the application gives it (a calendar, a tree, a small form) in an anchored overlay; closed as accepted or cancelled by the application, a click away or Escape; a combo box to assistive technology. |
| [`TreeListView`](https://gui-forms.readthedocs.io/api/generated/gui_forms.TreeListView.html) |  | Tree with tabular columns: nodes kept by stable ID, expand and collapse, sorting within siblings, resizable and movable columns, and only visible rows realized. |
| [`TreeView`](https://gui-forms.readthedocs.io/api/generated/gui_forms.TreeView.html) |  | Flat-model retained tree that paints and publishes only visible rows while item identity and expansion state stay stable for unrealized descendants. |
| [`VirtualRowsView`](https://gui-forms.readthedocs.io/api/generated/gui_forms.VirtualRowsView.html) |  | A very large number of owner-drawn rows of varying height on a height index: estimated heights refined lazily as rows are shown, scroll anchoring, only visible rows measured, painted and described. |
| [`CheckBox`](https://gui-forms.readthedocs.io/api/generated/gui_forms.CheckBox.html) | Value setting | Two- or three-state selection control with optional automatic cycling, three indicator families, and ordered state events. |
| [`ColorPicker`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ColorPicker.html) |  | Colour picker with a saturation-brightness field, a hue track, an optional alpha track and a swatch, picked by pointer drags or the keyboard. |
| [`ColorValueEditor`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ColorValueEditor.html) |  | Compound editor that delegates editing to a real TextBox and adds a checker-backed swatch with canonical #RRGGBBAA conversion. |
| [`Dial`](https://gui-forms.readthedocs.io/api/generated/gui_forms.Dial.html) |  | Rotary knob from the instruments package: a RangeControl value set by turning, dragging or the TrackBar keys over a 270-degree scale, a slider to assistive technology. |
| [`DomainUpDown`](https://gui-forms.readthedocs.io/api/generated/gui_forms.DomainUpDown.html) |  | Text field with up and down arrows stepping through an ordered string list; the selection follows the text, with optional wrapping, sorting and a read-only field. |
| [`FlagsValueEditor`](https://gui-forms.readthedocs.io/api/generated/gui_forms.FlagsValueEditor.html) |  | Compact editor for independent-bit enumeration values that opens a real CheckedListBox overlay under Window overlay and focus-scope leases. |
| [`NumericUpDown`](https://gui-forms.readthedocs.io/api/generated/gui_forms.NumericUpDown.html) |  | Composite numeric editor over an owned TextBox and source-private spin buttons with ordered ranges, bounded step and precision, and decimal or hexadecimal formatting. |
| [`PropertyGrid`](https://gui-forms.readthedocs.io/api/generated/gui_forms.PropertyGrid.html) |  | Metadata-driven inspector and editor over one or more selected Controls that projects descriptors into a PropertyList. |
| [`PropertyList`](https://gui-forms.readthedocs.io/api/generated/gui_forms.PropertyList.html) |  | Settings surface over caller-authored stable groups and rows that owns stock or replacement child editors, reset buttons, and one vertical scroll plane. |
| [`RadioButton`](https://gui-forms.readthedocs.io/api/generated/gui_forms.RadioButton.html) |  | Retained checked state with container-scoped named exclusion groups, optional automatic checking, and radio semantics. |
| [`RangeControl`](https://gui-forms.readthedocs.io/api/generated/gui_forms.RangeControl.html) |  | Nonvisual retained authority for ordered bounds, a constrained value, small/large changes, and orientation that TrackBar, ProgressBar, and ScrollBar specialize. |
| [`ToggleSwitch`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ToggleSwitch.html) |  | On/off switch for a setting that takes effect at once: a rounded track and thumb, a label and optional state text; a switch to assistive technology. |
| [`TrackBar`](https://gui-forms.readthedocs.io/api/generated/gui_forms.TrackBar.html) |  | Slider over RangeControl with bounded tick frequency, absolute pointer positioning, keyboard movement, and slider semantics. |
| [`UpDownBase`](https://gui-forms.readthedocs.io/api/generated/gui_forms.UpDownBase.html) |  | Abstract base of the up-down controls (NumericUpDown, DomainUpDown), as Windows Forms names it: the edit field and spin column both own. |
| [`ValueBar`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ValueBar.html) |  | Blender-style value bar over RangeControl: a fill or field style, drag-to-scrub within a soft range, click-to-type bounded arithmetic with units within the hard range, snapping and step arrows. |
| [`DateTimePicker`](https://gui-forms.readthedocs.io/api/generated/gui_forms.DateTimePicker.html) | Date setting | Civil date/time field with validated bounds, four formatting policies, optional check state, and calendar or spin presentation. |
| [`MonthCalendar`](https://gui-forms.readthedocs.io/api/generated/gui_forms.MonthCalendar.html) |  | One or more month pages for selecting a date or a run of dates, with a date range, today marker, bold dates, week numbers and keyboard navigation. |
| [`Card`](https://gui-forms.readthedocs.io/api/generated/gui_forms.Card.html) | Grouping | Header/body/footer composition that owns each installed section as an ordinary visual child and returns the detached predecessor on replacement. |
| [`CompositeControl`](https://gui-forms.readthedocs.io/api/generated/gui_forms.CompositeControl.html) |  | A control described by a .control document, made only from its compiled definition, whose parts, properties, rules, children and events the definition declares. |
| [`ContainerControl`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ContainerControl.html) |  | ScrollableControl with descendant-scoped active-control authority and inherited validation policy. |
| [`ExpandableSections`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ExpandableSections.html) |  | Stack of captioned sections whose content controls expand and collapse individually or in single-open mode. |
| [`GroupBox`](https://gui-forms.readthedocs.io/api/generated/gui_forms.GroupBox.html) |  | Titled Panel with mnemonic focus routing, caption-aware border painting, and group semantics. |
| [`MaterialPanel`](https://gui-forms.readthedocs.io/api/generated/gui_forms.MaterialPanel.html) |  | Content-agnostic container painted with a SurfaceMaterial. |
| [`NavigationPane`](https://gui-forms.readthedocs.io/api/generated/gui_forms.NavigationPane.html) |  | Outlook-style navigation pane over its own PageSet: header with collapse, the selected page's control, a grip stepping the large buttons, an overflow icon strip with a configure menu (more, fewer, hidden pages, options event), a collapsed bar with a turned caption opening the content in an overlay, and a state record the program saves. |
| [`PageStrip`](https://gui-forms.readthedocs.io/api/generated/gui_forms.PageStrip.html) |  | The tab headers of a borrowed PageSet in one row on any edge (turned labels on the sides): content-sized, fixed or fill tabs with minimum and maximum widths, scroll and list buttons or shrink then a counted list when they overflow, close buttons with frozen widths, modified dots, icon-only pinned tabs, live drag reorder with a claimable drag start, automatic or manual keyboard selection, mnemonics, and tab-list semantics without press. |
| [`PageView`](https://gui-forms.readthedocs.io/api/generated/gui_forms.PageView.html) |  | A PageStrip over the view's own PageSet with the selected page's control below it, in the strip or document preset: per-page focus memory, late content requested on first selection, close requests decided by the owner with Ctrl+F4 and middle click, Ctrl+PageDown and a Ctrl+Tab policy for nesting and docking, optional F6 region, and tab panels linked from their tabs. |
| [`Panel`](https://gui-forms.readthedocs.io/api/generated/gui_forms.Panel.html) |  | Scroll-capable surface primitive with theme-role rendering, explicit background and border overrides, and optional named-group semantics. |
| [`ScaledGroupBox`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ScaledGroupBox.html) |  | GroupBox whose children occupy stable design-space slots arranged proportionally to the current content bounds. |
| [`TabControl`](https://gui-forms.readthedocs.io/api/generated/gui_forms.TabControl.html) |  | Owner of TabPage lifetime and selection with per-page focus restoration, tabs on an internal PageStrip (caption-sized, fill or fixed by size mode, scroll and list buttons when they overflow), four header alignments, three appearances, tab images from an ImageList by key or index, and virtual tab semantics. |
| [`TabPage`](https://gui-forms.readthedocs.io/api/generated/gui_forms.TabPage.html) |  | Panel surface owned by a TabControl with bounded caption text and page semantics. |
| [`UserControl`](https://gui-forms.readthedocs.io/api/generated/gui_forms.UserControl.html) |  | Authored-container base that distinguishes current attachment from first committed load and counts attachment epochs. |
| [`Wizard`](https://gui-forms.readthedocs.io/api/generated/gui_forms.Wizard.html) |  | Guided sequence of WizardPage children shown one at a time, with the page's title and description, a step indicator, Back, Next or Finish and Cancel, and a cancellable page_changing. |
| [`WizardPage`](https://gui-forms.readthedocs.io/api/generated/gui_forms.WizardPage.html) |  | One page of a Wizard: a Panel with the title and description the wizard shows and can_advance, the gate on its Next button. |
| [`BlockPanel`](https://gui-forms.readthedocs.io/api/generated/gui_forms.BlockPanel.html) | Layout | CSS block formatting context: block items stacked with collapsing margins and auto horizontal margins, and runs of inline items broken into line boxes with text-align, a line strut and vertical-align, nested panels sharing margins, and right-to-left lines. |
| [`CommandOverflowPanel`](https://gui-forms.readthedocs.io/api/generated/gui_forms.CommandOverflowPanel.html) |  | Horizontal command-group container that owns only layout collapse and the overflow actuator's availability while command authority stays with the consumer. |
| [`DockNavigator`](https://gui-forms.readthedocs.io/api/generated/gui_forms.DockNavigator.html) |  | The two-list Ctrl+Tab switcher of docking: active tool windows beside active files in most-recently-active order, stepping with Tab and the arrows and choosing on the modifier's release, Enter or a press. |
| [`DockSite`](https://gui-forms.readthedocs.io/api/generated/gui_forms.DockSite.html) |  | The docked part of a DockWorkspace in one window: binary splits with 3-unit seams moved by pointer and keyboard within minimums, captioned tool stacks and the document area built from PageView, root-level pins that auto-hide a stack to side tabs on the window's edges with sliding in-window flyouts, the position menu, F6 regions, the Ctrl+Tab navigator, Escape and Shift+Escape, a maximized document area, tool stacks collapsing by priority behind side tabs when the window is too small, and dragging in one window: caption and tab drags with a postage-stamp miniature, position-sensitive targets with quiet tiles over the hovered pane and global edge targets, Ctrl suppression, snap-back, and the keyboard move mode. |
| [`FlexPanel`](https://gui-forms.readthedocs.io/api/generated/gui_forms.FlexPanel.html) |  | CSS Flexbox container: rows or columns, wrapping lines, grow and shrink with frozen minimums and maximums, justify and align, auto margins, order and right-to-left mirroring. |
| [`FlowLayoutPanelCompat`](https://gui-forms.readthedocs.io/api/generated/gui_forms.FlowLayoutPanelCompat.html) |  | For Windows Forms migration, the Windows Forms FlowLayoutPanel: four flow directions, optional wrapping, bounded spacing, per-child margins and stable flow breaks; use FlexPanel for new work. |
| [`FormLayout`](https://gui-forms.readthedocs.io/api/generated/gui_forms.FormLayout.html) |  | Panel of labelled rows: a caption column sized to the widest caption (or a fixed width) beside a column of controls, with captions naming their controls. |
| [`GridPanel`](https://gui-forms.readthedocs.io/api/generated/gui_forms.GridPanel.html) |  | CSS Grid container: explicit and implicit tracks, line-based and automatic placement with dense packing, named areas, intrinsic, fixed and flexible track sizing, auto-fill and auto-fit repeats, gaps, box alignment with baselines, and right-to-left mirroring. |
| [`MasterDetailView`](https://gui-forms.readthedocs.io/api/generated/gui_forms.MasterDetailView.html) |  | Content-agnostic master/detail shell with responsive presentation, a draggable and keyboard-operable splitter, and focus transfer on collapse. |
| [`ResponsiveTrackPanel`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ResponsiveTrackPanel.html) |  | Track-based container that places each child in one authored track and collapses tracks as an effective-layout state without changing author visibility. |
| [`ScaledPanel`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ScaledPanel.html) |  | Panel that maps caller-authored design-space child rectangles into the current content bounds while retaining slot identity independently of child order. |
| [`SplitContainer`](https://gui-forms.readthedocs.io/api/generated/gui_forms.SplitContainer.html) |  | Two-pane allocation container with bounded splitter distance, fixed-pane resize preservation, pointer and keyboard seam input, and collapse. |
| [`Splitter`](https://gui-forms.readthedocs.io/api/generated/gui_forms.Splitter.html) |  | Windows Forms migration facade: a bar docked after a docked sibling that resizes it by dragging, within MinSize and MinExtra, over the dock layout; new code uses SplitContainer. |
| [`SplitterPanel`](https://gui-forms.readthedocs.io/api/generated/gui_forms.SplitterPanel.html) |  | Allocated pane surface owned by SplitContainer that paints its own background from committed bounds. |
| [`TableLayoutPanelCompat`](https://gui-forms.readthedocs.io/api/generated/gui_forms.TableLayoutPanelCompat.html) |  | For Windows Forms migration, the Windows Forms TableLayoutPanel: bounded rows and columns, absolute/percent/auto tracks, explicit or automatic placement and row/column spans; use GridPanel for new work. |
| [`HScrollBar`](https://gui-forms.readthedocs.io/api/generated/gui_forms.HScrollBar.html) | Scrolling | Explicit horizontal ScrollBar leaf type. |
| [`ScrollableControl`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ScrollableControl.html) |  | Retained scrolling state machine with overflow discovery, viewport rectangles, two axis policies, wheel/track/thumb interaction, and virtual scrollbar semantics. |
| [`ScrollBar`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ScrollBar.html) |  | RangeControl with bounded button and thumb geometry, proportional thumb allocation, drag and track interaction, and retained auto-repeat. |
| [`VScrollBar`](https://gui-forms.readthedocs.io/api/generated/gui_forms.VScrollBar.html) |  | Explicit vertical ScrollBar leaf type. |
| [`BackstageView`](https://gui-forms.readthedocs.io/api/generated/gui_forms.BackstageView.html) | Menus and commands | The File tab's full page: a column of fast commands and topics beside the selected topic's page, opened by a Ribbon over everything below its tab row. |
| [`BindingNavigator`](https://gui-forms.readthedocs.io/api/generated/gui_forms.BindingNavigator.html) |  | ToolStrip that moves through a BindingSource with first, previous, position, count, next, last, add and delete, each a shared Command enabled by the source's position, count and permissions. |
| [`ColorCommand`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ColorCommand.html) |  | Value command of a colour picker: shares identity and state with a Command and carries a colour, or Automatic, and the recent colours. |
| [`Command`](https://gui-forms.readthedocs.io/api/generated/gui_forms.Command.html) |  | Shared retained authority for menu, shortcut, context, semantic, and test surfaces with validated UTF-8 state and enabled-only invocation. |
| [`ContextMenu`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ContextMenu.html) |  | Overlay-menu controller whose rows are temporary overlay presentations over stable MenuItemSpec identities and bound Commands. |
| [`FontCommand`](https://gui-forms.readthedocs.io/api/generated/gui_forms.FontCommand.html) |  | Value command of a font control: shares identity and state with a Command and carries a font family and size. |
| [`GalleryCommand`](https://gui-forms.readthedocs.io/api/generated/gui_forms.GalleryCommand.html) |  | Value command of a gallery: shares identity and state with a Command, carries the chosen item, and raises preview and cancel-preview events. |
| [`MenuStrip`](https://gui-forms.readthedocs.io/api/generated/gui_forms.MenuStrip.html) |  | Top-level application menu bar whose active menu is presented by ContextMenu as a separate overlay root bound to shared Command instances. |
| [`QuickAccessToolbar`](https://gui-forms.readthedocs.io/api/generated/gui_forms.QuickAccessToolbar.html) |  | Ribbon Quick Access Toolbar: a ToolStrip of flat command buttons with a customize menu that shows or hides each declared command and records the toolbar's placement above or below the ribbon. |
| [`Ribbon`](https://gui-forms.readthedocs.io/api/generated/gui_forms.Ribbon.html) |  | Office 2010-style ribbon: File tab and core tabs over a command plane of captioned groups with dialog launchers and command records bound to shared Commands, hosted editors and galleries, adaptive scaling by group layouts and a reduction order (collapsed groups open in an overlay, scrolling below the narrowest layout), the document-area hide rule, contextual tab sets tinted from the accent ramp with built-in selection rules, application modes, and minimizing by a click on the selected tab. |
| [`RibbonColorPicker`](https://gui-forms.readthedocs.io/api/generated/gui_forms.RibbonColorPicker.html) |  | Ribbon drop-down colour picker: a split button that applies its colour, and a palette overlay of Automatic, palette and recent colours, through a ColorCommand. |
| [`RibbonFontControl`](https://gui-forms.readthedocs.io/api/generated/gui_forms.RibbonFontControl.html) |  | Ribbon font control: a family list and a size list choosing one font through a FontCommand, hosted in a Ribbon or standalone. |
| [`RibbonGallery`](https://gui-forms.readthedocs.io/api/generated/gui_forms.RibbonGallery.html) |  | Ribbon gallery of image items in categories, in the ribbon with scroll and more buttons or as a drop-down overlay, with live preview through a GalleryCommand and only visible rows realized. |
| [`StatusStrip`](https://gui-forms.readthedocs.io/api/generated/gui_forms.StatusStrip.html) |  | Status bar laid out as a ToolStrip that never overflows, with spring labels sharing the free width and a sizing grip. |
| [`ToolStrip`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ToolStrip.html) |  | Command strip of buttons, labels, separators, drop-down and split buttons laid out as an item system, with an overflow menu for items that do not fit. |
| [`ToolStripContainer`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ToolStripContainer.html) |  | Four ToolStripPanels around a content panel; the edge panels take the room their strips need and the content takes the rest. |
| [`ToolStripPanel`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ToolStripPanel.html) |  | Band along one edge that stacks joined ToolStrips in rows (top, bottom) or vertical columns (left, right), as thick as its strips. |
| [`AboutDialog`](https://gui-forms.readthedocs.io/api/generated/gui_forms.AboutDialog.html) | Dialogs and overlays | An application's About box: a TaskDialog preset with the information icon, the product and version, description and copyright, credits behind an expander, and OK. |
| [`AnchoredOverlayLayer`](https://gui-forms.readthedocs.io/api/generated/gui_forms.AnchoredOverlayLayer.html) |  | Full-client overlay that owns one retained overlay content subtree, re-resolves anchored bounds on resize, and reports click-away and Escape requests. |
| [`BusinessCard`](https://gui-forms.readthedocs.io/api/generated/gui_forms.BusinessCard.html) |  | The program's business card, one for every GUI.Forms program: the identity's vendor, product, version and website on a flat themed card, lying on a page or held in the hand over the window; D held with a secondary press on the vendor name toggles the diagnostic overlay. |
| [`Callout`](https://gui-forms.readthedocs.io/api/generated/gui_forms.Callout.html) |  | Non-modal teaching callout at a target control: a card with a beak pointing at the target, a title, wrapped text, a close mark and an optional action, placed below or above the target in an overlay, with optional light dismiss. |
| [`ColorDialog`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ColorDialog.html) |  | The host's dialog for choosing a color, opaque unless alpha is allowed, shown modally through HostServices. |
| [`FolderBrowserDialog`](https://gui-forms.readthedocs.io/api/generated/gui_forms.FolderBrowserDialog.html) |  | The host's dialog for choosing a folder, with a description and a starting folder, shown modally through HostServices. |
| [`FontDialog`](https://gui-forms.readthedocs.io/api/generated/gui_forms.FontDialog.html) |  | In-window owned dialog choosing a bundled face by role, a style the face has, and a size, with a preview and Apply, OK and Cancel; returns a FontSpec. |
| [`ModalLayer`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ModalLayer.html) |  | In-window modal layer: any control shown centred over a scrim dimming its owner's window, taking every press outside it and holding focus, closed with a DialogResult through a cancellable closing. |
| [`RibbonToolTip`](https://gui-forms.readthedocs.io/api/generated/gui_forms.RibbonToolTip.html) |  | Nonvisual provider of enhanced tooltips on controls and ToolStrip items: title, description, shortcut, image, a disabled command's reason, and an F1 help topic reported as an event. |
| [`SaveFileDialog`](https://gui-forms.readthedocs.io/api/generated/gui_forms.SaveFileDialog.html) |  | The host's dialog for choosing where to save a file, with a Windows Forms filter string, a default extension, an overwrite prompt and a cancellable file_ok, shown modally through HostServices. |
| [`TaskDialog`](https://gui-forms.readthedocs.io/api/generated/gui_forms.TaskDialog.html) |  | In-window owned message dialog of TaskDialogPage pages: heading, text, icon, standard and custom buttons, radio buttons, a verification check box, an expander, a footnote and a progress bar, with navigation between pages. |
| [`ThreadExceptionDialog`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ThreadExceptionDialog.html) |  | The dialog for an exception the application did not handle: a TaskDialog preset with the error icon, the message, details behind an expander, and Continue and Quit, returned as cancel and abort. |
| [`ToolTip`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ToolTip.html) |  | Nonvisual provider that maps Controls to tooltip text and presents a retained, input-transparent overlay owned by each target. |
| [`ContentSurface`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ContentSurface.html) | Drawing | Region whose finished frames a consumer renders and publishes from its own execution context; every frame is validated, a missed-frame watchdog marks it stale while the last good frame stays, and the consumer supplies its semantic text. |
| [`ContentTextEditor`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ContentTextEditor.html) |  | Editable text a consumer lays out and renders with its own engine and fonts, while GUI.Forms keeps the caret, selection, keys, input methods, undo, clipboard and accessibility; every layout and frame is validated. |
| [`DrawingSurface`](https://gui-forms.readthedocs.io/api/generated/gui_forms.DrawingSurface.html) |  | Owner-render surface configured through the renderer-neutral Painter vocabulary without a Control subclass. |
| [`LiveSurface`](https://gui-forms.readthedocs.io/api/generated/gui_forms.LiveSurface.html) |  | Latest-frame surface where a producer publishes complete frame candidates and painters acquire only the newest immutable one. |
| [`NodeCanvas`](https://gui-forms.readthedocs.io/api/generated/gui_forms.NodeCanvas.html) |  | Pannable, deeply zoomable editor over a node graph: level of detail, the grid, nodes with ports and lamps, magnetic soft or routed links, marquee and keyboard selection, grid-snapped moves as single undo steps, and an application-hosted editor. |
| [`RasterCanvas`](https://gui-forms.readthedocs.io/api/generated/gui_forms.RasterCanvas.html) |  | Viewport over an owned GUI.Drawing bitmap that handles presentation, coordinate transforms, resource synchronization, and local invalidation. |
| [`SubSurfaceHost`](https://gui-forms.readthedocs.io/api/generated/gui_forms.SubSurfaceHost.html) |  | Region control that runs one threaded sub-surface with its own retained tree, sizes and reconfigures it, composes its LiveSurface frames into the window, and forwards input and keyboard focus to it. |
| [`MetricsView`](https://gui-forms.readthedocs.io/api/generated/gui_forms.MetricsView.html) | Diagnostics | View over the structured Window metrics snapshot. |
| [`BackgroundWorker`](https://gui-forms.readthedocs.io/api/generated/gui_forms.BackgroundWorker.html) | Components | Runs one work function at a time on a gui_forms Worker thread and delivers progress and completion on its window's UI thread through the dispatcher, with cooperative cancellation. |
| [`Binding`](https://gui-forms.readthedocs.io/api/generated/gui_forms.Binding.html) |  | Connects one Control property to one BindingSource field with validated conversion, update timing, and error routing. |
| [`BindingContext`](https://gui-forms.readthedocs.io/api/generated/gui_forms.BindingContext.html) |  | Window-scoped weak membership and disposal subscriptions for BindingSources. |
| [`BindingSource`](https://gui-forms.readthedocs.io/api/generated/gui_forms.BindingSource.html) |  | Owns stable rows, currency, edit snapshots, list and error events, and the active Bindings for one Window. |
| [`DockWorkspace`](https://gui-forms.readthedocs.io/api/generated/gui_forms.DockWorkspace.html) |  | Docking workspace component: owns the DockLayout, the panel registrations with lazy factories and their content, and the active panel and active document tracks with their histories, named on the window's command routing chain; asks the program before documents close at the user's request (each or combined, cancellable and deferrable); saves and restores the layout on live windows, and keeps named layouts for the program to save. |
| [`ErrorProvider`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ErrorProvider.html) |  | Validation adornment provider that projects error text onto the target semantic node and gives each visible target an independent overlay glyph. |
| [`HelpBookSystem`](https://gui-forms.readthedocs.io/api/generated/gui_forms.HelpBookSystem.html) |  | The program's help: catalog of help fields, helpbook compile, F1 walking up to the window page, What's This, window cards, paper popups and the help window; external links go to the program. |
| [`HelpProvider`](https://gui-forms.readthedocs.io/api/generated/gui_forms.HelpProvider.html) |  | Policy-free help provider that retains authored metadata and routes F1 and pointer help requests to the consumer. |
| [`ImageList`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ImageList.html) |  | Ordered, keyed collection of PNG-sourced Window image resources with density and state variants and atomic mutation. |
| [`NotifyIcon`](https://gui-forms.readthedocs.io/api/generated/gui_forms.NotifyIcon.html) |  | Icon in the desktop's notification area (Windows tray, macOS status item, X11 system tray) with a tooltip, clicks, a native context menu and notification text, each refused explicitly where the host lacks the capability. |
| [`OpenFileDialog`](https://gui-forms.readthedocs.io/api/generated/gui_forms.OpenFileDialog.html) |  | The host's dialog for choosing existing files, with a Windows Forms filter string, multiple selection and a cancellable file_ok, shown modally through HostServices. |
| [`PlotLinkGroup`](https://gui-forms.readthedocs.io/api/generated/gui_forms.PlotLinkGroup.html) |  | Component that keeps the x, y or both axes of its member PlotViews on one range, following each member's pan and zoom. |
| [`SemanticFeedback`](https://gui-forms.readthedocs.io/api/generated/gui_forms.SemanticFeedback.html) |  | Turns one-shot application transitions into bounded, traceable host cues. |
| [`Timer`](https://gui-forms.readthedocs.io/api/generated/gui_forms.Timer.html) |  | Timer whose callbacks are serialized with input, layout, and paint on the owning Window's UI thread and whose late ticks are coalesced. |
| [`ToastNotification`](https://gui-forms.readthedocs.io/api/generated/gui_forms.ToastNotification.html) |  | Desktop notification shown by the platform's own notification service (macOS UNUserNotificationCenter, Windows toasts, freedesktop notifications) with activated, dismissed and failed events, refused explicitly where the host lacks the capability and compiled out of high-integrity builds. |
<!-- controls:end -->

</details>

## Contributing

CI must pass on every platform. C++ follows the
[house style](https://github.com/malkuth-software/notes/blob/main/HOUSE_STYLE.md);
run `python3 -B tools/check_house_style.py include src lab demo examples tools fuzz`
and the other checks that [`AGENTS.md`](AGENTS.md) lists before you push. See
the [contributor's guide](https://gui-forms.readthedocs.io/en/latest/dev/index.html).

## License

[MIT](LICENSE). Bundled fonts carry their own notices in
[`assets/fonts/ATTRIBUTION.md`](assets/fonts/ATTRIBUTION.md).
