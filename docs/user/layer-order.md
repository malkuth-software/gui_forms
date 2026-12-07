(layer-order)=
# GUI.Forms layer order

Companion to [How GUI.Forms works](how-gui-forms-works.md).

![Who names whom in GUI.Forms core, with each exception traced](diagrams/layer-matrix.svg)

## Reading the matrix

This is a design structure matrix. Every area is a row and a column, in one
order. A cell holds how many distinct names its row's area uses from its
column's area.

A design is acyclic when some order exists in which every filled cell lies
below the diagonal: each area names only areas before it. A filled cell
above the diagonal is a cycle. Two areas that name each other cannot be
understood, built, tested or changed apart, and a cycle through several
areas ties all of them together.

GUI.Forms fixes that order in a manifest: twelve library layers, lowest
first, and inside core nine areas, lowest first: `presentation`, `theme`,
`display`, `dispatcher`, `tracker`, `control`, `surface_root`, `window`,
`resolver`.

## What adherence buys

- **Reading order.** An area can be read knowing only what stands before
  it. `tracker` is understood without `control`; `theme` without any
  control or window.
- **Bounded change.** A change in a later area cannot break an earlier one.
  A change to `resolver` rebuilds and retests nothing below it.
- **Honest roles.** A theme that named controls would decide for them. In
  this order it cannot: `theme` stands second, and what it may say about a
  control is a declaration other areas define.
- **A number.** Whether structure got better or worse is a count, per pair,
  that a reviewer and an agent read alike.

## How it is held

`tools/check_layers.py` reads sources with no compiler and no build tree,
and runs in the repository's gate on every change. It counts two things
pointing up the order: an `#include` of a header in a later area, and a
type name that a later area defines, attributed through namespaces. A
member reached through an object is not counted where it is used; its type
is counted where that type is named.

A cell above the diagonal may stand in one way only: the manifest names it
as an exception, with the exact names it covers and a reason. An exception
covers those names and nothing else; using another name of that area
fails. Some pairs are forbidden whatever else the manifest says: nothing
of `dispatcher`, `tracker` or `theme` may name `control`, `surface_root`
or `window` beyond theme's named declarations. Counts recorded for a pair
may fall and may never rise.

The exceptions that touch core's nine areas, traced in the figure:

- **E7.** `theme` declares functions that take a `Control` or a `Window`.
  They are defined in `control` and `resolver`, and callers call them
  there. Declaration and definition sit on opposite sides of the diagonal
  on purpose: a theme's public face may mention what it styles; its code
  may not. Its row for `surface_root` names nothing.
- **E1.** A control tree and its root are mutual by design. A control
  reaches its root to record a mark and to take capture and focus, through
  a frozen list of names. The pair also holds three includes at their
  recorded count.
- **E2.** A control and a surface root may name `Window`: a link back to
  whoever presents them, which observes and never owns.
- **E3.** `surface_root` and `window` name `RuleSet`, a seam: core holds a
  window's rule set and names none of its members.
- **E4.** Any core area may name the renderer's offscreen raster parts
  (`OffscreenRasterAccess`, `Parts`), a private implementation it names
  and never calls.

## Scope

The order ranks library layers and core's nine areas. Core's other areas
(layout, text, events and more) are not ranked against each other; their
references are reported and never fail. Counts are of names, not of calls:
a cell says how wide a dependence is, not how hot.

## Other toolkits, briefly

Every large toolkit has an order between its libraries, because a linker
or an assembly loader refuses a cycle there. What differs is whether any
order is stated and checked inside one library, where most code lives.

| Toolkit | Order stated between | What holds it | Inside one library |
|---|---|---|---|
| Qt | modules: Core, then GUI, then Widgets | linking | none stated |
| GTK | libraries: GLib, GObject, Pango and Cairo, GDK, GSK, GTK | linking | none stated |
| WPF | assemblies: PresentationFramework over PresentationCore over `milcore` | assembly references | none stated |
| Windows Forms | one assembly over System.Drawing | assembly references | none stated |
| Flutter | framework libraries, each depending on its underlying layer | stated as design | none stated |
| Chromium | directories, by `DEPS` include rules | a checker (`checkdeps`), with allow, forbid and temporary-allow rules | same rules at any depth |
| GUI.Forms | library layers, and nine areas inside core | a checker over includes and names, with named exceptions and counts that only fall | this page |

Chromium is nearest in practice, though it is a browser and not a
toolkit: rules per directory, checked on every change, with an explicit
mark for a temporary allowance. GUI.Forms differs in three ways: it counts
names and not only includes, so a forward declaration cannot hide a
dependence; an exception lists its names; and a recorded count can only
fall.

Sources: Qt, [All Modules](https://doc.qt.io/qt-6/qtmodules.html); WPF,
[WPF architecture](https://learn.microsoft.com/en-us/dotnet/desktop/wpf/advanced/wpf-architecture);
Flutter, [Flutter architectural overview](https://docs.flutter.dev/resources/architectural-overview);
Chromium, [Managing Chromium dependencies](https://chromium.googlesource.com/chromium/src/+/refs/heads/main/docs/dependencies.md).
GTK's and Windows Forms' rows are general knowledge of those systems.
"None stated" means those sources publish no order inside a library, not
that their authors keep none.
