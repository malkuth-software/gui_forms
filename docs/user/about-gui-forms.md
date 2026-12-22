(about-gui-forms)=
# About GUI.Forms

GUI.Forms is a C++20 toolkit for desktop applications built from a
retained tree of controls. You describe the tree in XML, bind it to a
C++ model, and address every control by a stable ID: in the form, in a
binding, in a test and in a running window, and an agent operates the
program by the same ID.

If you are porting from Windows Forms, start with the
[porting guide](for-windows-forms-developers.md). To build something
small first, follow [Get started](get-started.md).

## The same pixels on every host

Most toolkits hand text and shapes to the host: GDI or DirectWrite on
Windows, Core Text on macOS, FreeType and fontconfig on Linux. Each host measures
a word slightly differently, so a label that fits on the developer's Mac
can wrap on a customer's Windows machine, and a screenshot test passes on
one CI runner and fails on the next.

GUI.Forms draws on the CPU with its own rasterizer, its own text engine
and the faces it bundles. Given the same scale, space, theme and rendering
settings, a window lays out the same way and draws the same glyphs on
macOS, Windows and Linux.

Measured, the same 13 px label is 168 to 198 px wide in each host's own
interface font, and even one font file comes out between 209 and 218 px
depending on the host's engine and hinting. GUI.Forms measures it at
209.9 px everywhere:

![The label "Restore 14 files to Taxes 2025" at 13 px. In each host's interface font it measures 181.8 px with Core Text, 167.9 px with DirectWrite, 182.0 px with GDI and 198.0 px with FreeType. The same Portsmouth file measures 209.9, 209.9, 218.0 and 209.0 px through those engines. GUI.Forms measures 209.9 px on every host.](diagrams/label-widths.svg)

When two
screenshots differ, the difference is in those three inputs, not in the
host, which turns a cross-platform rendering bug into a short search.

## Failures with a defined outcome

In a toolkit that lets an application rebuild its interface while it
runs, a callback can close the window that raised it, and a worker can
finish after its destination is gone. GUI.Forms defines what happens in
each case.
An operation that can fail returns its result or its error, never both.
At a language boundary a failure is recorded and returned through the
channel that call defines. Where continuing would have no defined
meaning, the process stops with the failure recorded, rather than
running on with damaged state. See [error handling](reliability-errors.md).

## Checked code, not only tested code

GUI.Forms and STXlib are written in STXC, a C++20 dialect whose
[rules](reliability-stxc.md) cover ownership, mutation and control flow.
Some mistakes become impossible to write: a temporary string cannot lend
a view that outlives it. Others are caught in checked builds, such as a
view of a list that a handler has since reordered. The bytes are still
there, so ordinary address checking would miss it. The cost of that
checking stays out of release builds.
[State and lifecycle](reliability-state.md) shows the cases an
application meets.

Closing a large window stays inside one frame. Even in the instrumented
build used to hunt lifetime errors, releasing a window of 4,161 controls
takes about 4 ms, a quarter of a 60 Hz frame, and the time grows in step
with the number of controls:

![Time to release a window against its number of controls, on logarithmic axes. All three measured sizes fall below one 60 Hz frame of 16.7 ms; 4,161 controls take 4.2 ms.](diagrams/release-time.svg)

The [memory page](reliability-memory.md#measured-costs) gives the full
measurements and how they were taken.

## A running program an agent can operate

Desktop builds include the Model Context Protocol. Launch an application
with `--mcp-shared` and an agent can find a control by ID, read its state
and invoke its actions while you watch, through the same tree the
application uses itself. Nothing is recognised from screenshots, so a
translated label or another theme does not break the agent's work.
See [MCP tools](mcp-tools.md), and [launch options](talk-to-a-program.md#launch)
for unattended runs and scripts.

## Forms and themes you can change while the program runs

A GUI.Forms form is an XML document holding the control tree and its
bindings. Windows Forms keeps the same information in designer-generated
code (`InitializeComponent`), which only the Visual Studio designer reads
back. A form file can be read, generated and reviewed like any other
document.

The theme language is a subset of CSS level 3. A designer can restyle a
program at run time, down to the parts of an individual control, without
touching its code, and the program keeps its commands, values and
keyboard behavior:

```css
:root { ink-on-paper: #1d3557 on #ffffff; }

.status {
  color: role(ink-on-paper);
  font-family: content;
  font-size: 15px;
  font-weight: 600;
}
```

GUI.Forms ships [familiar themes](themes.md) that recreate Windows and
macOS looks for applications that want to blend in.
[Create your first window](first-window.md) puts a form, a model and a
theme together.

## Fonts that ship inside the program

Every GUI.Forms program carries its typefaces compiled in: 39 faces, 16.0 MB of
font files, packed into 6.07 MB. A toolkit that draws with the system's fonts lays
the same text out differently on each machine; a GUI.Forms window measures and
draws the same glyphs everywhere, and no font file ships beside the program. The
packer compresses faces that are used together as one group, so their shared
tables are stored once: the interface group, 15 faces of Portsmouth and Carlito,
packs from 4.68 MB to 1.10 MB. Each group decodes on its own, on GUI.Forms' worker
pool, while the theme compiles and the first window is built, and a script's
fallback faces decode only when text needs them, so they change the program's
size and leave its first frame alone. Each face is checked against its stored
CRC before it is used. [The font pack](font-pack.md) gives the format and the
groups.

## Accessible and translatable from the start

Stock controls expose their role, name, state and actions through a
semantic tree, and the native hosts publish that tree to each platform's
accessibility services. The same tree serves screen readers, tests and
agents, so work done for one serves the others. Check the names and
keyboard order of your own controls. For translated text, see
[localizable literals](localizable-literals.md).

## Windows Forms vocabulary on every host

Docking, anchoring, tab order, validation and default buttons work as a
Windows Forms developer expects, on macOS and Linux as well as Windows.
The [porting guide](for-windows-forms-developers.md) lists the
differences and the features without a direct equivalent.

## STXlib underneath

STXlib supplies allocation, threads, files and mathematics, so a port to
another host brings no other allocator, thread model or rounding of the
last digit. See [Built on STXlib](built-on-stxlib.md) and
[allocation routes](reliability-memory.md#allocation-routes).

## Language bindings

- **C**: function tables negotiated through one exported function,
  fixed-width types and a status from every call. A
  [conformance kit](c-abi-conformance-kit.md) runs the ABI's checks in a
  program's own tests.
- **C++20**: the library itself, as static archives through CMake.
- **C#**: `GuiForms.Interop`, and `GuiForms.Forms` with Windows Forms'
  protected `On*` hooks as virtuals.
- **Python**: [PyGUIForms](https://github.com/malkuth-software/pyguiforms),
  pure Python over the C ABI, CPython 3.10 or later.

GUI.Forms does its best not to make breaking changes, it is moving toward a
stable ABI, and there have been few changes since 1.0.

## Binary size

GUI.Forms ships as static archives. The linker keeps what the program
reaches, except `libgui_forms_application.a`, which links whole because its
controls and themes register themselves at static initialization. A C++
program ships as one executable with no GUI.Forms library beside it
([Runtime files to ship](consume-the-sdk.md#runtime-files-to-ship)).

## License

GUI.Forms, STXlib and PyGUIForms are MIT licensed. Parts of the renderer
and the glyph hinter extend designs from Skia and FreeType, so their
notices stay with that code: Skia's BSD license and the FreeType license.
Portsmouth is MIT licensed. The other bundled faces keep their SIL Open
Font Licenses and the C++ library its LLVM Apache license. All are listed
in {src}`THIRD_PARTY_NOTICES.md`.

## Where the designs come from

The design draws on Rocklyte Systems' Athena DML and Pandora engine,
Windows Forms and other desktop toolkits. Windows Forms developers
recognize the vocabulary of controls and events. The retained tree,
rendering model and agent interface have their own architecture. See
[Desktop toolkit comparison](design-comparison.md).

The CPU renderer extends Skia's. The font reader follows ttf-parser and
Skrifa, and the hinter extends Skrifa's auto-hinter, itself after
FreeType's. The allocator is derived from mimalloc, with TLSF for its
free runs.
