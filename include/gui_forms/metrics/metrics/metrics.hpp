#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/layout/viewport_fit/viewport_fit.hpp"
#include "gui_forms/metrics/types/metrics_types.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace gui_forms {

class GUI_FORMS_API Metrics {
public:
    [[nodiscard]] MetricsSnapshot snapshot() const;
    void reset_activity() noexcept;

    void set_population(std::uint64_t controls, std::uint64_t stable_ids) noexcept;
    void record_mutation() noexcept;
    void record_dirty_mark(double requested_damage_area) noexcept;
    // Adds a settled mark's damage area; the mark was counted at its write.
    void record_requested_damage(double requested_damage_area) noexcept;
    void record_measure(std::uint64_t nodes_visited,
                        std::uint64_t callbacks) noexcept;
    void record_measure_cache_hit() noexcept;
    // `control_pass_misses` is the missing control's miss count in the
    // current layout pass, this miss included.
    void record_measure_cache_miss(std::uint64_t control_pass_misses) noexcept;
    void record_layout_boundary_stop() noexcept;
    void record_layout_measure_clamp() noexcept;
    void record_resize_relayout() noexcept;
    void record_layout_placement() noexcept;
    void record_arrange(std::uint64_t nodes_visited,
                        std::uint64_t callbacks) noexcept;
    void record_paint(std::uint64_t nodes_visited,
                      std::uint64_t controls,
                      std::uint64_t invalidations_consumed,
                      std::uint64_t chunks_rebuilt,
                      std::uint64_t chunks_reused,
                      std::uint64_t commands_replayed,
                      double area,
                      double bounding_area,
                      std::uint64_t rectangles,
                      bool full_window) noexcept;
    void set_display_cache(std::uint64_t entries,
                           std::uint64_t generation) noexcept;
    void record_input() noexcept;
    void record_focus_transition() noexcept;
    void record_focus_scope_opened(std::size_t depth) noexcept;
    void record_focus_scope_closed(bool restored_focus,
                                   std::size_t depth) noexcept;
    void record_focus_scope_rejection() noexcept;
    void record_activation() noexcept;
    void record_disposal(std::uint64_t count = 1) noexcept;
    // A theme engine part record was made; `live` records remain.
    void record_engine_part_created(bool index_fallback, std::uint64_t live) noexcept;
    // `released` part records were released; `live` records remain.
    void record_engine_parts_released(std::uint64_t released, std::uint64_t live) noexcept;
    // `evicted` item-part records were evicted; `live` records remain.
    void record_engine_parts_evicted(std::uint64_t evicted, std::uint64_t live) noexcept;
    void record_wrong_thread_rejection() noexcept;
    void record_subscription_connected() noexcept;
    void record_subscription_disconnected() noexcept;
    void record_callback_emitted(std::uint64_t count = 1) noexcept;
    void record_focus_revocation() noexcept;
    void record_capture_revocation() noexcept;
    void record_press_revocation() noexcept;
    void record_undeclared_mutation() noexcept;
    void record_damage_region(std::size_t rectangle_count,
                              std::uint64_t compactions,
                              std::uint64_t collapses) noexcept;
    void enter_update_scope() noexcept;
    void leave_update_scope() noexcept;
    void record_flush(bool read_barrier) noexcept;
    void record_pass_limit_hit() noexcept;
    void record_callback_arbitration_retry(bool limit_hit) noexcept;
    void record_frame_request() noexcept;
    void record_internal_wake_refused() noexcept;
    void record_frame_poll(std::uint64_t deadlines_fired,
                           std::uint64_t motion_clock_ticks,
                           std::uint64_t ui_timer_ticks,
                           std::uint64_t coalesced_requests) noexcept;
    // The motion clock: a move started, a value settled on a frame, a value
    // jumped to its end at once, and the values moving now.
    void record_motion_started() noexcept;
    void record_motion_settled() noexcept;
    void record_motion_finished() noexcept;
    void set_motion_values_moving(std::uint64_t moving) noexcept;
    // The engine's inputs: one change seen, and `parts` parts damaged over
    // `area` because they read a changed input.
    void record_engine_input_change() noexcept;
    void record_engine_input_damage(std::uint64_t parts, double area) noexcept;
    // An ambient part repainted for its effect, or an effect refused.
    void record_engine_ambient_frame() noexcept;
    void record_engine_ambient_refusal() noexcept;
    // An ambient frame advanced a control's effects.
    void record_effect_ambient_frame() noexcept;
    // A primitive refused to draw a part (EnginePrimitive::accepts), which
    // the built-in recipe drew instead.
    void record_engine_primitive_refusal() noexcept;
    // A material's dither was lowered by `steps` to stay within the bake
    // budget (MetricsSnapshot::engine_dither_degradations).
    void record_engine_dither_degradations(std::uint64_t steps) noexcept;
    // A part with an engine primitive drawn by the built-in recipe at this
    // paint (MetricsSnapshot::engine_built_in_fallbacks), and of those, one
    // the primitive accepted but no raster was made for
    // (MetricsSnapshot::engine_raster_failures).
    void record_engine_built_in_fallback() noexcept;
    void record_engine_raster_failure() noexcept;
    void record_engine_material_assembly() noexcept;
    void record_paint_group_refusals(std::uint64_t refusals) noexcept;
    // A control arranged while the layout pass was arranging another
    // (LayoutDiagnosticCode::arrange_outside_slot), refused. Counts it and,
    // at the 1st, 2nd, 4th, 8th... refusal, prints one diagnostic line
    // naming both controls' stable identities.
    void record_layout_arrange_refusal(std::string_view arranged, std::string_view arranging) noexcept;
    // An overflow record made: counts
    // it under the answer the owner gives, and under overflow_unanswered
    // when that answer is not carried out.
    void record_overflow(OverflowAnswer answer, bool answered) noexcept;
    // `refusals` uses of an image identity the registry no longer holds
    // (ImageResourceError::stale_image_id), refused: `operation` names the
    // window call (a scoped patch, replace or update) or `draw` for a paint
    // that drew it. Counts them and, each time the count reaches a new
    // power of two, prints one diagnostic line naming the operation and the
    // identity's value.
    void record_stale_image_refusals(std::string_view operation, std::uint64_t image,
                                     std::uint64_t refusals) noexcept;
    // A read that found no resolution the settle wrote, resolved fresh and
    // kept nothing (MetricsSnapshot::fresh_resolutions). True when the
    // count reached a new power of two (1, 2, 4, 8...): the caller then
    // reports the read's key with report_fresh_resolution, which prints one
    // diagnostic line naming the kind (recipe, plan, font, clarity), the
    // control's stable identity and the key.
    [[nodiscard]] bool record_fresh_resolution() noexcept;
    void report_fresh_resolution(std::string_view kind, std::string_view control,
                                 std::string_view key) const noexcept;
    // Counts a missed housekeeping expectation and, rate-limited, prints
    // one telemetry line: `expected` and `observed` are in the
    // expectation's unit (nanoseconds, frames or rectangles).
    void record_expectation_miss(HousekeepingExpectation expectation, std::uint64_t expected,
                                 std::uint64_t observed) noexcept;
    [[nodiscard]] const ExpectationThresholds& expectation_thresholds() const noexcept;
    void set_expectation_thresholds(const ExpectationThresholds& thresholds) noexcept;
    void record_reentrant_frame_poll() noexcept;
    void record_occlusion_transition(bool occluded) noexcept;
    void record_occluded_frame_poll() noexcept;
    void record_present(std::uint64_t duration_nanoseconds) noexcept;
    // One frame's settle and recording phases (settle_nanoseconds,
    // record_nanoseconds).
    void record_frame_phases(std::uint64_t settle_nanoseconds, std::uint64_t record_nanoseconds) noexcept;
    // Declared damage of `area` a frame took from the overlay plane
    // (`overlay`) or a content plane.
    void record_plane_damage(bool overlay, double area) noexcept;
    // A retained present that copied `device_pixels` in `rectangles`.
    void record_present(std::uint64_t duration_nanoseconds, std::uint64_t device_pixels,
                        std::uint64_t rectangles) noexcept;
    // Time spent only copying pixels to the screen.
    void record_screen_copy(std::uint64_t nanoseconds) noexcept;
    // One live-surface frame copied to the screen.
    void record_live_present(std::uint64_t duration_nanoseconds, std::uint64_t device_pixels,
                             std::uint64_t rectangles) noexcept;
    // One present tick a live surface waited for its required content.
    void record_live_pairing_wait() noexcept;
    // One live frame presented although older than its required content.
    void record_live_unpaired_presentation() noexcept;
    void set_renderer(std::string_view name, bool cpu_only);
    // Whether the window's renderer replayed its last backplane image
    // whole.
    void set_backplane_replay(bool replayed) noexcept;

private:
    MetricsSnapshot values_;
    ExpectationThresholds thresholds_{};
    std::atomic<std::uint64_t> wrong_thread_rejections_{};
};

} // namespace gui_forms
