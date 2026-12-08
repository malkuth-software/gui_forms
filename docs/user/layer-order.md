(layer-order)=
# GUI.Forms layer order

Companion to [How GUI.Forms works](how-gui-forms-works.md). GUI.Forms fixes
one order for its libraries and for the areas inside its core, and a check
on every change refuses a reference that points up that order. Windows
Forms, WPF and Qt state an order between their assemblies or modules only;
inside one library no order is stated or checked.

The figure below is the matrix of who names whom inside core; look for the
filled cells above the diagonal, each of which is a named exception.

![A matrix with the nine core areas and the controls and render libraries as rows and columns, lowest first. Each cell gives how many distinct names the row's area uses from the column's area. Nearly every filled cell lies below the diagonal; the few above it are labeled with the exception that allows them (E1, E2, E3, E7) and how many names it covers; a legend gives the third kind, recorded counts above the diagonal that may only fall.](diagrams/layer-matrix.svg)

The next figure gives the reason for each labeled exception; match it to
its cells by ID.

![Each exception to the layer order (E7, E1, E2, E3), the cells it covers and why it is needed](diagrams/layer-matrix-exceptions.svg)

## Reading the matrix

This is a design structure matrix. Every area is a row and a column, in one
order. A cell holds how many distinct names its row's area uses from its
column's area.

A design is acyclic when some order exists in which every filled cell lies
below the diagonal: each area names only areas before it. A filled cell
above the diagonal is a cycle. Two areas that name each other cannot be
understood, built, tested or changed apart, and a cycle through several
areas ties all of them together.

{src}`manifests/layers.toml` fixes the order: twelve library layers, lowest
first (`threading`, `core`, `audio`, `drawing`, `render`, `plots`,
`controls`, `host`, `automation`, `surface`, `runtime`, `abi`), and inside
core nine areas, lowest first: `presentation`, `theme`, `display`,
`dispatcher`, `tracker`, `control`, `surface_root`, `window`, `resolver`.

## What adherence gives

- **Reading order.** An area can be read knowing only what stands before
  it. `tracker` is understood without `control`; `theme` without any
  control or window.
- **Bounded change.** A change in a later area cannot break an earlier one.
  A change to `resolver` rebuilds and retests nothing below it.
- **Separate roles.** A theme that named controls would decide for them. In
  this order it cannot: `theme` stands second, and what it may say about a
  control is a declaration other areas define.
- **A number.** Whether structure got better or worse is a count, per pair,
  that a reviewer and an agent read alike.

## The rules

{src}`tools/check_layers.py` reads the sources with no compiler and no
build tree. It counts two things that point up the order: an `#include` of
a header in a later area, and a type name that a later area defines,
attributed through namespaces. A member reached through an object is not
counted where it is used; its type is counted where that type is named.
The native workflow runs `check_layers.py check` against
{src}`manifests/layers_baseline.json` on every change, after the checker's
own tests ({src}`tools/test_check_layers.py`).

| Rule | What it prevents | Enforced by |
|---|---|---|
| A reference may not point up the library order or the core order unless an exception names it. | A cycle between libraries or core areas. | `check_layers.py check`, which fails the gate |
| An exception lists the exact names (or the one include) it covers, with a reason; any other name across the same pair fails. | An exception widening into a general allowance. | `check_layers.py check` |
| Eleven pairs hold no upward reference at all, whatever the baseline says: `dispatcher` to `control`, `surface_root` or `window`; `tracker` to `control`, `surface_root`, `window` or `resolver`; `theme` to `control`, `surface_root`, `window` or `resolver` (beyond the declarations E7 names). | The posted-work queue, the tracker records or the theme coming to depend on controls, roots, windows or the style resolver. | `check_layers.py check` (`forbidden` in the manifest) |
| The include and name counts recorded per upward pair may fall and never rise. The one upward pair left, `control` to `surface_root`, holds three includes at that count. | Structure growing worse a little at a time. | `check_layers.py check`; `record` rewrites the baseline only when nothing grew, and a rise needs `--accept-rise` with a reason |
| The functions and types that reach a section of a control's tracker record are used only in the areas and files {src}`manifests/tracker_sections.toml` names. | Tracker internals spreading through core. | `check_layers.py check` |
| Only the functions {src}`manifests/handover_points.toml` lists (and a few named `Control` members) call `require_root_thread`. | Thread checks scattered below the public entries that make them once. | `check_layers.py check` |

### Named exceptions

Each row is an `[[exception]]` entry of the manifest.

| ID | Pair | Names | Why |
|---|---|---|---|
| E1 | `control` to `surface_root` | `SurfaceRoot`, `SurfaceTreeAccess`, `SurfaceMouseRuleAccess`, `MouseRuleEvent`, `WindowOverrides` | A control tree and its root are mutual by design: a control reaches its root to record a mark and to take capture and focus. The list is frozen. |
| E2 | `control` and `surface_root` to `window` | `Window` | A control's `window()` and the root's link back to the window that presents it, which observes and never owns. |
| E3 | `surface_root` and `window` to the `controls` library | `RuleSet` | A seam: core holds a window's rule set and names none of its members. |
| E4 | any core area to the `render` library | `OffscreenRasterAccess`, `Parts` | The renderer's offscreen raster parts, a private implementation core names and never calls. |
| E5 | `surface` to `abi` (by path) | two files | The C ABI library's Windows platform half lives under `src/surface/windows/` but is compiled into the ABI, so the manifest maps those files to `abi`. |
| E6, E6b | `threading` to `core` | one include each | The thread start and the worker pool include core's header-only fail-fast. |
| E7 | `theme` to `control` and `window` | `Control`, `Window`, in the theme's public headers only | `theme` declares functions that take a `Control` or a `Window`; they are defined in `control` and `resolver`, and callers call them there. A theme's public face may mention what it styles; its code may not. Its row for `surface_root` names nothing. |

## Scope

The order ranks library layers and core's nine areas. Core's other areas
(layout, text, events and more) are not ranked against each other; their
references are reported by `check_layers.py report` and never fail. Counts
are of names, not of calls: a cell says how wide a dependence is, not how
hot.

## Other toolkits, briefly

Every large toolkit has an order between its libraries, because a linker
or an assembly loader refuses a cycle there. What differs is whether any
order is stated and checked inside one library, where most code lives.

| Toolkit | Order stated between | What holds it | Inside one library |
|---|---|---|---|
| Qt | modules: Core, then GUI, then Widgets | linking | none stated |
| GTK | libraries: GLib, GObject, Pango and Cairo, GDK, GSK, GTK | linking | none stated |
| WPF | assemblies: PresentationFramework over PresentationCore over `milcore` | assembly references | none stated |
| Windows Forms | `System.Windows.Forms` over `System.Drawing` | assembly references | none stated |
| Flutter | framework libraries, each depending on its underlying layer | stated as design | none stated |
| Chromium | directories, by `DEPS` include rules | a checker (`checkdeps`), with allow, forbid and temporary-allow rules | same rules at any depth |
| GUI.Forms | library layers, and nine areas inside core | a checker over includes and names, with named exceptions and counts that only fall | this page |

Chromium is nearest in practice, though it is a browser and not a
toolkit: rules per directory, checked on every change, with an explicit
mark for a temporary allowance. GUI.Forms differs in three ways: it counts
names and not only includes, so a forward declaration cannot hide a
dependence; an exception lists its names; and a recorded count can only
fall.

Sources: Qt, [All Modules](https://doc.qt.io/qt-6/qtmodules.html); GTK,
[GTK architecture](https://docs.gtk.org/gtk4/overview.html); WPF,
[WPF architecture](https://learn.microsoft.com/en-us/dotnet/desktop/wpf/advanced/wpf-architecture);
Windows Forms, [System.Windows.Forms namespace](https://learn.microsoft.com/en-us/dotnet/api/system.windows.forms);
Flutter, [Flutter architectural overview](https://docs.flutter.dev/resources/architectural-overview);
Chromium, [Managing Chromium dependencies](https://chromium.googlesource.com/chromium/src/+/refs/heads/main/docs/dependencies.md).
"None stated" means those sources publish no order inside a library, not
that their authors keep none.

## Where it lives

- {src}`manifests/layers.toml`: the library layers, the core order, the
  forbidden pairs and the exceptions.
- {src}`manifests/layers_baseline.json`: the recorded counts per upward pair.
- {src}`tools/check_layers.py`: the check, with `check`, `record`, `report`
  and `handover` commands.
