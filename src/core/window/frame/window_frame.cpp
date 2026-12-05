#include "gui_forms/window.hpp"

// The window's frame sequence (moved from SurfaceRoot by the layer order):
// paint and take_damage, the captures, prepare_frame and the three engines.
// SubSurface keeps a copy (sub_surface_frame.cpp) until it folds into
// ContentSurface.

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
    const std::span<std::byte> pixels = framebuffer.pixels();
    const std::size_t row = width * 4U;
    if (width == 0U || height == 0U || source_row < row || pixels.size() < source_row * height) return false;
    bgra.resize(row * height);
    for (std::size_t y = 0; y < height; ++y) {
        const std::byte* const from = pixels.data() + y * source_row;
        std::copy(from, from + row, bgra.data() + y * row);
    }
    return true;
}
} // namespace detail

void Window::set_framebuffer_painter(Painter* const painter) {
    require_root_thread("set_framebuffer_painter");
    const bool composed_before = band_composed_at_present();
    framebuffer_painter_ = painter;
    // The band's rendered strips belong to the previous renderer; a band
    // that moves into or out of present time is painted again.
    for (std::unique_ptr<PaintFramebuffer>& strip : band_strip_framebuffers_) strip.reset();
    band_strips_generation_ = 0U;
    if (composed_before != band_composed_at_present()) repaint_band_strips();
    // The backplane replay's framebuffer belongs to the previous renderer.
    backplane_framebuffer_.reset();
    backplane_framebuffer_scale_ = 0.0;
    // A sub-surface configured before the painter came (a macOS view attaches
    // and its fonts load after the tree is laid out) got no framebuffer;
    // its host sends the configuration again on this notice, not on a resize.
    if (painter != nullptr && presenting_window_ == this) (*presenting_window_).notice_framebuffer_available();
}

namespace {

// `rect` grown outward to whole device pixels at `scale`. A painted
// rectangle covers whole pixels, so every drawing under its clip repaints
// each pixel it touches entirely: a part raster's composite and an
// anti-aliased fill agree there, and no partly covered pixel blends the new
// frame with the old one.
Rect device_aligned(Rect rect, double scale) noexcept {
    if (rect.empty() || !std::isfinite(scale) || scale <= 0.0) return rect;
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
    if (!nearly_touch(left, right)) return false;
    // Overlapping rectangles always merge: painted apart, their overlap
    // would be painted twice, and translucent content blends twice there
    // (resize_damage_equivalence_tests).
    if (!Rect::intersection(left, right).empty()) return true;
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
        if (clipped.empty()) continue;
        const Rect aligned = Rect::intersection(device_aligned(clipped, scale), window_bounds);
        merged.push_back(aligned);
    }
    bool changed = true;
    while (changed) {
        changed = false;
        for (std::size_t first = 0; first < merged.size() && !changed; ++first) {
            for (std::size_t second = first + 1U; second < merged.size(); ++second) {
                if (!worth_merging(merged[first], merged[second])) continue;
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
        if (painted[index].contains(pending)) return true;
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

} // namespace

// Four stages: validate the request; record the subtree's planes into one
// display chunk; replay that chunk into an offscreen framebuffer; copy the
// pixels into the image registry as premultiplied BGRA.
stxlib::Optional<ControlSnapshot> Window::snapshot_control(const Control::Ptr& control, const double scale) {
    require_root_thread("snapshot_control");
    if (routines_running() || framebuffer_painter_ == nullptr || !control) return stxlib::Optional<ControlSnapshot>::none();
    if (!(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment()) || !(*control).effectively_visible()) return stxlib::Optional<ControlSnapshot>::none();
    if (!std::isfinite(scale) || scale <= 0.0 || scale > 8.0) return stxlib::Optional<ControlSnapshot>::none();
    const Rect bounds = absolute_bounds_of(*control);
    if (bounds.empty() || !bounds.finite()) return stxlib::Optional<ControlSnapshot>::none();
    const Size logical{bounds.width, bounds.height};
    const std::unique_ptr<PaintFramebuffer> framebuffer = create_framebuffer(logical, scale);
    if (!framebuffer) return stxlib::Optional<ControlSnapshot>::none();
    // Its painter is new: the chunks are prepared again for it.
    preparing_capture_ = true;
    // Record: the subtree's planes, each in order, into one command list in
    // the subtree's own coordinates, its materials baked at the snapshot's
    // scale.
    // What the frame owes is described first, its regions collected (E-3).
    prepare_frame();
    // Painting from here to the return, as paint is for its pass.
    const CapturePaintLease painting(*this, scale);
    std::uint64_t visited_nodes = 0;
    std::uint64_t painted_controls = 0;
    std::uint64_t consumed_invalidations = 0;
    std::uint64_t chunks_rebuilt = 0;
    std::uint64_t chunks_reused = 0;
    // At the surface's own scale in retained presenting, the subtree and the
    // overlays it owns are specified first, as a frame's pass does (stage B,
    // 2.2).
    // The handover follows (stage C, 2.3).
    if (transient_recording_scale_ <= 0.0 && detail::retained_presenting()) {
        std::vector<Control::Ptr> specified{};
        gather_owned_overlays(*control, specified);
        specified.insert(specified.begin(), control);
        settle_capture_for_presenting(specified, false);
    }
    // The subtree's planes, each in order, into one frame batch.
    begin_frame_batch();
    for (std::size_t index = 0; index < paint_plane_count; ++index) {
        const PaintPlane plane = static_cast<PaintPlane>(index);
        paint_recursive(control, parent_frame_of(*control), bounds, plane, visited_nodes, painted_controls,
                        consumed_invalidations, chunks_rebuilt, chunks_reused);
    }
    // The overlays the subtree owns, over it (gathered before any paints:
    // a paint callback may close one, which the liveness check skips).
    std::vector<Control::Ptr> owned_overlays;
    gather_owned_overlays(*control, owned_overlays);
    for (const Control::Ptr& overlay : owned_overlays) {
        if (!(*overlay).is_alive() || !detail::ControlTreeAccess::indexed_by(*overlay, segment())) continue;
        for (std::size_t index = 0; index < paint_plane_count; ++index) {
            const PaintPlane plane = static_cast<PaintPlane>(index);
            paint_recursive(overlay, parent_frame_of(*overlay), bounds, plane, visited_nodes, painted_controls,
                            consumed_invalidations, chunks_rebuilt, chunks_reused);
        }
    }
    const Rect local{0.0, 0.0, logical.width, logical.height};
    // Rebuilt chunks consumed their paint dirt without reaching the screen:
    // damage over the area, as capture_window.
    if (consumed_invalidations > 0U) add_damage_all_planes(bounds);
    // The batch, in the subtree's own coordinates, into the offscreen raster.
    if (!(*framebuffer).begin(image_resources(), local)) {
        end_frame_batch();
        return stxlib::Optional<ControlSnapshot>::none();
    }
    Painter& offscreen = (*framebuffer).painter();
    offscreen.save();
    offscreen.translate({-bounds.x, -bounds.y});
    flush_frame_batch(offscreen);
    offscreen.restore();
    end_frame_batch();
    (*framebuffer).end();
    // Register the pixels in the registry's layout.
    std::vector<std::byte> bgra;
    if (!detail::copy_framebuffer_bgra(*framebuffer, bgra)) return stxlib::Optional<ControlSnapshot>::none();
    const std::uint32_t width = (*framebuffer).width();
    const std::uint32_t height = (*framebuffer).height();
    const std::uint64_t row = static_cast<std::uint64_t>(width) * 4U;
    const ImageLoadResult loaded = (*resources_).registry().load_bgra32_premultiplied(width, height, row, bgra);
    if (!loaded) return stxlib::Optional<ControlSnapshot>::none();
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
std::optional<WindowCapture> Window::capture_window(const WindowCaptureOptions& options) {
    require_root_thread("capture_window");
    if (routines_running() || framebuffer_painter_ == nullptr || !root_ || !(*root_).is_alive()) return std::nullopt;
    const double scale = options.scale == 0.0 ? scale_ : options.scale;
    if (!std::isfinite(scale) || scale <= 0.0 || scale > 8.0) return std::nullopt;
    ensure_layout(true);
    if (!(*root_).is_alive()) return std::nullopt;
    const Size logical = client_extent_.size();
    const Rect window_bounds{0.0, 0.0, logical.width, logical.height};
    if (window_bounds.empty() || !window_bounds.finite()) return std::nullopt;
    const std::unique_ptr<PaintFramebuffer> framebuffer = create_framebuffer(logical, scale);
    if (!framebuffer) return std::nullopt;
    // Its painter is new: the chunks are prepared again for it.
    preparing_capture_ = true;
    // What the frame owes is described first, its regions collected (E-3).
    prepare_frame();
    // Painting from here to the return, as paint is for its pass.
    const CapturePaintLease painting(*this, scale);
    std::uint64_t visited_nodes = 0;
    std::uint64_t painted_controls = 0;
    std::uint64_t consumed_invalidations = 0;
    std::uint64_t chunks_rebuilt = 0;
    std::uint64_t chunks_reused = 0;
    ControlVisualContext backplane_context;
    backplane_context.surface = active_ ? ControlSurfaceState::normal : ControlSurfaceState::deactivated;
    backplane_context.high_contrast = presentation_settings_.high_contrast;
    backplane_context.dark = presentation_settings_.colour_scheme == ColourScheme::dark;
    const SurfaceMaterial backplane = backplane_base(backplane_context);
    const bool starts_clear = backdrop_grant_.granted != WindowBackdrop::opaque;
    // The automation's sign (the wash, the veil and the band) only when
    // asked: by default a capture shows the program without it (MCP round
    // 2).
    // At the surface's own scale in retained presenting, everything the
    // capture shows is specified first, as a frame's pass does (stage B).
    if (transient_recording_scale_ <= 0.0 && detail::retained_presenting()) {
        std::vector<Control::Ptr> specified{root_};
        if (options.include_overlays) {
            for (const std::shared_ptr<detail::OverlayAttachment>& overlay : overlays_) {
                specified.push_back((*overlay).overlay());
            }
        }
        settle_capture_for_presenting(specified, options.include_model_sign);
    } else if (options.include_model_sign) {
        gather_model_veil_if_due();
    }
    // Everything into one frame batch, as a frame builds it.
    begin_frame_batch();
    // At the window's own scale in retained presenting, the capture is
    // gathered from the frame plan as a frame is (Gather and Generate, the
    // whole window as one explicit rectangle): the chunks the engines
    // described above, drawn through the same items. A capture at another
    // scale records transient chunks the plan does not hold, and the
    // reference path walks: both keep the walk below.
    const bool planned_capture = transient_recording_scale_ <= 0.0 && detail::retained_presenting();
    const std::array<Rect, 1> whole_window{window_bounds};
    if (planned_capture) {
        // The batch's rectangles are this capture's, not the last frame's.
        painted_rectangles_.assign(1U, window_bounds);
        draw_from_order(nullptr, whole_window, true, backplane, starts_clear, window_bounds, visited_nodes,
                        painted_controls, options.include_model_sign, options.include_overlays);
    } else {
        const bool wash = options.include_model_sign && emit_wash_begin(nullptr, window_bounds);
        emit_backplane(nullptr, window_bounds, backplane, starts_clear);
        for (std::size_t index = 0; index < paint_plane_count; ++index) {
            const PaintPlane plane = static_cast<PaintPlane>(index);
            paint_recursive(root_, parent_frame_of(*root_), window_bounds, plane, visited_nodes, painted_controls,
                            consumed_invalidations, chunks_rebuilt, chunks_reused);
        }
        if (wash) emit_wash_end(nullptr);
        if (options.include_model_sign) emit_veil(nullptr, whole_window);
    }
    // The overlay roots, gathered before any paints: a paint callback may
    // close one, which the liveness check below then skips. A planned
    // capture drew them from their kept order.
    std::vector<Control::Ptr> overlay_roots;
    if (options.include_overlays && !planned_capture) {
        overlay_roots.reserve(overlays_.size());
        for (const std::shared_ptr<detail::OverlayAttachment>& overlay : overlays_) {
            overlay_roots.push_back((*overlay).overlay());
        }
    }
    for (const Control::Ptr& overlay : overlay_roots) {
        if (!overlay || !(*overlay).is_alive() || !detail::ControlTreeAccess::indexed_by(*overlay, segment())) continue;
        for (std::size_t index = 0; index < paint_plane_count; ++index) {
            const PaintPlane plane = static_cast<PaintPlane>(index);
            paint_recursive(overlay, parent_frame_of(*overlay), window_bounds, plane, visited_nodes, painted_controls,
                            consumed_invalidations, chunks_rebuilt, chunks_reused);
        }
    }
    if (options.include_model_sign) {
        const std::array<Rect, 1> whole{window_bounds};
        emit_band(nullptr, whole);
    }
    // Rebuilt chunks consumed their paint dirt without reaching the screen.
    // They are what the next paint would record (a capture at another scale
    // records transiently and consumes none), so the screen owes only their
    // presentation: damage, which take_damage hands to the host and a paint
    // discharges.
    if (consumed_invalidations > 0U) add_damage_all_planes(window_bounds);
    if (!(*framebuffer).begin(image_resources(), window_bounds)) {
        end_frame_batch();
        return std::nullopt;
    }
    flush_frame_batch((*framebuffer).painter());
    if (planned_capture) {
        // What a planned capture drew, as a frame's counts read (the
        // routes and Gather's figures); a capture is the only draw an
        // offscreen program makes.
        FrameDrawCounts drawn{};
        drawn.controls_scanned = visited_nodes;
        drawn.chunks_replayed = painted_controls;
        drawn.commands = frame_batch_commands_;
        drawn.state_calls = frame_state_calls_;
        drawn.items = frame_batch_items_;
        drawn.batch_bytes = frame_batch_items_ * sizeof(FrameBatchItem);
        drawn.through_plan = frame_planned_;
        drawn.items_by_kind = frame_kinds_;
        if (frame_plan_) {
            for (const detail::FramePlanList& list : (*frame_plan_).lists) {
                drawn.plan_items += list.items().size();
                drawn.dropped_calls += list.dropped_calls();
            }
        }
        drawn.gather_touched = frame_gather_touched_;
        drawn.gathered_items = frame_gathered_;
        drawn.hidden_items = frame_hidden_;
        drawn.hidden_area = frame_hidden_area_;
        drawn.levels = frame_levels_;
        drawn.runs = frame_generated_.runs;
        drawn.runs_to_workers = frame_generated_.runs_to_workers;
        drawn.dropped_items = frame_generated_.dropped;
        drawn.kernel_items = frame_generated_.kernel_items;
        drawn.by_call_items = frame_generated_.by_call_items;
        drawn.by_call_commands = frame_generated_.by_call_commands;
        drawn.window_chunk_commands = frame_generated_.window_chunk_commands;
        drawn.chunks_prepared = frame_chunks_prepared_;
        drawn.prepare_nanoseconds = frame_prepare_nanoseconds_;
        frame_chunks_prepared_ = 0U;
        frame_prepare_nanoseconds_ = 0U;
        frame_draw_ = drawn;
    }
    end_frame_batch();
    (*framebuffer).end();
    WindowCapture capture{};
    if (!detail::copy_framebuffer_bgra(*framebuffer, capture.bgra)) return std::nullopt;
    capture.logical_size = logical;
    capture.scale = scale;
    capture.pixel_width = (*framebuffer).width();
    capture.pixel_height = (*framebuffer).height();
    return capture;
}

// capture_window's sequence over one subtree: validate; record the
// backplane under the area and the subtree's planes; replay offscreen; copy
// the pixels out.
std::optional<WindowCapture> Window::capture_control(const Control::Ptr& control,
                                                         const ControlCaptureOptions& options) {
    require_root_thread("capture_control");
    if (routines_running() || framebuffer_painter_ == nullptr || !control) return std::nullopt;
    const double scale = options.scale == 0.0 ? scale_ : options.scale;
    if (!std::isfinite(scale) || scale <= 0.0 || scale > 8.0) return std::nullopt;
    if (!std::isfinite(options.margin) || options.margin < 0.0) return std::nullopt;
    ensure_layout(true);
    if (!(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment()) || !(*control).effectively_visible()) return std::nullopt;
    const Rect bounds = absolute_bounds_of(*control);
    if (bounds.empty() || !bounds.finite()) return std::nullopt;
    // The control's bounds grown by the margin, clipped to the window.
    const double left = std::max(0.0, bounds.x - options.margin);
    const double top = std::max(0.0, bounds.y - options.margin);
    const double right = std::min(client_extent_.width(), bounds.x + bounds.width + options.margin);
    const double bottom = std::min(client_extent_.height(), bounds.y + bounds.height + options.margin);
    if (right <= left || bottom <= top) return std::nullopt;
    const Rect area{left, top, right - left, bottom - top};
    const Size logical{area.width, area.height};
    const std::unique_ptr<PaintFramebuffer> framebuffer = create_framebuffer(logical, scale);
    if (!framebuffer) return std::nullopt;
    // Its painter is new: the chunks are prepared again for it.
    preparing_capture_ = true;
    // What the frame owes is described first, its regions collected (E-3).
    prepare_frame();
    // Painting from here to the return, as paint is for its pass.
    const CapturePaintLease painting(*this, scale);
    std::uint64_t visited_nodes = 0;
    std::uint64_t painted_controls = 0;
    std::uint64_t consumed_invalidations = 0;
    std::uint64_t chunks_rebuilt = 0;
    std::uint64_t chunks_reused = 0;
    // At the surface's own scale in retained presenting, the subtree and the
    // overlays it owns are specified first, as a frame's pass does (stage B).
    if (transient_recording_scale_ <= 0.0 && detail::retained_presenting()) {
        std::vector<Control::Ptr> specified{};
        if (options.include_overlays) gather_owned_overlays(*control, specified);
        specified.insert(specified.begin(), control);
        settle_capture_for_presenting(specified, options.include_model_sign);
    } else if (options.include_model_sign) {
        gather_model_veil_if_due();
    }
    // Everything into one frame batch, in window coordinates.
    begin_frame_batch();
    if (options.include_backplane) {
        ControlVisualContext backplane_context;
        backplane_context.surface = active_ ? ControlSurfaceState::normal : ControlSurfaceState::deactivated;
        backplane_context.high_contrast = presentation_settings_.high_contrast;
        backplane_context.dark = presentation_settings_.colour_scheme == ColourScheme::dark;
        const SurfaceMaterial backplane = backplane_base(backplane_context);
        const bool starts_clear = backdrop_grant_.granted != WindowBackdrop::opaque;
        emit_backplane(nullptr, area, backplane, starts_clear);
    }
    for (std::size_t index = 0; index < paint_plane_count; ++index) {
        const PaintPlane plane = static_cast<PaintPlane>(index);
        paint_recursive(control, parent_frame_of(*control), area, plane, visited_nodes, painted_controls,
                        consumed_invalidations, chunks_rebuilt, chunks_reused);
    }
    // The AI-mode veil only when asked, as capture_window draws it.
    if (options.include_model_sign) {
        const std::array<Rect, 1> veiled{area};
        emit_veil(nullptr, veiled);
    }
    // The overlays the subtree owns, over it (exhibit gap E3).
    std::vector<Control::Ptr> owned_overlays;
    if (options.include_overlays) gather_owned_overlays(*control, owned_overlays);
    for (const Control::Ptr& overlay : owned_overlays) {
        if (!(*overlay).is_alive() || !detail::ControlTreeAccess::indexed_by(*overlay, segment())) continue;
        for (std::size_t index = 0; index < paint_plane_count; ++index) {
            const PaintPlane plane = static_cast<PaintPlane>(index);
            paint_recursive(overlay, parent_frame_of(*overlay), area, plane, visited_nodes, painted_controls,
                            consumed_invalidations, chunks_rebuilt, chunks_reused);
        }
    }
    const Rect local{0.0, 0.0, logical.width, logical.height};
    // Rebuilt chunks consumed their paint dirt without reaching the screen:
    // damage over the area, as capture_window.
    if (consumed_invalidations > 0U) add_damage_all_planes(area);
    if (!(*framebuffer).begin(image_resources(), local)) {
        end_frame_batch();
        return std::nullopt;
    }
    Painter& offscreen = (*framebuffer).painter();
    offscreen.save();
    offscreen.translate({-area.x, -area.y});
    flush_frame_batch(offscreen);
    offscreen.restore();
    end_frame_batch();
    (*framebuffer).end();
    WindowCapture capture{};
    if (!detail::copy_framebuffer_bgra(*framebuffer, capture.bgra)) return std::nullopt;
    capture.logical_size = logical;
    capture.scale = scale;
    capture.pixel_width = (*framebuffer).width();
    capture.pixel_height = (*framebuffer).height();
    return capture;
}

void Window::draw_from_order(Painter* const direct, const std::span<const Rect> painted,
                                  const bool explicit_request, const SurfaceMaterial& backplane,
                                  const bool starts_clear, const Rect paint_bounds, std::uint64_t& scanned,
                                  std::uint64_t& painted_controls, const bool with_sign,
                                  const bool with_overlays) {
    const std::size_t count = painted.size();
    draw_first_plane_.assign(count, paint_plane_count);
    draw_first_entry_.assign(count, 0U);
    // Gather and Generate (drawing plan, sub-plan 2) take the root's planes
    // of every frame handed to the host painter as a batch at the window's
    // own scale. A frame that takes the transaction (the blend study)
    // records as before, and a capture at another scale
    // records transient chunks the plan does not hold: both keep the walk.
    const bool planned = direct == nullptr && transient_recording_scale_ <= 0.0;
    if (planned) {
        // Placed at the settle (prepare_frame); here it places only what
        // was written after it (an abandoned pass's restored chunks, a
        // frame drawn without the engines), and is otherwise a no-op.
        refresh_frame_plan();
        frame_planned_ = true;
    }
    // The content wash of the MCP in-use sign over the application's
    // planes; the overlays and the band after it keep their colour.
    const bool wash = with_sign && emit_wash_begin(direct, paint_bounds);
    // Per rectangle, the highest plane that paints it whole and holds a
    // cover spanning it: that plane's draw starts at the cover, the planes
    // beneath and the backplane are not drawn there. Only an opaque window.
    for (std::size_t rectangle = 0U; rectangle < count; ++rectangle) {
        for (std::size_t index = paint_plane_count; index > 0U && !starts_clear; --index) {
            const std::size_t plane_index = index - 1U;
            const bool whole =
                explicit_request || device_aligned(plane_damage_[plane_index].bounds(), scale_).contains(painted[rectangle]);
            if (!whole) continue;
            const std::uint32_t start =
                draw_cover_start(draw_order_[plane_index], draw_hot_[plane_index], static_cast<PaintPlane>(plane_index),
                                 painted[rectangle]);
            if (start == detail::no_draw_entry) continue;
            draw_first_plane_[rectangle] = plane_index;
            draw_first_entry_[rectangle] = start;
            break;
        }
        if (draw_first_plane_[rectangle] == paint_plane_count) {
            emit_backplane(direct, painted[rectangle], backplane, starts_clear);
        }
    }
    for (std::size_t plane_index = 0U; plane_index < paint_plane_count; ++plane_index) {
        const std::vector<detail::DrawEntry>& entries = draw_order_[plane_index];
        draw_bounds_.assign(count, Rect{});
        draw_starts_.assign(count, static_cast<std::uint32_t>(entries.size()));
        for (std::size_t rectangle = 0U; rectangle < count; ++rectangle) {
            const std::size_t first = draw_first_plane_[rectangle];
            if (first != paint_plane_count && plane_index < first) continue;
            draw_bounds_[rectangle] = plane_paint_bounds(plane_index, painted[rectangle], explicit_request);
            draw_starts_[rectangle] = plane_index == first ? draw_first_entry_[rectangle] : 0U;
        }
        if (planned) {
            gather_plane(plane_index, draw_bounds_, draw_starts_, scanned, painted_controls);
        } else {
            draw_entries(entries, draw_hot_[plane_index], 0U, entries.size(), draw_bounds_, draw_starts_, scanned,
                         painted_controls);
        }
    }
    if (wash) emit_wash_end(direct);
    // The AI-mode veil over the application's control surfaces, under the
    // overlays.
    if (with_sign) emit_veil(direct, painted);
    if (!with_overlays) return;
    // The window's overlays after all application content, in opening
    // order, each plane by plane.
    for (const detail::DrawSegment& segment : overlay_draw_segments_) {
        const std::size_t plane_index = paint_plane_index(segment.plane);
        draw_bounds_.assign(count, Rect{});
        draw_starts_.assign(count, segment.begin);
        for (std::size_t rectangle = 0U; rectangle < count; ++rectangle) {
            draw_bounds_[rectangle] = plane_paint_bounds(plane_index, painted[rectangle], explicit_request);
        }
        draw_entries(overlay_draw_order_, overlay_draw_hot_, segment.begin, segment.end, draw_bounds_, draw_starts_,
                     scanned, painted_controls);
    }
}

stxlib::Optional<PaintReceipt> Window::paint(Painter& painter,
                                          Rect requested_damage) {
    // A paint no take_damage began begins its own frame before it prepares:
    // opened later (in the pass), the frame would move what this
    // preparation's routines owed to the next frame back to this one, and
    // the pass's own preparation would run them again.
    open_frame();
    // Prepared again first: marks may arrive between take_damage and paint
    // (macOS and Windows schedule the paint). What this run collects
    // outside the rectangles stays damage for the next frame. Inside the
    // window's paint frame, as take_damage prepares: the routines it runs
    // are this paint's, and a failure names the frame.
    prepare_frame_in_shadow_frame();
    // One rectangle: the request, or else the bounds of all damage.
    if (!requested_damage.empty()) {
        const std::array<Rect, 1> request{requested_damage};
        return paint_timed(painter, request, true);
    }
    DamageRegion aggregate;
    for (const DamageRegion& plane : plane_damage_) {
        for (const Rect rect : plane.rectangles()) {
            aggregate.add(rect);
        }
    }
    const std::array<Rect, 1> bounds{aggregate.bounds()};
    return paint_timed(painter, bounds, false);
}

stxlib::Optional<PaintReceipt> Window::paint(Painter& painter,
                                          std::span<const Rect> requested_damage) {
    open_frame();
    prepare_frame_in_shadow_frame();
    if (!requested_damage.empty()) {
        return paint_timed(painter, requested_damage, true);
    }
    std::vector<Rect> pending;
    for (const DamageRegion& plane : plane_damage_) {
        const std::span<const Rect> rectangles = plane.rectangles();
        pending.insert(pending.end(), rectangles.begin(), rectangles.end());
    }
    return paint_timed(painter, pending, false);
}

// One paint tick, checked against the paint budget (paint_within_budget):
// a tick that took longer is a missed expectation, never a fault.
stxlib::Optional<PaintReceipt> Window::paint_timed(Painter& painter, std::span<const Rect> rectangles,
                                                     bool explicit_request) {
    const FrameTime started = FrameClock::now();
    stxlib::Optional<PaintReceipt> receipt = paint_rectangles(painter, rectangles, explicit_request);
    const FrameInterval elapsed = FrameClock::now() - started;
    // With the preparation take_damage did for this frame (the routines').
    const std::uint64_t nanoseconds = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()) + prepared_nanoseconds_;
    prepared_nanoseconds_ = 0U;
    const std::uint64_t budget = metrics_.expectation_thresholds().paint_budget_nanoseconds;
    if (nanoseconds > budget) {
        metrics_.record_expectation_miss(HousekeepingExpectation::paint_within_budget, budget, nanoseconds);
    }
    if (blend_frame_pending_) {
        blend_frame_pending_ = false;
        blend_last_.paint_nanoseconds = nanoseconds;
        add_blend_frame(blend_totals_, blend_last_);
        ++blend_frames_;
        // GUI_FORMS_BLEND_STUDY_LOG, when set (blend_study.hpp).
        if ((*root_).is_alive()) append_blend_study_log((*root_).stable_id().value(), blend_frames_, blend_last_);
    }
    return receipt;
}

stxlib::Optional<PaintReceipt> Window::paint_rectangles(
    Painter& painter, std::span<const Rect> rectangles, bool explicit_request) {
    require_root_thread("paint");
    if (routines_running()) {
        // Refresh/Update/native paint recursion requests a later pass. It must
        // never re-enter application painting while the exclusive lease is held.
        ++reentrant_paint_requests_deferred_;
        dirty_after_render_ = true;
        // Audit C6: the later pass paints what was asked, not the whole
        // window. A request for the pending damage leaves that damage
        // pending as it is; an explicit request adds its rectangles.
        // Asked while the engines describe (a routine's request in the
        // frame take_damage prepares): owed to the next frame, as a mark a
        // routine makes is (next_frame_damage_), so that the frame being
        // prepared does not take it.
        if (explicit_request) {
            const Rect window_bounds{0.0, 0.0, client_extent_.width(), client_extent_.height()};
            for (const Rect requested : rectangles) {
                const Rect clipped = Rect::intersection(requested, window_bounds);
                if (clipped.empty()) continue;
                if (describing_now()) {
                    next_frame_damage_.push_back(clipped);
                } else {
                    add_damage_all_planes(clipped);
                }
            }
        }
        request_paint_wake();
        return stxlib::Optional<PaintReceipt>::none();
    }
    if (occluded_) return stxlib::Optional<PaintReceipt>::none();
    // The lease this paint starts, when it paints anything.
    ShadowFrameCall shadow_frame(ShadowFrameKind::paint_pass, (*root_).stable_id().value(), std::string_view{},
                                 paint_leases_started_ + 1U);
    stxlib::Optional<PaintReceipt> receipt = paint_rectangles_in_frame(painter, rectangles, explicit_request);
    shadow_frame.returned();
    return receipt;
}

// The paint pass itself, inside paint_rectangles' frame.
stxlib::Optional<PaintReceipt> Window::paint_rectangles_in_frame(Painter& painter, std::span<const Rect> rectangles,
                                                                   bool explicit_request) {
    // A paint no take_damage began begins its own frame (a host that only
    // paints): what was owed to it is owed now. paint opened it already;
    // this holds for any other caller of the pass.
    open_frame();
    prepare_frame();

    if (!(*root_).is_alive()) {
        return stxlib::Optional<PaintReceipt>::none();
    }

    const Rect window_bounds{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    std::vector<Rect>& painted = painted_rectangles_;
    merge_paint_rectangles(rectangles, window_bounds, scale_, painted);
    if (painted.empty()) {
        return stxlib::Optional<PaintReceipt>::none();
    }
    Rect paint_bounds = painted.front();
    double painted_area = 0.0;
    for (std::size_t index = 0; index < painted.size(); ++index) {
        paint_bounds = Rect::united(paint_bounds, painted[index]);
        painted_area += painted[index].area();
    }

    paint_checkpoints_.clear();

    const std::uint64_t lease_revision = content_revision_;
    const std::uint64_t lease_epoch = surface_epoch_;
    const std::uint64_t generation_before = display_generation_;
    ++paint_leases_started_;
    lease_settling_revision_ = settling_revision_;
    // The pass begins, recording its checkpoints (audit C1).
    paint_phase_ = detail::paint_phase_begun(paint_phase_, detail::PaintPhase::painting);
    dirty_after_render_ = false;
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
    const PresentingEnd presenting_end(paint_phase_);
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
        const bool transaction_frame = frame_takes_transaction();
        struct HostPainterScope final {
            Painter*& slot;
            HostPainterScope(Painter*& held, Painter& host) noexcept : slot(held) { slot = &host; }
            HostPainterScope(const HostPainterScope&) = delete;
            HostPainterScope& operator=(const HostPainterScope&) = delete;
            HostPainterScope(HostPainterScope&&) = delete;
            HostPainterScope& operator=(HostPainterScope&&) = delete;
            ~HostPainterScope() { slot = nullptr; }
        };
        const HostPainterScope host_painter_scope(frame_host_painter_, painter);
        std::optional<detail::RecordingPainter> candidate{};
        if (transaction_frame) {
            candidate.emplace(text_metrics_provider_, DeviceScale{scale()});
        }
        Painter* const direct = transaction_frame ? static_cast<Painter*>(&*candidate) : nullptr;
        frame_state_calls_ = 0U;
        begin_frame_batch();
        drawn.through_transaction = transaction_frame;
        // A top-level retained surface owns an explicit backplane even when
        // its application root is a transparent layout container. Replaying
        // only children cannot erase pixels formerly occupied by an overlay
        // in the gaps between those children. Resolve the immutable Window
        // recipe in full-window coordinates, then clip it to each painted
        // rectangle so partial gradient repainting never shifts its authored
        // geometry.
        ControlVisualContext backplane_context;
        backplane_context.surface = active_
            ? ControlSurfaceState::normal
            : ControlSurfaceState::deactivated;
        backplane_context.high_contrast = presentation_settings_.high_contrast;
        backplane_context.dark = presentation_settings_.colour_scheme == ColourScheme::dark;
        // Over a non-opaque grant, the theme's base for it (stage T5).
        const SurfaceMaterial backplane = backplane_base(backplane_context);
        // A window granted a non-opaque backdrop (stage T5) starts each
        // painted rectangle clear: its backplane is drawn in a copy group,
        // which replaces the previous frame's pixels, transparent included,
        // instead of blending over them. An opaque window draws exactly as
        // before, so its presented bytes are unchanged.
        const bool starts_clear = backdrop_grant_.granted != WindowBackdrop::opaque;
        // Every chunk this frame paints is recorded first, nothing replayed
        // (recording is not rasterising), so that the covers below are
        // decided from this frame's recordings: explicit reports made while
        // recording and the automatic rule on the new commands (owner,
        // 2026-12-02). A control repainting every frame covers in that frame;
        // a cover its new recording no longer gives is simply none. A capture
        // at another scale records transient chunks as it paints instead.
        // The handover (stage C, 2.3): from its return to the end of this
        // frame no control code runs and no control memory is written.
        settle_for_presenting();
        // The reference path records ahead what this pass will reach, so
        // that its covers are decided from this frame's chunks as the
        // retained path's are (the describe engine ran in prepare_frame).
        if (!detail::retained_presenting() && transient_recording_scale_ <= 0.0) {
            record_ahead(painted, explicit_request, consumed_invalidations, chunks_rebuilt);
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
            const bool wash = emit_wash_begin(direct, paint_bounds);
            for (std::size_t index = 0; index < painted.size(); ++index) {
                if (!starts_clear) first_plane[index] = covering_plane(painted[index], explicit_request, cover_path);
                if (first_plane[index] == paint_plane_count) {
                    emit_backplane(direct, painted[index], backplane, starts_clear);
                }
            }
            std::vector<Control::Ptr> overlay_roots;
            overlay_roots.reserve(overlays_.size());
            for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) overlay_roots.push_back((*overlay).overlay());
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
                    if (first != paint_plane_count && index < first) continue;
                    if (index == first) {
                        // A callback since may have changed the cover: then
                        // what it skipped is painted first.
                        cover_path.clear();
                        if (!find_paint_cover(root_, parent_frame_of(*root_), painted[rectangle], plane, cover_path)) {
                            emit_backplane(direct, painted[rectangle], backplane, starts_clear);
                            for (std::size_t earlier = 0; earlier < index; ++earlier) {
                                paint_plane_rectangle(earlier, painted[rectangle], explicit_request, cover_path,
                                                      visited_nodes, painted_controls, consumed_invalidations,
                                                      chunks_rebuilt, chunks_reused);
                            }
                        }
                    }
                    paint_plane_rectangle(index, painted[rectangle], explicit_request, cover_path, visited_nodes,
                                          painted_controls, consumed_invalidations, chunks_rebuilt, chunks_reused);
                }
            }
            if (wash) emit_wash_end(direct);
            // The AI-mode veil over the application's control surfaces, under
            // the overlays (a menu opened over a striped toolbar is clear).
            emit_veil(direct, painted);
            // Window-owned overlay roots are composited after all application
            // content, in opening order and independently of consumer layout.
            for (const Control::Ptr& overlay : overlay_roots) {
                if (!overlay || !(*overlay).is_alive() || !detail::ControlTreeAccess::indexed_by(*overlay, segment())) {
                    continue;
                }
                for (std::size_t index = 0; index < paint_plane_count; ++index) {
                    const PaintPlane plane = static_cast<PaintPlane>(index);
                    for (std::size_t rectangle = 0; rectangle < painted.size(); ++rectangle) {
                        const Rect plane_bounds =
                            plane_paint_bounds(index, painted[rectangle], explicit_request);
                        if (plane_bounds.empty()) continue;
                        paint_recursive(overlay, parent_frame_of(*overlay), plane_bounds, plane, visited_nodes,
                                        painted_controls, consumed_invalidations, chunks_rebuilt, chunks_reused);
                    }
                }
            }
        }
        // The outer band over every plane, overlays included (owner,
        // 2026-11-08): what lies beneath it in the band shows only where
        // its colour lets it. Composed at present time instead (owner
        // ruling, 2026-12-04), the host draws it over its raster's copy.
        if (!band_composed_at_present()) emit_band(direct, painted);
        if (transaction_frame) {
            // What the batch still holds, into the recording.
            flush_frame_batch(*candidate);
            commands_replayed = frame_batch_commands_;
            const std::shared_ptr<const detail::DisplayChunk> transaction =
                (*candidate).finish(display_generation_, PaintPlane::control, window_bounds);
            if (lease_epoch != surface_epoch_ || !(*root_).is_alive()) {
                end_frame_batch();
                abandon_paint(generation_before);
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
            if (blend_study_mode() != BlendStudyMode::off) {
                count_blend_frame(*transaction, painter, painted, window_bounds);
            }
        } else {
            // The whole frame in one call: the chunks' commands, and the
            // state calls around the items and in the chunks.
            flush_frame_batch(painter);
            commands_replayed = frame_batch_commands_;
            drawn.commands = commands_replayed;
            drawn.state_calls = frame_state_calls_;
        }
        drawn.items = frame_batch_items_;
        drawn.batch_bytes = frame_batch_items_ * sizeof(FrameBatchItem);
        end_frame_batch();
        // A backend painter may enter a native callback while replaying. A
        // resize, scale transition, or owner retirement at that boundary
        // invalidates the candidate even though every draw command returned.
        // The host receives no receipt and therefore cannot publish it.
        if (lease_epoch != surface_epoch_ || !(*root_).is_alive()) {
            abandon_paint(generation_before);
            return stxlib::Optional<PaintReceipt>::none();
        }
    } catch (...) {
        end_frame_batch();
        abandon_paint(generation_before);
        throw;
    }

    // The pass is complete: the checkpoints release their controls.
    recorded_ahead_.clear();
    paint_checkpoints_.clear();
    // The pass ends, and presenting with it: the bookkeeping and the
    // deferred image fills below are neither (stage C, 2.3).
    paint_phase_ = detail::PaintPhase::idle;
    // The frame ends: what a routine owed to the next one stays owed to it
    // until that frame begins (take_damage, or a paint with no frame open),
    // so a capture between frames does not describe it.
    frame_open_ = false;
    if (invalidation_overlay_ != nullptr) attribute_painted_damage(painted);
    ++paint_leases_completed_;
    // The settling work asked for before the pass is drawn; work asked for
    // during it keeps the window wanting a frame.
    if (lease_settling_revision_ > painted_settling_revision_) painted_settling_revision_ = lease_settling_revision_;
    rendered_revision_ = lease_revision;
    damage_awaiting_paint_ = false;

    // Damage that arrived while callbacks were running belongs to the next
    // revision. Never consume it as though it were part of this lease. A
    // plane's damage is consumed only when a painted rectangle covers each
    // of its pending rectangles.
    const bool changed_while_rendering =
        dirty_after_render_ || content_revision_ != lease_revision;
    if (!changed_while_rendering) {
        for (std::size_t index = 0; index < paint_plane_count; ++index) {
            const std::span<const Rect> pending = plane_damage_[index].rectangles();
            bool covered = true;
            for (std::size_t rectangle = 0; rectangle < pending.size(); ++rectangle) {
                const Rect visible = Rect::intersection(pending[rectangle], window_bounds);
                if (!visible.empty() && !covered_by(visible, painted)) covered = false;
            }
            if (covered) plane_damage_[index].clear();
        }
    }

    // What the engines recorded for this frame, and what the draw reused
    // (retained presenting; the reference path counted its own as it
    // recorded).
    chunks_rebuilt += engine_chunks_rebuilt_;
    consumed_invalidations += engine_invalidations_consumed_;
    chunks_reused += frame_chunks_reused_;
    engine_chunks_rebuilt_ = 0U;
    engine_invalidations_consumed_ = 0U;
    frame_chunks_reused_ = 0U;
    drawn.controls_scanned = visited_nodes;
    drawn.chunks_replayed = painted_controls;
    drawn.entries_rewritten = draw_entries_rewritten_;
    draw_entries_rewritten_ = 0U;
    drawn.through_plan = frame_planned_;
    if (frame_planned_) {
        drawn.items_by_kind = frame_kinds_;
        if (frame_plan_) {
            for (const detail::FramePlanList& list : (*frame_plan_).lists) {
                drawn.plan_items += list.items().size();
                drawn.dropped_calls += list.dropped_calls();
            }
        }
        drawn.plan_items_placed = frame_plan_placed_;
        drawn.gather_touched = frame_gather_touched_;
        drawn.gathered_items = frame_gathered_;
        // legacy_items, legacy_commands, whole_items and whole_commands
        // stay zero: no item replays a range of commands, and no picture
        // is replayed whole.
        drawn.runs = frame_generated_.runs;
        drawn.hidden_items = frame_hidden_;
        drawn.hidden_area = frame_hidden_area_;
        drawn.levels = frame_levels_;
        drawn.runs_to_workers = frame_generated_.runs_to_workers;
        drawn.dropped_items = frame_generated_.dropped;
    }
    // The routes are counted on every frame, the transaction's too (its
    // batch draws into the recording through the same default).
    drawn.kernel_items = frame_generated_.kernel_items;
    drawn.by_call_items = frame_generated_.by_call_items;
    drawn.by_call_commands = frame_generated_.by_call_commands;
    drawn.window_chunk_commands = frame_generated_.window_chunk_commands;
    drawn.chunks_prepared = frame_chunks_prepared_;
    drawn.prepare_nanoseconds = frame_prepare_nanoseconds_;
    frame_chunks_prepared_ = 0U;
    frame_prepare_nanoseconds_ = 0U;
    frame_plan_placed_ = 0U;
    frame_draw_ = drawn;
    const bool full_window = painted_area >= window_bounds.area();
    metrics_.record_paint(visited_nodes, painted_controls, consumed_invalidations,
                          chunks_rebuilt, chunks_reused, commands_replayed,
                          painted_area, paint_bounds.area(),
                          static_cast<std::uint64_t>(painted.size()), full_window);
    update_display_cache_metrics();

    // Fills an image atlas deferred during the pass: written now that the
    // pass is over, their damage requests the next frame (never throws).
    if (resources_) (*resources_).apply_deferred_image_fills();
    schedule_deferred_input_drain();
    const PaintReceipt receipt{lease_revision, lease_epoch};
    const stxlib::Optional<PaintReceipt> result = stxlib::Optional<PaintReceipt>::of(receipt);
    return result;
}

void Window::settle_capture_for_presenting(const std::span<const Control::Ptr> roots, const bool with_veil) {
    settle_dirty();
    describe_for_capture(roots);
    if (with_veil) gather_model_veil_if_due();
    if (transient_recording_scale_ > 0.0 || !detail::retained_presenting()) return;
    if (detail::published_checking()) check_presenting_validity();
    paint_phase_ = detail::paint_phase_presented(paint_phase_);
}

void Window::prepare_frame_in_shadow_frame() {
    // The routines run here (E-3): inside the window's paint frame, as they
    // ran inside paint before, so that a failure names the frame (the lease
    // the paint that follows will start).
    const std::string_view subject = root_ ? (*root_).stable_id().value() : std::string_view{};
    ShadowFrameCall shadow_frame(ShadowFrameKind::paint_pass, subject, std::string_view{}, paint_leases_started_ + 1U);
    const FrameTime started = FrameClock::now();
    prepare_frame();
    // The frame's preparation is part of the paint tick the budget measures
    // (paint_timed): the routines run here.
    const FrameInterval elapsed = FrameClock::now() - started;
    prepared_nanoseconds_ += static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
    shadow_frame.returned();
}

DamageRegion Window::take_damage() {
    require_root_thread("damage mutation");
    // Hosts request damage before entering their native paint transaction
    // and fix the frame from it: a new frame begins (what was owed to it is
    // owed now) and is prepared (settle, resolve, layout, describe, collect;
    // E-3), so the region is exact and complete.
    advance_frame_bits();
    if (!frame_open_) frame_generation_floor_ = display_generation_;
    frame_open_ = true;
    prepare_frame_in_shadow_frame();
    DamageRegion result;
    for (DamageRegion& plane : plane_damage_) {
        for (const Rect rect : plane.rectangles()) {
            result.add(rect);
        }
        plane = {};
    }
    acknowledge_paint_wake_if_damage_drained();
    // Nothing to paint: the frame ends here, and the fills its routines
    // deferred are written (their marks are the next frame's). Damage taken
    // is the host's to paint now: its revision is presented by the receipt
    // of that paint, never here (the planes are drained, so nothing would
    // look owed, and the host's receipt would then be refused as old).
    if (result.empty()) {
        apply_frame_end_fills();
        present_unchanged_revision();
    } else {
        damage_awaiting_paint_ = true;
    }
    return result;
}

DamageRegion Window::take_damage(PaintPlane plane) {
    require_root_thread("plane damage mutation");
    if (!is_valid_paint_plane(plane)) {
        throw std::invalid_argument("invalid paint plane");
    }
    advance_frame_bits();
    if (!frame_open_) frame_generation_floor_ = display_generation_;
    frame_open_ = true;
    prepare_frame_in_shadow_frame();
    const std::size_t index = paint_plane_index(plane);
    DamageRegion result = std::move(plane_damage_[index]);
    plane_damage_[index] = {};
    acknowledge_paint_wake_if_damage_drained();
    // As take_damage(): damage taken is presented by its paint's receipt.
    if (result.empty()) {
        present_unchanged_revision();
    } else {
        damage_awaiting_paint_ = true;
    }
    return result;
}

void Window::prepare_frame() {
    if (frame_phases_.within(detail::FramePhase::preparing) || routines_running() || presenting_now()) return;
    const detail::FramePhaseScope preparing(frame_phases_, detail::FramePhase::preparing);
    frame_described_ = 0U;
    frame_presented_ = 0U;
    frame_visited_ = 0U;
    settle_dirty();
    run_resolve_engine();
    ensure_layout(true);
    if (!root_ || !(*root_).is_alive()) return;
    // With retained presenting off the walks record as they paint (the
    // reference path): the settle placed the damage.
    if (!detail::retained_presenting()) return;
    // The kept draw order after layout and before describe (D-2).
    refresh_draw_order();
    run_describe_engine();
    run_present_engine();
    // Glass over a backplane these descriptions changed shows the change in
    // this frame (E9-B).
    present_backplane_readers(true);
    // The settle of the window's plan: every chunk the engines replaced
    // noted its entry as it was written (note_display_chunk_change), a
    // rebuilt draw order marked the plan whole; placed once, here, from
    // the chunks the controls now hold, so that Gather only selects.
    refresh_frame_plan();
    // The input that arrived while the routines ran. An image atlas's fills
    // they deferred wait for the frame's end (the paint pass's, or
    // take_damage's when it leaves nothing to paint): written now, their
    // pixels would reach this frame's draw through the chunks already
    // described, which show the slot's old content.
    schedule_deferred_input_drain();
}

void Window::run_resolve_engine() {
    if (!segment_.frame_bits_pending(detail::tracker::FrameBit::resolve_owed)) return;
    engine_indices_.clear();
    static_cast<void>(segment_.take_frame_bits(detail::tracker::FrameBit::resolve_owed, engine_indices_));
    for (const std::uint32_t index : engine_indices_) {
        detail::tracker::Record* const record = segment_.record_at_index(index);
        if (record == nullptr) continue;
        product::make_current(detail::ControlTreeAccess::control_of(*record));
    }
    engine_indices_.clear();
}

void Window::run_describe_engine() {
    if (!segment_.frame_bits_pending(detail::tracker::FrameBit::describe_owed)) return;
    // One snapshot per frame: a mark a routine makes sets the bit again for
    // the next frame.
    engine_indices_.clear();
    static_cast<void>(segment_.take_frame_bits(detail::tracker::FrameBit::describe_owed, engine_indices_));
    const detail::FramePhaseScope describing(frame_phases_, detail::FramePhase::describing);
    std::size_t position = 0U;
    // A routine that throws: the controls after it still owe theirs.
    SnapshotUnwind unwind(*this, position);
    for (; position < engine_indices_.size(); ++position) {
        // A set bit is a live slot: a release clears its bits. A slot an
        // earlier routine released is empty now; one reused since belongs
        // to a control attached in this loop, which owes its description
        // too.
        detail::tracker::Record* const record = segment_.record_at_index(engine_indices_[position]);
        if (record == nullptr) continue;
        ++frame_visited_;
        Control& control = detail::ControlTreeAccess::control_of(*record);
        const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(control);
        // Before the routines, the shown test alone (decision 4); a control
        // being initialized keeps its last description until end_init.
        if (!shown_for_describe(control) || detail::ControlTreeAccess::initializing(control)) {
            segment_.set_frame_bit(slot, detail::tracker::FrameBit::describe_deferred);
            continue;
        }
        static_cast<void>(describe_control(control, slot, true));
        ++frame_described_;
    }
    unwind.dismiss();
    engine_indices_.clear();
    // The recorders keep no chunk of the frame past it (inherit_caches).
    engine_recorders().specifying.reset(nullptr, DeviceScale{});
}

bool Window::describe_control(Control& control, const detail::tracker::Slot slot, const bool invalidated) {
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
        DescribeUnwind unwind(*this, control, slot, previous);
        specified = specify_display_chunk(control, frame_scale, plane, logical, invalidated, consumed, rebuilt,
                                          explicit_regions);
        unwind.dismiss();
    }
    engine_chunks_rebuilt_ += rebuilt;
    engine_invalidations_consumed_ += consumed;
    if (!specified) return false;
    // Its paint bit is clear (or set again by its routine): its subtree
    // flags and its ancestors' follow (Control::subtree_dirty), as the
    // paint walk kept them before the engines.
    refresh_ancestor_summaries(control);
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
            ++frame_stale_texts_;
        } else if (stale) {
            note_describe_owed(control);
        }
    } else if (stale) {
        note_describe_owed(control);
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
    collect_region(control, previous.get(), current, false);
    return true;
}

void Window::check_localized_claim(const Control& control, const detail::DisplayChunk& previous,
                                        const detail::DisplayChunk& current, const Rect area) {
    detail::RecordingPainter& measurer = engine_recorders().presenting;
    measurer.reset(text_metrics_provider_, DeviceScale{scale()});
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
    if (same) return;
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
    message += frame_phases_.innermost(phase) ? detail::frame_phase_name(phase) : "none";
    message += " (depth ";
    append_number_text(message, stxlib::text::to_text(frame_phases_.depth()));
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
        message += std::to_string(static_cast<unsigned>(previous.commands()[before[at].index].operation));
        message += " at ";
        append_rect_text(message, before[at].placed);
    }
    if (at < after.size()) {
        message += "; after: #";
        message += std::to_string(after[at].index);
        message += " op ";
        message += std::to_string(static_cast<unsigned>(current.commands()[after[at].index].operation));
        message += " at ";
        append_rect_text(message, after[at].placed);
    }
    if (at == shared && before.size() == after.size()) {
        message += "; same places and operations: an argument or payload differs";
        // The first command changed in place, and in what.
        for (std::size_t position = 0U; position < shared; ++position) {
            const std::string_view field = detail::display_command_difference(
                previous.commands()[before[position].index], current.commands()[after[position].index]);
            if (field.empty()) continue;
            message += "; first: #";
            message += std::to_string(after[position].index);
            message += " op ";
            message += std::to_string(static_cast<unsigned>(current.commands()[after[position].index].operation));
            message += " at ";
            append_rect_text(message, after[position].placed);
            message += ", its ";
            message += field;
            break;
        }
    }
    detail::fail_fast("surface_root.localized_mark", message);
}

void Window::run_present_engine() {
    if (!segment_.frame_bits_pending(detail::tracker::FrameBit::present_owed)) {
        explicit_presentations_.clear();
        whole_presentations_.clear();
        variant_presentations_.clear();
        return;
    }
    engine_indices_.clear();
    static_cast<void>(segment_.take_frame_bits(detail::tracker::FrameBit::present_owed, engine_indices_));
    const detail::FramePhaseScope describing(frame_phases_, detail::FramePhase::describing);
    for (const std::uint32_t index : engine_indices_) {
        detail::tracker::Record* const record = segment_.record_at_index(index);
        if (record == nullptr) continue;
        Control& control = detail::ControlTreeAccess::control_of(*record);
        const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(control);
        // Not shown: its presentation is deferred as a description
        // (describe_deferred), given back when a shown bit clears; its old
        // chunk is never shown again unchanged. Described again this frame,
        // or owing that: its description wins over a variant made current
        // before layout.
        if (!shown_for_describe(control)) {
            segment_.set_frame_bit(slot, detail::tracker::FrameBit::describe_deferred);
            continue;
        }
        if (segment_.frame_bit(slot, detail::tracker::FrameBit::describe_owed) ||
            segment_.frame_bit(slot, detail::tracker::FrameBit::describe_deferred) ||
            has_dirty(detail::ControlTreeAccess::root_dirty(control), Dirty::paint)) {
            continue;
        }
        const std::shared_ptr<const detail::DisplayChunk> previous = detail::ControlTreeAccess::root_display_chunk(control);
        const Rect arranged = control.committed_arranged_bounds();
        const Rect logical{0.0, 0.0, arranged.width, arranged.height};
        std::uint64_t rebuilt = 0U;
        const bool presented = present_again(control, detail::ControlTreeAccess::root_frame_scale(control),
                                             detail::ControlTreeAccess::placed_plane(control), logical, rebuilt);
        if (!presented) {
            // Nothing to present from any more: described at the next frame.
            detail::ControlTreeAccess::root_dirty(control) |= Dirty::paint;
            segment_.set_frame_bit(slot, detail::tracker::FrameBit::describe_owed);
            touch_paint();
            continue;
        }
        ++frame_presented_;
        engine_chunks_rebuilt_ += rebuilt;
        // Asked for with explicit regions only (engine parts' extents,
        // placed at the settle): nothing more. A remembered variant made
        // current collects only where its chunk draws differently from the
        // shown one (draws_same_as compares raster digests and image
        // revisions). Else the region is collected whether or not the
        // commands compare equal: an engine part may draw new pixels under
        // the same raster.
        const bool variant = std::find(variant_presentations_.begin(), variant_presentations_.end(), slot) !=
                             variant_presentations_.end();
        const bool whole = std::find(whole_presentations_.begin(), whole_presentations_.end(), slot) !=
                           whole_presentations_.end();
        const bool explicit_only = !variant && std::find(explicit_presentations_.begin(),
                                                         explicit_presentations_.end(), slot) !=
                                                   explicit_presentations_.end();
        if (!explicit_only) {
            const bool always = !(variant && !whole);
            collect_region(control, previous.get(), detail::ControlTreeAccess::root_display_chunk(control).get(),
                           always);
        }
    }
    explicit_presentations_.clear();
    whole_presentations_.clear();
    variant_presentations_.clear();
    engine_indices_.clear();
    engine_recorders().presenting.reset(nullptr, DeviceScale{});
}

void Window::describe_for_capture(const std::span<const Control::Ptr> roots) {
    if (!detail::retained_presenting() || transient_recording_scale_ > 0.0) return;
    // First the controls the capture shows that owe a description, by slot
    // (no routine runs while the tree is walked); then each is described.
    engine_indices_.clear();
    for (const Control::Ptr& subtree : roots) {
        if (!subtree || !(*subtree).is_alive() || !detail::ControlTreeAccess::indexed_by(*subtree, segment_)) continue;
        detail::SubtreeWalk walk(*subtree);
        for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
            if (!detail::ControlTreeAccess::indexed_by(*current, segment_) || hidden_now(*current)) {
                walk.skip_children();
                continue;
            }
            const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(*current);
            const std::shared_ptr<const detail::DisplayChunk>& chunk = detail::ControlTreeAccess::root_display_chunk(*current);
            const Rect arranged = (*current).committed_arranged_bounds();
            const Rect logical{0.0, 0.0, arranged.width, arranged.height};
            // Shown is forced for what the capture shows: a deferred
            // description is owed here too.
            const bool owed = segment_.frame_bit(slot, detail::tracker::FrameBit::describe_owed) ||
                              segment_.frame_bit(slot, detail::tracker::FrameBit::describe_deferred) || !chunk ||
                              !((*chunk).logical_bounds() == logical) ||
                              !(detail::ControlTreeAccess::root_recorded_frame_scale(*current) ==
                                detail::ControlTreeAccess::root_frame_scale(*current));
            if (!owed || detail::ControlTreeAccess::initializing(*current)) continue;
            engine_indices_.push_back(slot.index);
        }
    }
    const detail::FramePhaseScope describing(frame_phases_, detail::FramePhase::describing);
    // A capture's descriptions are not the window's paint pass's: its
    // counters stand as they were (engine_chunks_rebuilt_).
    const std::uint64_t rebuilt_before = engine_chunks_rebuilt_;
    const std::uint64_t consumed_before = engine_invalidations_consumed_;
    for (const std::uint32_t index : engine_indices_) {
        detail::tracker::Record* const record = segment_.record_at_index(index);
        if (record == nullptr) continue;
        Control& control = detail::ControlTreeAccess::control_of(*record);
        const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(control);
        segment_.reset_frame_bit(slot, detail::tracker::FrameBit::describe_deferred);
        static_cast<void>(describe_control(control, slot, false));
    }
    engine_chunks_rebuilt_ = rebuilt_before;
    engine_invalidations_consumed_ = consumed_before;
    engine_indices_.clear();
    engine_recorders().specifying.reset(nullptr, DeviceScale{});
}

void Window::present_backplane_readers(const bool again) {
    if (backplane_readers_owed_.empty()) return;
    std::vector<std::size_t> owed{};
    owed.swap(backplane_readers_owed_);
    EngineDamage damaged{};
    for (const std::size_t slot : owed) {
        const EnginePartRecord* const record = engine_parts_.record_in_slot(slot);
        if (record == nullptr || !(*record).reads_backplane) continue;
        static_cast<void>(damage_engine_part(*record, damaged));
    }
    if (damaged.parts > 0U) metrics_.record_engine_input_damage(damaged.parts, damaged.area);
    if (!again) return;
    run_describe_engine();
    run_present_engine();
    // Readers this second round damaged (glass over glass on the backplane)
    // are owed to the next frame, never a third round.
    present_backplane_readers(false);
}

void Window::refresh_frame_plan() {
    if (!frame_plan_) {
        std::unique_ptr<detail::FramePlan> made = std::make_unique<detail::FramePlan>();
        frame_plan_.reset(made.release());
    }
    detail::FramePlan& plan = *frame_plan_;
    if (plan.scale != scale_) plan.whole = true;
    if (plan.whole) {
        for (std::size_t list = 0U; list < paint_plane_count; ++list) {
            plan_pictures_of(list, 0U, draw_order_[list].size(), plan.pictures);
            plan.lists[list].rebuild(plan.pictures, static_cast<PaintPlane>(list));
        }
        plan.whole = false;
        plan.scale = scale_;
    } else {
        // Each range noted since (a picture recorded again, a subtree
        // rewritten), in the order noted; overlapping ranges place twice.
        for (const detail::PlanRange& range : plan.ranges) {
            const std::size_t list = range.plane;
            detail::FramePlanList& lists = plan.lists[list];
            plan_pictures_of(list, range.begin, range.end, plan.pictures);
            const bool replaced = plan.pictures.size() == static_cast<std::size_t>(range.end - range.begin) &&
                                  lists.replace(range.begin, plan.pictures, static_cast<PaintPlane>(list));
            if (!replaced) {
                plan_pictures_of(list, 0U, draw_order_[list].size(), plan.pictures);
                lists.rebuild(plan.pictures, static_cast<PaintPlane>(list));
            }
        }
    }
    plan.ranges.clear();
    // A list placed from another draw order than the current one (an entry
    // count that differs) is placed whole.
    for (std::size_t list = 0U; list < paint_plane_count; ++list) {
        detail::FramePlanList& lists = plan.lists[list];
        if (lists.entry_count() != draw_order_[list].size()) {
            plan_pictures_of(list, 0U, draw_order_[list].size(), plan.pictures);
            lists.rebuild(plan.pictures, static_cast<PaintPlane>(list));
        }
        lists.settle();
        frame_plan_placed_ += lists.take_placed();
    }
}

} // namespace gui_forms
