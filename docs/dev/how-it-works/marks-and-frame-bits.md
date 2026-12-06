# GUI.Forms marks and frame bits

Draft, 2026-12-05. Source: gui_forms `942c5f6bd`: `include/gui_forms/dirty.hpp`,
`include/gui_forms/tracker/segment/segment.hpp`,
`SurfaceRoot::mark_dirty`, `settle_touch`, `settle_dirty`,
`prepare_frame` (since `4e3ce934a`, `detail::FrameSequence::prepare_frame`). Companion to [GUI.Forms window loop](the-window-loop.md).

![What each kind of write owes a frame](diagrams/marks-and-bits.svg)

## Problem this solves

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
| `style` | what its parts are made of changed: classes, inline style, look, theme, fonts, back and fore colour. Always comes with `paint`. Only this clears kept resolutions |

Named sets property writes use (`invalidation::`): `paint_only` (paint);
`content` and `style_only` (style, paint); `bounds`, `text_content`,
`visibility`, `visual_tree` (measure, arrange, paint, hit test, semantics,
accessibility); `enabled` (paint, hit test, semantics, accessibility);
`focus` (paint, semantics, accessibility); `focusability` (hit test,
semantics, accessibility). Stock properties pick a narrowest correct set.
A custom control states its own with `invalidate_declared(Dirty)`.

A paint mark for a state or a value leaves kept resolutions alone: states
are keys into them.

## Where bits live

| Store | Holds | Indexed by |
|---|---|---|
| control's Record (`root` section) | exact `Dirty` bits pending; subtree flags for its descendants | control |
| `Segment`, per surface | one bitset per `DirtyKind` (`layout`, `paint`, `other`, `subtree`, `states`); one `PendingTouch` per slot; frame bits; shown bits | slot index |

A `PendingTouch` is what one control owes at next settle. Touches between
two settles merge (`Segment::touch`): kinds and flags are or-ed, so each
piece of work is owed once; a subtree mark stays "states only" only while
every subtree mark merged into it was.

## At a write (`mark_dirty`)

![One window: marks, regions and how updates aggregate](diagrams/window-regions.svg)

1. `measure` adds `arrange`.
2. Bits are set on control and in its segment's kind bitsets; touch merged.
3. Flags only: layout dirty, hit test dirty, semantic generation advanced.
4. If paint was asked: one paint wake.

No ancestor is visited. No layout runs, nothing is described. Exception:
a mark made while layout or paint routines are running settles at once,
and a layout mark made from a paint routine is reported
(`layout_invalidated_in_paint`): paint reads layout, never changes it.

## At settle (`settle_dirty`)

Order is fixed:

1. Subtree marks. One lying inside another pending subtree mark of same
   kinds is dropped first, so outcome does not depend on index order.
2. Each other kind, in slot index order. Per control (`settle_touch`):
   - **State mark** (`invalidate_states`; hover, focus, focus cue,
     enablement): decided once, from final state (`settle_states`). For a
     type that follows GUI.Forms' states: if its current specification was
     written under these very states, nothing (a press and its release, a
     hover on and off, inside one frame); if these states were described
     before, that remembered specification is presented, no routine runs
     and region is only where its picture differs from one shown; if new,
     one description, remembered in turn. Up to eight specifications are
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

## Frame bits (`FrameBit`)

Bitsets that outlive settle and are walked by index by GUI.Forms engines.

| Bit | Set by | Taken by |
|---|---|---|
| `resolve_owed` | style mark at settle; attach | resolve engine |
| `describe_owed` | paint mark at settle; committed size changed at arrange; frame scale changed; attach | describe engine: runs paint routine once, keeps picture |
| `describe_deferred` | describe engine, for a control not shown | moved back to `describe_owed` when its `hidden` or `out_of_view` bit (or an ancestor's) clears, or at `end_init` |
| `present_owed` | `mark_present_again`: a transition step, an ambient frame, an engine input a part reads, a remembered variant | present engine: picture recorded again from retained specification; routine not run |
| `describe_next` | a routine marking its own control while engines describe | moved to `describe_owed` at next frame boundary, so such a control is described once a frame |

Shown bits (`hidden`, `out_of_view`) are written where each fact becomes
known: a visibility write, and GUI.Forms draw order build. A hidden or
out-of-view control owes its description but does not run until shown.

## What a port should expect

| Windows Forms | GUI.Forms |
|---|---|
| `Invalidate()` | `invalidate(Dirty::paint)`; most code never calls it, property writes mark |
| `Invalidate(Rectangle)` | `invalidate(Rect)`: a localized mark |
| `Invalidate(true)` (children) | `invalidate_subtree(Dirty)` |
| `PerformLayout` after a batch | not needed; settle merges marks. `perform_layout()` exists for an explicit early flush |
| handler toggles state repeatedly in one event | one decision at settle from final state |
| owner-draw control repaints on hover | state mark; a remembered picture is reused if one exists for that state |
| theme or font change invalidates everything | style mark on what changed; kept resolutions cleared for those controls only |
| hidden control still receives `OnPaint` after `Invalidate` | description deferred until shown |

## Found while reading

`docs/user/update-scopes-and-dirtiness.md` lists `text` and `resource`
flags, and says `text_content` adds `text`. `dirty.hpp` removed both
(owner ruling D4); `text_content` equals `bounds`. That guide page needs
correcting.

## Not read

- `settle_subtree` body.
- Hit test and semantics rebuild paths after their flags are set.
