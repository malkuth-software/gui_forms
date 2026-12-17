#include "../../collections/vector.hpp"
#include "frame_sequence.hpp"

// The frame sequence the presenting surfaces share (frame_sequence.hpp):
// paint and take_damage, the captures, prepare_frame and the three engines,
// over the root's state through SurfaceFrameAccess.

#include "gui_forms/diagnostics/shadow_frames/shadow_frames.hpp"
#include "gui_forms/live_surface.hpp"
#include "gui_forms/surface_material/painting/surface_material_painting.hpp"
#include "../../control/control/control_tree_access.hpp"
#include "../../control/control/control_tree_walk.hpp"
#include "../../tracker/presenter/presenter_records.hpp"
#include "gui_forms/engine/light_planes/light_planes.hpp"
#include "../../scheduler/request/scheduled_frame_request.hpp"
#include "gui_forms/paint_framebuffer.hpp"
#include "gui_forms/resources/application_resources/application_resources.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../diagnostics/blend_study/count_display_blend.hpp"
#include "../../display/chunk/display_chunk.hpp"
#include "../../display/frame_plan/frame_plan.hpp"
#include "../../display/recording_painter/recording_painter.hpp"
#include "../../display/replay/replay_display_chunk.hpp"
#include "../../engine/primitives/material/material_raster.hpp"
#include "../../image/png_scale.hpp"
#include "../../image/png_writer.hpp"
#include "../../failure/fail_fast.hpp"
#include "../../theme_language/diagnostics/theme_diagnostics.hpp"
#include "../../surface_root/model_sign/model_sign_state.hpp"
#include "../../surface_root/overlay/overlay_attachment.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "../../surface_root/engines/engine_recorders.hpp"
#include "../../tracker/parts/specified_parts.hpp"
#include "gui_forms/control/product/resolved_product.hpp"
#include "gui_forms/tracker/record/record.hpp"
#include "gui_forms/tracker/segment/segment.hpp"
#include "gui_forms/engine/theme_rules/theme_rules.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "../../surface_root/engines/engine_unwind.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <stxlib/numeric_text.hpp>
#include <stxlib/optional.hpp>
#include <utility>
#include <vector>

namespace gui_forms {

namespace detail {
// Replaces `bgra` with the framebuffer's pixels as tightly packed
// premultiplied BGRA rows of width * 4 bytes, the image registry's layout,
// row by row: the framebuffer is BGRA already. False, leaving
// `bgra` empty, for an empty framebuffer or one whose pixel span is shorter
// than its rows. The framebuffer is only read.
bool copy_framebuffer_bgra(PaintFramebuffer& framebuffer, std::vector<std::byte>& bgra) {
    bgra.clear();
    const std::size_t width = framebuffer.width();
    const std::size_t height = framebuffer.height();
    const std::size_t source_row = framebuffer.row_bytes();
    const BorrowedMutableSpan<std::byte> pixels = framebuffer.pixels();
    const std::size_t row = width * 4U;
    if (width == 0U || height == 0U || source_row < row || pixels.size() < source_row * height) {
        return false;
    }
    bgra.resize(row * height);
    for (std::size_t y = 0; y < height; ++y) {
        const std::byte* const from = pixels.data() + y * source_row;
        std::copy(from, from + row, bgra.data() + y * row);
    }
    return true;
}
} // namespace detail

namespace {

// `rect` grown outward to whole device pixels at `scale`. A painted
// rectangle covers whole pixels, so every drawing under its clip repaints
// each pixel it touches entirely: a part raster's composite and an
// anti-aliased fill agree there, and no partly covered pixel blends the new
// frame with the old one.
Rect device_aligned(Rect rect, double scale) noexcept {
    if (rect.empty() || !std::isfinite(scale) || scale <= 0.0) {
        return rect;
    }
    const double left = std::floor(rect.x * scale) / scale;
    const double top = std::floor(rect.y * scale) / scale;
    const double right = std::ceil((rect.x + rect.width) * scale) / scale;
    const double bottom = std::ceil((rect.y + rect.height) * scale) / scale;
    const Rect aligned{left, top, right - left, bottom - top};
    return aligned;
}


// Rectangles closer than this, in logical units, paint as one: replaying a
// hairline gap costs less than replaying the chunks that straddle it twice.
constexpr double damage_merge_distance = 2.0;

bool nearly_touch(Rect left, Rect right) noexcept {
    const Rect grown{left.x - damage_merge_distance, left.y - damage_merge_distance,
                     left.width + damage_merge_distance * 2.0,
                     left.height + damage_merge_distance * 2.0};
    const bool touching = !Rect::intersection(grown, right).empty();
    return touching;
}

// Whether two nearly touching rectangles are better painted as one: their
// union covers little more than the two do (a quarter of the smaller one's
// area at most). Strips meeting at a corner, such as the band's four edges,
// stay apart: their union is the whole window (MCP round 4: the band's
// glint painted the whole window at 30 frames a second).
bool worth_merging(Rect left, Rect right) noexcept {
    if (!nearly_touch(left, right)) {
        return false;
    }
    // Overlapping rectangles always merge: painted apart, their overlap
    // would be painted twice, and translucent content blends twice there
    // (resize_damage_equivalence_tests).
    if (!Rect::intersection(left, right).empty()) {
        return true;
    }
    const double covered = left.area() + right.area() - Rect::intersection(left, right).area();
    const double waste = Rect::united(left, right).area() - covered;
    const bool worth = waste <= std::min(left.area(), right.area()) * 0.25;
    return worth;
}

// Clips `input` to `window_bounds`, each grown to whole device pixels at
// `scale`, merges rectangles that overlap, or nearly touch where their
// union wastes little (worth_merging), until none do, and fills `merged`.
// A set larger than the damage region's capacity collapses to its bounds,
// as DamageRegion does.
void merge_paint_rectangles(std::span<const Rect> input, Rect window_bounds, double scale,
                            std::vector<Rect>& merged) {
    merged.clear();
    merged.reserve(input.size());
    for (std::size_t index = 0; index < input.size(); ++index) {
        const Rect clipped = Rect::intersection(input[index], window_bounds);
        if (clipped.empty()) {
            continue;
        }
        const Rect aligned = Rect::intersection(device_aligned(clipped, scale), window_bounds);
        merged.push_back(aligned);
    }
    bool changed = true;
    while (changed) {
        changed = false;
        for (std::size_t first = 0; first < merged.size() && !changed; ++first) {
            for (std::size_t second = first + 1U; second < merged.size(); ++second) {
                if (!worth_merging(merged[first], merged[second])) {
                    continue;
                }
                merged[first] = Rect::united(merged[first], merged[second]);
                merged.erase(merged.begin() + static_cast<std::ptrdiff_t>(second));
                changed = true;
                break;
            }
        }
    }
    if (merged.size() > DamageRegion::maximum_rectangles) {
        Rect bounds = merged.front();
        for (std::size_t index = 1; index < merged.size(); ++index) {
            bounds = Rect::united(bounds, merged[index]);
        }
        merged.clear();
        merged.push_back(bounds);
    }
}

bool covered_by(Rect pending, std::span<const Rect> painted) noexcept {
    for (std::size_t index = 0; index < painted.size(); ++index) {
        if (painted[index].contains(pending)) {
            return true;
        }
    }
    return false;
}



// A number in its shortest round-trip text, for a fail-fast message.
void append_number_text(std::string& out, const stxlib::text::NumberText& number) {
    const stxlib::TextView text = number.view();
    out.append(text.data(), text.count());
}

// A rectangle as "x,y wxh" for a fail-fast message.
void append_rect_text(std::string& out, const Rect rect) {
    append_number_text(out, stxlib::text::to_text(rect.x));
    out += ',';
    append_number_text(out, stxlib::text::to_text(rect.y));
    out += ' ';
    append_number_text(out, stxlib::text::to_text(rect.width));
    out += 'x';
    append_number_text(out, stxlib::text::to_text(rect.height));
}

// The nanoseconds between two reads of the frame clock.
std::uint64_t elapsed_nanoseconds(FrameTime from, FrameTime to) noexcept {
    const std::uint64_t nanoseconds =
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(to - from).count());
    return nanoseconds;
}

// Counts plane `index`'s declared damage, `damage`, as taken by a frame
// (MetricsSnapshot::overlay_damage_area, content_damage_area): a sum over
// its rectangles, with no allocation.
void record_plane_damage(Metrics& metrics, std::size_t index, const DamageRegion& damage) noexcept {
    if (damage.empty()) {
        return;
    }
    double area = 0.0;
    for (const Rect& rectangle : damage.rectangles()) {
        area += rectangle.area();
    }
    metrics.record_plane_damage(index == paint_plane_index(PaintPlane::overlay), area);
}

} // namespace

// Four stages: validate the request; record the subtree's planes into one
// display chunk; replay that chunk into an offscreen framebuffer; copy the
// pixels into the image registry as premultiplied BGRA.
stxlib::Optional<ControlSnapshot> detail::FrameSequence::snapshot_control(const Control::Ptr& control, const double scale) {
    require_root_thread("snapshot_control");
    if (Access::routines_running(surface_) || Access::framebuffer_painter(surface_) == nullptr || !control) {
        return stxlib::Optional<ControlSnapshot>::none();
    }
    if (!(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, surface_.segment()) || !(*control).effectively_visible()) {
        return stxlib::Optional<ControlSnapshot>::none();
    }
    if (!std::isfinite(scale) || scale <= 0.0 || scale > 8.0) {
        return stxlib::Optional<ControlSnapshot>::none();
    }
    const Rect bounds = Access::absolute_bounds_of(surface_, *control);
    if (bounds.empty() || !bounds.finite()) {
        return stxlib::Optional<ControlSnapshot>::none();
    }
    const Size logical{bounds.width, bounds.height};
    const std::unique_ptr<PaintFramebuffer> framebuffer = surface_.create_framebuffer(logical, scale);
    if (!framebuffer) {
        return stxlib::Optional<ControlSnapshot>::none();
    }
    // Its painter is new: the chunks are prepared again for it.
    frame_.preparing_capture = true;
    // Record: the subtree's planes, each in order, into one command list in
    // the subtree's own coordinates, its materials baked at the snapshot's
    // scale.
    // What the frame owes is described first, its regions collected (E-3).
    prepare_frame();
    // Painting from here to the return, as paint is for its pass.
    // A capture borrows the window's backplane at its scale, made here
    // (when not held already), before its walk records anything that reads
    // it; after one at another scale the next frame makes the window's own
    // again.
    Access::make_window_backplane(surface_, DeviceScale{scale});
    const CapturePaintLease painting(surface_, scale);
    std::uint64_t visited_nodes = 0;
    std::uint64_t painted_controls = 0;
    std::uint64_t consumed_invalidations = 0;
    std::uint64_t chunks_rebuilt = 0;
    std::uint64_t chunks_reused = 0;
    // At the surface's own scale in retained presenting, the subtree and the
    // overlays it owns are specified first, as a frame's pass does (stage B,
    // 2.2).
    // The handover follows (stage C, 2.3).
    if (frame_.transient_recording_scale <= 0.0 && detail::retained_presenting()) {
        std::vector<Control::Ptr> specified{};
        Access::gather_owned_overlays(surface_, *control, specified);
        specified.insert(specified.begin(), control);
        settle_capture_for_presenting(specified, false);
    }
    // The subtree's planes, each in order, into one frame batch.
    Access::begin_frame_batch(surface_);
    for (std::size_t index = 0; index < paint_plane_count; ++index) {
        const PaintPlane plane = static_cast<PaintPlane>(index);
        Access::paint_recursive(surface_, control, Access::parent_frame_of(surface_, *control), bounds, plane, visited_nodes, painted_controls,
                        consumed_invalidations, chunks_rebuilt, chunks_reused);
    }
    // The overlays the subtree owns, over it (gathered before any paints:
    // a paint callback may close one, which the liveness check skips).
    std::vector<Control::Ptr> owned_overlays;
    Access::gather_owned_overlays(surface_, *control, owned_overlays);
    for (const Control::Ptr& overlay : owned_overlays) {
        if (!(*overlay).is_alive() || !detail::ControlTreeAccess::indexed_by(*overlay, surface_.segment())) {
            continue;
        }
        for (std::size_t index = 0; index < paint_plane_count; ++index) {
            const PaintPlane plane = static_cast<PaintPlane>(index);
            Access::paint_recursive(surface_, overlay, Access::parent_frame_of(surface_, *overlay), bounds, plane, visited_nodes, painted_controls,
                            consumed_invalidations, chunks_rebuilt, chunks_reused);
        }
    }
    const Rect local{0.0, 0.0, logical.width, logical.height};
    // Rebuilt chunks consumed their paint dirt without reaching the screen:
    // damage over the area, as capture_window.
    if (consumed_invalidations > 0U) {
        Access::add_damage_all_planes(surface_, bounds);
    }
    // The batch, in the subtree's own coordinates, into the offscreen raster.
    if (!(*framebuffer).begin(surface_.image_resources(), local)) {
        Access::end_frame_batch(surface_);
        return stxlib::Optional<ControlSnapshot>::none();
    }
    Painter& offscreen = (*framebuffer).painter();
    offscreen.save();
    offscreen.translate({-bounds.x, -bounds.y});
    Access::flush_frame_batch(surface_, offscreen);
    offscreen.restore();
    Access::end_frame_batch(surface_);
    (*framebuffer).end();
    // Register the pixels in the registry's layout.
    std::vector<std::byte> bgra;
    if (!detail::copy_framebuffer_bgra(*framebuffer, bgra)) {
        return stxlib::Optional<ControlSnapshot>::none();
    }
    const std::uint32_t width = (*framebuffer).width();
    const std::uint32_t height = (*framebuffer).height();
    const std::uint64_t row = static_cast<std::uint64_t>(width) * 4U;
    const ImageLoadResult loaded = (*Access::resources(surface_)).load_bgra32_premultiplied(width, height, row, bgra);
    if (!loaded) {
        return stxlib::Optional<ControlSnapshot>::none();
    }
    ControlSnapshot snapshot{};
    snapshot.image = loaded.image;
    snapshot.logical_size = logical;
    snapshot.scale = scale;
    snapshot.pixel_width = width;
    snapshot.pixel_height = height;
    const stxlib::Optional<ControlSnapshot> result = stxlib::Optional<ControlSnapshot>::of(snapshot);
    return result;
}

// The sequence paint() presents, over the whole window and without its
// damage bookkeeping: the backplane, the content's planes, the overlays'
// planes, then the band; replayed offscreen and copied out.
std::optional<WindowCapture> detail::FrameSequence::capture_window(const WindowCaptureOptions& options) {
    require_root_thread("capture_window");
    if (Access::routines_running(surface_) || Access::framebuffer_painter(surface_) == nullptr || !Access::root(surface_) || !(*Access::root(surface_)).is_alive()) {
        return std::nullopt;
    }
    const double scale = options.scale == 0.0 ? Access::scale(surface_) : options.scale;
    if (!std::isfinite(scale) || scale <= 0.0 || scale > 8.0) {
        return std::nullopt;
    }
    Access::ensure_layout(surface_, true);
    if (!(*Access::root(surface_)).is_alive()) {
        return std::nullopt;
    }
    Access::refresh_focus_ring(surface_);
    const Size logical = Access::client_extent(surface_).size();
    const Rect window_bounds{0.0, 0.0, logical.width, logical.height};
    if (window_bounds.empty() || !window_bounds.finite()) {
        return std::nullopt;
    }
    const std::unique_ptr<PaintFramebuffer> framebuffer = surface_.create_framebuffer(logical, scale);
    if (!framebuffer) {
        return std::nullopt;
    }
    // Its painter is new: the chunks are prepared again for it.
    frame_.preparing_capture = true;
    // What the frame owes is described first, its regions collected (E-3).
    prepare_frame();
    // Painting from here to the return, as paint is for its pass.
    // A capture borrows the window's backplane at its scale, made here
    // (when not held already), before its walk records anything that reads
    // it; after one at another scale the next frame makes the window's own
    // again.
    Access::make_window_backplane(surface_, DeviceScale{scale});
    const CapturePaintLease painting(surface_, scale);
    std::uint64_t visited_nodes = 0;
    std::uint64_t painted_controls = 0;
    std::uint64_t consumed_invalidations = 0;
    std::uint64_t chunks_rebuilt = 0;
    std::uint64_t chunks_reused = 0;
    ControlVisualContext backplane_context;
    backplane_context.surface = Access::active(surface_) ? ControlSurfaceState::normal : ControlSurfaceState::deactivated;
    backplane_context.high_contrast = Access::presentation_settings(surface_).high_contrast;
    backplane_context.dark = Access::presentation_settings(surface_).colour_scheme == ColourScheme::dark;
    const SurfaceMaterial backplane = Access::backplane_base(surface_, backplane_context);
    const bool starts_clear = Access::backdrop_grant(surface_).granted != WindowBackdrop::opaque;
    // The automation's sign (the wash, the veil and the band) only when
    // asked: by default a capture shows the program without it (MCP round
    // 2).
    // At the surface's own scale in retained presenting, everything the
    // capture shows is specified first, as a frame's pass does (stage B).
    if (frame_.transient_recording_scale <= 0.0 && detail::retained_presenting()) {
        std::vector<Control::Ptr> specified{Access::root(surface_)};
        if (options.include_overlays) {
            for (const std::shared_ptr<detail::OverlayAttachment>& overlay : Access::overlays(surface_)) {
                specified.push_back((*overlay).overlay());
            }
        }
        settle_capture_for_presenting(specified, options.include_model_sign);
    } else if (options.include_model_sign) {
        Access::gather_model_veil_if_due(surface_);
    }
    // Everything into one frame batch, as a frame builds it.
    Access::begin_frame_batch(surface_);
    // At the window's own scale in retained presenting, the capture is
    // gathered from the frame plan as a frame is (Gather and Generate, the
    // whole window as one explicit rectangle): the chunks the engines
    // described above, drawn through the same items. A capture at another
    // scale records transient chunks the plan does not hold, and the
    // reference path walks: both keep the walk below.
    const bool planned_capture = frame_.transient_recording_scale <= 0.0 && detail::retained_presenting();
    const stx::Array<Rect, 1> whole_window{window_bounds};
    if (planned_capture) {
        // The batch's rectangles are this capture's, not the last frame's.
        frame_.painted_rectangles.assign(1U, window_bounds);
        draw_from_order(nullptr, whole_window, true, backplane, starts_clear, window_bounds, visited_nodes,
                        painted_controls, options.include_model_sign, options.include_overlays);
    } else {
        const bool wash = options.include_model_sign && Access::emit_wash_begin(surface_, nullptr, window_bounds);
        Access::emit_backplane(surface_, nullptr, window_bounds, backplane, starts_clear);
        for (std::size_t index = 0; index < paint_plane_count; ++index) {
            const PaintPlane plane = static_cast<PaintPlane>(index);
            Access::paint_recursive(surface_, Access::root(surface_), Access::parent_frame_of(surface_, *Access::root(surface_)), window_bounds, plane, visited_nodes, painted_controls,
                            consumed_invalidations, chunks_rebuilt, chunks_reused);
        }
        if (wash) {
            Access::emit_wash_end(surface_, nullptr);
        }
        if (options.include_model_sign) {
            Access::emit_veil(surface_, nullptr, whole_window);
        }
    }
    // The overlay roots, gathered before any paints: a paint callback may
    // close one, which the liveness check below then skips. A planned
    // capture drew them from their kept order.
    stx::Vector<Control::Ptr> overlay_roots;
    if (options.include_overlays && !planned_capture) {
        overlay_roots.reserve_or_throw(Access::overlays(surface_).size());
        for (const std::shared_ptr<detail::OverlayAttachment>& overlay : Access::overlays(surface_)) {
            overlay_roots.append_or_throw((*overlay).overlay());
        }
    }
    for (const Control::Ptr& overlay : overlay_roots.view()) {
        if (!overlay || !(*overlay).is_alive() || !detail::ControlTreeAccess::indexed_by(*overlay, surface_.segment())) {
            continue;
        }
        for (std::size_t index = 0; index < paint_plane_count; ++index) {
            const PaintPlane plane = static_cast<PaintPlane>(index);
            Access::paint_recursive(surface_, overlay, Access::parent_frame_of(surface_, *overlay), window_bounds, plane, visited_nodes, painted_controls,
                            consumed_invalidations, chunks_rebuilt, chunks_reused);
        }
    }
    if (options.include_model_sign) {
        const stx::Array<Rect, 1> whole{window_bounds};
        Access::emit_band(surface_, nullptr, whole);
    }
    // The focus ring over every plane and the band, as the screen shows it:
    // it is the window's, so a window capture has it and a control capture
    // (capture_control) does not.
    const stx::Array<Rect, 1> ring_bounds{window_bounds};
    Access::emit_focus_ring(surface_, nullptr, ring_bounds, false);
    // Rebuilt chunks consumed their paint dirt without reaching the screen.
    // They are what the next paint would record (a capture at another scale
    // records transiently and consumes none), so the screen owes only their
    // presentation: damage, which take_damage hands to the host and a paint
    // discharges.
    if (consumed_invalidations > 0U) {
        Access::add_damage_all_planes(surface_, window_bounds);
    }
    if (!(*framebuffer).begin(surface_.image_resources(), window_bounds)) {
        Access::end_frame_batch(surface_);
        return std::nullopt;
    }
    Access::flush_frame_batch(surface_, (*framebuffer).painter());
    if (planned_capture) {
        // What a planned capture drew, as a frame's counts read (the
        // routes and Gather's figures); a capture is the only draw an
        // offscreen program makes.
        FrameDrawCounts drawn{};
        drawn.controls_scanned = visited_nodes;
        drawn.chunks_replayed = painted_controls;
        drawn.commands = frame_.frame_batch_commands;
        drawn.state_calls = frame_.frame_state_calls;
        drawn.items = frame_.frame_batch_items;
        drawn.batch_bytes = frame_.frame_batch_items * sizeof(FrameBatchItem);
        drawn.through_plan = frame_.frame_planned;
        drawn.items_by_kind = frame_.frame_kinds;
        if (frame_.frame_plan) {
            for (const detail::FramePlanList& list : (*frame_.frame_plan).lists) {
                drawn.plan_items += list.items().size();
                drawn.dropped_calls += list.dropped_calls();
            }
        }
        drawn.gather_touched = frame_.frame_gather_touched;
        drawn.gathered_items = frame_.frame_gathered;
        drawn.hidden_items = frame_.frame_hidden;
        drawn.hidden_area = frame_.frame_hidden_area;
        drawn.levels = frame_.frame_levels;
        drawn.runs = frame_.frame_generated.runs;
        drawn.runs_to_workers = frame_.frame_generated.runs_to_workers;
        drawn.dropped_items = frame_.frame_generated.dropped;
        drawn.kernel_items = frame_.frame_generated.kernel_items;
        drawn.by_call_items = frame_.frame_generated.by_call_items;
        drawn.by_call_commands = frame_.frame_generated.by_call_commands;
        drawn.window_chunk_commands = frame_.frame_generated.window_chunk_commands;
        drawn.chunks_prepared = frame_.frame_chunks_prepared;
        drawn.prepare_nanoseconds = frame_.frame_prepare_nanoseconds;
        frame_.frame_chunks_prepared = 0U;
        frame_.frame_prepare_nanoseconds = 0U;
        frame_.frame_draw = drawn;
    }
    Access::end_frame_batch(surface_);
    (*framebuffer).end();
    WindowCapture capture{};
    if (!detail::copy_framebuffer_bgra(*framebuffer, capture.bgra)) {
        return std::nullopt;
    }
    capture.logical_size = logical;
    capture.scale = scale;
    capture.pixel_width = (*framebuffer).width();
    capture.pixel_height = (*framebuffer).height();
    return capture;
}

// capture_window's sequence over one subtree: validate; record the
// backplane under the area and the subtree's planes; replay offscreen; copy
// the pixels out. The picture is the subtree's own paint, so the window's
// focus ring, drawn over every control rather than by one, is not in it,
// even within the margin; the control's inner focus cues are.
std::optional<WindowCapture> detail::FrameSequence::capture_control(const Control::Ptr& control,
                                                         const ControlCaptureOptions& options) {
    require_root_thread("capture_control");
    if (Access::routines_running(surface_) || Access::framebuffer_painter(surface_) == nullptr || !control) {
        return std::nullopt;
    }
    const double scale = options.scale == 0.0 ? Access::scale(surface_) : options.scale;
    if (!std::isfinite(scale) || scale <= 0.0 || scale > 8.0) {
        return std::nullopt;
    }
    if (!std::isfinite(options.margin) || options.margin < 0.0) {
        return std::nullopt;
    }
    Access::ensure_layout(surface_, true);
    if (!(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, surface_.segment()) || !(*control).effectively_visible()) {
        return std::nullopt;
    }
    const Rect bounds = Access::absolute_bounds_of(surface_, *control);
    if (bounds.empty() || !bounds.finite()) {
        return std::nullopt;
    }
    // The control's bounds grown by the margin, clipped to the window.
    const double left = std::max(0.0, bounds.x - options.margin);
    const double top = std::max(0.0, bounds.y - options.margin);
    const double right = std::min(Access::client_extent(surface_).width(), bounds.x + bounds.width + options.margin);
    const double bottom = std::min(Access::client_extent(surface_).height(), bounds.y + bounds.height + options.margin);
    if (right <= left || bottom <= top) {
        return std::nullopt;
    }
    const Rect area{left, top, right - left, bottom - top};
    const Size logical{area.width, area.height};
    const std::unique_ptr<PaintFramebuffer> framebuffer = surface_.create_framebuffer(logical, scale);
    if (!framebuffer) {
        return std::nullopt;
    }
    // Its painter is new: the chunks are prepared again for it.
    frame_.preparing_capture = true;
    // What the frame owes is described first, its regions collected (E-3).
    prepare_frame();
    // Painting from here to the return, as paint is for its pass.
    // A capture borrows the window's backplane at its scale, made here
    // (when not held already), before its walk records anything that reads
    // it; after one at another scale the next frame makes the window's own
    // again.
    Access::make_window_backplane(surface_, DeviceScale{scale});
    const CapturePaintLease painting(surface_, scale);
    std::uint64_t visited_nodes = 0;
    std::uint64_t painted_controls = 0;
    std::uint64_t consumed_invalidations = 0;
    std::uint64_t chunks_rebuilt = 0;
    std::uint64_t chunks_reused = 0;
    // At the surface's own scale in retained presenting, the subtree and the
    // overlays it owns are specified first, as a frame's pass does (stage B).
    if (frame_.transient_recording_scale <= 0.0 && detail::retained_presenting()) {
        std::vector<Control::Ptr> specified{};
        if (options.include_overlays) {
            Access::gather_owned_overlays(surface_, *control, specified);
        }
        specified.insert(specified.begin(), control);
        settle_capture_for_presenting(specified, options.include_model_sign);
    } else if (options.include_model_sign) {
        Access::gather_model_veil_if_due(surface_);
    }
    // Everything into one frame batch, in window coordinates.
    Access::begin_frame_batch(surface_);
    if (options.include_backplane) {
        ControlVisualContext backplane_context;
        backplane_context.surface = Access::active(surface_) ? ControlSurfaceState::normal : ControlSurfaceState::deactivated;
        backplane_context.high_contrast = Access::presentation_settings(surface_).high_contrast;
        backplane_context.dark = Access::presentation_settings(surface_).colour_scheme == ColourScheme::dark;
        const SurfaceMaterial backplane = Access::backplane_base(surface_, backplane_context);
        const bool starts_clear = Access::backdrop_grant(surface_).granted != WindowBackdrop::opaque;
        Access::emit_backplane(surface_, nullptr, area, backplane, starts_clear);
    }
    for (std::size_t index = 0; index < paint_plane_count; ++index) {
        const PaintPlane plane = static_cast<PaintPlane>(index);
        Access::paint_recursive(surface_, control, Access::parent_frame_of(surface_, *control), area, plane, visited_nodes, painted_controls,
                        consumed_invalidations, chunks_rebuilt, chunks_reused);
    }
    // The AI-mode veil only when asked, as capture_window draws it.
    if (options.include_model_sign) {
        const stx::Array<Rect, 1> veiled{area};
        Access::emit_veil(surface_, nullptr, veiled);
    }
    // The overlays the subtree owns, over it (exhibit gap E3).
    std::vector<Control::Ptr> owned_overlays;
    if (options.include_overlays) {
        Access::gather_owned_overlays(surface_, *control, owned_overlays);
    }
    for (const Control::Ptr& overlay : owned_overlays) {
        if (!(*overlay).is_alive() || !detail::ControlTreeAccess::indexed_by(*overlay, surface_.segment())) {
            continue;
        }
        for (std::size_t index = 0; index < paint_plane_count; ++index) {
            const PaintPlane plane = static_cast<PaintPlane>(index);
            Access::paint_recursive(surface_, overlay, Access::parent_frame_of(surface_, *overlay), area, plane, visited_nodes, painted_controls,
                            consumed_invalidations, chunks_rebuilt, chunks_reused);
        }
    }
    const Rect local{0.0, 0.0, logical.width, logical.height};
    // Rebuilt chunks consumed their paint dirt without reaching the screen:
    // damage over the area, as capture_window.
    if (consumed_invalidations > 0U) {
        Access::add_damage_all_planes(surface_, area);
    }
    if (!(*framebuffer).begin(surface_.image_resources(), local)) {
        Access::end_frame_batch(surface_);
        return std::nullopt;
    }
    Painter& offscreen = (*framebuffer).painter();
    offscreen.save();
    offscreen.translate({-area.x, -area.y});
    Access::flush_frame_batch(surface_, offscreen);
    offscreen.restore();
    Access::end_frame_batch(surface_);
    (*framebuffer).end();
    WindowCapture capture{};
    if (!detail::copy_framebuffer_bgra(*framebuffer, capture.bgra)) {
        return std::nullopt;
    }
    capture.logical_size = logical;
    capture.scale = scale;
    capture.pixel_width = (*framebuffer).width();
    capture.pixel_height = (*framebuffer).height();
    return capture;
}

void detail::FrameSequence::draw_from_order(Painter* const direct, const std::span<const Rect> painted,
                                  const bool explicit_request, const SurfaceMaterial& backplane,
                                  const bool starts_clear, const Rect paint_bounds, std::uint64_t& scanned,
                                  std::uint64_t& painted_controls, const bool with_sign,
                                  const bool with_overlays) {
    const std::size_t count = painted.size();
    frame_.draw_first_plane.assign(count, paint_plane_count);
    frame_.draw_first_entry.assign(count, 0U);
    // Gather and Generate (drawing plan, sub-plan 2) take the root's planes
    // of every frame handed to the host painter as a batch at the window's
    // own scale. A frame that takes the transaction (the blend study)
    // records as before, and a capture at another scale
    // records transient chunks the plan does not hold: both keep the walk.
    const bool planned = direct == nullptr && frame_.transient_recording_scale <= 0.0;
    if (planned) {
        // Placed at the settle (prepare_frame); here it places only what
        // was written after it (an abandoned pass's restored chunks, a
        // frame drawn without the engines), and is otherwise a no-op.
        refresh_frame_plan();
        frame_.frame_planned = true;
    }
    // The content wash of the MCP in-use sign over the application's
    // planes; the overlays and the band after it keep their colour.
    const bool wash = with_sign && Access::emit_wash_begin(surface_, direct, paint_bounds);
    // Per rectangle, the highest plane that paints it whole and holds a
    // cover spanning it: that plane's draw starts at the cover, the planes
    // beneath and the backplane are not drawn there. Only an opaque window.
    for (std::size_t rectangle = 0U; rectangle < count; ++rectangle) {
        for (std::size_t index = paint_plane_count; index > 0U && !starts_clear; --index) {
            const std::size_t plane_index = index - 1U;
            const bool whole =
                explicit_request || device_aligned(Access::plane_damage(surface_)[plane_index].bounds(), Access::scale(surface_)).contains(painted[rectangle]);
            if (!whole) {
                continue;
            }
            const std::uint32_t start =
                Access::draw_cover_start(surface_, frame_.draw_order[plane_index], frame_.draw_hot[plane_index], static_cast<PaintPlane>(plane_index),
                                 painted[rectangle]);
            if (start == detail::no_draw_entry) {
                continue;
            }
            frame_.draw_first_plane[rectangle] = plane_index;
            frame_.draw_first_entry[rectangle] = start;
            break;
        }
        if (frame_.draw_first_plane[rectangle] == paint_plane_count) {
            Access::emit_backplane(surface_, direct, painted[rectangle], backplane, starts_clear);
        }
    }
    for (std::size_t plane_index = 0U; plane_index < paint_plane_count; ++plane_index) {
        const std::vector<detail::DrawEntry>& entries = frame_.draw_order[plane_index];
        frame_.draw_bounds.assign(count, Rect{});
        frame_.draw_starts.assign(count, static_cast<std::uint32_t>(entries.size()));
        for (std::size_t rectangle = 0U; rectangle < count; ++rectangle) {
            const std::size_t first = frame_.draw_first_plane[rectangle];
            if (first != paint_plane_count && plane_index < first) {
                continue;
            }
            frame_.draw_bounds[rectangle] = Access::plane_paint_bounds(surface_, plane_index, painted[rectangle], explicit_request);
            frame_.draw_starts[rectangle] = plane_index == first ? frame_.draw_first_entry[rectangle] : 0U;
        }
        if (planned) {
            Access::gather_plane(surface_, plane_index, frame_.draw_bounds, frame_.draw_starts, scanned, painted_controls);
        } else {
            Access::draw_entries(surface_, entries, frame_.draw_hot[plane_index], 0U, entries.size(), frame_.draw_bounds, frame_.draw_starts, scanned,
                         painted_controls);
        }
    }
    if (wash) {
        Access::emit_wash_end(surface_, direct);
    }
    // The AI-mode veil over the application's control surfaces, under the
    // overlays.
    if (with_sign) {
        Access::emit_veil(surface_, direct, painted);
    }
    if (!with_overlays) {
        return;
    }
    // The window's overlays after all application content, in opening
    // order, each plane by plane.
    for (const detail::DrawSegment& segment : frame_.overlay_draw_segments) {
        const std::size_t plane_index = paint_plane_index(segment.plane);
        frame_.draw_bounds.assign(count, Rect{});
        frame_.draw_starts.assign(count, segment.begin);
        for (std::size_t rectangle = 0U; rectangle < count; ++rectangle) {
            frame_.draw_bounds[rectangle] = Access::plane_paint_bounds(surface_, plane_index, painted[rectangle], explicit_request);
        }
        Access::draw_entries(surface_, frame_.overlay_draw_order, frame_.overlay_draw_hot, segment.begin, segment.end, frame_.draw_bounds, frame_.draw_starts,
                     scanned, painted_controls);
    }
}

bool detail::FrameSequence::begin_paint() {
    require_root_thread("paint");
    // Preparation itself can run paint callbacks. Leave the frame unopened
    // while hidden. Nested requests still go through the deferral path.
    if (Access::occluded(surface_) && !Access::routines_running(surface_)) {
        return false;
    }
    // A paint no take_damage began begins its own frame before it prepares:
    // opened later (in the pass), the frame would move what this
    // preparation's routines owed to the next frame back to this one, and
    // the pass's own preparation would run them again.
    Access::open_frame(surface_);
    // Prepared again first: marks may arrive between take_damage and paint
    // (macOS and Windows schedule the paint). What this run collects
    // outside the rectangles stays damage for the next frame. Inside the
    // window's paint frame, as take_damage prepares: the routines it runs
    // are this paint's, and a failure names the frame.
    prepare_frame_in_shadow_frame();
    return true;
}

stxlib::Optional<PaintReceipt> detail::FrameSequence::paint(Painter& painter,
                                          Rect requested_damage) {
    if (!begin_paint()) {
        return stxlib::Optional<PaintReceipt>::none();
    }
    // One rectangle: the request, or else the bounds of all damage.
    if (!requested_damage.empty()) {
        const stx::Array<Rect, 1> request{requested_damage};
        return paint_timed(painter, request, true);
    }
    DamageRegion aggregate;
    for (const DamageRegion& plane : Access::plane_damage(surface_)) {
        for (const Rect rect : plane.rectangles()) {
            aggregate.add(rect);
        }
    }
    const stx::Array<Rect, 1> bounds{aggregate.bounds()};
    return paint_timed(painter, bounds, false);
}

stxlib::Optional<PaintReceipt> detail::FrameSequence::paint(Painter& painter,
                                          std::span<const Rect> requested_damage) {
    if (!begin_paint()) {
        return stxlib::Optional<PaintReceipt>::none();
    }
    if (!requested_damage.empty()) {
        return paint_timed(painter, requested_damage, true);
    }
    std::vector<Rect> pending;
    for (const DamageRegion& plane : Access::plane_damage(surface_)) {
        const std::span<const Rect> rectangles = plane.rectangles();
        pending.insert(pending.end(), rectangles.begin(), rectangles.end());
    }
    return paint_timed(painter, pending, false);
}

// One paint tick, checked against the paint budget (paint_within_budget):
// a tick that took longer is a missed expectation, never a fault.
stxlib::Optional<PaintReceipt> detail::FrameSequence::paint_timed(Painter& painter, std::span<const Rect> rectangles,
                                                     bool explicit_request) {
    const FrameTime started = FrameClock::now();
    stxlib::Optional<PaintReceipt> receipt = paint_rectangles(painter, rectangles, explicit_request);
    // The live frames this paint drew from controls' paint, reported shown
    // when its receipt is presented (SurfaceRoot::notify_presented). A paint
    // with no receipt presents nothing of its own.
    std::vector<PaintedLiveFrame>& painted_live = Access::painted_live_frames(surface_);
    painted_live.clear();
    painter.take_painted_live_frames(painted_live);
    // With what the window's own framebuffers drew since (the backplane
    // replay, the band strips): this paint carries them to the screen.
    std::vector<PaintedLiveFrame>& offscreen_live = Access::offscreen_live_frames(surface_);
    painted_live.insert(painted_live.end(), offscreen_live.begin(), offscreen_live.end());
    offscreen_live.clear();
    if (receipt.present()) {
        Access::painted_live_revision(surface_) = (*receipt.value()).rendered_revision;
    } else {
        painted_live.clear();
    }
    const FrameInterval elapsed = FrameClock::now() - started;
    // With the preparation take_damage did for this frame (the routines').
    const std::uint64_t nanoseconds = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()) + frame_.prepared_nanoseconds;
    frame_.prepared_nanoseconds = 0U;
    const std::uint64_t budget = Access::metrics(surface_).expectation_thresholds().paint_budget_nanoseconds;
    if (nanoseconds > budget) {
        Access::metrics(surface_).record_expectation_miss(HousekeepingExpectation::paint_within_budget, budget, nanoseconds);
    }
    if (Access::blend_frame_pending(surface_)) {
        Access::blend_frame_pending(surface_) = false;
        Access::blend_last(surface_).paint_nanoseconds = nanoseconds;
        add_blend_frame(Access::blend_totals(surface_), Access::blend_last(surface_));
        ++Access::blend_frames(surface_);
        // GUI_FORMS_BLEND_STUDY_LOG, when set (blend_study.hpp).
        if ((*Access::root(surface_)).is_alive()) {
            append_blend_study_log((*Access::root(surface_)).stable_id().value(), Access::blend_frames(surface_), Access::blend_last(surface_));
        }
    }
    return receipt;
}

stxlib::Optional<PaintReceipt> detail::FrameSequence::paint_rectangles(
    Painter& painter, std::span<const Rect> rectangles, bool explicit_request) {
    if (Access::routines_running(surface_)) {
        // Refresh/Update/native paint recursion requests a later pass. It must
        // never re-enter application painting while the exclusive lease is held.
        ++frame_.reentrant_paint_requests_deferred;
        frame_.dirty_after_render = true;
        // Audit C6: the later pass paints what was asked, not the whole
        // window. A request for the pending damage leaves that damage
        // pending as it is; an explicit request adds its rectangles.
        // Asked while the engines describe (a routine's request in the
        // frame take_damage prepares): owed to the next frame, as a mark a
        // routine makes is (frame_.next_frame_damage), so that the frame being
        // prepared does not take it.
        if (explicit_request) {
            const Rect window_bounds{0.0, 0.0, Access::client_extent(surface_).width(), Access::client_extent(surface_).height()};
            for (const Rect requested : rectangles) {
                const Rect clipped = Rect::intersection(requested, window_bounds);
                if (clipped.empty()) {
                    continue;
                }
                if (Access::describing_now(surface_)) {
                    if (frame_.next_frame_damage.push_copy(clipped).failed()) {
                        throw std::bad_alloc();
                    }
                } else {
                    Access::add_damage_all_planes(surface_, clipped);
                }
            }
        }
        Access::request_paint_wake(surface_);
        return stxlib::Optional<PaintReceipt>::none();
    }
    if (Access::occluded(surface_)) {
        return stxlib::Optional<PaintReceipt>::none();
    }
    // The lease this paint starts, when it paints anything.
    ShadowFrameCall shadow_frame(ShadowFrameKind::paint_pass, (*Access::root(surface_)).stable_id().value(), std::string_view{},
                                 frame_.paint_leases_started + 1U);
    stxlib::Optional<PaintReceipt> receipt = paint_rectangles_in_frame(painter, rectangles, explicit_request);
    shadow_frame.returned();
    return receipt;
}

// The paint pass itself, inside paint_rectangles' frame.
stxlib::Optional<PaintReceipt> detail::FrameSequence::paint_rectangles_in_frame(Painter& painter, std::span<const Rect> rectangles,
                                                                   bool explicit_request) {
    // A paint no take_damage began begins its own frame (a host that only
    // paints): what was owed to it is owed now. paint opened it already;
    // this holds for any other caller of the pass.
    Access::open_frame(surface_);
    prepare_frame();

    if (!(*Access::root(surface_)).is_alive()) {
        return stxlib::Optional<PaintReceipt>::none();
    }

    const Rect window_bounds{0.0, 0.0, Access::client_extent(surface_).width(), Access::client_extent(surface_).height()};
    std::vector<Rect>& painted = frame_.painted_rectangles;
    merge_paint_rectangles(rectangles, window_bounds, Access::scale(surface_), painted);
    if (painted.empty()) {
        return stxlib::Optional<PaintReceipt>::none();
    }
    Rect paint_bounds = painted.front();
    double painted_area = 0.0;
    for (std::size_t index = 0; index < painted.size(); ++index) {
        paint_bounds = Rect::united(paint_bounds, painted[index]);
        painted_area += painted[index].area();
    }

    frame_.paint_checkpoints.clear();

    // A routine's touch while the frame was described is owed to the next
    // frame: this lease renders the revision before it, and starts dirty.
    const std::uint64_t lease_revision =
        frame_.routine_touched ? frame_.routine_touch_revision : frame_.content_revision;
    const std::uint64_t lease_epoch = frame_.surface_epoch;
    const std::uint64_t generation_before = Access::display_generation(surface_);
    ++frame_.paint_leases_started;
    Access::lease_settling_revision(surface_) = Access::settling_revision(surface_);
    // The pass begins, recording its checkpoints (audit C1).
    frame_.paint_phase = detail::paint_phase_begun(frame_.paint_phase, detail::PaintPhase::painting);
    frame_.dirty_after_render = frame_.routine_touched;
    // Presenting ends where the pass ends (and in abandon_paint); this
    // guard ends it on any other exit (set by the handover below).
    class PresentingEnd final {
    public:
        explicit PresentingEnd(detail::PaintPhase& phase) noexcept : phase_(phase) {}
        PresentingEnd(const PresentingEnd&) = delete;
        PresentingEnd& operator=(const PresentingEnd&) = delete;
        PresentingEnd(PresentingEnd&&) = delete;
        PresentingEnd& operator=(PresentingEnd&&) = delete;
        ~PresentingEnd() { phase_ = detail::paint_phase_unpresented(phase_); }

    private:
        detail::PaintPhase& phase_;
    };
    const PresentingEnd presenting_end(frame_.paint_phase);
    std::uint64_t visited_nodes = 0;
    std::uint64_t painted_controls = 0;
    std::uint64_t consumed_invalidations = 0;
    std::uint64_t chunks_rebuilt = 0;
    std::uint64_t chunks_reused = 0;
    std::uint64_t commands_replayed = 0;
    FrameDrawCounts drawn{};
    try {
        // An ordinary frame is built as one batch and handed to the host
        // painter in one call (D-3). A frame that takes the transaction
        // (frame_takes_transaction: the blend study) records into one
        // frame-wide recording, as at D-1: its batch is executed into the
        // recording, the window's own drawing straight into it between, and
        // the recording is replayed into the host painter after. Either way
        // Gather asks the host painter whether a live surface's newest frame
        // covers (live_surface_window_cover), for the pass's draw only.
        const bool transaction_frame = Access::frame_takes_transaction(surface_);
        struct HostPainterScope final {
            Painter*& slot;
            HostPainterScope(Painter*& held, Painter& host) noexcept : slot(held) { slot = &host; }
            HostPainterScope(const HostPainterScope&) = delete;
            HostPainterScope& operator=(const HostPainterScope&) = delete;
            HostPainterScope(HostPainterScope&&) = delete;
            HostPainterScope& operator=(HostPainterScope&&) = delete;
            ~HostPainterScope() { slot = nullptr; }
        };
        const HostPainterScope host_painter_scope(frame_.frame_host_painter, painter);
        std::optional<detail::RecordingPainter> candidate{};
        if (transaction_frame) {
            candidate.emplace(Access::text_metrics_provider(surface_), DeviceScale{surface_.scale()});
        }
        Painter* const direct = transaction_frame ? static_cast<Painter*>(&*candidate) : nullptr;
        frame_.frame_state_calls = 0U;
        Access::begin_frame_batch(surface_);
        drawn.through_transaction = transaction_frame;
        // A top-level retained surface owns an explicit backplane even when
        // its application root is a transparent layout container. Replaying
        // only children cannot erase pixels formerly occupied by an overlay
        // in the gaps between those children. Resolve the immutable Window
        // recipe in full-window coordinates, then clip it to each painted
        // rectangle so partial gradient repainting never shifts its authored
        // geometry.
        ControlVisualContext backplane_context;
        backplane_context.surface = Access::active(surface_)
            ? ControlSurfaceState::normal
            : ControlSurfaceState::deactivated;
        backplane_context.high_contrast = Access::presentation_settings(surface_).high_contrast;
        backplane_context.dark = Access::presentation_settings(surface_).colour_scheme == ColourScheme::dark;
        // Over a non-opaque grant, the theme's base for it (stage T5).
        const SurfaceMaterial backplane = Access::backplane_base(surface_, backplane_context);
        // A window granted a non-opaque backdrop (stage T5) starts each
        // painted rectangle clear: its backplane is drawn in a copy group,
        // which replaces the previous frame's pixels, transparent included,
        // instead of blending over them. An opaque window draws exactly as
        // before, so its presented bytes are unchanged.
        const bool starts_clear = Access::backdrop_grant(surface_).granted != WindowBackdrop::opaque;
        // Every chunk this frame paints is recorded first, nothing replayed
        // (recording is not rasterising), so that the covers below are
        // decided from this frame's recordings: explicit reports made while
        // recording and the automatic rule on the new commands (owner,
        // 2026-12-02). A control repainting every frame covers in that frame;
        // a cover its new recording no longer gives is simply none. A capture
        // at another scale records transient chunks as it paints instead.
        // The handover (stage C, 2.3): from its return to the end of this
        // frame no control code runs and no control memory is written.
        Access::settle_for_presenting(surface_);
        // The reference path records ahead what this pass will reach, so
        // that its covers are decided from this frame's chunks as the
        // retained path's are (the describe engine ran in prepare_frame).
        if (!detail::retained_presenting() && frame_.transient_recording_scale <= 0.0) {
            Access::record_ahead(surface_, painted, explicit_request, consumed_invalidations, chunks_rebuilt);
        }
        // The opaque cover hint (owner, 2026-10-28). Where a control's
        // current display chunk leaves a whole painted rectangle opaque in a
        // plane that paints all of it, the backplane and the earlier planes
        // lie beneath it there: that rectangle starts at that plane, its
        // `first_plane`, and paint_plane_count means none covers it. Only
        // an opaque window: a clear one starts each rectangle transparent.
        // Retained presenting draws the kept draw order (D-2); the reference
        // path (retained presenting off) walks the tree as the recording is
        // made, and so does a capture.
        if (detail::retained_presenting()) {
            draw_from_order(direct, painted, explicit_request, backplane, starts_clear, paint_bounds, visited_nodes,
                            painted_controls, true, true);
        } else {
            std::vector<std::size_t> first_plane(painted.size(), paint_plane_count);
            std::vector<Control::Ptr> cover_path;
            // The content wash of the MCP in-use sign: the application's planes
            // inside one group over what this frame paints; the overlays and
            // the band after it keep their colour.
            const bool wash = Access::emit_wash_begin(surface_, direct, paint_bounds);
            for (std::size_t index = 0; index < painted.size(); ++index) {
                if (!starts_clear) {
                    first_plane[index] = Access::covering_plane(surface_, painted[index], explicit_request, cover_path);
                }
                if (first_plane[index] == paint_plane_count) {
                    Access::emit_backplane(surface_, direct, painted[index], backplane, starts_clear);
                }
            }
            stx::Vector<Control::Ptr> overlay_roots;
            overlay_roots.reserve_or_throw(Access::overlays(surface_).size());
            for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : Access::overlays(surface_)) {
                overlay_roots.append_or_throw((*overlay).overlay());
            }
            // Complete the application root across every paint plane before any
            // overlay root. An overlay is one composited retained surface; interleaving
            // its backplane with later application planes lets ordinary content
            // paint over the overlay root, leaving visible only those of its pixels
            // that lie in the overlay paint plane.
            // Painted rectangles are disjoint, so each is a separate clip; a
            // chunk that touches several is replayed once per rectangle and
            // rebuilt at most once.
            for (std::size_t index = 0; index < paint_plane_count; ++index) {
                const PaintPlane plane = static_cast<PaintPlane>(index);
                for (std::size_t rectangle = 0; rectangle < painted.size(); ++rectangle) {
                    const std::size_t first = first_plane[rectangle];
                    if (first != paint_plane_count && index < first) {
                        continue;
                    }
                    if (index == first) {
                        // A callback since may have changed the cover: then
                        // what it skipped is painted first.
                        cover_path.clear();
                        if (!Access::find_paint_cover(surface_, Access::root(surface_), Access::parent_frame_of(surface_, *Access::root(surface_)), painted[rectangle], plane, cover_path)) {
                            Access::emit_backplane(surface_, direct, painted[rectangle], backplane, starts_clear);
                            for (std::size_t earlier = 0; earlier < index; ++earlier) {
                                Access::paint_plane_rectangle(surface_, earlier, painted[rectangle], explicit_request, cover_path,
                                                      visited_nodes, painted_controls, consumed_invalidations,
                                                      chunks_rebuilt, chunks_reused);
                            }
                        }
                    }
                    Access::paint_plane_rectangle(surface_, index, painted[rectangle], explicit_request, cover_path, visited_nodes,
                                          painted_controls, consumed_invalidations, chunks_rebuilt, chunks_reused);
                }
            }
            if (wash) {
                Access::emit_wash_end(surface_, direct);
            }
            // The AI-mode veil over the application's control surfaces, under
            // the overlays (a menu opened over a striped toolbar is clear).
            Access::emit_veil(surface_, direct, painted);
            // Window-owned overlay roots are composited after all application
            // content, in opening order and independently of consumer layout.
            for (const Control::Ptr& overlay : overlay_roots.view()) {
                if (!overlay || !(*overlay).is_alive() || !detail::ControlTreeAccess::indexed_by(*overlay, surface_.segment())) {
                    continue;
                }
                for (std::size_t index = 0; index < paint_plane_count; ++index) {
                    const PaintPlane plane = static_cast<PaintPlane>(index);
                    for (std::size_t rectangle = 0; rectangle < painted.size(); ++rectangle) {
                        const Rect plane_bounds =
                            Access::plane_paint_bounds(surface_, index, painted[rectangle], explicit_request);
                        if (plane_bounds.empty()) {
                            continue;
                        }
                        Access::paint_recursive(surface_, overlay, Access::parent_frame_of(surface_, *overlay), plane_bounds, plane, visited_nodes,
                                        painted_controls, consumed_invalidations, chunks_rebuilt, chunks_reused);
                    }
                }
            }
        }
        // The outer band over every plane, overlays included (owner,
        // 2026-11-08): what lies beneath it in the band shows only where
        // its colour lets it. Composed at present time instead (owner
        // ruling, 2026-12-04), the host draws it over its raster's copy.
        if (!Access::band_composed_at_present(surface_)) {
            Access::emit_band(surface_, direct, painted);
        }
        // The focus ring (gui-study item 26) is a splash on top of the
        // window (owner ruling, 2026-12-15): over every plane, overlay and
        // the band, clipped only by the window. Where the band is composed
        // at present time, the part of the ring over the band is composed
        // there too, after the band (SurfaceRoot::compose_band), and the
        // raster holds the rest. Its damage is the overlay plane's, so no
        // control under it, and not the band, repaints.
        Access::emit_focus_ring(surface_, direct, painted, true);
        if (transaction_frame) {
            // What the batch still holds, into the recording.
            Access::flush_frame_batch(surface_, *candidate);
            commands_replayed = frame_.frame_batch_commands;
            const std::shared_ptr<const detail::DisplayChunk> transaction =
                (*candidate).finish(Access::display_generation(surface_), PaintPlane::control, window_bounds);
            if (lease_epoch != frame_.surface_epoch || !(*Access::root(surface_)).is_alive()) {
                Access::end_frame_batch(surface_);
                Access::abandon_paint(surface_, generation_before);
                return stxlib::Optional<PaintReceipt>::none();
            }
            // The frame's recording is replayed into the terminal painter as
            // recorded: what a live surface's cover hid the batch already
            // left out (draw_cover_start).
            static_cast<void>(detail::replay_display_chunk(*transaction, painter));
            // What reached the host painter: the transaction's commands and
            // its state calls among them.
            drawn.commands = (*transaction).commands().size();
            drawn.state_calls = (*transaction).state_commands();
            // The blend study (blend_study.hpp) walks the same commands.
            if (surface_.blend_study_mode() != BlendStudyMode::off) {
                Access::count_blend_frame(surface_, *transaction, painter, painted, window_bounds);
            }
        } else {
            // The whole frame in one call: the chunks' commands, and the
            // state calls around the items and in the chunks.
            Access::flush_frame_batch(surface_, painter);
            commands_replayed = frame_.frame_batch_commands;
            drawn.commands = commands_replayed;
            drawn.state_calls = frame_.frame_state_calls;
        }
        drawn.items = frame_.frame_batch_items;
        drawn.batch_bytes = frame_.frame_batch_items * sizeof(FrameBatchItem);
        Access::end_frame_batch(surface_);
        // A backend painter may enter a native callback while replaying. A
        // resize, scale transition, or owner retirement at that boundary
        // invalidates the candidate even though every draw command returned.
        // The host receives no receipt and therefore cannot publish it.
        if (lease_epoch != frame_.surface_epoch || !(*Access::root(surface_)).is_alive()) {
            Access::abandon_paint(surface_, generation_before);
            return stxlib::Optional<PaintReceipt>::none();
        }
    } catch (...) {
        Access::end_frame_batch(surface_);
        Access::abandon_paint(surface_, generation_before);
        throw;
    }

    // The pass is complete: the checkpoints release their controls.
    frame_.recorded_ahead.clear();
    frame_.paint_checkpoints.clear();
    // The pass ends, and presenting with it: the bookkeeping and the
    // deferred image fills below are neither (stage C, 2.3).
    frame_.paint_phase = detail::PaintPhase::idle;
    // The frame ends: what a routine owed to the next one stays owed to it
    // until that frame begins (take_damage, or a paint with no frame open),
    // so a capture between frames does not describe it.
    frame_.frame_open = false;
    if (Access::invalidation_overlay(surface_) != nullptr || SurfaceRoot::invalidation_traced()) {
        Access::attribute_painted_damage(surface_, painted);
    }
    ++frame_.paint_leases_completed;
    // The settling work asked for before the pass is drawn; work asked for
    // during it keeps the window wanting a frame.
    if (Access::lease_settling_revision(surface_) > Access::painted_settling_revision(surface_)) {
        Access::painted_settling_revision(surface_) = Access::lease_settling_revision(surface_);
    }
    frame_.rendered_revision = lease_revision;
    frame_.damage_awaiting_paint = false;

    // Damage that arrived while callbacks were running belongs to the next
    // revision. Never consume it as though it were part of this lease. A
    // plane's damage is consumed only when a painted rectangle covers each
    // of its pending rectangles.
    const bool changed_while_rendering =
        frame_.dirty_after_render || frame_.content_revision != lease_revision;
    if (!changed_while_rendering) {
        for (std::size_t index = 0; index < paint_plane_count; ++index) {
            const std::span<const Rect> pending = Access::plane_damage(surface_)[index].rectangles();
            bool covered = true;
            for (std::size_t rectangle = 0; rectangle < pending.size(); ++rectangle) {
                const Rect visible = Rect::intersection(pending[rectangle], window_bounds);
                if (!visible.empty() && !covered_by(visible, painted)) {
                    covered = false;
                }
            }
            if (covered) {
                record_plane_damage(Access::metrics(surface_), index, Access::plane_damage(surface_)[index]);
                Access::plane_damage(surface_)[index].clear();
            }
        }
    }

    // What the engines recorded for this frame, and what the draw reused
    // (retained presenting; the reference path counted its own as it
    // recorded).
    chunks_rebuilt += frame_.engine_chunks_rebuilt;
    consumed_invalidations += frame_.engine_invalidations_consumed;
    chunks_reused += frame_.frame_chunks_reused;
    frame_.engine_chunks_rebuilt = 0U;
    frame_.engine_invalidations_consumed = 0U;
    frame_.frame_chunks_reused = 0U;
    drawn.controls_scanned = visited_nodes;
    drawn.chunks_replayed = painted_controls;
    drawn.entries_rewritten = frame_.draw_entries_rewritten;
    frame_.draw_entries_rewritten = 0U;
    drawn.through_plan = frame_.frame_planned;
    if (frame_.frame_planned) {
        drawn.items_by_kind = frame_.frame_kinds;
        if (frame_.frame_plan) {
            for (const detail::FramePlanList& list : (*frame_.frame_plan).lists) {
                drawn.plan_items += list.items().size();
                drawn.dropped_calls += list.dropped_calls();
            }
        }
        drawn.plan_items_placed = frame_.frame_plan_placed;
        drawn.gather_touched = frame_.frame_gather_touched;
        drawn.gathered_items = frame_.frame_gathered;
        // legacy_items, legacy_commands, whole_items and whole_commands
        // stay zero: no item replays a range of commands, and no picture
        // is replayed whole.
        drawn.runs = frame_.frame_generated.runs;
        drawn.hidden_items = frame_.frame_hidden;
        drawn.hidden_area = frame_.frame_hidden_area;
        drawn.levels = frame_.frame_levels;
        drawn.runs_to_workers = frame_.frame_generated.runs_to_workers;
        drawn.dropped_items = frame_.frame_generated.dropped;
    }
    // The routes are counted on every frame, the transaction's too (its
    // batch draws into the recording through the same default).
    drawn.kernel_items = frame_.frame_generated.kernel_items;
    drawn.by_call_items = frame_.frame_generated.by_call_items;
    drawn.by_call_commands = frame_.frame_generated.by_call_commands;
    drawn.window_chunk_commands = frame_.frame_generated.window_chunk_commands;
    drawn.chunks_prepared = frame_.frame_chunks_prepared;
    drawn.prepare_nanoseconds = frame_.frame_prepare_nanoseconds;
    frame_.frame_chunks_prepared = 0U;
    frame_.frame_prepare_nanoseconds = 0U;
    frame_.frame_plan_placed = 0U;
    frame_.frame_draw = drawn;
    const bool full_window = painted_area >= window_bounds.area();
    Access::metrics(surface_).record_paint(visited_nodes, painted_controls, consumed_invalidations,
                          chunks_rebuilt, chunks_reused, commands_replayed,
                          painted_area, paint_bounds.area(),
                          static_cast<std::uint64_t>(painted.size()), full_window);
    Access::update_display_cache_metrics(surface_);

    // Fills an image atlas deferred during the pass: written now that the
    // pass is over, their damage requests the next frame (never throws).
    Access::apply_deferred_image_fills(surface_);
    Access::schedule_deferred_input_drain(surface_);
    const PaintReceipt receipt{lease_revision, lease_epoch};
    const stxlib::Optional<PaintReceipt> result = stxlib::Optional<PaintReceipt>::of(receipt);
    return result;
}

void detail::FrameSequence::settle_capture_for_presenting(const std::span<const Control::Ptr> roots, const bool with_veil) {
    Access::settle_dirty(surface_);
    describe_for_capture(roots);
    if (with_veil) {
        Access::gather_model_veil_if_due(surface_);
    }
    if (frame_.transient_recording_scale > 0.0 || !detail::retained_presenting()) {
        return;
    }
    if (detail::published_checking()) {
        Access::check_presenting_validity(surface_);
    }
    frame_.paint_phase = detail::paint_phase_presented(frame_.paint_phase);
}

void detail::FrameSequence::prepare_frame_in_shadow_frame() {
    // The routines run here (E-3): inside the window's paint frame, as they
    // ran inside paint before, so that a failure names the frame (the lease
    // the paint that follows will start).
    const std::string_view subject = Access::root(surface_) ? (*Access::root(surface_)).stable_id().value() : std::string_view{};
    ShadowFrameCall shadow_frame(ShadowFrameKind::paint_pass, subject, std::string_view{}, frame_.paint_leases_started + 1U);
    const FrameTime started = FrameClock::now();
    prepare_frame();
    // The frame's preparation is part of the paint tick the budget measures
    // (paint_timed): the routines run here.
    const FrameInterval elapsed = FrameClock::now() - started;
    frame_.prepared_nanoseconds += static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
    shadow_frame.returned();
}

DamageRegion detail::FrameSequence::take_damage() {
    require_root_thread("damage mutation");
    // Hosts request damage before entering their native paint transaction
    // and fix the frame from it: a new frame begins (what was owed to it is
    // owed now) and is prepared (settle, resolve, layout, describe, collect;
    // E-3), so the region is exact and complete.
    Access::advance_frame_bits(surface_);
    if (!frame_.frame_open) {
        frame_.frame_generation_floor = Access::display_generation(surface_);
    }
    frame_.frame_open = true;
    prepare_frame_in_shadow_frame();
    DamageRegion result;
    std::size_t plane_index = 0U;
    for (DamageRegion& plane : Access::plane_damage(surface_)) {
        record_plane_damage(Access::metrics(surface_), plane_index, plane);
        Access::note_draw_damage(surface_, plane_index, plane);
        ++plane_index;
        for (const Rect rect : plane.rectangles()) {
            result.add(rect);
        }
        plane = {};
    }
    Access::acknowledge_paint_wake_if_damage_drained(surface_);
    // Nothing to paint: the frame ends here, and the fills its routines
    // deferred are written (their marks are the next frame's). Damage taken
    // is the host's to paint now: its revision is presented by the receipt
    // of that paint, never here (the planes are drained, so nothing would
    // look owed, and the host's receipt would then be refused as old).
    if (result.empty()) {
        Access::apply_frame_end_fills(surface_);
        Access::present_unchanged_revision(surface_);
    } else {
        frame_.damage_awaiting_paint = true;
    }
    return result;
}

DamageRegion detail::FrameSequence::take_damage(PaintPlane plane) {
    require_root_thread("plane damage mutation");
    if (!is_valid_paint_plane(plane)) {
        throw std::invalid_argument("invalid paint plane");
    }
    Access::advance_frame_bits(surface_);
    if (!frame_.frame_open) {
        frame_.frame_generation_floor = Access::display_generation(surface_);
    }
    frame_.frame_open = true;
    prepare_frame_in_shadow_frame();
    const std::size_t index = paint_plane_index(plane);
    DamageRegion result = std::move(Access::plane_damage(surface_)[index]);
    Access::plane_damage(surface_)[index] = {};
    record_plane_damage(Access::metrics(surface_), index, result);
    Access::note_draw_damage(surface_, index, result);
    Access::acknowledge_paint_wake_if_damage_drained(surface_);
    // As take_damage(): damage taken is presented by its paint's receipt.
    if (result.empty()) {
        Access::present_unchanged_revision(surface_);
    } else {
        frame_.damage_awaiting_paint = true;
    }
    return result;
}

void detail::FrameSequence::prepare_frame() {
    if (Access::frame_phases(surface_).within(detail::FramePhase::preparing) || Access::routines_running(surface_) || Access::presenting_now(surface_)) {
        return;
    }
    const detail::FramePhaseScope preparing(Access::frame_phases(surface_), detail::FramePhase::preparing);
    frame_.frame_described = 0U;
    frame_.frame_presented = 0U;
    frame_.frame_visited = 0U;
    // The settle's and the recording's times (MetricsSnapshot::
    // settle_nanoseconds, record_nanoseconds): the settle's end read is the
    // recording's start.
    const FrameTime settling = FrameClock::now();
    // The settle runs an owed presentation's consequences once, before the
    // marks they make are settled; a handler that closed the window ends the
    // frame.
    if (!Access::settle_presentation_effects(surface_)) {
        return;
    }
    Access::settle_dirty(surface_);
    run_resolve_engine();
    Access::ensure_layout(surface_, true);
    if (!Access::root(surface_) || !(*Access::root(surface_)).is_alive()) {
        Access::metrics(surface_).record_frame_phases(elapsed_nanoseconds(settling, FrameClock::now()), 0U);
        return;
    }
    // The focus ring follows focus at the settle, from the layout just
    // committed (gui-study item 26): its damage is the overlay plane's.
    Access::refresh_focus_ring(surface_);
    const FrameTime settled = FrameClock::now();
    // With retained presenting off the walks record as they paint (the
    // reference path): the settle placed the damage, and the window's
    // backplane image is made between the backplane plane's recording and
    // the rest (record_ahead).
    if (!detail::retained_presenting()) {
        Access::metrics(surface_).record_frame_phases(elapsed_nanoseconds(settling, settled), 0U);
        return;
    }
    // The kept draw order after layout and before describe (D-2).
    Access::refresh_draw_order(surface_);
    // Paint first, then display, never a partial frame (owner, 2026-12-05).
    // The window's backplane image is made of its material and the
    // backplane plane's chunks alone (make_window_backplane): those are
    // described and presented first, the image made from them, and only
    // then is anything that reads it described, once.
    run_describe_engine(EnginePlanes::backplane);
    run_present_engine(EnginePlanes::backplane);
    Access::make_window_backplane(surface_, DeviceScale{Access::scale(surface_)});
    // Glass over a backplane those descriptions changed shows the change in
    // this frame (E9-B): presented from its specification below, or
    // described there when it owes that anyway.
    present_backplane_readers();
    run_describe_engine(EnginePlanes::rest);
    run_present_engine(EnginePlanes::rest);
    // A reader described here for the first time found no image (the
    // image is made only while some part reads it): the settle makes it
    // now, and the readers are presented again over it, in this frame.
    if (Access::backplane_wanted(surface_)) {
        Access::make_window_backplane(surface_, DeviceScale{Access::scale(surface_)});
        present_backplane_readers();
        run_present_engine(EnginePlanes::rest);
    }
    // Readers a routine's mark of the backplane plane damaged while the
    // rest was described: presented at the next frame, after its image.
    present_backplane_readers();
    // The settle of the window's plan: every chunk the engines replaced
    // noted its entry as it was written (note_display_chunk_change), a
    // rebuilt draw order marked the plan whole; placed once, here, from
    // the chunks the controls now hold, so that Gather only selects.
    refresh_frame_plan();
    Access::metrics(surface_).record_frame_phases(elapsed_nanoseconds(settling, settled),
                                                  elapsed_nanoseconds(settled, FrameClock::now()));
    // The input that arrived while the routines ran. An image atlas's fills
    // they deferred wait for the frame's end (the paint pass's, or
    // take_damage's when it leaves nothing to paint): written now, their
    // pixels would reach this frame's draw through the chunks already
    // described, which show the slot's old content.
    Access::schedule_deferred_input_drain(surface_);
}

detail::FrameSequence::FrameSequence(SurfaceRoot& surface) noexcept
    : surface_(surface), frame_(SurfaceFrameAccess::frame(surface)) {
    ++frame_.resolution_writing;
}

detail::FrameSequence::~FrameSequence() {
    --frame_.resolution_writing;
}

void detail::FrameSequence::run_resolve_engine() {
    if (!Access::segment(surface_).frame_bits_pending(detail::tracker::FrameBit::resolve_owed)) {
        return;
    }
    frame_.engine_indices.clear();
    static_cast<void>(Access::segment(surface_).take_frame_bits(detail::tracker::FrameBit::resolve_owed, frame_.engine_indices));
    for (const std::uint32_t index : frame_.engine_indices) {
        detail::tracker::Record* const record = Access::segment(surface_).record_at_index(index);
        if (record == nullptr) {
            continue;
        }
        product::make_current(detail::ControlTreeAccess::control_of(*record));
    }
    frame_.engine_indices.clear();
}

namespace {

// Whether an engine run takes `control`: the backplane run (`backplane_run`)
// takes the controls placed in the backplane plane, the other run the rest.
bool engine_run_takes(const Control& control, const bool backplane_run) noexcept {
    const bool backplane = detail::ControlTreeAccess::placed_plane(control) == PaintPlane::backplane;
    return backplane == backplane_run;
}

} // namespace

void detail::FrameSequence::run_describe_engine(const EnginePlanes planes) {
    if (!Access::segment(surface_).frame_bits_pending(detail::tracker::FrameBit::describe_owed)) {
        return;
    }
    // One snapshot per frame: a mark a routine makes sets the bit again for
    // the next frame.
    frame_.engine_indices.clear();
    static_cast<void>(Access::segment(surface_).take_frame_bits(detail::tracker::FrameBit::describe_owed, frame_.engine_indices));
    const detail::FramePhaseScope describing(Access::frame_phases(surface_), detail::FramePhase::describing);
    std::size_t position = 0U;
    // A routine that throws: the controls after it still owe theirs.
    SnapshotUnwind unwind(surface_, position);
    for (; position < frame_.engine_indices.size(); ++position) {
        // A set bit is a live slot: a release clears its bits. A slot an
        // earlier routine released is empty now; one reused since belongs
        // to a control attached in this loop, which owes its description
        // too.
        detail::tracker::Record* const record = Access::segment(surface_).record_at_index(frame_.engine_indices[position]);
        if (record == nullptr) {
            continue;
        }
        Control& control = detail::ControlTreeAccess::control_of(*record);
        const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(control);
        // Another run's control keeps its bit for that run.
        if (!engine_run_takes(control, planes == EnginePlanes::backplane)) {
            Access::segment(surface_).set_frame_bit(slot, detail::tracker::FrameBit::describe_owed);
            continue;
        }
        ++frame_.frame_visited;
        // Before the routines, the shown test alone (decision 4); a control
        // being initialized keeps its last description until end_init.
        if (!Access::shown_for_describe(surface_, control) || detail::ControlTreeAccess::initializing(control)) {
            Access::segment(surface_).set_frame_bit(slot, detail::tracker::FrameBit::describe_deferred);
            continue;
        }
        // Held for the routines (audit M2): a routine that releases its own
        // control (detaches it, drops the program's last reference) leaves
        // the control alive until its description is placed.
        const Control::Ptr held = control.weak_from_this().lock();
        if (held == nullptr) {
            continue;
        }
        static_cast<void>(describe_control(*held, slot, true));
        ++frame_.frame_described;
    }
    unwind.dismiss();
    frame_.engine_indices.clear();
    // The recorders keep no chunk of the frame past it (inherit_caches).
    Access::engine_recorders(surface_).specifying.reset(nullptr, DeviceScale{});
}

bool detail::FrameSequence::describe_control(Control& control, const detail::tracker::Slot slot, const bool invalidated) {
    const std::shared_ptr<const detail::DisplayChunk> previous = detail::ControlTreeAccess::root_display_chunk(control);
    const Rect arranged = control.committed_arranged_bounds();
    const Rect logical{0.0, 0.0, arranged.width, arranged.height};
    const double frame_scale = detail::ControlTreeAccess::root_frame_scale(control);
    const PaintPlane plane = detail::ControlTreeAccess::placed_plane(control);
    std::uint64_t consumed = 0U;
    std::uint64_t rebuilt = 0U;
    bool specified = false;
    ExplicitRegions explicit_regions{};
    {
        // A routine that throws leaves the control's old description, its
        // paint bit and its describe_owed bit (decision 7): the run cleared
        // both before the routines.
        DescribeUnwind unwind(surface_, control, slot, previous);
        specified = Access::specify_display_chunk(surface_, control, frame_scale, plane, logical, invalidated, consumed, rebuilt,
                                          explicit_regions);
        unwind.dismiss();
    }
    frame_.engine_chunks_rebuilt += rebuilt;
    frame_.engine_invalidations_consumed += consumed;
    if (!specified) {
        return false;
    }
    // Its paint bit is clear (or set again by its routine): its subtree
    // flags and its ancestors' follow (Control::subtree_dirty), as the
    // paint walk kept them before the engines.
    Access::refresh_ancestor_summaries(surface_, control);
    const detail::DisplayChunk* const current = detail::ControlTreeAccess::root_display_chunk(control).get();
    // A prepared text already stale when described is owed a new
    // description (the next frame's) instead of failing while drawing; a
    // second stale description in a row fails fast under checking, and is
    // otherwise counted and not owed again until the control is next
    // marked, so that the frame loop ends.
    detail::tracker::SpecifiedParts* const specification =
        detail::tracker::specified_parts_of(detail::ControlTreeAccess::record(control));
    const bool stale = current != nullptr && detail::display_chunk_prepared_text_stale(*current);
    if (specification != nullptr) {
        const bool stale_before = (*specification).prepared_text_stale();
        (*specification).note_prepared_text_stale(stale);
        if (stale && stale_before) {
            if (detail::published_checking()) {
                std::string message = "published checking: control '";
                message += control.stable_id().value();
                message += "' described a stale prepared text twice in a row";
                detail::fail_fast("surface_root.prepared_text", message);
            }
            ++frame_.frame_stale_texts;
        } else if (stale) {
            Access::note_describe_owed(surface_, control);
        }
    } else if (stale) {
        Access::note_describe_owed(surface_, control);
    }
    if (explicit_regions.localized || explicit_regions.scroll_copied || explicit_regions.resized) {
        // The rectangles the caller stated (or the copy's bands) are on the
        // repaint list already. Under published checking the claim is
        // verified: outside the localized rectangles the two chunks draw
        // the same.
        // A frame that also scroll-copied the control changed it outside
        // the rectangles by the copy (its bands are damaged): not checked.
        if (explicit_regions.localized && !explicit_regions.scroll_copied && detail::published_checking() &&
            previous != nullptr && current != nullptr) {
            check_localized_claim(control, *previous, *current, explicit_regions.area);
        }
        return true;
    }
    Access::collect_region(surface_, control, previous.get(), current, false);
    return true;
}

void detail::FrameSequence::check_localized_claim(const Control& control, const detail::DisplayChunk& previous,
                                        const detail::DisplayChunk& current, const Rect area) {
    detail::RecordingPainter& measurer = Access::engine_recorders(surface_).presenting;
    measurer.reset(Access::text_metrics_provider(surface_), DeviceScale{surface_.scale()});
    std::vector<detail::DisplayExtentLevel> levels{};
    std::vector<detail::PlacedCommand> before{};
    std::vector<detail::PlacedCommand> after{};
    // The area the chunk can show: its bounds grown by the control's visual
    // outsets (what is drawn past them is clipped away).
    const Rect bounds = current.logical_bounds();
    const Insets outsets = detail::ControlTreeAccess::effective_visual_outsets(control);
    const Rect visible{bounds.x - outsets.left, bounds.y - outsets.top, bounds.width + outsets.left + outsets.right,
                       bounds.height + outsets.top + outsets.bottom};
    const bool same =
        detail::same_outside(previous.commands(), current.commands(), area, visible, measurer, levels, before, after);
    measurer.reset(nullptr, DeviceScale{});
    if (same) {
        return;
    }
    // The message names what the next build needs to find the writer: the
    // control, the mark's area, the phase the check ran in against the one
    // the claim expects (describing), and the first command that differs
    // outside the area.
    std::string message = "published checking: control '";
    message += control.stable_id().value();
    message += "' changed outside the rectangles its invalidate(Rect) named; mark ";
    append_rect_text(message, area);
    detail::FramePhase phase{};
    message += "; phase ";
    message += Access::frame_phases(surface_).innermost(phase) ? detail::frame_phase_name(phase) : "none";
    message += " (depth ";
    append_number_text(message, stxlib::text::to_text(Access::frame_phases(surface_).depth()));
    message += "), expected describing; outside: ";
    append_number_text(message, stxlib::text::to_text(before.size()));
    message += " commands before, ";
    append_number_text(message, stxlib::text::to_text(after.size()));
    message += " after";
    const std::size_t shared = std::min(before.size(), after.size());
    std::size_t at = 0U;
    while (at < shared && before[at].bounded == after[at].bounded && before[at].placed == after[at].placed &&
           previous.commands()[before[at].index].operation == current.commands()[after[at].index].operation) {
        ++at;
    }
    if (at < before.size()) {
        message += "; first differing before: #";
        message += std::to_string(before[at].index);
        message += " op ";
        message += std::to_string(static_cast<std::uint32_t>(previous.commands()[before[at].index].operation));
        message += " at ";
        append_rect_text(message, before[at].placed);
    }
    if (at < after.size()) {
        message += "; after: #";
        message += std::to_string(after[at].index);
        message += " op ";
        message += std::to_string(static_cast<std::uint32_t>(current.commands()[after[at].index].operation));
        message += " at ";
        append_rect_text(message, after[at].placed);
    }
    if (at == shared && before.size() == after.size()) {
        message += "; same places and operations: an argument or payload differs";
        // The first command changed in place, and in what.
        for (std::size_t position = 0U; position < shared; ++position) {
            const std::string_view field = detail::display_command_difference(
                previous.commands()[before[position].index], current.commands()[after[position].index]);
            if (field.empty()) {
                continue;
            }
            message += "; first: #";
            message += std::to_string(after[position].index);
            message += " op ";
            message += std::to_string(static_cast<std::uint32_t>(current.commands()[after[position].index].operation));
            message += " at ";
            append_rect_text(message, after[position].placed);
            message += ", its ";
            message += field;
            break;
        }
    }
    detail::fail_fast("surface_root.localized_mark", message);
}

void detail::FrameSequence::clear_presentation_requests() noexcept {
    Access::segment(surface_).clear_frame_bits(detail::tracker::FrameBit::present_explicit);
    Access::segment(surface_).clear_frame_bits(detail::tracker::FrameBit::present_whole);
    Access::segment(surface_).clear_frame_bits(detail::tracker::FrameBit::present_variant);
}

void detail::FrameSequence::run_present_engine(const EnginePlanes planes) {
    if (!Access::segment(surface_).frame_bits_pending(detail::tracker::FrameBit::present_owed)) {
        if (planes == EnginePlanes::rest) {
            clear_presentation_requests();
        }
        return;
    }
    frame_.engine_indices.clear();
    static_cast<void>(Access::segment(surface_).take_frame_bits(detail::tracker::FrameBit::present_owed, frame_.engine_indices));
    const detail::FramePhaseScope describing(Access::frame_phases(surface_), detail::FramePhase::describing);
    for (const std::uint32_t index : frame_.engine_indices) {
        detail::tracker::Record* const record = Access::segment(surface_).record_at_index(index);
        if (record == nullptr) {
            continue;
        }
        Control& control = detail::ControlTreeAccess::control_of(*record);
        const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(control);
        // Another run's control keeps its bit for that run, as in the
        // describe engine: a backplane reader presented in the backplane
        // run would bake before the window's image is made, find none lent
        // (engine_backplane), and keep that raster under the generation's key.
        if (!engine_run_takes(control, planes == EnginePlanes::backplane)) {
            Access::segment(surface_).set_frame_bit(slot, detail::tracker::FrameBit::present_owed);
            continue;
        }
        // Not shown: its presentation is deferred as a description
        // (describe_deferred), given back when a shown bit clears; its old
        // chunk is never shown again unchanged. Described again this frame,
        // or owing that: its description wins over a variant made current
        // before layout.
        if (!Access::shown_for_describe(surface_, control)) {
            Access::segment(surface_).set_frame_bit(slot, detail::tracker::FrameBit::describe_deferred);
            continue;
        }
        if (Access::segment(surface_).frame_bit(slot, detail::tracker::FrameBit::describe_owed) ||
            Access::segment(surface_).frame_bit(slot, detail::tracker::FrameBit::describe_deferred) ||
            has_dirty(detail::ControlTreeAccess::root_dirty(control), Dirty::paint)) {
            continue;
        }
        const std::shared_ptr<const detail::DisplayChunk> previous = detail::ControlTreeAccess::root_display_chunk(control);
        const Rect arranged = control.committed_arranged_bounds();
        const Rect logical{0.0, 0.0, arranged.width, arranged.height};
        std::uint64_t rebuilt = 0U;
        const bool presented = Access::present_again(surface_, control, detail::ControlTreeAccess::root_frame_scale(control),
                                             detail::ControlTreeAccess::placed_plane(control), logical, rebuilt);
        if (!presented) {
            // Nothing to present from any more: described at the next frame.
            detail::ControlTreeAccess::root_dirty(control) |= Dirty::paint;
            Access::segment(surface_).set_frame_bit(slot, detail::tracker::FrameBit::describe_owed);
            Access::touch_paint(surface_);
            continue;
        }
        ++frame_.frame_presented;
        frame_.engine_chunks_rebuilt += rebuilt;
        // Asked for with explicit regions only (engine parts' extents,
        // placed at the settle): nothing more. A remembered variant made
        // current collects only where its chunk draws differently from the
        // shown one (draws_same_as compares raster digests and image
        // revisions). Else the region is collected whether or not the
        // commands compare equal: an engine part may draw new pixels under
        // the same raster.
        const bool variant = Access::segment(surface_).frame_bit(slot, detail::tracker::FrameBit::present_variant);
        const bool whole = Access::segment(surface_).frame_bit(slot, detail::tracker::FrameBit::present_whole);
        const bool explicit_only =
            !variant && Access::segment(surface_).frame_bit(slot, detail::tracker::FrameBit::present_explicit);
        if (!explicit_only) {
            const bool always = !(variant && !whole);
            Access::collect_region(surface_, control, previous.get(), detail::ControlTreeAccess::root_display_chunk(control).get(),
                           always);
        }
    }
    if (planes == EnginePlanes::rest) {
        clear_presentation_requests();
    }
    frame_.engine_indices.clear();
    Access::engine_recorders(surface_).presenting.reset(nullptr, DeviceScale{});
}

void detail::FrameSequence::describe_for_capture(const std::span<const Control::Ptr> roots) {
    if (!detail::retained_presenting() || frame_.transient_recording_scale > 0.0) {
        return;
    }
    // First the controls the capture shows that owe a description, by slot
    // (no routine runs while the tree is walked); then each is described.
    frame_.engine_indices.clear();
    for (const Control::Ptr& subtree : roots) {
        if (!subtree || !(*subtree).is_alive() || !detail::ControlTreeAccess::indexed_by(*subtree, Access::segment(surface_))) {
            continue;
        }
        detail::SubtreeWalk walk(*subtree);
        for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
            if (!detail::ControlTreeAccess::indexed_by(*current, Access::segment(surface_)) || Access::hidden_now(surface_, *current)) {
                walk.skip_children();
                continue;
            }
            const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(*current);
            const std::shared_ptr<const detail::DisplayChunk>& chunk = detail::ControlTreeAccess::root_display_chunk(*current);
            const Rect arranged = (*current).committed_arranged_bounds();
            const Rect logical{0.0, 0.0, arranged.width, arranged.height};
            // Shown is forced for what the capture shows: a deferred
            // description is owed here too.
            const bool owed = Access::segment(surface_).frame_bit(slot, detail::tracker::FrameBit::describe_owed) ||
                              Access::segment(surface_).frame_bit(slot, detail::tracker::FrameBit::describe_deferred) || !chunk ||
                              !((*chunk).logical_bounds() == logical) ||
                              !(detail::ControlTreeAccess::root_recorded_frame_scale(*current) ==
                                detail::ControlTreeAccess::root_frame_scale(*current));
            if (!owed || detail::ControlTreeAccess::initializing(*current)) {
                continue;
            }
            frame_.engine_indices.push_back(slot.index);
        }
    }
    const detail::FramePhaseScope describing(Access::frame_phases(surface_), detail::FramePhase::describing);
    // A capture's descriptions are not the window's paint pass's: its
    // counters stand as they were (frame_.engine_chunks_rebuilt).
    const std::uint64_t rebuilt_before = frame_.engine_chunks_rebuilt;
    const std::uint64_t consumed_before = frame_.engine_invalidations_consumed;
    for (const std::uint32_t index : frame_.engine_indices) {
        detail::tracker::Record* const record = Access::segment(surface_).record_at_index(index);
        if (record == nullptr) {
            continue;
        }
        Control& control = detail::ControlTreeAccess::control_of(*record);
        const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(control);
        Access::segment(surface_).reset_frame_bit(slot, detail::tracker::FrameBit::describe_deferred);
        // Held for the routines, as in the describe engine (audit M2).
        const Control::Ptr held = control.weak_from_this().lock();
        if (held == nullptr) {
            continue;
        }
        static_cast<void>(describe_control(*held, slot, false));
    }
    frame_.engine_chunks_rebuilt = rebuilt_before;
    frame_.engine_invalidations_consumed = consumed_before;
    frame_.engine_indices.clear();
    Access::engine_recorders(surface_).specifying.reset(nullptr, DeviceScale{});
}

void detail::FrameSequence::present_backplane_readers() {
    if (Access::backplane_readers_owed(surface_).empty()) {
        return;
    }
    std::vector<std::size_t> owed{};
    owed.swap(Access::backplane_readers_owed(surface_));
    EngineDamage damaged{};
    for (const std::size_t slot : owed) {
        const EnginePartRecord* const record = Access::engine_parts(surface_).record_in_slot(slot);
        if (record == nullptr || !(*record).reads_backplane) {
            continue;
        }
        static_cast<void>(Access::damage_engine_part(surface_, *record, damaged));
    }
    if (damaged.parts > 0U) {
        Access::metrics(surface_).record_engine_input_damage(damaged.parts, damaged.area);
    }
}

void detail::FrameSequence::refresh_frame_plan() {
    if (!frame_.frame_plan) {
        std::unique_ptr<detail::FramePlan> made = std::make_unique<detail::FramePlan>();
        frame_.frame_plan.reset(made.release());
    }
    detail::FramePlan& plan = *frame_.frame_plan;
    if (plan.scale != Access::scale(surface_)) {
        plan.whole = true;
    }
    if (plan.whole) {
        for (std::size_t list = 0U; list < paint_plane_count; ++list) {
            Access::plan_pictures_of(surface_, list, 0U, frame_.draw_order[list].size(), plan.pictures);
            plan.lists[list].rebuild(plan.pictures, static_cast<PaintPlane>(list));
        }
        plan.whole = false;
        plan.scale = Access::scale(surface_);
    } else {
        // Each range noted since (a picture recorded again, a subtree
        // rewritten), in the order noted; overlapping ranges place twice.
        for (const detail::PlanRange& range : plan.ranges) {
            const std::size_t list = range.plane;
            detail::FramePlanList& lists = plan.lists[list];
            Access::plan_pictures_of(surface_, list, range.begin, range.end, plan.pictures);
            const bool replaced = plan.pictures.size() == static_cast<std::size_t>(range.end - range.begin) &&
                                  lists.replace(range.begin, plan.pictures, static_cast<PaintPlane>(list));
            if (!replaced) {
                Access::plan_pictures_of(surface_, list, 0U, frame_.draw_order[list].size(), plan.pictures);
                lists.rebuild(plan.pictures, static_cast<PaintPlane>(list));
            }
        }
    }
    plan.ranges.clear();
    // A list placed from another draw order than the current one (an entry
    // count that differs) is placed whole.
    for (std::size_t list = 0U; list < paint_plane_count; ++list) {
        detail::FramePlanList& lists = plan.lists[list];
        if (lists.entry_count() != frame_.draw_order[list].size()) {
            Access::plan_pictures_of(surface_, list, 0U, frame_.draw_order[list].size(), plan.pictures);
            lists.rebuild(plan.pictures, static_cast<PaintPlane>(list));
        }
        lists.settle();
        frame_.frame_plan_placed += lists.take_placed();
    }
}

} // namespace gui_forms
