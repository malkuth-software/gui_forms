#pragma once

// The authority of the frame sequence over a root's paint and frame state
// (layer order, rulings C and D): the root's detail::FrameState, the root
// state the sequence reads and writes beside it, and the root's frame
// primitives (opening a frame, the settle, the frame batch, the emitters,
// the paint walk, the damage and the presentation bookkeeping) as the
// sequence calls them.
//
// Holders: detail::FrameSequence (src/core/window/frame/frame_sequence.hpp),
// the frame sequence Window and SubSurface share, and Window's
// set_framebuffer_painter. Neither surface is a friend of the root: what
// their frame code needs of the root's private state is named here.
//
// Stale use: the sequence is made for one call of its surface's entry point
// on the root's thread and holds the root by reference for that call only.
// The functions are static and keep nothing; a reference they return is
// the root's member and lives as long as the root.

#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/resources/application_resources/application_resources.hpp"
#include "../engines/engine_unwind.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace gui_forms::detail {

class SurfaceFrameAccess final {
public:
    SurfaceFrameAccess() = delete;

    using CapturePaintLease = SurfaceRoot::CapturePaintLease;
    using DescribeUnwind = SurfaceRoot::DescribeUnwind;
    using EngineDamage = SurfaceRoot::EngineDamage;
    using ExplicitRegions = SurfaceRoot::ExplicitRegions;
    using SnapshotUnwind = SurfaceRoot::SnapshotUnwind;

    // The root's paint and frame state.
    [[nodiscard]] static FrameState& frame(SurfaceRoot& root) noexcept { return root.frame_; }
    [[nodiscard]] static std::vector<PaintedLiveFrame>& painted_live_frames(SurfaceRoot& root) noexcept {
        return root.painted_live_frames_;
    }
    [[nodiscard]] static std::vector<PaintedLiveFrame>& offscreen_live_frames(SurfaceRoot& root) noexcept {
        return root.offscreen_live_frames_;
    }
    [[nodiscard]] static std::uint64_t& painted_live_revision(SurfaceRoot& root) noexcept {
        return root.painted_live_revision_;
    }

    // The root state the sequence reads and writes beside its frame state,
    // one accessor per member (the member's name without its underscore).
    [[nodiscard]] static bool& active(SurfaceRoot& root) noexcept { return root.active_; }
    [[nodiscard]] static WindowBackdropGrant& backdrop_grant(SurfaceRoot& root) noexcept {
        return root.backdrop_grant_;
    }
    // The pressure hook (SurfaceRoot::yield_caches_to_pressure): the window
    // manager calls it when a frame's memory is refused, before it retries.
    static void yield_caches_to_pressure(SurfaceRoot& root) noexcept { root.yield_caches_to_pressure(); }
    [[nodiscard]] static std::unique_ptr<PaintFramebuffer>& backplane_framebuffer(SurfaceRoot& root) noexcept {
        return root.backplane_framebuffer_;
    }
    [[nodiscard]] static double& backplane_framebuffer_scale(SurfaceRoot& root) noexcept {
        return root.backplane_framebuffer_scale_;
    }
    [[nodiscard]] static std::vector<std::size_t>& backplane_readers_owed(SurfaceRoot& root) noexcept {
        return root.backplane_readers_owed_;
    }
    [[nodiscard]] static std::array<std::unique_ptr<PaintFramebuffer>, 4>& band_strip_framebuffers(
        SurfaceRoot& root) noexcept {
        return root.band_strip_framebuffers_;
    }
    [[nodiscard]] static std::uint64_t& band_strips_generation(SurfaceRoot& root) noexcept {
        return root.band_strips_generation_;
    }
    static void release_focus_ring_splash(SurfaceRoot& root) noexcept { root.release_focus_ring_splash(); }
    [[nodiscard]] static bool present_wake_alone(const SurfaceRoot& root) noexcept {
        return root.present_wake_alone();
    }
    [[nodiscard]] static bool& blend_frame_pending(SurfaceRoot& root) noexcept { return root.blend_frame_pending_; }
    [[nodiscard]] static std::uint64_t& blend_frames(SurfaceRoot& root) noexcept { return root.blend_frames_; }
    [[nodiscard]] static BlendFrameCounters& blend_last(SurfaceRoot& root) noexcept { return root.blend_last_; }
    [[nodiscard]] static BlendFrameCounters& blend_totals(SurfaceRoot& root) noexcept { return root.blend_totals_; }
    [[nodiscard]] static detail::ExtentSize& client_extent(SurfaceRoot& root) noexcept { return root.client_extent_; }
    [[nodiscard]] static std::uint64_t display_generation(const SurfaceRoot& root) noexcept {
        return root.frame_.cycle.display_generation();
    }
    [[nodiscard]] static EnginePartTable& engine_parts(SurfaceRoot& root) noexcept { return root.engine_parts_; }
    [[nodiscard]] static detail::FramePhaseStack& frame_phases(SurfaceRoot& root) noexcept {
        return root.frame_phases_;
    }
    [[nodiscard]] static Painter*& framebuffer_painter(SurfaceRoot& root) noexcept { return root.framebuffer_painter_; }
    [[nodiscard]] static std::unique_ptr<InvalidationOverlay>& invalidation_overlay(SurfaceRoot& root) noexcept {
        return root.invalidation_overlay_;
    }
    [[nodiscard]] static std::uint64_t& lease_settling_revision(SurfaceRoot& root) noexcept {
        return root.lease_settling_revision_;
    }
    [[nodiscard]] static Metrics& metrics(SurfaceRoot& root) noexcept { return root.metrics_; }
    [[nodiscard]] static bool& occluded(SurfaceRoot& root) noexcept { return root.occluded_; }
    [[nodiscard]] static SurfaceRoot::OverlayList& overlays(SurfaceRoot& root) noexcept { return root.overlays_; }
    [[nodiscard]] static std::uint64_t& painted_settling_revision(SurfaceRoot& root) noexcept {
        return root.painted_settling_revision_;
    }
    [[nodiscard]] static std::array<DamageRegion, paint_plane_count>& plane_damage(SurfaceRoot& root) noexcept {
        return root.plane_damage_;
    }
    // The draw trace's record of plane damage handed to the host (nothing
    // while the trace is off).
    static void note_draw_damage(SurfaceRoot& root, std::size_t plane_index, const DamageRegion& damage) {
        root.note_draw_damage(plane_index, damage);
    }
    [[nodiscard]] static PresentationSettings& presentation_settings(SurfaceRoot& root) noexcept {
        return root.presentation_settings_;
    }
    [[nodiscard]] static detail::LendingPointer<Window>& presenting_window(SurfaceRoot& root) noexcept {
        return root.presenting_window_;
    }
    [[nodiscard]] static std::shared_ptr<ApplicationResources>& resources(SurfaceRoot& root) noexcept {
        return root.resources_;
    }
    // Fills the image atlases deferred during the pass (never throws).
    // The settle's backplane image at `scale` (SurfaceRoot::make_window_backplane).
    static void make_window_backplane(SurfaceRoot& root, const DeviceScale scale) {
        root.make_window_backplane(scale);
    }
    // Whether a reader found no backplane image this frame
    // (SurfaceRoot::engine_backplane).
    [[nodiscard]] static bool backplane_wanted(const SurfaceRoot& root) noexcept {
        return root.backplane_wanted_;
    }
    static void apply_deferred_image_fills(SurfaceRoot& root) noexcept {
        if (root.resources_) {
            (*root.resources_).apply_deferred_image_fills();
        }
    }
    [[nodiscard]] static Control::Ptr& root(SurfaceRoot& root) noexcept { return root.root_; }
    [[nodiscard]] static double& scale(SurfaceRoot& root) noexcept { return root.scale_; }
    [[nodiscard]] static detail::tracker::Segment& segment(SurfaceRoot& root) noexcept { return root.segment_; }
    [[nodiscard]] static std::uint64_t& settling_revision(SurfaceRoot& root) noexcept {
        return root.settling_revision_;
    }
    [[nodiscard]] static TextMetricsProvider*& text_metrics_provider(SurfaceRoot& root) noexcept {
        return root.text_metrics_provider_;
    }

    // The root's thread check (SurfaceRoot::require_root_thread), which the
    // sequence's entry points make once for everything they reach.
    static void require_root_thread(SurfaceRoot& root, const std::string_view operation) {
        root.require_root_thread(operation);
    }

    // The root's frame primitives, each forwarding to the root's member of
    // the same name (SurfaceRoot documents each).
    static void abandon_paint(SurfaceRoot& root, std::uint64_t generation_before) {
        root.abandon_paint(generation_before);
    }
    [[nodiscard]] static Rect absolute_bounds_of(SurfaceRoot& root, const Control& control) {
        return root.absolute_bounds_of(control);
    }
    static void acknowledge_paint_wake_if_damage_drained(SurfaceRoot& root) noexcept {
        root.acknowledge_paint_wake_if_damage_drained();
    }
    static void add_damage_all_planes(SurfaceRoot& root, Rect damage) { root.add_damage_all_planes(damage); }
    static void advance_frame_bits(SurfaceRoot& root) { root.advance_frame_bits(); }
    static void apply_frame_end_fills(SurfaceRoot& root) noexcept { root.apply_frame_end_fills(); }
    static void attribute_painted_damage(SurfaceRoot& root, std::span<const Rect> painted) {
        root.attribute_painted_damage(painted);
    }
    [[nodiscard]] static SurfaceMaterial backplane_base(SurfaceRoot& root, const ControlVisualContext& context) {
        return root.backplane_base(context);
    }
    [[nodiscard]] static bool band_composed_at_present(SurfaceRoot& root) noexcept {
        return root.band_composed_at_present();
    }
    static void begin_frame_batch(SurfaceRoot& root) noexcept { root.begin_frame_batch(); }
    static void check_presenting_validity(SurfaceRoot& root) { root.check_presenting_validity(); }
    static void collect_region(SurfaceRoot& root, const Control& control, const detail::DisplayChunk* previous,
                               const detail::DisplayChunk* current, bool always) {
        root.collect_region(control, previous, current, always);
    }
    static void count_blend_frame(SurfaceRoot& root, const detail::DisplayChunk& transaction, Painter& painter,
                                  std::span<const Rect> painted, Rect window_bounds) noexcept {
        root.count_blend_frame(transaction, painter, painted, window_bounds);
    }
    [[nodiscard]] static std::size_t covering_plane(SurfaceRoot& root, Rect rectangle, bool explicit_request,
                                                    std::vector<Control::Ptr>& path) {
        return root.covering_plane(rectangle, explicit_request, path);
    }
    static bool damage_engine_part(SurfaceRoot& root, const EnginePartRecord& record,
                                  SurfaceRoot::EngineDamage& damage) {
        return root.damage_engine_part(record, damage);
    }
    [[nodiscard]] static bool describing_now(SurfaceRoot& root) noexcept { return root.describing_now(); }
    [[nodiscard]] static std::uint32_t draw_cover_start(SurfaceRoot& root,
                                                        const std::vector<detail::DrawEntry>& entries,
                                                        const std::vector<detail::DrawHot>& hot, PaintPlane plane,
                                                        Rect rectangle) {
        return root.draw_cover_start(entries, hot, plane, rectangle);
    }
    static void draw_entries(SurfaceRoot& root, const std::vector<detail::DrawEntry>& entries,
                             const std::vector<detail::DrawHot>& hot, std::size_t begin, std::size_t end,
                             std::span<const Rect> rectangles, std::span<const std::uint32_t> starts,
                             std::uint64_t& scanned, std::uint64_t& painted_controls) {
        root.draw_entries(entries, hot, begin, end, rectangles, starts, scanned, painted_controls);
    }
    static void emit_backplane(SurfaceRoot& root, Painter* direct, Rect rectangle, const SurfaceMaterial& backplane,
                               bool starts_clear) {
        root.emit_backplane(direct, rectangle, backplane, starts_clear);
    }
    static void emit_band(SurfaceRoot& root, Painter* direct, std::span<const Rect> painted) {
        root.emit_band(direct, painted);
    }
    static void emit_veil(SurfaceRoot& root, Painter* direct, std::span<const Rect> painted) {
        root.emit_veil(direct, painted);
    }
    [[nodiscard]] static bool emit_wash_begin(SurfaceRoot& root, Painter* direct, Rect bounds) {
        return root.emit_wash_begin(direct, bounds);
    }
    static void emit_wash_end(SurfaceRoot& root, Painter* direct) { root.emit_wash_end(direct); }
    static void end_frame_batch(SurfaceRoot& root) noexcept { root.end_frame_batch(); }
    [[nodiscard]] static detail::EngineRecorders& engine_recorders(SurfaceRoot& root) {
        return root.engine_recorders();
    }
    static void ensure_layout(SurfaceRoot& root, bool read_barrier) { root.ensure_layout(read_barrier); }
    // The settle's presentation consequences (SurfaceRoot::
    // settle_presentation_effects): false when a handler closed the window.
    [[nodiscard]] static bool settle_presentation_effects(SurfaceRoot& root) {
        return root.settle_presentation_effects();
    }
    static void refresh_focus_ring(SurfaceRoot& root) { root.refresh_focus_ring(); }
    static void emit_focus_ring(SurfaceRoot& root, Painter* direct, std::span<const Rect> painted) {
        root.emit_focus_ring(direct, painted);
    }
    [[nodiscard]] static bool find_paint_cover(SurfaceRoot& root, const Control::Ptr& control,
                                               const ScaleFrame& parent_frame, Rect damage, PaintPlane plane,
                                               std::vector<Control::Ptr>& path) {
        return root.find_paint_cover(control, parent_frame, damage, plane, path);
    }
    static void flush_frame_batch(SurfaceRoot& root, Painter& painter) { root.flush_frame_batch(painter); }
    [[nodiscard]] static bool frame_takes_transaction(SurfaceRoot& root) noexcept {
        return root.frame_takes_transaction();
    }
    static void gather_model_veil_if_due(SurfaceRoot& root) { root.gather_model_veil_if_due(); }
    static void gather_owned_overlays(SurfaceRoot& root, const Control& subtree, std::vector<Control::Ptr>& roots) {
        root.gather_owned_overlays(subtree, roots);
    }
    static void gather_plane(SurfaceRoot& root, std::size_t plane_index, std::span<const Rect> rectangles,
                             std::span<const std::uint32_t> starts, std::uint64_t& scanned,
                             std::uint64_t& painted_controls) {
        root.gather_plane(plane_index, rectangles, starts, scanned, painted_controls);
    }
    [[nodiscard]] static bool hidden_now(SurfaceRoot& root, const Control& control) noexcept {
        return root.hidden_now(control);
    }
    static void note_describe_owed(SurfaceRoot& root, const Control& control) noexcept {
        root.note_describe_owed(control);
    }
    static void open_frame(SurfaceRoot& root) { root.open_frame(); }
    static void paint_plane_rectangle(SurfaceRoot& root, std::size_t index, Rect rectangle, bool explicit_request,
                                      std::vector<Control::Ptr>& path, std::uint64_t& visited_nodes,
                                      std::uint64_t& painted_controls, std::uint64_t& consumed_invalidations,
                                      std::uint64_t& chunks_rebuilt, std::uint64_t& chunks_reused) {
        root.paint_plane_rectangle(
            index, rectangle, explicit_request, path, visited_nodes, painted_controls, consumed_invalidations,
            chunks_rebuilt, chunks_reused);
    }
    static void paint_recursive(SurfaceRoot& root, const Control::Ptr& control, const ScaleFrame& parent_frame,
                                Rect window_damage, PaintPlane plane, std::uint64_t& visited_nodes,
                                std::uint64_t& painted_controls, std::uint64_t& consumed_invalidations,
                                std::uint64_t& chunks_rebuilt, std::uint64_t& chunks_reused) {
        root.paint_recursive(
            control, parent_frame, window_damage, plane, visited_nodes, painted_controls, consumed_invalidations,
            chunks_rebuilt, chunks_reused);
    }
    [[nodiscard]] static ScaleFrame parent_frame_of(SurfaceRoot& root, const Control& control) {
        return root.parent_frame_of(control);
    }
    static void plan_pictures_of(SurfaceRoot& root, std::size_t list, std::size_t begin, std::size_t end,
                                 std::vector<detail::PlanPicture>& into) {
        root.plan_pictures_of(list, begin, end, into);
    }
    [[nodiscard]] static Rect plane_paint_bounds(SurfaceRoot& root, std::size_t index, Rect rectangle,
                                                 bool explicit_request) {
        return root.plane_paint_bounds(index, rectangle, explicit_request);
    }
    [[nodiscard]] static bool present_again(SurfaceRoot& root, Control& control, double frame_scale, PaintPlane plane,
                                            Rect logical_bounds, std::uint64_t& chunks_rebuilt) {
        return root.present_again(control, frame_scale, plane, logical_bounds, chunks_rebuilt);
    }
    static void present_unchanged_revision(SurfaceRoot& root) noexcept { root.present_unchanged_revision(); }
    [[nodiscard]] static bool presenting_now(SurfaceRoot& root) noexcept { return root.presenting_now(); }
    static void record_ahead(SurfaceRoot& root, std::span<const Rect> painted, bool explicit_request,
                             std::uint64_t& consumed_invalidations, std::uint64_t& chunks_rebuilt) {
        root.record_ahead(painted, explicit_request, consumed_invalidations, chunks_rebuilt);
    }
    static void refresh_ancestor_summaries(SurfaceRoot& root, Control& first) noexcept {
        root.refresh_ancestor_summaries(first);
    }
    static void refresh_draw_order(SurfaceRoot& root) { root.refresh_draw_order(); }
    static void repaint_band_strips(SurfaceRoot& root) { root.repaint_band_strips(); }
    static void request_paint_wake(SurfaceRoot& root) noexcept { root.request_paint_wake(); }
    [[nodiscard]] static bool routines_running(SurfaceRoot& root) noexcept { return root.routines_running(); }
    static void schedule_deferred_input_drain(SurfaceRoot& root) noexcept { root.schedule_deferred_input_drain(); }
    static void settle_dirty(SurfaceRoot& root) { root.settle_dirty(); }
    static void settle_for_presenting(SurfaceRoot& root) { root.settle_for_presenting(); }
    [[nodiscard]] static bool shown_for_describe(SurfaceRoot& root, const Control& control) noexcept {
        return root.shown_for_describe(control);
    }
    [[nodiscard]] static bool specify_display_chunk(SurfaceRoot& root, Control& control, double frame_scale,
                                                    PaintPlane plane, Rect logical_bounds, bool invalidated,
                                                    std::uint64_t& consumed_invalidations,
                                                    std::uint64_t& chunks_rebuilt,
                                                    SurfaceRoot::ExplicitRegions& explicit_regions) {
        return root.specify_display_chunk(
            control, frame_scale, plane, logical_bounds, invalidated, consumed_invalidations, chunks_rebuilt,
            explicit_regions);
    }
    static void touch_paint(SurfaceRoot& root) noexcept { root.touch_paint(); }
    static void update_display_cache_metrics(SurfaceRoot& root) noexcept { root.update_display_cache_metrics(); }
};

} // namespace gui_forms::detail
