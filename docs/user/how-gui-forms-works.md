(how-gui-forms-works)=
# How GUI.Forms works

This page is a map for engineers who know Windows Forms, WPF or Qt, and for
whoever ports an application from Windows Forms. Each layer and mechanism
has its own page; this one says where each lives, and its glossary defines
the GUI.Forms terms the other pages use.

The figure below sets the first four GUI.Forms layers as rows, from a thing
coming to exist to its look being known; under each row, read what Windows
Forms has at the same point.

![Four rows, Instantiation to Acquisition. Each row names what GUI.Forms does at that layer (form document, program code, controls with a tracker Record each, one native window; native entries, one dispatch to completion, marks recorded by kind; settle, layout and theme engine part plans; the resolver renewing resolved state, controls reading their look there, the presenter gathering kept products) and, under it, what Windows Forms has there (one HWND per control; a WndProc per control with nested sent messages; layout at each write; no gathering, colors and fonts read at paint).](diagrams/seven-layers.svg)

The next figure continues with the three layers that turn the look into
pixels; compare them with Windows Forms, which does all three inside one
`OnPaint` call.

![Three rows, Production to Emission: describe once into a retained specification, a picture per control, the window plan and the exact region; kernels select items from the plan and draw with no control code; the window raster goes to the OS with live-surface buffers and pacing, and goes out opaque. Under each row, Windows Forms: OnPaint draws at once through Graphics and GDI+; an update region per HWND, composed by DWM.](diagrams/seven-layers-output.svg)

## In one paragraph

A GUI.Forms window is a retained tree of controls inside one native
window. A form document says what exists; a theme says how things look;
neither names the other. Input and writes record marks and nothing else.
Marks are settled together before a frame: styles are resolved for what
changed, layout runs for what changed, each changed control describes
itself once and its picture is kept. A frame draws only where a new picture
differs from an old one, from kept pictures, with no control code running.
Content with its own clock publishes into buffers and is copied in. An idle
window does nothing. Windows Forms instead gives every control a native
window, lays out at each write unless `SuspendLayout` is held, and runs
`OnPaint` against live state at each repaint.

The figure below draws the form and the theme in one specification layer
above the controls they lead to; look at the form instantiating controls and
the theme compiling into rule tables, with no line between the two.

![Two horizontal layers. Specification: the theme's five layers (built-in, library pack, project theme, user theme, inline code), later overriding earlier, compile into rule tables; the form, in program code, says what exists. Instantiation: the window, its root, owns its tree; a container grants values and room to a control and reads its desired room; the control writes its tracker Record (own facts, granted values, style marks, layout, parts slot). The form instantiates controls; no line joins theme and form.](diagrams/look-hierarchy.svg)

## Seven layers

From a thing coming to exist to its pixels on a screen:

| Layer | What happens | What lives there | Page |
|---|---|---|---|
| Instantiation | things come to exist | form documents, controls, each control's tracker record, attachment to a root, the window session | [Retained tree](retained-tree.md), [Lifecycle](lifecycle.md) |
| Interaction | things are done to them | native entries, input dispatch, posted work, timers, property writes; marks recorded | [Window loop](the-window-loop.md), [Order of events](order-of-events-in-a-window.md) |
| Evaluation | what that means is decided | the {term}`settle step <settle>`, layout, the {term}`theme engine`'s part plans | [Marks and frame bits](marks-and-frame-bits.md), [Layout](layout.md) |
| Acquisition | information is gathered | the {term}`style resolver` and the resolved state; the {term}`presenter` gathering kept products | [Themes](themes.md) |
| Production | drawing is yielded, as data | the {term}`describe step <describe>` (a paint routine, once), the retained specification, a picture per control, the {term}`window plan`, the {term}`damage region` | [Painting and damage](painting-and-damage.md) |
| Generation | pixels are made | selection from the window plan; `stx_skia` kernels | [Generation](generation.md) |
| Emission | pixels reach a screen | the window raster to the OS, live-surface buffers and pacing, receipts, the window backdrop | [Surfaces](surfaces.md), [Live surfaces and pacing](live-surfaces.md) |

## Control flow

The four figures below split the same work into lanes by where it runs;
follow a wire from one lane to another by the pair of ports that share its
name (α to η). In lane 1, look at how every entry ends in damage collection.

![Lane 1, per entry: a native entry is dispatched, a write records a typed mark, a question settles and lays out or resolves what it needs, and every entry ends in damage collection, which asks the OS to redraw and calls take_damage](diagrams/control-flow.svg)

Lane 2 starts from lane 1's marks (α) and `take_damage` (β); look at how
the frame bits decide which steps run.

![Lane 2, frame preparation: marks and take_damage become owed bits, then resolve, layout, describe, present and plan, ending in a region and a window plan](diagrams/control-flow-frame.svg)

Lanes 3 and 4 take lane 2's window plan (δ) to the screen; look at the
window raster (ε) passing from draw to emission.

![Lanes 3 and 4, draw and emission: gather and generate write the window raster, which is handed to the OS with live frames placed](diagrams/control-flow-output.svg)

Lane 5 is a producer on its own thread; look at its two ports, the frame
(ζ) and the presented report (η), which meet lane 4.

![Lane 5, a producer: from the presented report through its pacer and a write lease to a published frame](diagrams/control-flow-producer.svg)

Lanes are where work runs; a wire that leaves its lane is cut into a pair
of named ports.

- **Interaction, Evaluation and Acquisition loop.** They go round per event
  with no frame involved: a dispatch records marks; a hit test or a
  geometry read settles and lays out what is dirty; a style question
  resolves what it needs. A burst of input can go round many times before
  anything is drawn.
- **Production is triggered.** It runs when a host entry ends in
  {term}`damage collection` and finds work owed: the describe step for
  controls whose `describe_owed` bit is set, the {term}`present step
  <present>` for `present_owed`, then the window plan and the damage region.
- **Generation follows.** It draws that region from kept pictures: no
  control code, no theme lookup, no layout.
- **Emission is managed.** A host decides when a frame is handed over;
  pacing decides when a producer may start another. Neither is driven by
  application code.

The areas of GUI.Forms' core stand in one order, and an area names only
areas before it; a gate holds that on every change
([GUI.Forms layer order](layer-order.md)).

## What each layer never does

- **Instantiation.** Only a top-level window is native. A control has no
  handle; creating, reparenting or hiding one creates nothing in the OS.
- **Interaction.** One dispatch at a time, to completion. A write changes
  its value at once and records a typed mark; it never lays out or paints.
- **Evaluation.** The settle step decides each control once, from its final
  state. Layout is measure then arrange, in logical pixels identical at
  every scale; edges snap to device pixels only at paint. A flush runs at
  most four passes and records a control that keeps invalidating itself.
- **Acquisition.** The style resolver answers how a part looks, from theme
  rules, the control's own facts and its place among ancestors. A control
  and the presenter read the resolved state; a control never reads its
  theme.
- **Production.** A paint routine runs once per owed description; its
  result is kept and presented again without running it. One keep policy
  decides, when a picture is written, what is generated once and kept.
- **Generation.** The kernels draw kept items and are stateless; they are
  told nothing about caches or history.
- **Emission.** A finished region goes to the OS and its receipt makes that
  revision presented. Output goes out opaque; a transparent or material
  window backdrop is a declared exception
  ([Transparency](transparency.md)).

The figure below sets the style resolver beside the layers it reads; look at
the lines that all start at the resolver, and at the one store it writes,
the resolved state, which the window and the controls read.

![The resolver, in an accumulation layer of its own, reads the rule tables in cascade order, the window's media facts, activity, text scale and theme in force, and each control's own facts, content marks and place among ancestors. It writes (renews) the resolved state: style place, recipe and plan per part and state, font, clarity and activity reading, reached through product::part_recipe, part_plan, part_font and canvas_look. The window reads the activity reading at the settle step; a control reads its look only there.](diagrams/look-resolver.svg)

The next figure sets the presenter beside the resolver; look at the
presenter using the state the resolver renews, rather than following the
resolver as a step.

![Resolver and presenter side by side in the accumulation layer. The resolver writes the resolved state; the presenter reads from it the plan and recipe of each part it draws, reads each control's retained specification (parts in paint order, covers, commands), and writes a picture per control, whose old and new versions give the exact region. Pictures feed the window plan, then pixels.](diagrams/look-presenter.svg)

## Words with more than one meaning

| Word | Meanings | Say |
|---|---|---|
| surface | a separate stack (`SurfaceRoot`, window, sub-surface); a buffered route (`LiveSurface`); a window's pixel buffer; a part's material | surface root; live surface; raster; material ([Surfaces](surfaces.md)) |
| frame | a host's turn (damage collection, draw, present); one published buffer; a display refresh | host frame; published frame; refresh |
| paint | describe (routine runs, result kept); present (picture made again, no routine); draw (kept pictures to raster) | describe; present; draw |
| opaque | solid (full alpha); replaces (a write that does not read its destination); covers (hides what is beneath); promised opaque (a producer's promise); window backdrop; present copy | each by its own name |
| pacing | when a producer may start its next frame: by free buffers (inventory) or by display (display). Not vsync | inventory pacing; display pacing |
| dispatch | input delivered to a control (`HostSession::dispatch`); posted work run on the UI thread (the window's dispatcher) | input dispatch; the window's dispatcher |
| presenter | the surface root's presenting services (below); a tooltip's presenter (`ToolTipPresenter`) | the window's presenter; the tooltip presenter |

### GUI.Forms terms

Other pages name these in full at first use ("the frame's settle step") or
link here.

```{glossary}
settle
  The first step of every frame and of every read of settled state
  (`SurfaceRoot::settle_dirty`). It does the bookkeeping the marks recorded
  since the last settle owe, once per control and from its final state: a
  paint mark owes the control its description, a style mark its
  resolution, a layout mark is passed to layout. A hit test, a geometry
  read, a layout pass and `take_damage` each settle first.

resolve
  The frame step after the settle (the resolve engine) that makes current
  the kept resolution of each control whose `resolve_owed` bit is set.

style resolver
  The code that answers how a part looks for one control
  ({src}`src/core/resolver/`): it matches the theme's rules against the
  control's own facts and its place among its ancestors and keeps the
  answer as resolved state. Controls and the presenter read that state.

theme engine
  `ThemeEngine` ({src}`include/gui_forms/engine/theme_engine/theme_engine.hpp`):
  holds a theme's compiled rules and draws a control's parts from the
  resolved recipe, including their state transitions on the window's
  motion clock.

describe
  The frame step (the describe engine) that runs a shown control's paint
  routines once, for each control whose `describe_owed` bit is set. They
  write the control's retained specification, and its picture (display
  chunk) is recorded from it. A control not shown keeps its debt.

present
  The frame step (the present engine) that records a control's picture
  again from its kept specification, for each control whose `present_owed`
  bit is set. No paint routine runs.

presenter
  The window's presenter: the surface root's presenting services, which
  record a control's picture from its specification and keep per-control
  products between recordings (`PresenterRecords`). Not the tooltip
  presenter.

window plan
  `FramePlan` ({src}`src/core/display/frame_plan/frame_plan.hpp`): per
  paint plane, every shown picture's items in drawing order with window
  device boxes, kept and updated only where something changed. A frame's
  Gather step selects from it the items under the rectangles being painted
  ([Generation](generation.md)).

damage region
  The rectangles a frame repaints (`DamageRegion`, at most
  `DamageRegion::maximum_rectangles()` rectangles, 64 unless set): for each control described or
  presented, the union of its old and new picture's extents, plus the
  places a move, a resize or a scroll copy exposed.

take_damage
  `Window::take_damage()` (also on `SubSurface`): opens a frame, runs frame
  preparation (settle, resolve, layout, describe, present, then the window
  plan) and returns the damage region. `Window::paint` runs the preparation
  again for marks that arrived since, then draws.

damage collection
  The step every host entry ends in, and the only place a frame begins:
  `-[GUIFormsView collectDamage]` on macOS, `collect_damage` on Windows,
  inside `Runtime::service_windows` on Linux. It fires due schedule
  requests, calls `take_damage`, asks the OS to redraw the returned
  rectangles and arms the wake timer ([GUI.Forms window loop](the-window-loop.md)).

dispatcher
  The window's dispatcher: the queue of work posted to the UI thread by
  `Window::begin_invoke`, `Window::invoke` or a `WindowDispatcher` handle
  from any thread, drained on the UI thread by `drain_posted_work()`. Input
  dispatch (`HostSession::dispatch`) is separate.
```

## Eight things to hold when porting from Windows Forms

1. No control is a window. Nothing that assumes a handle, a window
   procedure or per-control messages carries over.
2. A write is not a repaint. There is no `Update()` or `Refresh()`.
3. The order of events is specified and the same on every host. `MouseUp`
   precedes `Click`.
4. No call pumps messages: `Application.DoEvents` has no counterpart. Only
   a modal window (`ApplicationWindows::show_modal`) or a host dialog runs a
   nested loop; each handler it runs is a dispatch of its own, run to
   completion.
5. Layout does not run at each write. Reading arranged geometry forces it
   for what is dirty.
6. A control does not draw to a screen. Its paint routine describes; what
   it described is kept and reused until it marks itself again.
7. A control never asks its theme. It reads resolved state.
8. Anything with its own clock belongs on a live surface or a sub-surface,
   off the UI thread.
