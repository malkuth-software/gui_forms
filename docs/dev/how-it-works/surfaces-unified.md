# GUI.Forms surfaces, unified

Draft, 2026-12-05. A revision of how GUI.Forms documents surfaces. Source:
gui_forms `942c5f6bd` (`live_surface` headers, `content_channel.cpp`,
`content_surface.cpp`, guide pages `content-surfaces.md`,
`painting-and-damage.md`, `animation-and-live-content.md`,
`overlays-popups-and-splash.md`); GUI.Forms design records kept outside
this repository (gathered statements on sub-surfaces; rulings of
2026-12-03). Companion to
[GUI.Forms live surfaces and pacing](live-surfaces-and-pacing.md).

![One route for every kind of surface](diagrams/unified-surface.svg)

## Why revise

Guide pages today present three things separately: `LiveSurface` under
animation, `SubSurfaceHost` under painting, `ContentSurface` on a page of
its own. A reader meets three vocabularies for one idea, and a word,
"sub-surface", that has meant two different things in GUI.Forms' own
records: a GUI.Forms control tree on its own thread, and a region drawn by
a program's own engine. This page states one model and says, per kind,
what is built.

## One idea

A **surface** is a rectangle of a window whose pixels are produced
somewhere other than that window's UI thread, and which that window shows
by copying finished frames. Its window never waits for it.

Three words stay distinct:

- **Surface root**: a control tree with its own marks, layout, paint and
  dispatcher. A window has one. It is a stack, not a rectangle of pixels.
- **Live surface**: a buffer pool between one producer and one window. It
  is a route, with no tree, no input and no callbacks.
- **Surface** (this page): a control that places such a rectangle in a
  window's tree, plus whatever produces into it.

## One route, already built

Every kind publishes into a `LiveSurface` and is presented by one path:

| Kind | Who draws | Publishes through |
|---|---|---|
| raw producer | application code, on its thread | a `LiveSurface` it creates |
| `SubSurfaceHost` | a GUI.Forms control tree on its own thread | a live surface its host owns |
| `ContentSurface` | a program's own engine, on a thread | a live surface its channel creates |
| hosted content | a program in its own process | frame slots into that same channel |

So these hold for all four, without exception, and are documented once:

- whole frames with a damage rectangle; premultiplied sRGB BGRA8;
- inventory or display pacing, chosen per surface;
- sized in device pixels, so frames are copied, never scaled;
- placement per present tick: placed only when its control is shown;
  clipped by ancestors' viewports; what is drawn above it is kept and
  repainted over a new frame in same tick;
- a promised-opaque frame is copied and covers what lies beneath; any
  other frame is blended;
- its control is not described again when a frame arrives.

## One contract, per kind as built

| | raw `LiveSurface` | `SubSurfaceHost` | `ContentSurface` | hosted content |
|---|---|---|---|---|
| content is | pixels | GUI.Forms controls | pixels | pixels |
| runs | producer's thread | its own thread | a thread | its own process |
| told what size to draw | by its owner | configuration with a content epoch; window pairs epoch with a frame | `request()` with a generation | size messages through `pump` |
| input | none | pointer over host, keys and text while focused, forwarded in order; unhandled keys return | forwarded to its program | forwarded over its channel |
| theme and settings | none | its window's theme, settings, user theme | none: content brings its own look | none |
| fonts | producer's | interface fonts; application fonts allowed | content's own | content's own |
| accessibility | none | snapshots stitched as virtual children of its host | `publish_semantics` text | same |
| if it stalls | window shows last frame | window shows last frame; its interface is unaffected, since that tree runs on its own thread | watchdog: `stale`, veil, caption | same, and process can be ended |
| stop | owner stops producer | stop requested, its pending invokes onto its parent revoked, then joined (cancel before join) | stop token; abandoned after a grace (250 ms) | stop message; forced end |
| nesting | n/a | hosts no other sub-surface | inert inside a sub-surface | same |

Rows differ on purpose, by who is inside. A sub-surface holds GUI.Forms'
own controls: its stop follows GUI.Forms' wait rule (2026-11-29): every
wait can be ended by its owner, cancel comes before join, nothing waits
on what must wake it, and no timeout or deadline is added as a safety
mechanism. A content surface holds code GUI.Forms does not control, which
may never return: so it alone has a watchdog, a veil and abandonment.

## Direction, ruled 2026-12-03, not yet built

By GUI.Forms' owner:

1. **One concept.** Sub-surface folds into content surface. A surface may
   hold a GUI.Forms control tree or foreign pixels, in process or out.
2. **Input.** Forward all; return what is unhandled.
3. **No nesting.** A sub-surface hosts no other.
4. **Sub-surfaces present through live surfaces,** and are the preferred
   place for a text editor, a very large table, or anything that must not
   lag its parent's interface. A very large rows view typically lives on
   its own surface.
5. **Tooltips are splashes.** Tooltips and splashes share one persistent
   thread. A popup runs on its calling window's thread. Detached docked
   panes get a second persistent thread, created only when a program uses
   detachable docking.

## What uses each, today

Checked by search over toolkit, devkit and applications at checkpoint
2026-12-05:

| Kind | Used by |
|---|---|
| raw `LiveSurface` | PlaySuite (its games), Pocket Library's view, Plan Paint's canvas, Gallery's live-surfaces page |
| `SubSurfaceHost` | `DataGridView`'s cells region, `PlotView`'s live plot, Pocket Reference's speed mockups (market board, card stream, tile sweep) |
| `ContentTextEditor` (content editing mode) | SwiftEdit's query field, Plan Paint's canvas text: text an application lays out and draws itself, edited through GUI.Forms' editing engine (caret, selection, input methods, undo, clipboard, accessibility) |
| `ContentSurface` with a program or hosted content | toolkit examples only (`examples/content_boundary`: a freezing renderer, a crashing program, a hosted crash) and Gallery; no application ships one yet |

So content surfaces earn their keep in two ways, and neither is a control
tree: text an application shapes itself, and pixels from code that may
stall or crash. Their input rule follows from that: GUI.Forms sees each
event first, and only physical events nobody handled are forwarded. A
sub-surface's rule is other way round because its content is part of
GUI.Forms' own interface: everything reaching its host is forwarded in
order and unhandled keys come back, so tab order, accelerators and dialog
keys work across its edge. Each keeps its own rule.

## What stays open

- **Text ranges and menus leaving a surface** for a control tree on a
  sub-surface: deferred after 0.5, not built. An editor made of GUI.Forms
  controls on a sub-surface needs host text ranges there.
- **Tooltip requests** once tooltips run on a persistent thread: whether a
  sub-surface's request passes through its window first is not stated.
- **What "fold sub-surface into content surface" changes in API**, given
  that each keeps its own input rule and its own stop.

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| a busy region that must not freeze a form | second UI thread with its own top-level window, or a child `HWND` from another thread | a surface: same window, same tree, own thread |
| host a renderer (DirectX, video) | child `HWND`; nothing draws over it | raw live surface; controls draw over it |
| isolate a component that may crash or hang | separate process and a hosted window handle | hosted content: own process, watchdog, forced end |
| heavy grid or editor | virtual mode on UI thread | control tree on a sub-surface (today); unified surface (direction) |

## Pages this replaces or absorbs

- `animation-and-live-content.md`: keeps its how-to; its pacing section
  moves here or to live surfaces and pacing.
- `painting-and-damage.md`, sections "Live surfaces", "Sub-surfaces",
  "Pacing producers", "Sub-surface input": move here.
- `content-surfaces.md`: stays as reference for channel, watchdog and
  hosted content; its opening points here.
- `hosts-and-capabilities.md` line that mixes both senses of sub-surface:
  to correct.

## Not read

- `SubSurfaceHost` and `SubSurface` sources (their behaviour here is
  guide's and gathered statements').
- Hosted content's slot protocol.
- Splash windows' presentation path and persistent-thread code, if any
  exists yet.
