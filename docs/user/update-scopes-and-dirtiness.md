# GUI.Forms update scopes and dirtiness

Every mutation in GUI.Forms records exactly what it invalidated, and the
window decides when to act on those records. A text change does not lay out
an unrelated panel again, and ten property changes in a row cause one layout
pass. Windows Forms lays out at each layout-affecting write unless
`SuspendLayout` is in force; GUI.Forms lays out before a frame, or when code
reads arranged geometry.

## The dirty vocabulary

`Dirty` ({src}`include/gui_forms/dirty.hpp`) is a typed bit set: `measure`, `arrange`,
`paint`, `hit_test`, `semantics`, `accessibility` and `style`, with
`Dirty::layout` for `measure | arrange`. The `invalidation` namespace names
the combinations that property writes use. Each bit, each named set, and
what the frame's settle step makes of them are on
[GUI.Forms marks and frame bits](marks-and-frame-bits.md).

## Three ways to invalidate

`invalidate(Dirty)`
: Marks this control and the path to the root. This is what property writes call.

`invalidate_subtree(Dirty)`
: Marks every descendant too. Use it when a change to this control changes
  how its children must be measured or painted, such as a font change on a
  container.

`invalidate_declared(Dirty)`
: For custom controls. Pass the effects of the mutation at the call site.
  A nonempty mask is forwarded to `invalidate`; there is no separate property
  declaration against which it is checked. Passing `Dirty::none` increments
  `MetricsSnapshot::undeclared_mutations` for an attached control and throws
  without `NDEBUG`; with `NDEBUG`, it invalidates the conservative subtree set.

Marks are coalesced per control: marking paint twice stores one entry.
`MetricsSnapshot::dirty_marks` and `mutations` both count every call that
marks dirtiness, so they show how much invalidation an interaction caused,
not how much of it was coalesced.

## Update scopes

`Window::begin_update()` returns a move-only `UpdateScope`. While any scope is
open the window records dirtiness, and reading geometry does not force a
layout pass: read barriers wait for the scope to close. An explicit
`perform_layout()` still runs, and paint damage is recorded as each change is
made, so the host may be woken; nothing is painted until the host's next
frame. Closing the outermost scope (or letting it go out of scope) runs one
bounded flush: a settle and a layout. Scopes nest; an inner close does nothing but decrement depth.
Always obtain a scope from `begin_update()`: a default-constructed
`UpdateScope` opens nothing but still closes a scope when it is destroyed.

```cpp
{
    gf::UpdateScope scope = window.begin_update();
    (*status).text = "Working…";
    (*progress).value = 0.0;
    (*cancel).enabled = true;
}   // one layout pass, one damage publication
```

Inside a scope you may call `scope.perform_layout()` to force layout early
when you need arranged geometry mid-transaction. Reading arranged or absolute
bounds outside a scope triggers the layout read barrier, which flushes pending
layout before returning; `MetricsSnapshot::read_barrier_flushes` counts those
reads so you can see when a hot loop is accidentally forcing layout.

`begin_init()` / `end_init()` on a control is the related per-control
transaction. During initialization the control's state events coalesce by
event identity and publish once, in first-event order, after the outer
`end_init()`. Entering initialization also revokes the control's focus and
capture and makes it ineligible for routed input until commit. This is the
mechanism behind designer-style staged construction and behind the
`loaded()` ordering described in [Lifecycle](lifecycle.md).

## Bounded flushes

A flush is not a loop until clean. It settles the marks, then runs at most
four measure and arrange passes; a layout that keeps dirtying itself hits
the pass limit, the window keeps the layout it reached, drops the requests
of the controls still dirty, and `MetricsSnapshot::bounded_pass_limit_hits`
increments. Callback arbitration has the same bound: a hit test or a
semantic snapshot whose handlers keep changing the tree is taken again at
most four times (`callback_arbitration_retries`,
`callback_arbitration_limit_hits`). GUI.Forms never spins; it stops and
reports.

The flush order is fixed: settle the marks, measure dirty controls (top
down, preferred sizes flow up), then arrange dirty containers. Paint marks
become damage in the frame
([GUI.Forms painting and damage](painting-and-damage.md#the-frame)).
Hit-test and semantics marks are consumed lazily by the next hit test or
snapshot. Text is shaped during measure, because shaping determines size.
A mark recorded while the frame describes or draws is owed to the next
frame: nothing lays out, and the control shows its last chunk.

`invalidate_states()` and `mark_items_moved()` are paint marks a frame can
narrow: the first to a remembered specification, the second to the rows
that moved ([Painting and damage](painting-and-damage.md#specifying-and-presenting)).
`Dirty::style` says what a control's parts are made of changed (its
classes, inline style, look, theme, fonts or colors); it comes with paint,
and it is what renews the control's kept look.

## Where damage goes

The window holds a `DamageRegion` per paint plane. The host asks for it
with `take_damage()`, which runs the frame through its damage step, and
paints its rectangles, each under its own clip ([Painting and damage](painting-and-damage.md#damage-regions)). If
no native host is attached (tests, headless automation), the damage
accumulates until something calls `paint`.

## Reading the counters

`Window::metrics_snapshot()` returns a `MetricsSnapshot` with, among others:

- `update_scopes_started`, `update_scope_depth`, `maximum_update_scope_depth`
- `flush_count`, `read_barrier_flushes`, `bounded_pass_limit_hits`
- `measure_passes`, `arrange_passes`, `controls_measured`, `controls_arranged`
- `dirty_marks`, `mutations`, `undeclared_mutations`

`to_json()` serializes the whole snapshot. The `print_metrics_on_close`
window option writes it to the log when the window closes, and the optional
diagnostics panel shows it live. A claim that a change "is cheaper" is made by comparing these
numbers for the same workload, not by inspection.
