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
#include "gui_forms/window.hpp"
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
#include "../model_sign/model_sign_state.hpp"
#include "../overlay/overlay_attachment.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <atomic>
#include <chrono>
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

void SurfaceRoot::set_framebuffer_painter(Painter* const painter) {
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

SurfaceRoot::CapturePaintLease::CapturePaintLease(SurfaceRoot& root, const double capture_scale) noexcept
    : root_(root) {
    root_.paint_phase_ = detail::paint_phase_begun(root_.paint_phase_, detail::PaintPhase::capturing);
    root_.transient_recording_scale_ = capture_scale != root_.scale_ ? capture_scale : 0.0;
}

SurfaceRoot::CapturePaintLease::~CapturePaintLease() {
    root_.paint_phase_ = detail::PaintPhase::idle;
    root_.transient_recording_scale_ = 0.0;
    // Fills an image atlas deferred during the capture, then the input
    // deferred during it, as paint's end does (neither throws).
    if (root_.resources_) (*root_.resources_).apply_deferred_image_fills();
    root_.schedule_deferred_input_drain();
}

// Four stages: validate the request; record the subtree's planes into one
// display chunk; replay that chunk into an offscreen framebuffer; copy the
// pixels into the image registry as premultiplied BGRA.
stxlib::Optional<ControlSnapshot> SurfaceRoot::snapshot_control(const Control::Ptr& control, const double scale) {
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
    // A capture borrows the window's backplane at its scale, made here
    // (when not held already), before its walk records anything that reads
    // it; after one at another scale the next frame makes the window's own
    // again.
    make_window_backplane(DeviceScale{scale});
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

bool SurfaceRoot::release_control_snapshot(ImageId image) {
    require_root_thread("release_control_snapshot");
    // The repainting removal: a stamp that showed the picture may still be
    // in a retained chunk.
    const bool removed = (*resources_).remove_image(image);
    return removed;
}

// The sequence paint() presents, over the whole window and without its
// damage bookkeeping: the backplane, the content's planes, the overlays'
// planes, then the band; replayed offscreen and copied out.
std::optional<WindowCapture> SurfaceRoot::capture_window(const WindowCaptureOptions& options) {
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
    // A capture borrows the window's backplane at its scale, made here
    // (when not held already), before its walk records anything that reads
    // it; after one at another scale the next frame makes the window's own
    // again.
    make_window_backplane(DeviceScale{scale});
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
std::optional<WindowCapture> SurfaceRoot::capture_control(const Control::Ptr& control,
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
    // A capture borrows the window's backplane at its scale, made here
    // (when not held already), before its walk records anything that reads
    // it; after one at another scale the next frame makes the window's own
    // again.
    make_window_backplane(DeviceScale{scale});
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

void SurfaceRoot::gather_owned_overlays(const Control& subtree, std::vector<Control::Ptr>& roots) const {
    roots.clear();
    for (const std::shared_ptr<detail::OverlayAttachment>& overlay : overlays_) {
        const Control::Ptr owner = (*overlay).owner();
        const Control::Ptr root = (*overlay).overlay();
        if (!owner || !root) continue;
        // The owner's ancestor chain, bounded by maximum_control_tree_depth
        // (the tree refuses deeper attachments).
        bool inside = false;
        for (const Control* current = owner.get(); current != nullptr; current = detail::ControlTreeAccess::parent_link_(*current)) {
            if (current == &subtree) {
                inside = true;
                break;
            }
        }
        if (inside) roots.push_back(root);
    }
}

bool encode_window_capture_png(const WindowCapture& capture, std::vector<std::byte>& png) {
    png.clear();
    const std::uint64_t row = static_cast<std::uint64_t>(capture.pixel_width) * 4U;
    const std::uint64_t needed = row * capture.pixel_height;
    if (capture.pixel_width == 0U || capture.pixel_height == 0U || capture.bgra.size() < needed) return false;
    image::PngEncodeInput input;
    input.width = capture.pixel_width;
    input.height = capture.pixel_height;
    input.row_bytes = row;
    input.pixels = std::span<const std::byte>(capture.bgra.data(), static_cast<std::size_t>(needed));
    input.order = image::PngChannelOrder::bgra;
    input.alpha = image::PngSourceAlpha::premultiplied;
    const bool encoded = image::encode_png(input, png);
    if (!encoded) {
        png.clear();
        return false;
    }
    // The capture opens at its real size: its density is its scale.
    static_cast<void>(image::mark_png_scale(png, capture.scale));
    return true;
}

std::unique_ptr<PaintFramebuffer> SurfaceRoot::create_framebuffer(const Size logical_size, const double scale) {
    require_root_thread("create_framebuffer");
    std::unique_ptr<PaintFramebuffer> result{};
    if (framebuffer_painter_ != nullptr) {
        result = (*framebuffer_painter_).create_framebuffer(logical_size, scale);
    }
    return result;
}

// Audit C1: a paint records a checkpoint only where it replaces a chunk
// (paint_recursive), not for every control of the tree. Restored newest
// first, so a control rebuilt twice in one pass gets its chunk from before
// the pass; only those controls are paint-dirty again, and only their
// ancestor chains are summarised.
void SurfaceRoot::abandon_paint(std::uint64_t generation_before) {
    // Presenting ends with the abandoned pass (stage C, 2.3); the pass
    // itself ends below, once its checkpoints are restored.
    paint_phase_ = detail::paint_phase_unpresented(paint_phase_);
    recorded_ahead_.clear();
    for (PaintControlCheckpointList::reverse_iterator checkpoint = paint_checkpoints_.rbegin();
         checkpoint != paint_checkpoints_.rend(); ++checkpoint) {
        const Control::Ptr& control = (*checkpoint).control;
        if (!control || !(*control).is_alive()) continue;
        detail::ControlTreeAccess::root_display_chunk(*control) = (*checkpoint).chunk;
        note_frame_plan_picture(*control);
        // Only the control's own flag: refresh_ancestor_summaries below
        // carries it up, and stops early where a summary already holds it.
        detail::ControlTreeAccess::root_dirty(*control) |= Dirty::paint;
        // Its description is owed again (E-1).
        note_describe_owed(*control);
    }
    for (const PaintControlCheckpoint& checkpoint : paint_checkpoints_) {
        if (!checkpoint.control || !(*checkpoint.control).is_alive() ||
            !detail::ControlTreeAccess::indexed_by(*checkpoint.control, segment())) {
            continue;
        }
        refresh_ancestor_summaries(*checkpoint.control);
    }
    paint_checkpoints_.clear();
    // The chunks came back wholesale; count them again once.
    recount_display_cache();
    const std::span<const Rect> painted_rectangles = painted_rectangles_;
    display_generation_ = generation_before;
    for (std::size_t index = 0; index < painted_rectangles.size(); ++index) {
        add_damage_all_planes(painted_rectangles[index]);
    }
    dirty_after_render_ = true;
    paint_phase_ = detail::PaintPhase::idle;
    ++paint_leases_abandoned_;
    // Fills an image atlas deferred during the pass (never throws).
    if (resources_) (*resources_).apply_deferred_image_fills();
    update_display_cache_metrics();
    if (!root_ || !(*root_).is_alive()) {
        abandon_deferred_input();
    } else {
        schedule_deferred_input_drain();
    }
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

} // namespace

Rect SurfaceRoot::plane_paint_bounds(std::size_t index, Rect rectangle,
                                bool explicit_request) const {
    if (explicit_request) return rectangle;
    // Plane damage grows to whole device pixels like the painted rectangle
    // it is clipped to, so no plane paints part of a pixel it covers.
    const Rect damage = device_aligned(plane_damage_[index].bounds(), scale_);
    const Rect plane = Rect::intersection(damage, rectangle);
    return plane;
}

bool SurfaceRoot::frame_takes_transaction() const noexcept {
    // Only the blend study, which walks the frame's commands. A live
    // surface is one item of the batch (owner, 2026-12-04).
    const bool study = blend_study_mode() != BlendStudyMode::off;
    return study;
}

// The frame batch (D-3). -----------------------------------------------------

void SurfaceRoot::begin_frame_batch() noexcept {
    frame_items_.clear();
    frame_chunks_.clear();
    frame_item_slots_.clear();
    frame_effects_.clear();
    frame_open_groups_.clear();
    frame_flushed_ = 0U;
    frame_batch_commands_ = 0U;
    frame_batch_items_ = 0U;
    frame_generated_ = FrameGenerateCounts{};
    frame_kinds_.fill(0U);
    frame_gather_touched_ = 0U;
    frame_gathered_ = 0U;
    frame_hidden_ = 0U;
    frame_hidden_area_ = 0.0;
    frame_levels_ = 0U;
    frame_planned_ = false;
}

void SurfaceRoot::end_frame_batch() noexcept {
    // The items' chunks are released here, not kept to the next frame.
    frame_items_.clear();
    frame_chunks_.clear();
    frame_item_slots_.clear();
    frame_effects_.clear();
    frame_open_groups_.clear();
    frame_flushed_ = 0U;
}

void SurfaceRoot::batch_chunk(const std::shared_ptr<const detail::DisplayChunk>& chunk, const ScaleFrame& frame,
                              const Rect clip, const Rect local_clip, const Control* const owner) {
    FrameBatchItem item{};
    item.kind = FrameBatchItemKind::chunk;
    item.chunk = chunk.get();
    item.frame = frame;
    item.clip = clip;
    item.local_clip = local_clip;
    frame_items_.push_back(item);
    frame_chunks_.push_back(chunk);
    const bool indexed = owner != nullptr && detail::ControlTreeAccess::indexed_by(*owner, segment_);
    frame_item_slots_.push_back(indexed ? detail::ControlTreeAccess::link_slot(*owner) : detail::tracker::Slot{});
}

void SurfaceRoot::batch_paint_item(const std::shared_ptr<const detail::DisplayChunk>& chunk, const ScaleFrame& frame,
                                   const Rect clip, const Rect local_clip, const Control* const owner,
                                   const std::uint32_t paint_index, const std::uint32_t level) {
    FrameBatchItem item{};
    item.kind = FrameBatchItemKind::paint_item;
    item.chunk = chunk.get();
    item.frame = frame;
    item.clip = clip;
    item.local_clip = local_clip;
    item.paint_index = paint_index;
    item.level = level;
    frame_items_.push_back(item);
    frame_chunks_.push_back(chunk);
    const bool indexed = owner != nullptr && detail::ControlTreeAccess::indexed_by(*owner, segment_);
    frame_item_slots_.push_back(indexed ? detail::ControlTreeAccess::link_slot(*owner) : detail::tracker::Slot{});
}

void SurfaceRoot::batch_window_chunk(const std::shared_ptr<const detail::DisplayChunk>& chunk) {
    // A chunk whose list the window wrote itself (drawing sub-plan 9) has
    // items and no commands.
    if (!chunk || ((*chunk).commands().empty() && (*chunk).paint_list().empty())) return;
    FrameBatchItem item{};
    item.kind = FrameBatchItemKind::window_chunk;
    item.chunk = chunk.get();
    frame_items_.push_back(item);
    frame_chunks_.push_back(chunk);
    frame_item_slots_.push_back(detail::tracker::Slot{});
}

void SurfaceRoot::batch_group_begin(const Rect clip, const PaintGroup& group, const bool clipped) {
    FrameBatchItem item{};
    item.kind = FrameBatchItemKind::group_begin;
    item.clipped = clipped;
    item.isolated = group.isolated;
    item.composite = group.composite;
    item.clip = clip;
    item.bounds = group.bounds;
    if (group.effect) {
        item.effect = static_cast<std::uint32_t>(frame_effects_.size());
        frame_effects_.push_back(group.effect);
    }
    frame_open_groups_.push_back(static_cast<std::uint32_t>(frame_items_.size()));
    frame_items_.push_back(item);
    frame_chunks_.push_back(std::shared_ptr<const detail::DisplayChunk>{});
    frame_item_slots_.push_back(detail::tracker::Slot{});
}

void SurfaceRoot::batch_group_end() {
    FrameBatchItem item{};
    item.kind = FrameBatchItemKind::group_end;
    if (!frame_open_groups_.empty()) {
        // The end carries its begin's clipped (whether to restore), and the
        // begin learns where its group ends.
        const std::uint32_t begin = frame_open_groups_.back();
        frame_open_groups_.pop_back();
        item.clipped = frame_items_[begin].clipped;
        frame_items_[begin].skip = static_cast<std::uint32_t>(frame_items_.size() + 1U);
    }
    item.skip = static_cast<std::uint32_t>(frame_items_.size() + 1U);
    frame_items_.push_back(item);
    frame_chunks_.push_back(std::shared_ptr<const detail::DisplayChunk>{});
    frame_item_slots_.push_back(detail::tracker::Slot{});
}

void SurfaceRoot::flush_frame_batch(Painter& painter) {
    const std::size_t begin = frame_flushed_;
    const std::size_t end = frame_items_.size();
    if (begin >= end) return;
    frame_stale_.assign(end - begin, 0U);
    FrameBatch batch{};
    batch.items = std::span<const FrameBatchItem>(frame_items_).subspan(begin, end - begin);
    batch.effects = std::span<const std::shared_ptr<const PaintGroupEffect>>(frame_effects_);
    batch.rectangles = std::span<const Rect>(painted_rectangles_);
    batch.scale = transient_recording_scale_ > 0.0 ? transient_recording_scale_ : scale_;
    batch.stale = std::span<std::uint8_t>(frame_stale_);
    batch.generated = &frame_generated_;
    frame_flushed_ = end;
    // K-2: each chunk's products made for where it is drawn, before the
    // draw (Painter::prepare_commands), by a painter that keeps them; a
    // chunk already prepared for this scale and subpixel phase is not
    // prepared again. Serial, before the draw: draws then only read.
    const FrameTime preparing = FrameClock::now();
    if (&painter != preparing_painter_ || preparing_capture_) {
        preparing_painter_ = &painter;
        preparing_epoch_ = detail::next_preparation_epoch();
        preparing_capture_ = false;
    }
    for (std::size_t index = begin; index < end; ++index) {
        // A paint item's chunk is prepared whole, as a chunk item at the
        // same placement (an item drawn by its call replays that command).
        FrameBatchItem item = frame_items_[index];
        if (item.kind == FrameBatchItemKind::paint_item) item.kind = FrameBatchItemKind::chunk;
        const bool chunk_item = item.kind == FrameBatchItemKind::chunk || item.kind == FrameBatchItemKind::window_chunk;
        if (!chunk_item || item.chunk == nullptr) continue;
        if ((*item.chunk).prepared_for(item.frame, batch.scale, preparing_epoch_)) continue;
        if (painter.prepare_commands(item, batch.scale)) {
            (*item.chunk).note_prepared(item.frame, batch.scale, preparing_epoch_);
            ++frame_chunks_prepared_;
        }
    }
    frame_prepare_nanoseconds_ += static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(FrameClock::now() - preparing).count());
    frame_batch_commands_ += painter.draw_frame(batch);
    frame_batch_items_ += end - begin;
    // The state calls the default issues around the items, and the chunks'
    // own (D-0's count, as the walk counted them before the batch).
    for (std::size_t index = begin; index < end; ++index) {
        const FrameBatchItem& item = frame_items_[index];
        if (item.kind == FrameBatchItemKind::chunk && item.chunk != nullptr) {
            frame_state_calls_ += (item.frame.scale == 1.0 ? 4U : 0U) + (*item.chunk).state_commands();
        } else if (item.kind == FrameBatchItemKind::window_chunk && item.chunk != nullptr) {
            frame_state_calls_ += (*item.chunk).state_commands();
        } else if (item.kind == FrameBatchItemKind::group_begin && item.clipped) {
            frame_state_calls_ += 3U;
        } else if (item.kind == FrameBatchItemKind::paint_item && item.frame.scale == 1.0) {
            // A run of one chunk's paint items shares one save, translate,
            // clip and restore.
            const FrameBatchItem* const previous = index > begin ? &frame_items_[index - 1U] : nullptr;
            const bool opens = previous == nullptr || (*previous).kind != FrameBatchItemKind::paint_item ||
                               (*previous).chunk != item.chunk || (*previous).frame != item.frame ||
                               !((*previous).local_clip == item.local_clip);
            if (opens) frame_state_calls_ += 4U;
        }
    }
    // A stale prepared text drew nothing: its control is owed a
    // description (after the call: the painter runs no control code).
    for (std::size_t offset = 0U; offset < frame_stale_.size(); ++offset) {
        if (frame_stale_[offset] == 0U) continue;
        detail::tracker::Record* const record = segment_.record_at(frame_item_slots_[begin + offset]);
        if (record != nullptr) note_stale_prepared_text(detail::ControlTreeAccess::control_of(*record));
    }
}

double SurfaceRoot::window_recording_scale() const noexcept {
    const double scale = transient_recording_scale_ > 0.0 ? transient_recording_scale_ : scale_;
    return scale;
}

void SurfaceRoot::emit_backplane(Painter* const direct, const Rect rectangle, const SurfaceMaterial& backplane,
                                 const bool starts_clear) {
    if (direct != nullptr) {
        flush_frame_batch(*direct);
        paint_backplane_rectangle(*direct, rectangle, backplane, starts_clear);
        return;
    }
    // The kept chunks hold while the key holds; one per rectangle.
    const double scale = window_recording_scale();
    const bool same_key = backplane_chunk_material_.has_value() && *backplane_chunk_material_ == backplane &&
                          backplane_chunk_size_ == client_extent_.size() && backplane_chunk_scale_ == scale &&
                          backplane_chunk_clear_ == starts_clear;
    if (!same_key) {
        backplane_chunks_.clear();
        backplane_chunk_material_ = backplane;
        backplane_chunk_size_ = client_extent_.size();
        backplane_chunk_scale_ = scale;
        backplane_chunk_clear_ = starts_clear;
    }
    for (const BackplaneChunk& kept : backplane_chunks_) {
        if (kept.rectangle == rectangle) {
            batch_window_chunk(kept.chunk);
            return;
        }
    }
    // Drawing sub-plan 9: a baked backplane is written as a pixels item,
    // with no recorder; one that does not bake is recorded as before.
    std::shared_ptr<const detail::DisplayChunk> written = backplane_items_chunk(rectangle, backplane, starts_clear);
    if (written) {
        BackplaneChunk kept{};
        kept.rectangle = rectangle;
        kept.chunk = std::move(written);
        if (backplane_chunks_.size() >= 8U) backplane_chunks_.erase(backplane_chunks_.begin());
        backplane_chunks_.push_back(kept);
        batch_window_chunk(kept.chunk);
        return;
    }
    // Recorded, its material baked by the recorder (a pixels item of the
    // chunk's list, LEGACY_INVENTORY R1) or painted as layers when it does
    // not bake. The last chunk's material raster is taken again when it was
    // baked over the same box at the same scale (inherit_caches): the
    // material spans the window, so every rectangle shares one raster.
    detail::RecordingPainter recorder(text_metrics_provider_, DeviceScale{scale});
    if (!backplane_chunks_.empty()) recorder.inherit_caches(backplane_chunks_.back().chunk);
    paint_backplane_rectangle(recorder, rectangle, backplane, starts_clear);
    const Rect window_bounds{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    BackplaneChunk made{};
    made.rectangle = rectangle;
    made.chunk = recorder.finish(display_generation_, PaintPlane::backplane, window_bounds);
    // A few rectangles kept: a frame's damage seldom has more.
    if (backplane_chunks_.size() >= 8U) backplane_chunks_.erase(backplane_chunks_.begin());
    backplane_chunks_.push_back(made);
    batch_window_chunk(made.chunk);
}

bool SurfaceRoot::emit_wash_begin(Painter* const direct, const Rect bounds) {
    if (direct != nullptr) {
        flush_frame_batch(*direct);
        const bool begun = begin_content_wash(*direct, bounds);
        return begun;
    }
    // begin_content_wash's group, as a batch item: unclipped, as it was.
    PaintGroup group{};
    if (!content_wash_group(bounds, group)) return false;
    batch_group_begin(bounds, group, false);
    return true;
}

void SurfaceRoot::emit_wash_end(Painter* const direct) {
    if (direct != nullptr) {
        flush_frame_batch(*direct);
        (*direct).end_group();
        return;
    }
    batch_group_end();
}

void SurfaceRoot::emit_veil(Painter* const direct, const std::span<const Rect> painted) {
    if (direct != nullptr) {
        flush_frame_batch(*direct);
        paint_model_veil(*direct, painted);
        return;
    }
    // Recorded each frame it draws: its inputs (the rectangles) change.
    if (!model_sign_ || !(*model_sign_).veil_shown || presentation_settings_.high_contrast) return;
    // Drawing sub-plan 9: written as items, with no recorder.
    std::shared_ptr<const detail::DisplayChunk> written = veil_items_chunk(painted);
    if (written) {
        veil_recorded_.reset();
        batch_window_chunk(written);
        return;
    }
    // Recorded, materials baked by the recorder (LEGACY_INVENTORY R1), the
    // last recording's rasters taken again where they match.
    detail::RecordingPainter recorder(text_metrics_provider_, DeviceScale{window_recording_scale()});
    if (veil_recorded_) recorder.inherit_caches(veil_recorded_);
    paint_model_veil(recorder, painted);
    const Rect window_bounds{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    veil_recorded_ = recorder.finish(display_generation_, PaintPlane::overlay, window_bounds);
    batch_window_chunk(veil_recorded_);
}

void SurfaceRoot::emit_band(Painter* const direct, const std::span<const Rect> painted) {
    if (direct != nullptr) {
        flush_frame_batch(*direct);
        paint_band(*direct, painted);
        return;
    }
    // Recorded each frame it draws: its inputs (the rectangles, its
    // animation's phase) change. No band reserved: nothing recorded.
    const Insets& widths = band_.reserved;
    const bool reserved = widths.left > 0.0 || widths.top > 0.0 || widths.right > 0.0 || widths.bottom > 0.0;
    if (!reserved) return;
    // Drawing sub-plan 9: written as items, with no recorder, unless the
    // band is textured (its material is painted through the recorder).
    std::shared_ptr<const detail::DisplayChunk> written = band_items_chunk(painted);
    if (written) {
        band_recorded_.reset();
        batch_window_chunk(written);
        return;
    }
    // A textured band: recorded, its material baked by the recorder (a
    // pixels item, LEGACY_INVENTORY R1). It is recorded each frame it draws,
    // so the last recording's raster is taken again when the material, its
    // box and the scale match (inherit_caches): one bake, not one a frame.
    detail::RecordingPainter recorder(text_metrics_provider_, DeviceScale{window_recording_scale()});
    if (band_recorded_) recorder.inherit_caches(band_recorded_);
    paint_band(recorder, painted);
    const Rect window_bounds{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    band_recorded_ = recorder.finish(display_generation_, PaintPlane::overlay, window_bounds);
    batch_window_chunk(band_recorded_);
}

bool SurfaceRoot::has_plane_damage() const noexcept {
    for (const DamageRegion& damage : plane_damage_) {
        if (!damage.empty()) return true;
    }
    return false;
}

bool SurfaceRoot::paint_pending() const noexcept {
    if (dirty_after_render_) return true;
    if (segment_.pending(detail::tracker::DirtyKind::paint) ||
        segment_.pending(detail::tracker::DirtyKind::states) || !pending_local_damage_.empty() ||
        !pending_content_gathers_.empty()) {
        return true;
    }
    // Work the frame's engines owe (E-3): a description or a presentation
    // still owed after a settle. The reference path (retained presenting
    // off) runs no describe engine: it records what its walk reaches, and a
    // bit left on a control the walk never reaches (outside the client
    // area, hidden) owes it nothing.
    if (detail::retained_presenting() &&
        (segment_.frame_bits_pending(detail::tracker::FrameBit::describe_owed) ||
         segment_.frame_bits_pending(detail::tracker::FrameBit::present_owed) ||
         segment_.frame_bits_pending(detail::tracker::FrameBit::describe_next))) {
        return true;
    }
    if (!next_frame_damage_.empty()) return true;
    const bool damaged = has_plane_damage();
    return damaged;
}

namespace {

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

} // namespace

void SurfaceRoot::note_inline_with_theme(const Control& control) {
    if (inline_with_theme_reported_) return;
    inline_with_theme_reported_ = true;
    theme_language::ThemeDiagnostic warning{};
    warning.code = theme_language::DiagnosticCode::inline_with_theme;
    warning.file = "inline:" + std::string(control.stable_id().value());
    theme_language::ThemeDiagnosticList list{};
    list.add(std::move(warning));
    theme_language::write_theme_diagnostics(list, stderr);
}

stxlib::Optional<PartRecordHandle> SurfaceRoot::note_engine_part(const Control& control, const PartKey& key,
                                                         AnatomyStateSet states) {
    // A keyed part noted during a specification run was painted at once
    // (past the bound, through a painter wrapping the specifying one): its
    // transitions cannot advance from the entries (stage B, 2.4).
    if (specifying_parts_ != nullptr) note_specification_painted_at_once();
    // By owner key and part identity (stage B, 2.4): the subject's slot, so
    // that a fixed part's lookup builds no text.
    const bool indexed = detail::ControlTreeAccess::indexed_by(control, segment_);
    const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(control);
    const PartOwnerKey owner{slot.index, slot.generation};
    const PartRecordAcquisition acquired = indexed ? engine_parts_.acquire(owner, control.stable_id().value(), key)
                                                   : engine_parts_.acquire(control.stable_id().value(), key);
    if (acquired.created) metrics_.record_engine_part_created(key.index_fallback(), engine_parts_.record_count());
    if (acquired.evicted > 0U) metrics_.record_engine_parts_evicted(acquired.evicted, engine_parts_.record_count());
    EnginePartRecord* const record = engine_parts_.record(acquired.handle);
    if (record == nullptr) return stxlib::Optional<PartRecordHandle>::none();
    // time_in_state counts from the paint that first shows new states.
    if (acquired.created || !((*record).states == states)) (*record).state_entered = motion_clock_.now();
    (*record).states = states;
    // The paint in progress, counted as the paints completed before it.
    (*record).last_painted = paint_leases_completed_;
    const stxlib::Optional<PartRecordHandle> result = stxlib::Optional<PartRecordHandle>::of(acquired.handle);
    return result;
}

PartRasterResult SurfaceRoot::engine_part_raster(PartRecordHandle handle, const PartRasterRequest& request) {
    const PartRasterResult result = engine_parts_.raster_for(handle, request, paint_leases_completed_);
    // A procedural pattern it asked for is generated in an idle frame (E10).
    if (engine_parts_.patterns_waiting()) arm_engine_idle();
    return result;
}

std::shared_ptr<const PartRaster> SurfaceRoot::engine_finish_tile(PartRecordHandle waiter, const FinishTileKey& key) {
    std::shared_ptr<const PartRaster> tile = engine_parts_.finish_tile(key, waiter, paint_leases_completed_);
    // A tile not held is painted in an idle frame.
    if (engine_parts_.finish_tiles_waiting()) arm_engine_idle();
    return tile;
}

void SurfaceRoot::engine_queue_keyframe(const PartRasterRequest& request) {
    engine_parts_.queue_idle_keyframe(request);
    if (engine_parts_.idle_keyframes_waiting()) arm_engine_idle();
}

void SurfaceRoot::arm_engine_idle() {
    for (const std::shared_ptr<gui_forms::detail::ScheduledFrameRequest>& scheduled : frame_requests_) {
        if ((*scheduled).connected() && (*scheduled).kind == detail::FrameRequestKind::engine_idle) return;
    }
    compact_frame_requests();
    if (frame_requests_.size() >= maximum_scheduled_frame_requests) return;
    const FrameTime first = motion_clock_.now() + motion_frame_interval;
    std::shared_ptr<gui_forms::detail::ScheduledFrameRequest> idle = gui_forms::detail::make_library_shared<detail::ScheduledFrameRequest>(
        detail::FrameRequestKind::engine_idle, Control::WeakPtr{}, first, motion_frame_interval);
    frame_requests_.push_back(std::move(idle));
    metrics_.record_frame_request();
    // Usually armed while painting, after the host armed its wake.
    request_schedule_wake();
}

PartRasterResult SurfaceRoot::engine_unkeyed_raster(const PartRasterRequest& request) {
    const std::uint64_t awaits = engine_parts_.unrecorded_awaits();
    const PartRasterResult result = engine_parts_.raster_without_record(request, paint_leases_completed_);
    // Who drew a ground awaiting a pattern (invalidation study C7): the
    // control being recorded, repainted alone when the pattern is made.
    if (engine_parts_.unrecorded_awaits() != awaits) note_pattern_drawer(recording_control_);
    if (engine_parts_.patterns_waiting()) arm_engine_idle();
    return result;
}

void SurfaceRoot::paint_backplane_rectangle(Painter& candidate, const Rect rectangle,
                                       const SurfaceMaterial& backplane, const bool starts_clear) {
    const Rect window_bounds{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    candidate.save();
    candidate.clip_rect(rectangle);
    if (starts_clear) {
        PaintGroup cleared{};
        cleared.bounds = rectangle;
        cleared.composite = PaintGroupComposite::copy;
        cleared.isolated = true;
        candidate.begin_group(cleared);
        paint_backplane_material(candidate, window_bounds, backplane);
        candidate.end_group();
    } else {
        paint_backplane_material(candidate, window_bounds, backplane);
    }
    candidate.restore();
}

bool SurfaceRoot::bake_backplane(const Rect window_bounds, const SurfaceMaterial& backplane) {
    const bool bakes = !window_bounds.empty() && valid_surface_material(backplane) && backplane.finish == 0.0 &&
                       detail::material_painting(backplane) == detail::MaterialPainting::kernel;
    if (!bakes) return false;
    const std::optional<SurfaceMaterial> stripped = detail::material_as_painted(backplane);
    const SurfaceMaterial& material = stripped ? *stripped : backplane;
    const Size size{window_bounds.width, window_bounds.height};
    const bool kept = backplane_baked_raster_ && *backplane_baked_material_ == material &&
                      backplane_baked_size_ == size && (*backplane_baked_raster_).scale() == DeviceScale{scale_};
    if (kept) return true;
    backplane_baked_raster_.reset();
    backplane_baked_material_.reset();
    const double outset = detail::material_raster_outset(material);
    std::shared_ptr<const PartRaster> raster = detail::bake_material_raster(material, size, DeviceScale{scale_}, outset);
    if (!raster) return false;
    backplane_baked_raster_ = std::move(raster);
    backplane_baked_material_ = gui_forms::detail::make_library_shared<const SurfaceMaterial>(material);
    backplane_baked_size_ = size;
    backplane_baked_outset_ = outset;
    return true;
}

void SurfaceRoot::paint_backplane_material(Painter& candidate, const Rect window_bounds,
                                           const SurfaceMaterial& backplane) {
    if (!bake_backplane(window_bounds, backplane)) {
        paint_surface_material(candidate, window_bounds, backplane);
        return;
    }
    candidate.draw_baked_surface_material(window_bounds, backplane_baked_material_, backplane_baked_raster_,
                                          backplane_baked_outset_);
}

std::size_t SurfaceRoot::covering_plane(const Rect rectangle, const bool explicit_request,
                                   std::vector<Control::Ptr>& path) const {
    for (std::size_t index = paint_plane_count; index > 0U; --index) {
        const std::size_t plane_index = index - 1U;
        // A plane paints the whole rectangle when asked to or when its
        // damage holds it (plane_paint_bounds).
        const bool whole =
            explicit_request || device_aligned(plane_damage_[plane_index].bounds(), scale_).contains(rectangle);
        if (!whole) continue;
        path.clear();
        if (find_paint_cover(root_, parent_frame_of(*root_), rectangle, static_cast<PaintPlane>(plane_index), path)) return plane_index;
    }
    return paint_plane_count;
}

void SurfaceRoot::paint_plane_rectangle(const std::size_t index, const Rect rectangle,
                                   const bool explicit_request, std::vector<Control::Ptr>& path,
                                   std::uint64_t& visited_nodes, std::uint64_t& painted_controls,
                                   std::uint64_t& consumed_invalidations, std::uint64_t& chunks_rebuilt,
                                   std::uint64_t& chunks_reused) {
    const Rect plane_bounds = plane_paint_bounds(index, rectangle, explicit_request);
    if (plane_bounds.empty()) return;
    const PaintPlane plane = static_cast<PaintPlane>(index);
    // From the control that covers what the plane paints here, when one does.
    path.clear();
    if (find_paint_cover(root_, parent_frame_of(*root_), plane_bounds, plane, path)) {
        paint_from_cover(path, plane_bounds, plane, visited_nodes, painted_controls,
                         consumed_invalidations, chunks_rebuilt, chunks_reused);
        return;
    }
    paint_recursive(root_, parent_frame_of(*root_), plane_bounds, plane, visited_nodes, painted_controls,
                    consumed_invalidations, chunks_rebuilt, chunks_reused);
}

void SurfaceRoot::draw_from_order(Painter* const direct, const std::span<const Rect> painted,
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

void SurfaceRoot::count_blend_frame(const detail::DisplayChunk& transaction, Painter& painter,
                                    const std::span<const Rect> painted, const Rect window_bounds) noexcept {
    BlendFrameCounters counted{};
    try {
        if (!blend_planes_) blend_planes_ = std::make_unique<BlendStudyPlanes>();
        // The window's device extent, as its raster is sized: whole device
        // pixels, outward. Beyond the study's limit begin_frame refuses.
        const double device_width = std::ceil(client_extent_.width() * scale_);
        const double device_height = std::ceil(client_extent_.height() * scale_);
        const bool representable = device_width >= 0.0 && device_height >= 0.0 && device_width <= 65536.0 &&
                                   device_height <= 65536.0;
        const std::uint32_t width = representable ? static_cast<std::uint32_t>(device_width) : 0U;
        const std::uint32_t height = representable ? static_cast<std::uint32_t>(device_height) : 0U;
        blend_painted_.clear();
        for (const Rect rectangle : painted) blend_painted_.push_back(detail::device_outward(rectangle, scale_));
        BlendStudyPlanes& planes = *blend_planes_;
        if (planes.begin_frame(width, height, blend_painted_)) {
            detail::count_display_blend(transaction, painter, window_bounds, scale_, planes);
        }
        counted = planes.end_frame(blend_painted_);
    } catch (const std::exception&) {
        // The study is diagnostics: a frame it cannot count (storage, or a
        // painter's measurement failing) is counted as refused, and the
        // paint goes on.
        counted = BlendFrameCounters{};
        counted.refused = 1U;
    }
    blend_last_ = counted;
    blend_frame_pending_ = true;
}

void SurfaceRoot::set_blend_study(const stxlib::Optional<BlendStudyMode> mode) {
    require_root_thread("blend study setting");
    blend_study_setting_ = mode;
    if (blend_study_mode() == BlendStudyMode::off) blend_planes_.reset();
}

BlendStudyMode SurfaceRoot::blend_study_mode() const noexcept {
    const BlendStudyMode mode = blend_study_setting_.value_or(blend_study_default());
    return mode;
}

BlendStudySnapshot SurfaceRoot::blend_study_snapshot() const noexcept {
    BlendStudySnapshot snapshot{};
    snapshot.mode = blend_study_mode();
    snapshot.frames = blend_frames_;
    snapshot.last = blend_last_;
    snapshot.totals = blend_totals_;
    return snapshot;
}

void SurfaceRoot::reset_blend_study() noexcept {
    blend_frames_ = 0U;
    blend_last_ = BlendFrameCounters{};
    blend_totals_ = BlendFrameCounters{};
    blend_frame_pending_ = false;
}

BlendHeatMapView SurfaceRoot::blend_heat_map() const& noexcept {
    const BlendStudyMode mode = blend_study_mode();
    const bool heat = mode == BlendStudyMode::overdraw_heat_map || mode == BlendStudyMode::blend_heat_map;
    if (!heat || !blend_planes_) return BlendHeatMapView{};
    const BlendStudyPlanes& planes = *blend_planes_;
    const BlendHeatMapView view = planes.heat_map(mode);
    return view;
}

void SurfaceRoot::recording_report_cover(const Control& control, const Painter& painter, const Rect local) noexcept {
    // A control declared clear covers nothing, so that the backdrop is drawn
    // beneath it; one that reports a cover painted a full face of its own,
    // which is warned of once (the flag is the presenter's, in its slot).
    if (control.declares_clarity()) {
        if (!detail::ControlTreeAccess::indexed_by(control, segment_)) return;
        detail::tracker::PresenterRecords* records = nullptr;
        try {
            records = &detail::tracker::ensure_presenter_records(segment_, control.surface_slot());
        } catch (const std::exception&) {
            // No records for the slot (std::bad_alloc, or the segment's
            // std::logic_error for a slot it cannot hold): the warning is
            // advice; painting goes on.
            return;
        }
        if (!(*records).take_clear_face_warning()) detail::ControlTreeAccess::write_clear_face_warning(control);
        return;
    }
    note_opaque_cover(control, painter, local);
}

double SurfaceRoot::recording_surface_scale() const noexcept {
    return scale_;
}

engine_light::LightPlaneRaster* SurfaceRoot::recording_light_raster(const Control& control,
                                                                     const std::string_view part) {
    if (!detail::ControlTreeAccess::indexed_by(control, segment_)) return nullptr;
    detail::tracker::PresenterRecords& records =
        detail::tracker::ensure_presenter_records(segment_, control.surface_slot());
    // The part's ordinal among the light-plane parts of `control` in this
    // recording (recording_serial_ starts each recording's count).
    if (light_ordinal_serial_ != recording_serial_ || light_ordinal_control_ != &control) {
        light_ordinal_serial_ = recording_serial_;
        light_ordinal_control_ = &control;
        light_ordinal_ = 0U;
    }
    const std::uint32_t ordinal = light_ordinal_;
    ++light_ordinal_;
    engine_light::LightPlaneRaster& raster = records.raster_for(part, ordinal);
    return &raster;
}

void SurfaceRoot::note_opaque_cover(const Control& control, const Painter& painter, const Rect local) noexcept {
    const Painter* const recorder = recording_painter_;
    if (recording_control_ != &control || recorder != &painter) return;
    (*recording_painter_).mark_opaque_cover(local);
    // In a specification run the cover is also an entry at its place, so
    // that a recording from the entries reports it where the routine did.
    if (specifying_parts_ != nullptr) note_specified_cover(local);
}

void SurfaceRoot::open_frame() {
    if (frame_open_) return;
    advance_frame_bits();
    frame_generation_floor_ = display_generation_;
    frame_open_ = true;
}

stxlib::Optional<PaintReceipt> SurfaceRoot::paint(Painter& painter,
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

stxlib::Optional<PaintReceipt> SurfaceRoot::paint(Painter& painter,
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
stxlib::Optional<PaintReceipt> SurfaceRoot::paint_timed(Painter& painter, std::span<const Rect> rectangles,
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

stxlib::Optional<PaintReceipt> SurfaceRoot::paint_rectangles(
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
                    if (next_frame_damage_.push_copy(clipped).failed()) throw std::bad_alloc();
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
stxlib::Optional<PaintReceipt> SurfaceRoot::paint_rectangles_in_frame(Painter& painter, std::span<const Rect> rectangles,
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

void SurfaceRoot::settle_for_presenting() {
    settle_dirty();
    gather_model_veil_if_due();
    // A capture at another scale, and the reference path (retained
    // presenting off), record as the walk paints: no handover. In retained
    // presenting the engines described what is owed before the pass
    // (prepare_frame).
    if (transient_recording_scale_ > 0.0 || !detail::retained_presenting()) return;
    if (detail::published_checking()) check_presenting_validity();
    paint_phase_ = detail::paint_phase_presented(paint_phase_);
}

void SurfaceRoot::settle_capture_for_presenting(const std::span<const Control::Ptr> roots, const bool with_veil) {
    settle_dirty();
    describe_for_capture(roots);
    if (with_veil) gather_model_veil_if_due();
    if (transient_recording_scale_ > 0.0 || !detail::retained_presenting()) return;
    if (detail::published_checking()) check_presenting_validity();
    paint_phase_ = detail::paint_phase_presented(paint_phase_);
}

void SurfaceRoot::check_presenting_validity() {
    if (segment_.any_pending()) {
        detail::fail_fast("surface_root.published_checking",
                          "published checking: a touch is still pending at the handover to presenting");
    }
    std::vector<Control*> subtrees{};
    subtrees.push_back(root_.get());
    for (const std::shared_ptr<detail::OverlayAttachment>& overlay : overlays_) {
        const Control::Ptr overlay_root = (*overlay).overlay();
        if (overlay_root) subtrees.push_back(overlay_root.get());
    }
    for (Control* const subtree : subtrees) {
        if (subtree == nullptr || !(*subtree).is_alive() ||
            !detail::ControlTreeAccess::indexed_by(*subtree, segment_)) {
            continue;
        }
        detail::SubtreeWalk walk(*subtree);
        for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
            // What the presenter will not reach is not checked.
            if (!(*current).is_alive() || !(*current).visible.read() ||
                detail::ControlTreeAccess::granted_layout_collapsed(*current)) {
                walk.skip_children();
                continue;
            }
            detail::ControlTreeAccess::check_published_facts(*current);
        }
    }
}

bool SurfaceRoot::notify_presented(PaintReceipt receipt,
                              std::uint64_t duration_nanoseconds) {
    const PresentedArea unreported;
    return notify_presented(receipt, duration_nanoseconds, unreported);
}

bool SurfaceRoot::notify_presented(PaintReceipt receipt,
                              std::uint64_t duration_nanoseconds,
                              PresentedArea presented) {
    require_root_thread("paint presentation release");
    // The copy happened whether or not the receipt is newer (a tick that only
    // presents live frames repeats the presented revision).
    metrics_.record_screen_copy(presented.copy_nanoseconds);
    const bool current_epoch = receipt.surface_epoch == surface_epoch_;
    const bool complete_revision = receipt.rendered_revision != 0U &&
        receipt.rendered_revision <= rendered_revision_;
    const bool monotonic = receipt.rendered_revision > presented_revision_;
    if (!current_epoch || !complete_revision || !monotonic) {
        ++presentation_receipts_rejected_;
        return false;
    }
    presented_revision_ = receipt.rendered_revision;
    ++presentation_receipts_accepted_;
    metrics_.record_present(duration_nanoseconds, presented.device_pixels,
                            presented.rectangles);
    return true;
}

void SurfaceRoot::notify_presented(std::uint64_t duration_nanoseconds) {
    static_cast<void>(notify_presented(
        PaintReceipt{rendered_revision_, surface_epoch_}, duration_nanoseconds));
}

std::string PresentationAvailability::to_json() const {
    const char* const flag_true = "true";
    const char* const flag_false = "false";
    std::string json = "{\"contract_version\":" + std::to_string(contract_version) +
        ",\"extensions\":{\"partial_present\":" +
        (extensions.partial_present ? flag_true : flag_false) +
        ",\"zero_copy_import\":" + (extensions.zero_copy_import ? flag_true : flag_false) +
        ",\"presentation_fence\":" + (extensions.presentation_fence ? flag_true : flag_false) +
        ",\"native_surface_lease\":" + (extensions.native_surface_lease ? flag_true : flag_false) +
        "},\"lease\":{\"content_revision\":" + std::to_string(lease.content_revision) +
        ",\"rendered_revision\":" + std::to_string(lease.rendered_revision) +
        ",\"presented_revision\":" + std::to_string(lease.presented_revision) +
        ",\"surface_epoch\":" + std::to_string(lease.surface_epoch) +
        ",\"presentation_receipts_accepted\":" +
        std::to_string(lease.presentation_receipts_accepted) +
        ",\"presentation_receipts_rejected\":" +
        std::to_string(lease.presentation_receipts_rejected) + "}}";
    return json;
}

PaintLeaseSnapshot SurfaceRoot::paint_lease_snapshot() const noexcept {
    return {paint_lease_state(), content_revision_, rendered_revision_,
            presented_revision_, surface_epoch_, paint_leases_started_,
            paint_leases_completed_, paint_leases_abandoned_,
            reentrant_paint_requests_deferred_, paint_wakes_queued_,
            paint_wakes_coalesced_, presentation_receipts_accepted_,
            presentation_receipts_rejected_, paint_wake_pending_,
            dirty_after_render_};
}

void SurfaceRoot::set_schedule_wake_handler(std::function<void()> wake) {
    require_root_thread("schedule wake-handler mutation");
    schedule_wake_handler_ = std::move(wake);
    schedule_wake_pending_ = false;
    if (schedule_wake_handler_ && next_wake().present()) request_schedule_wake();
}

void SurfaceRoot::set_paint_wake_handler(std::function<void()> wake) {
    require_root_thread("paint wake-handler mutation");
    paint_wake_handler_ = std::move(wake);
    paint_wake_pending_ = false;
    if (paint_wake_handler_ && paint_pending() && !occluded_) {
        request_paint_wake();
    }
}

void SurfaceRoot::prepare_frame_in_shadow_frame() {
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

DamageRegion SurfaceRoot::take_damage() {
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

void SurfaceRoot::apply_frame_end_fills() noexcept {
    if (resources_) (*resources_).apply_deferred_image_fills();
}

void SurfaceRoot::present_unchanged_revision() noexcept {
    // The marks since the last presented frame changed nothing any paint
    // would draw (descriptions equal to the ones shown collect no region,
    // E-3): the front the host holds is the current content. It is reported
    // rendered and presented with nothing drawn, so that a host or a check
    // waiting for the content revision to be presented, or comparing its
    // front's revision with it, completes. Only with nothing owed, no
    // damage, no pass running and the last render already presented.
    // Damage an earlier take_damage handed out is owed too, though the
    // planes no longer hold it: a host polls again (a wake, the display
    // link) before AppKit draws, and that empty take must not present the
    // revision, or the paint's receipt is refused as old, the host keeps
    // its pending damage and repaints it whole in every later frame
    // (macos_damage_rectangles: presents=0, painted_area the whole view).
    if (damage_awaiting_paint_) return;
    if (in_paint_pass() || content_revision_ == rendered_revision_ || rendered_revision_ != presented_revision_) return;
    if (paint_pending()) return;
    rendered_revision_ = content_revision_;
    presented_revision_ = content_revision_;
}

DamageRegion SurfaceRoot::take_damage(PaintPlane plane) {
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

} // namespace gui_forms
