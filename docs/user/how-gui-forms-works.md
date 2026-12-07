(how-gui-forms-works)=
# How GUI.Forms works

This page is a map for engineers who know Windows Forms, WPF or Qt, and for
whoever ports an application from Windows Forms. Each layer and mechanism
has its own page; this one says where each lives.

![Seven layers of GUI.Forms beside Windows Forms](diagrams/seven-layers.svg)

## In one paragraph

A GUI.Forms window is a retained tree of controls inside one native
window. A form document says what exists; a theme says how things look;
neither names the other. Input and writes record marks and nothing else.
Marks are settled together before a frame: styles are resolved for what
changed, layout runs for what changed, each changed control describes
itself once and its picture is kept. A frame draws only where a new picture
differs from an old one, from kept pictures, with no control code running.
Content with its own clock publishes into buffers and is copied in. An idle
window does nothing.

## Seven layers

From a thing coming to exist to its pixels on a screen:

| Layer | What happens | What lives there | Page |
|---|---|---|---|
| Instantiation | things come to exist | form documents, controls, each control's tracker record, attachment to a root, the window session | [Retained tree](retained-tree.md), [Lifecycle](lifecycle.md) |
| Interaction | things are done to them | native entries, input dispatch, posted work, timers, property writes; marks recorded | [Window loop](the-window-loop.md), [Order of events](order-of-events-in-a-window.md) |
| Evaluation | what that means is decided | the settle, layout, the theme engine's part plans | [Marks and frame bits](marks-and-frame-bits.md), [Layout](layout.md) |
| Acquisition | information is gathered | the resolver and the resolved state; the presenter gathering kept products | [Themes](themes.md) |
| Production | drawing is yielded, as data | describe (a paint routine, once), the retained specification, a picture per control, the window plan, the region | [Painting and damage](painting-and-damage.md) |
| Generation | pixels are made | selection from the window plan; `stx_skia` kernels | [Generation](generation.md) |
| Emission | pixels reach a screen | the window raster to the OS, live-surface buffers and pacing, receipts, the window backdrop | [Surfaces](surfaces.md), [Live surfaces and pacing](live-surfaces.md) |

## Control flow

![GUI.Forms control flow, cut by lane](diagrams/control-flow.svg)

Lanes are where work runs; a wire that leaves its lane is cut into a pair
of named ports.

- **Interaction, Evaluation and Acquisition loop.** They go round per event
  with no frame involved: a dispatch records marks; a hit test or a
  geometry read settles and lays out what is dirty; a style question
  resolves what it needs. A burst of input can go round many times before
  anything is drawn.
- **Production is triggered.** It runs when a host entry collects and finds
  work owed: describe for controls whose `describe_owed` bit is set,
  present for `present_owed`, then the plan and the region.
- **Generation follows.** It draws that region from kept pictures: no
  control code, no theme lookup, no layout.
- **Emission is managed.** A host decides when a frame is handed over;
  pacing decides when a producer may start another. Neither is driven by
  application code.

Core's areas stand in one order, and an area names only areas before it; a
gate holds that on every change ([GUI.Forms layer order](layer-order.md)).

## What each layer never does

- **Instantiation.** Only a top-level window is native. A control has no
  handle; creating, reparenting or hiding one creates nothing in the OS.
- **Interaction.** One dispatch at a time, to completion. A write changes
  its value at once and records a typed mark; it never lays out or paints.
- **Evaluation.** The settle decides each control once, from its final
  state. Layout is measure then arrange, in logical pixels identical at
  every scale; edges snap to device pixels only at paint. A flush runs at
  most four passes and records a control that keeps invalidating itself.
- **Acquisition.** The resolver answers how a part looks, from theme rules,
  the control's own facts and its place among ancestors. A control and the
  presenter read the resolved state; a control never reads its theme.
- **Production.** A paint routine runs once per owed description; its
  result is kept and presented again without running it. One keep policy
  decides, when a picture is written, what is generated once and kept.
- **Generation.** Draws kept items with stateless kernels; is told nothing
  about caches or history.
- **Emission.** A finished region goes to the OS and its receipt makes that
  revision presented. Output goes out opaque; a transparent or material
  window backdrop is a declared exception
  ([Transparency](transparency.md)).

## Words with more than one meaning

| Word | Meanings | Say |
|---|---|---|
| surface | a separate stack (`SurfaceRoot`, window, sub-surface); a buffered route (`LiveSurface`); a window's pixel buffer; a part's material | surface root; live surface; raster; material ([Surfaces](surfaces.md)) |
| frame | a host's turn (collect, draw, present); one published buffer; a display refresh | host frame; published frame; refresh |
| paint | describe (routine runs, result kept); present (picture made again, no routine); draw (kept pictures to raster) | describe; present; draw |
| opaque | solid (full alpha); replaces (a write that does not read its destination); covers (hides what is beneath); promised opaque (a producer's promise); window backdrop; present copy | each by its own name |
| pacing | when a producer may start its next frame: by free buffers (inventory) or by display (display). Not vsync | inventory pacing; display pacing |

## Eight things to hold when porting from Windows Forms

1. No control is a window. Nothing that assumes a handle, a window
   procedure or per-control messages carries over.
2. A write is not a repaint. There is no `Update()` or `Refresh()`.
3. The order of events is specified and the same on every host. `MouseUp`
   precedes `Click`.
4. Nothing nests. No handler runs inside another; there is no `DoEvents`.
5. Layout does not run at each write. Reading arranged geometry forces it
   for what is dirty.
6. A control does not draw to a screen. Its paint routine describes; what
   it described is kept and reused until it marks itself again.
7. A control never asks its theme. It reads resolved state.
8. Anything with its own clock belongs on a live surface or a sub-surface,
   off the UI thread.
