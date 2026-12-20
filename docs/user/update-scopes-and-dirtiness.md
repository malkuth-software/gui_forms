# GUI.Forms update scopes and dirtiness

A GUI.Forms property write takes effect at once and records a mark; it lays
nothing out. Layout runs at the frame's settle step, or earlier when code
reads arranged geometry (the layout read barrier). An update scope
(`UpdateScope`, from `Window::begin_update()`) turns the read barrier off
for its duration and lays out once when the outermost scope closes. Windows
Forms lays out at each layout-affecting write unless `SuspendLayout` holds;
in GUI.Forms writes never lay out, and a scope controls only what a
geometry read inside it does.

The figure below follows one text write on an auto-sized label; look at
the marks it records before anything paints.

![A text write marks an auto-sized label for measurement and arrangement before paint.](diagrams/gf-layout.svg)

## The dirty vocabulary

`Dirty` ({src}`include/gui_forms/dirty.hpp`) is a typed bit set: `measure`,
`arrange`, `paint`, `hit_test`, `semantics`, `accessibility` and `style`,
with `Dirty::layout` for `measure | arrange`. The `invalidation` namespace
names the combinations that property writes use. Each bit, each named set,
and what the settle step makes of them are on
[GUI.Forms marks and frame bits](marks-and-frame-bits.md).

## Three ways to invalidate

| Call | What it marks | Use |
|---|---|---|
| `invalidate(Dirty)` | this control; `measure` adds `arrange`, `style` adds `paint` | what stock property writes call |
| `invalidate_subtree(Dirty)` | this control and every descendant | a change on a container that changes how its children measure or paint, such as a font change |
| `invalidate_declared(Dirty)` | as `invalidate`, for a custom control's own mutation | the call site states the mutation's effects |

On an attached control a mark touches no ancestor; the settle step marks
layout ancestors. On a detached control the mark sets each ancestor's
subtree flags at once and advances their measure generation, so a cached
measure that read the control is not reused.

`invalidate_declared(Dirty::none)` is an undeclared mutation. It behaves
the same in every build: it increments
`MetricsSnapshot::undeclared_mutations` for an attached control and
invalidates the subtree with `invalidation::conservative_subtree` (every
kind), so the window stays correct and tests see the missing declaration.

Marks coalesce per control: two paint marks before a settle owe one
description. `MetricsSnapshot::dirty_marks` and `mutations` count every
marking call, so they show how much invalidation an interaction caused,
not how much of it coalesced.

## Update scopes

`Window::begin_update()` increments the window's update depth and returns
a move-only `UpdateScope`. `close()` or the destructor leaves the level.
Inside any scope a geometry read returns the last committed geometry and
lays nothing out. When the outermost scope closes, the window settles its
marks and lays out what is pending.

```cpp
{
    gf::UpdateScope scope = window.begin_update();
    (*status).text = "Working…";
    (*progress).value = 0.0;
    (*cancel).enabled = true;
}   // the outermost scope closes: one settle, one layout
```

Scopes nest. A helper that opens its own scope inside a handler's leaves
the layout to the handler's scope:

| Operation | Depth after it | Layout |
|---|---:|---|
| Handler opens a scope | 1 | none; reads return committed geometry |
| Helper opens a scope and changes a label | 2 | none |
| Helper returns and its token is destroyed | 1 | none |
| Handler closes its scope | 0 | settle and lay out |

- `scope.perform_layout()` settles and lays out at once, inside the scope,
  for code that needs arranged geometry mid-transaction.
- Leaving a level the window never entered is a defect. `close()` throws
  `std::logic_error` ("GUI.Forms update scope underflow"); the destructor
  and move assignment stop the process through the fail-fast gate. An
  `UpdateScope` constructed directly from a `SurfaceRoot&` enters no level,
  so its close consumes another scope's level or underflows. Take every
  token from `begin_update()`.
- `abandon()` empties a token without touching the window, for a window
  that may already be destroyed. A window that lives on stays one level
  deeper for the rest of its life.

Outside a scope, reading arranged or absolute bounds runs the read barrier:
the window settles and lays out before it returns.
`MetricsSnapshot::read_barrier_flushes` counts those reads; a hot loop that
interleaves writes and geometry reads shows as a climbing count. While the
frame describes or draws, a read returns committed geometry in or out of a
scope, and a layout mark waits for the next frame.

## Initialization: `begin_init` and `end_init`

`begin_init()` and `end_init()` on a control are its per-control
transaction, the counterpart of `ISupportInitialize`. While the depth is
above zero:

- the control's marks are held and applied once at the outer `end_init()`;
- each state event is kept once per event identity, the latest
  publication replacing an earlier one, and all are published in
  first-event order after the outer `end_init()`;
- the control loses focus and capture and takes no routed input;
- a description it owes is deferred and owed again at `end_init()`.

`end_init()` without a matching `begin_init()` throws `std::logic_error`.
A publication's handler that begins a new transaction keeps the remaining
publications for that transaction's end. [Lifecycle](lifecycle.md) gives
the window order this runs inside.

## Bounded flushes

A flush settles the marks, then runs at most four measure and arrange
passes (`maximum_layout_passes`); a layout still dirty after the fourth
keeps the geometry it reached and counts `bounded_pass_limit_hits`. A hit
test or semantic snapshot whose handlers keep changing the tree is taken
at most four times (`callback_arbitration_retries`,
`callback_arbitration_limit_hits`). What each limit records and what the
window shows afterwards is under
[Retained layout](layout.md#retained-layout).

Within a flush the order is fixed: settle the marks, measure dirty controls
(preferred sizes flow up), arrange dirty containers. Text is shaped during
measure, because shaping determines size. Paint marks become damage in the
frame ([GUI.Forms painting and damage](painting-and-damage.md#the-frame)).
Hit-test and semantics marks are consumed by the next hit test or snapshot.
`invalidate_states()` and `mark_items_moved()` are paint marks the frame
can narrow: the first to a remembered specification, the second to the
rows that moved
([Painting and damage](painting-and-damage.md#specifying-and-presenting)).

## Where damage goes

The window holds a `DamageRegion` per paint plane. The host takes it with
`take_damage()`, which runs the frame through its damage step, and paints
its rectangles, each under its own clip
([Painting and damage](painting-and-damage.md#damage-regions)). With no
native host attached (tests, headless automation), damage accumulates
until a caller calls `paint`.

## Reading the counters

`Window::metrics_snapshot()` returns a `MetricsSnapshot`; these fields
cover this page:

| Fields | Count |
|---|---|
| `update_scopes_started`, `update_scope_depth`, `maximum_update_scope_depth` | scopes opened, the current depth, the deepest nesting |
| `flush_count`, `read_barrier_flushes`, `bounded_pass_limit_hits` | layout flushes, those forced by a geometry read, flushes stopped at the pass limit |
| `measure_passes`, `arrange_passes`, `controls_measured`, `controls_arranged` | layout work done |
| `dirty_marks`, `mutations`, `undeclared_mutations` | marking calls, and `invalidate_declared(Dirty::none)` calls |

`to_json()` serializes the whole snapshot. The `print_metrics_on_close`
window option writes it to the log when the window closes, and the
diagnostics panel shows it live. Compare these counters for one workload
before and after a change to show it costs less.

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| Batch layout-affecting writes | `SuspendLayout` / `ResumeLayout` | nothing: writes only mark; `begin_update()` also keeps geometry reads from laying out |
| Lay out now | `PerformLayout()` | `scope.perform_layout()` or `Window::perform_layout()` |
| Staged construction | `ISupportInitialize.BeginInit` / `EndInit` | `begin_init()` / `end_init()` |
| Repaint a control | `Invalidate()` | `invalidate(Dirty::paint)`; property writes mark for you |
