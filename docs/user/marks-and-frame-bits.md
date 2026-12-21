(marks-and-frame-bits)=
# GUI.Forms marks and frame bits

Companion to [GUI.Forms window loop](the-window-loop.md). This page is the
home of `Dirty` and of the frame bits; [Update scopes and
dirtiness](update-scopes-and-dirtiness.md) covers batching and flushes.

The figure below has one row per kind of write and one column per engine;
a filled cell is the work that write owes the next frame.

![A grid with one row per kind of write (value or state look, state mark, what parts are made of, size or text, enabled, focus, focusability, transition step) and one column per piece of work (resolve, layout, describe, present only, hit test, semantics); each row fills the cells it owes, and a state mark is decided once at the settle step from the final state.](diagrams/marks-and-bits.svg)

## The problem this solves

Windows Forms has one notion of staleness per mechanism: an update region
per `HWND` for paint (`Invalidate` adds a rectangle, `WM_PAINT` drains
it), and a layout request that runs at once unless a suspend count is
held. Neither says what changed. A style or theme change is handled by
system events and, often, handle recreation.

GUI.Forms records what changed, by kind, as bits. Cost then follows what
changed: a hover costs one control's picture; a class change costs one
control's resolution and picture; a text change costs layout of what
depends on it. Nothing walks a tree to find work.

## Dirty kinds (`Dirty`, public)

| Bit | Meaning |
|---|---|
| `measure` | preferred size is stale (implies `arrange`) |
| `arrange` | children's positions are stale |
| `paint` | picture is stale |
| `hit_test` | hit shape is stale |
| `semantics`, `accessibility` | published semantic snapshot is retired |
| `style` | what its parts are made of changed: classes, inline style, look, theme, fonts, back and fore color. Always comes with `paint`. Only this clears kept resolutions |

`Dirty::layout` is `measure | arrange`. The named sets that property writes
use ({src}`include/gui_forms/dirty.hpp`, `invalidation::`): `paint_only` (paint); `content`
and `style_only` (style, paint); `resource_content` (measure, arrange,
paint); `bounds`, `text_content`, `visibility`, `visual_tree` (measure,
arrange, paint, hit test, semantics, accessibility); `enabled` (paint, hit
test, semantics, accessibility); `focus` (paint, semantics,
accessibility); `focusability` (hit test, semantics, accessibility);
`conservative_subtree` (every kind). Stock properties pick a narrowest
correct set. A custom control states its own with
`invalidate_declared(Dirty)`. There is no text or resource kind: shaping
happens in measure, and an image that changes under the same ID is caught
by the revision each drawing command records
([Painting and damage](painting-and-damage.md#the-frame)).

A paint mark for a state or a value leaves kept resolutions alone: states
are keys into them.

## Where bits live

| Store | Holds | Indexed by |
|---|---|---|
| control's Record (`root` section) | exact `Dirty` bits pending; subtree flags for its descendants | control |
| `Segment`, per surface | one bitset per `DirtyKind` (`layout`, `paint`, `other`, `subtree`, `states`); one `PendingTouch` per slot; frame bits; shown bits | slot index |

A `PendingTouch` is what one control owes at the next settle step. Touches between
two settles merge (`Segment::touch`): kinds and flags are or-ed, so each
piece of work is owed once; a subtree mark stays "states only" only while
every subtree mark merged into it was.

## At a write (`mark_dirty`)

The figure below numbers six changes in one window; look at each outline,
drawn as the GUI.Forms invalidation overlay draws it.

![One window with six numbered changes: a hover on a button, a caret blink, a list scroll, a label that grows, a live surface publishing, and a write of an equal value](diagrams/window-regions.svg)

The next figure takes the six changes by number; compare what each marked
with the region that came of it and what ran.

![For each of the six changes: what was marked, the region that came of it, and what ran](diagrams/window-regions-changes.svg)

The last figure shows how those rectangles aggregate into one host frame;
look at when two rectangles merge and when they stay apart.

![How damage rectangles aggregate: the merge rule, 64 rectangles per region, one region per paint plane, one host frame](diagrams/window-regions-aggregation.svg)

1. `measure` adds `arrange`.
2. Bits are set on the control and in its segment's kind bitsets; the touch
   is merged.
3. Flags only: layout dirty, hit test dirty, semantic generation advanced.
4. If paint was asked: one paint wake.

No ancestor is visited. No layout runs, nothing is described. Exception:
a mark made while layout or paint routines are running settles at once,
and a layout mark made from a paint routine is reported
(`layout_invalidated_in_paint`): paint reads layout, never changes it.

## At the settle step (`settle_dirty`)

The order is fixed:

1. Subtree marks. One lying inside another pending subtree mark of the same
   kinds is dropped first, so the outcome does not depend on index order.
2. Each other kind, in slot index order. Per control (`settle_touch`):
   - **State mark** (`invalidate_states`; hover, focus, focus cue,
     enablement): decided once, from the final state (`settle_states`). For a
     type that follows GUI.Forms' states: if its current specification was
     written under these very states, nothing (a press and its release, a
     hover on and off, inside one frame); if these states were described
     before, that remembered specification is presented, no routine runs
     and the region is only where its picture differs from the one shown;
     otherwise one description, remembered in turn. Up to eight specifications are
     remembered per control; any other mark on it drops them. For every
     other type a state mark is a paint mark.
   - **Escalation**: a container type may take a child's kinds as its own
     subtree mark (`Control::child_touch_escalation`, a virtual; default
     none).
   - Published states sampled; geometry reports sampled.
   - **Frame bits set**: paint sets `describe_owed`; style sets
     `resolve_owed`.
   - Layout ancestors marked; ancestors' subtree flags updated.
3. Localized damage (`invalidate(Rect)`), in mark order.

The three figures below draw the rules the settle and describe steps apply:
each dot is one rule, joined to the facts that must hold (solid) or must not
(dashed). The first covers style, layout and paint marks; look at how a
hidden control defers its description.

![Facts (mark has style; mark has measure or arrange; mark has paint; control is shown; committed size changed at arrange) joined through rule dots to outcomes: style resolves; measure or arrange lays out; paint on a shown control describes; paint on a hidden one is deferred; a committed size change on a shown control describes.](diagrams/decision-paths.svg)

The second covers state marks; look at the three outcomes for a type that
follows GUI.Forms states.

![For a state mark on a type that follows GUI.Forms states: if its current specification was written under these states, nothing; if these states were described before, present only; if not, describe. A state mark on any other type describes.](diagrams/decision-paths-state-marks.svg)

The third covers presentations and regions; look at the equal-picture rule,
which holds whatever ran.

![An engine input or a transition step on a shown control presents only; a localized mark collects exactly its rectangle; a new picture that draws the same as the old one collects no region and paints nothing; otherwise the region is the old and new extents, grown by effect reach.](diagrams/decision-paths-regions.svg)

## Frame state (`DescribeState`, `PresentRequest`)

Each control keeps one description state and one presentation request,
which outlive the settle step; the GUI.Forms engines (resolve, describe and
present) walk them by slot. One value per control means two contradicting
facts cannot be held: a description owed and deferred at once, an explicit
and a whole presentation at once, a presentation's kind with no
presentation owed. Only the segment's transition functions write them.

| State | Set by | Taken by |
|---|---|---|
| resolve owed | a style mark at the settle step; attach | the resolve engine |
| `DescribeState::owed` | a paint mark at the settle step; a committed size changed at arrange; the frame scale changed; attach | the describe engine: runs the paint routine once and keeps the picture |
| `DescribeState::deferred` | the describe and present engines, for a control not shown | owed again when its `hidden` or `out_of_view` bit (or an ancestor's) clears, or at `end_init` |
| `DescribeState::next` | a routine marking its own control while the engines describe (a control already owed stays owed) | owed at the next frame boundary, so such a control is described once a frame |
| `PresentRequest` (`explicit_regions`, `variant`, `whole`) | `mark_present_again`: a transition step, an ambient frame, an engine input a part reads, a remembered variant; a second request keeps the stronger kind | the present engine, with its kind: the picture is recorded again from the retained specification; the routine does not run |

Shown bits (`hidden`, `out_of_view`) are written where each fact becomes
known: a visibility write, and the GUI.Forms draw-order build. A hidden or
out-of-view control owes its description but does not run until shown. The
engines' shown test reads `hidden` from its inputs along the ancestor chain;
the kept bit only detects a change.

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| Repaint a control | `Invalidate()` | `invalidate(Dirty::paint)`; property writes mark, so most code never calls it |
| Repaint part of a control | `Invalidate(Rectangle)` | `invalidate(Rect)`: a localized mark |
| Repaint the children too | `Invalidate(true)` | `invalidate_subtree(Dirty)` |
| Lay out after a batch of writes | `PerformLayout` | nothing: the settle step merges marks; `perform_layout()` lays out early on request |
| A handler toggles a state several times in one event | each toggle adds to the update region; one `WM_PAINT` paints the result | one decision at the settle step, from the final state |
| An owner-drawn control repaints on hover | `OnPaint` runs after each hover invalidation | a state mark; a remembered picture for that state is presented without running the routine |
| A theme or font change | system events, often handle recreation | a style mark on what changed; kept resolutions cleared for those controls only |

## Where it lives

`Dirty` and the named sets: {src}`include/gui_forms/dirty.hpp`. The settle
step (`settle_dirty`, `settle_touch`):
{src}`src/core/surface_root/surface_root_tree.cpp`; state marks
(`settle_states`): {src}`src/core/surface_root/specification/surface_root_specification.cpp`. The engines that take
the frame state: {src}`src/core/window/frame/frame_sequence.cpp`.
