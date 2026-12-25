The counters one window keeps about its own work: layout, paint, input, scheduling and presentation.

Every `SurfaceRoot` owns one `Metrics`. GUI.Forms calls its `record_` and
`set_` members as the window works; a program, a test or a diagnostics view
reads them as one `MetricsSnapshot`, through `SurfaceRoot::metrics_snapshot`
(which settles pending writes first) or through `snapshot`. The counters
answer questions such as how many controls the last frame painted, whether a
measure cache missed, or whether a scheduled wake came late. Windows Forms
has no counterpart; the nearest are Windows performance counters and ETW
events, which GUI.Forms does not use.

Two kinds of value are kept. Activity counters (passes, events, refusals)
grow until `reset_activity` clears them. Population values (the live control
and stable ID counts, the depth of update and focus scopes, the display
cache, the theme engine's live part records, the motion values moving, the
renderer) describe the window as it is and survive a reset.

Properties
----------
snapshot
    A copy of every counter as a `MetricsSnapshot`. It also reads three
    process-wide values when called: the wrong-thread rejection total, the
    effect programs registered unverified, and the host font lookups that
    found no bundled font directory.
expectation_thresholds
    The limits the housekeeping expectations are checked against
    (`ExpectationThresholds`): a wake later than 100 ms after its deadline,
    a paint longer than 50 ms, and a live-surface drain that skipped more
    than 8 frames count as misses by default.

Methods
-------
reset_activity
    Clears every activity counter and keeps the population values: control
    and stable ID counts, update and focus scope depths and their maximums,
    the renderer name and CPU-only flag, the backplane replay flag, the
    display cache entries and generation, the live engine part records and
    the motion values moving. Allocates nothing. Use
    `SurfaceRoot::reset_activity_metrics`, which settles pending writes
    first so that none counts after the reset.
set_population
    Sets the window's live control count and stable ID count.
record_mutation
    Counts one write the window records against a control: a dirty mark or
    a state change, which the frame's settle step decides on.
record_dirty_mark
    Counts one dirty mark and adds its requested damage area, in logical
    square units.
record_requested_damage
    Adds the damage area of a mark at the frame's settle step. The mark
    itself was counted when it was written.
record_measure
    Counts one measure pass, the nodes it visited and the controls it
    measured.
record_measure_cache_hit
    Counts one answer from a control's measure cache
    (`Control::measure_for_layout`).
record_measure_cache_miss
    Counts one measure cache miss and raises
    `maximum_measures_per_control_pass` when the control's misses in the
    current layout pass exceed it.
record_layout_boundary_stop
    Counts one measure propagation stopped at a layout boundary
    (`Control::size_depends_on_content`).
record_layout_measure_clamp
    Counts one measure result with a negative or non-finite dimension,
    clamped to zero.
record_resize_relayout
    Counts one arrange that changed a control's size, after its first,
    along an axis its children's layout follows
    (`Control::layout_resize_response`).
record_layout_placement
    Counts one control placed at a moved slot of the same size without a
    call to its arrange (a scroll, a sibling's shift).
record_arrange
    Counts one arrange pass, the nodes it visited and the controls it
    arranged.
record_paint
    Counts one paint pass with its nodes visited, controls painted,
    invalidations consumed, display chunks rebuilt and reused, commands
    replayed, painted and bounding areas and damage rectangles, and counts
    it as a full-window or a partial paint.
set_display_cache
    Sets the display cache's entry count and generation.
record_input
    Counts one input event.
record_focus_transition
    Counts one change of the focused control.
record_focus_scope_opened
    Counts one focus scope opened, sets the current depth and raises the
    maximum depth.
record_focus_scope_closed
    Counts one focus scope closed, sets the current depth and counts a
    focus restoration when the close restored focus.
record_focus_scope_rejection
    Counts one rejected focus scope operation.
record_activation
    Counts one control activated by its mnemonic or by the dialog's accept
    or cancel key.
record_disposal
    Adds `count` disposed controls (default 1).
record_engine_part_created
    Records that the GUI.Forms theme engine made a part record, counting it
    as an index fallback when the item part had no stable ID, and sets the
    live record count.
record_engine_parts_released
    Adds part records released because their control left the window and
    sets the live record count.
record_engine_parts_evicted
    Adds item part records evicted, least recently painted first, to keep
    within the window's cap, and sets the live record count.
record_wrong_thread_rejection
    Counts one operation refused because it came from a thread other than
    the window's UI thread. This is the one counter safe to call from any
    thread: it is atomic.
record_subscription_connected
    Counts one event subscription connected.
record_subscription_disconnected
    Counts one event subscription disconnected.
record_callback_emitted
    Adds `count` event callbacks run (default 1).
record_focus_revocation
    Counts one focus taken from a control because it, or an ancestor, left
    the window or became ineligible.
record_capture_revocation
    Counts one pointer capture taken from a control for the same reason.
record_press_revocation
    Counts one pressed state cleared for the same reason, without its
    release.
record_undeclared_mutation
    Counts one control change made without declaring its effects
    (`Control::invalidate_declared` with `Dirty::none`). The window then
    lays out and repaints the control's whole subtree.
record_damage_region
    Adds a `DamageRegion`'s compactions and collapses and raises the
    maximum rectangle count seen.
enter_update_scope
    Counts one update scope started, deepens the current depth and raises
    the maximum depth.
leave_update_scope
    Leaves one update scope. The depth never goes below zero.
record_flush
    Counts one flush, and one read-barrier flush when a read forced it.
record_pass_limit_hit
    Counts one layout flush whose passes did not converge within the pass
    limit. The window keeps the layout it reached.
record_callback_arbitration_retry
    Counts one hit test retried because a callback changed the window's
    controls while it ran, and one limit hit when the retry was the last
    allowed.
record_frame_request
    Counts one scheduled frame request.
record_internal_wake_refused
    Counts one of the window's own one-shot wakes (hover, band flash or
    cycle, tool tip or toast timing) refused because the window already held
    its maximum of scheduled frame requests. The wake is retried at the
    requester's next event.
record_frame_poll
    Adds one frame poll's fired deadlines, motion clock ticks, UI timer
    ticks and coalesced requests, and counts a scheduler wake when a
    deadline or a motion clock tick fired.
record_motion_started
    Counts one motion value starting to move. A retarget counts as a start.
record_motion_settled
    Counts one motion value that reached its settled condition on a frame.
record_motion_finished
    Counts one motion value that jumped to its end at once: reduced motion,
    an occluded or minimized window, a zero duration, or `finish_all`.
set_motion_values_moving
    Sets the number of motion values moving. Zero means the window schedules
    no motion frames.
record_engine_input_change
    Counts one change to an input a theme part may read: a pointer move
    inside the window, or a value published or withdrawn.
record_engine_input_damage
    Adds `parts` parts damaged over `area` (logical square units) because
    they read a changed input.
record_engine_ambient_frame
    Counts one frame that repainted an ambient part for its effect.
record_engine_ambient_refusal
    Counts one ambient effect refused for covering more than 10 % of the
    window on an everyday surface, when the refusal begins.
record_effect_ambient_frame
    Counts one ambient frame that advanced a control's effects.
record_engine_primitive_refusal
    Counts one part an engine primitive refused to draw
    (`EnginePrimitive::accepts`), drawn by the built-in recipe instead.
record_engine_dither_degradations
    Adds `steps` dither steps lowered so a material's part stays within the
    bake budget: one for blue noise to the ordered table or the ordered
    table to none, two for blue noise to none.
record_engine_built_in_fallback
    Counts one paint at which a part whose rule chose an engine primitive
    was drawn by the built-in recipe.
record_engine_raster_failure
    Counts one paint at which a primitive accepted a part but no raster was
    made for it, so the built-in recipe drew it.
record_engine_material_assembly
    Counts one material assembled from a recipe's material and the material
    fields a theme's rules set.
record_paint_group_refusals
    Adds paint groups begun deeper than `maximum_paint_group_depth` and drawn
    without isolation (`Painter::begin_group`).
record_layout_arrange_refusal
    Counts one arrangement refused because the layout pass was arranging
    another control (`LayoutDiagnosticCode::arrange_outside_slot`). At the
    1st, 2nd, 4th, 8th and later powers of two it prints one
    `gui-forms-diagnostic=arrange_outside_slot` line to standard error,
    naming both controls' stable IDs (each cut at 256 bytes).
record_overflow
    Counts one overflow record under its answer (scroll, contain, cover,
    clip), and under `overflow_unanswered` when the answer was not carried
    out or is not one of the enumeration.
record_stale_image_refusals
    Adds `refusals` uses of an image ID the registry no longer holds
    (`ImageResourceError::stale_image_id`). Each time the total reaches a
    new power of two it prints one `gui-forms-diagnostic=stale_image_id`
    line naming the operation and the ID.
record_fresh_resolution
    Counts one read of a control's resolution (recipe, part plan, font or
    clarity) that found none from the settle step and resolved it fresh.
    Returns true when the count reached a new power of two; the caller then
    calls `report_fresh_resolution`. In normal use the count stays 0.
report_fresh_resolution
    Prints one `gui-forms-diagnostic=fresh_resolution` line to standard
    error naming the kind, the control's stable ID and the key.
record_expectation_miss
    Counts one missed housekeeping expectation (`HousekeepingExpectation`).
    The 1st, 2nd, 4th, 8th and later powers of two print one
    `gui-forms-telemetry=expectation` line with the expected and observed
    values in the expectation's unit (nanoseconds, frames or rectangles) to
    standard error; with `GUI_FORMS_TELEMETRY=counts` in the environment the
    miss and its record are counted and nothing is written (a published web
    page, whose standard error is the browser's console).
    An expectation outside the enumeration counts as a wake miss.
record_reentrant_frame_poll
    Counts one frame poll deferred because it was asked for inside another.
record_occlusion_transition
    Counts one occlusion suspension (`occluded` true) or resumption.
record_occluded_frame_poll
    Counts one frame poll made while the window was occluded, which
    suppresses its paint.
record_present
    Counts one presented frame, adds its duration in nanoseconds and raises
    the worst duration. The overload with `device_pixels` and `rectangles`
    also adds what a retained present copied.
record_screen_copy
    Adds nanoseconds spent only copying pixels to the screen (conversion
    and the native copy).
record_live_present
    Counts one live-surface frame copied to the screen with its duration,
    device pixels and rectangles.
record_live_pairing_wait
    Counts one present tick at which a live surface kept its previous frame
    because its newest frame was older than the content it must show
    (`Window::require_live_surface_content`).
record_live_unpaired_presentation
    Counts one live frame presented after such a wait although it was still
    older than its required content.
set_renderer
    Sets the renderer's name and whether it draws on the CPU only.
set_backplane_replay
    Sets whether the window's renderer replayed its last backplane image
    whole.

See Also
--------
SurfaceRoot : The window root that owns the counters and settles before a snapshot.
MetricsSnapshot : The counters as one value, with `to_json`.
MetricsView : A control that shows a window's counters.

Notes
-----
Every member except `snapshot`, `set_renderer` and the diagnostic
printers is `noexcept` and allocates nothing. Use the counters from the
window's UI thread; only `record_wrong_thread_rejection` may be called from
another thread.

Housekeeping (the scheduler wake, paint ticks, live-surface drains, damage
collection) never throws. Its counters are compared with what it should
have produced, and a miss is counted and reported as rate-limited
telemetry, not raised as an error.

Examples
--------
Record two events and read them back. A window's own counters are read
the same way, through `SurfaceRoot::metrics_snapshot`:

.. code-block:: cpp

   gf::Metrics metrics;
   metrics.record_input();
   metrics.record_frame_request();
   const gf::MetricsSnapshot snapshot = metrics.snapshot();
   // snapshot.input_events == 1, snapshot.scheduled_frame_requests == 1
   metrics.reset_activity();
