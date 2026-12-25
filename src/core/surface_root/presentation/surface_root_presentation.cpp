#include "../../collections/vector.hpp"
#include "gui_forms/diagnostics/shadow_frames/shadow_frames.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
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

SurfaceRoot::CapturePaintLease::CapturePaintLease(SurfaceRoot& root, const double capture_scale) noexcept
    : root_(root) {
    root_.frame_.cycle.begin_capture();
    root_.frame_.transient_recording_scale = capture_scale != root_.scale_ ? capture_scale : 0.0;
}

SurfaceRoot::CapturePaintLease::~CapturePaintLease() {
    root_.frame_.cycle.end_capture();
    root_.frame_.transient_recording_scale = 0.0;
    // Fills an image atlas deferred during the capture, then the input
    // deferred during it, as paint's end does (neither throws).
    if (root_.resources_) {
        (*root_.resources_).apply_deferred_image_fills();
    }
    root_.schedule_deferred_input_drain();
}


bool SurfaceRoot::release_control_snapshot(ImageId image) {
    require_root_thread("release_control_snapshot");
    // The repainting removal: a stamp that showed the picture may still be
    // in a retained chunk.
    const bool removed = (*resources_).remove_image(image);
    return removed;
}



void SurfaceRoot::gather_owned_overlays(const Control& subtree, std::vector<Control::Ptr>& roots) const {
    roots.clear();
    for (const std::shared_ptr<detail::OverlayAttachment>& overlay : overlays_) {
        const Control::Ptr owner = (*overlay).owner();
        const Control::Ptr root = (*overlay).overlay();
        if (!owner || !root) {
            continue;
        }
        // The owner's ancestor chain, bounded by maximum_control_tree_depth
        // (the tree refuses deeper attachments).
        bool inside = false;
        for (const Control* current = owner.get(); current != nullptr; current = detail::ControlTreeAccess::parent_link_(*current)) {
            if (current == &subtree) {
                inside = true;
                break;
            }
        }
        if (inside) {
            roots.push_back(root);
        }
    }
}

bool encode_window_capture_png(const WindowCapture& capture, std::vector<std::byte>& png) {
    png.clear();
    const std::uint64_t row = static_cast<std::uint64_t>(capture.pixel_width) * 4U;
    const std::uint64_t needed = row * capture.pixel_height;
    if (capture.pixel_width == 0U || capture.pixel_height == 0U || capture.bgra.size() < needed) {
        return false;
    }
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
    frame_.cycle.end_presenting();
    frame_.recorded_ahead.clear();
    for (PaintControlCheckpointList::reverse_iterator checkpoint = frame_.paint_checkpoints.rbegin();
         checkpoint != frame_.paint_checkpoints.rend(); ++checkpoint) {
        const Control::Ptr& control = (*checkpoint).control;
        if (!control || !(*control).is_alive()) {
            continue;
        }
        detail::ControlTreeAccess::root_display_chunk(*control) = (*checkpoint).chunk;
        note_frame_plan_picture(*control);
        // Only the control's own flag: refresh_ancestor_summaries below
        // carries it up, and stops early where a summary already holds it.
        detail::ControlTreeAccess::root_dirty(*control) |= Dirty::paint;
        // Its description is owed again (E-1).
        note_describe_owed(*control);
    }
    for (const PaintControlCheckpoint& checkpoint : frame_.paint_checkpoints) {
        if (!checkpoint.control || !(*checkpoint.control).is_alive() ||
            !detail::ControlTreeAccess::indexed_by(*checkpoint.control, segment())) {
            continue;
        }
        refresh_ancestor_summaries(*checkpoint.control);
    }
    frame_.paint_checkpoints.clear();
    // The chunks came back wholesale; count them again once.
    recount_display_cache();
    const std::span<const Rect> painted_rectangles = frame_.painted_rectangles;
    frame_.cycle.restore_display_generation(generation_before);
    for (std::size_t index = 0; index < painted_rectangles.size(); ++index) {
        add_damage_all_planes(painted_rectangles[index]);
    }
    frame_.cycle.abandon_paint();
    ++frame_.paint_leases_abandoned;
    // Fills an image atlas deferred during the pass (never throws).
    if (resources_) {
        (*resources_).apply_deferred_image_fills();
    }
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

} // namespace

Rect SurfaceRoot::plane_paint_bounds(std::size_t index, Rect rectangle,
                                bool explicit_request) const {
    if (explicit_request) {
        return rectangle;
    }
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
    frame_.frame_items.clear();
    frame_.frame_chunks.clear();
    frame_.frame_item_slots.clear();
    frame_.frame_effects.clear();
    frame_.frame_open_groups.clear();
    frame_.frame_flushed = 0U;
    frame_.frame_batch_commands = 0U;
    frame_.frame_batch_items = 0U;
    frame_.pass.begin_batch();
}

void SurfaceRoot::end_frame_batch() noexcept {
    // The items' chunks are released here, not kept to the next frame.
    frame_.frame_items.clear();
    frame_.frame_chunks.clear();
    frame_.frame_item_slots.clear();
    frame_.frame_effects.clear();
    frame_.frame_open_groups.clear();
    frame_.frame_flushed = 0U;
}

void SurfaceRoot::batch_chunk(const std::shared_ptr<const detail::DisplayChunk>& chunk, const ScaleFrame& frame,
                              const Rect clip, const Rect local_clip, const Control* const owner) {
    FrameBatchItem item{};
    item.kind = FrameBatchItemKind::chunk;
    item.chunk = chunk.get();
    item.frame = frame;
    item.clip = clip;
    item.local_clip = local_clip;
    frame_.frame_items.push_back(item);
    frame_.frame_chunks.push_back(chunk);
    const bool indexed = owner != nullptr && detail::ControlTreeAccess::indexed_by(*owner, segment_);
    frame_.frame_item_slots.push_back(indexed ? detail::ControlTreeAccess::link_slot(*owner) : detail::tracker::Slot{});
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
    frame_.frame_items.push_back(item);
    frame_.frame_chunks.push_back(chunk);
    const bool indexed = owner != nullptr && detail::ControlTreeAccess::indexed_by(*owner, segment_);
    frame_.frame_item_slots.push_back(indexed ? detail::ControlTreeAccess::link_slot(*owner) : detail::tracker::Slot{});
}

void SurfaceRoot::batch_window_chunk(const std::shared_ptr<const detail::DisplayChunk>& chunk) {
    // A chunk whose list the window wrote itself (drawing sub-plan 9) has
    // items and no commands.
    if (!chunk || ((*chunk).commands().empty() && (*chunk).paint_list().empty())) {
        return;
    }
    FrameBatchItem item{};
    item.kind = FrameBatchItemKind::window_chunk;
    item.chunk = chunk.get();
    frame_.frame_items.push_back(item);
    frame_.frame_chunks.push_back(chunk);
    frame_.frame_item_slots.push_back(detail::tracker::Slot{});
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
        item.effect = static_cast<std::uint32_t>(frame_.frame_effects.size());
        frame_.frame_effects.push_back(group.effect);
    }
    frame_.frame_open_groups.push_back(static_cast<std::uint32_t>(frame_.frame_items.size()));
    frame_.frame_items.push_back(item);
    frame_.frame_chunks.push_back(std::shared_ptr<const detail::DisplayChunk>{});
    frame_.frame_item_slots.push_back(detail::tracker::Slot{});
}

void SurfaceRoot::batch_group_end() {
    FrameBatchItem item{};
    item.kind = FrameBatchItemKind::group_end;
    if (!frame_.frame_open_groups.empty()) {
        // The end carries its begin's clipped (whether to restore), and the
        // begin learns where its group ends.
        const std::uint32_t begin = frame_.frame_open_groups.back();
        frame_.frame_open_groups.pop_back();
        item.clipped = frame_.frame_items[begin].clipped;
        frame_.frame_items[begin].skip = static_cast<std::uint32_t>(frame_.frame_items.size() + 1U);
    }
    item.skip = static_cast<std::uint32_t>(frame_.frame_items.size() + 1U);
    frame_.frame_items.push_back(item);
    frame_.frame_chunks.push_back(std::shared_ptr<const detail::DisplayChunk>{});
    frame_.frame_item_slots.push_back(detail::tracker::Slot{});
}

void SurfaceRoot::flush_frame_batch(Painter& painter) {
    const std::size_t begin = frame_.frame_flushed;
    const std::size_t end = frame_.frame_items.size();
    if (begin >= end) {
        return;
    }
    frame_.frame_stale.assign(end - begin, 0U);
    FrameBatch batch{};
    batch.items = std::span<const FrameBatchItem>(frame_.frame_items).subspan(begin, end - begin);
    batch.effects = std::span<const std::shared_ptr<const PaintGroupEffect>>(frame_.frame_effects);
    batch.rectangles = std::span<const Rect>(frame_.painted_rectangles);
    batch.scale = frame_.transient_recording_scale > 0.0 ? frame_.transient_recording_scale : scale_;
    batch.stale = std::span<std::uint8_t>(frame_.frame_stale);
    batch.generated = frame_.pass.lend_generated();
    frame_.frame_flushed = end;
    // K-2: each chunk's products made for where it is drawn, before the
    // draw (Painter::prepare_commands), by a painter that keeps them; a
    // chunk already prepared for this scale and subpixel phase is not
    // prepared again. Serial, before the draw: draws then only read.
    const FrameTime preparing = FrameClock::now();
    if (frame_.preparation.stale_for(painter)) {
        frame_.preparation.begin(painter, detail::next_preparation_epoch());
    }
    for (std::size_t index = begin; index < end; ++index) {
        // A paint item's chunk is prepared whole, as a chunk item at the
        // same placement (an item drawn by its call replays that command).
        FrameBatchItem item = frame_.frame_items[index];
        if (item.kind == FrameBatchItemKind::paint_item) {
            item.kind = FrameBatchItemKind::chunk;
        }
        const bool chunk_item = item.kind == FrameBatchItemKind::chunk || item.kind == FrameBatchItemKind::window_chunk;
        if (!chunk_item || item.chunk == nullptr) {
            continue;
        }
        if ((*item.chunk).prepared_for(item.frame, batch.scale, frame_.preparation.epoch())) {
            continue;
        }
        if (painter.prepare_commands(item, batch.scale)) {
            (*item.chunk).note_prepared(item.frame, batch.scale, frame_.preparation.epoch());
            frame_.pass.chunk_prepared();
        }
    }
    frame_.pass.prepared_for(static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(FrameClock::now() - preparing).count()));
    frame_.frame_batch_commands += painter.draw_frame(batch);
    frame_.frame_batch_items += end - begin;
    // The state calls the default issues around the items, and the chunks'
    // own (D-0's count, as the walk counted them before the batch).
    for (std::size_t index = begin; index < end; ++index) {
        const FrameBatchItem& item = frame_.frame_items[index];
        if (item.kind == FrameBatchItemKind::chunk && item.chunk != nullptr) {
            frame_.pass.state_called((item.frame.scale == 1.0 ? 4U : 0U) + (*item.chunk).state_commands());
        } else if (item.kind == FrameBatchItemKind::window_chunk && item.chunk != nullptr) {
            frame_.pass.state_called((*item.chunk).state_commands());
        } else if (item.kind == FrameBatchItemKind::group_begin && item.clipped) {
            frame_.pass.state_called(3U);
        } else if (item.kind == FrameBatchItemKind::paint_item && item.frame.scale == 1.0) {
            // A run of one chunk's paint items shares one save, translate,
            // clip and restore.
            const FrameBatchItem* const previous = index > begin ? &frame_.frame_items[index - 1U] : nullptr;
            const bool opens = previous == nullptr || (*previous).kind != FrameBatchItemKind::paint_item ||
                               (*previous).chunk != item.chunk || (*previous).frame != item.frame ||
                               !((*previous).local_clip == item.local_clip);
            if (opens) {
                frame_.pass.state_called(4U);
            }
        }
    }
    // A stale prepared text drew nothing: its control is owed a
    // description (after the call: the painter runs no control code).
    for (std::size_t offset = 0U; offset < frame_.frame_stale.size(); ++offset) {
        if (frame_.frame_stale[offset] == 0U) {
            continue;
        }
        detail::tracker::Record* const record = segment_.record_at(frame_.frame_item_slots[begin + offset]);
        if (record != nullptr) {
            note_stale_prepared_text(detail::ControlTreeAccess::control_of(*record));
        }
    }
}

double SurfaceRoot::window_recording_scale() const noexcept {
    const double scale = frame_.transient_recording_scale > 0.0 ? frame_.transient_recording_scale : scale_;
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
    const bool same_key = frame_.backplane_chunk_material.has_value() && *frame_.backplane_chunk_material == backplane &&
                          frame_.backplane_chunk_size == client_extent_.size() && frame_.backplane_chunk_scale == scale &&
                          frame_.backplane_chunk_clear == starts_clear;
    if (!same_key) {
        frame_.backplane_chunks.clear();
        frame_.backplane_chunk_material = backplane;
        frame_.backplane_chunk_size = client_extent_.size();
        frame_.backplane_chunk_scale = scale;
        frame_.backplane_chunk_clear = starts_clear;
    }
    for (const detail::FrameState::BackplaneChunk& kept : frame_.backplane_chunks) {
        if (kept.rectangle == rectangle) {
            batch_window_chunk(kept.chunk);
            return;
        }
    }
    // Drawing sub-plan 9: a baked backplane is written as a pixels item,
    // with no recorder; one that does not bake is recorded as before.
    std::shared_ptr<const detail::DisplayChunk> written = backplane_items_chunk(rectangle, backplane, starts_clear);
    if (written) {
        detail::FrameState::BackplaneChunk kept{};
        kept.rectangle = rectangle;
        kept.chunk = std::move(written);
        if (frame_.backplane_chunks.size() >= 8U) {
            frame_.backplane_chunks.erase(frame_.backplane_chunks.begin());
        }
        frame_.backplane_chunks.push_back(kept);
        batch_window_chunk(kept.chunk);
        return;
    }
    // Recorded, its material baked by the recorder (a pixels item of the
    // chunk's list, LEGACY_INVENTORY R1) or painted as layers when it does
    // not bake. The last chunk's material raster is taken again when it was
    // baked over the same box at the same scale (inherit_caches): the
    // material spans the window, so every rectangle shares one raster.
    detail::RecordingPainter recorder(text_metrics_provider_, DeviceScale{scale});
    if (!frame_.backplane_chunks.empty()) {
        recorder.inherit_caches(frame_.backplane_chunks.back().chunk);
    }
    paint_backplane_rectangle(recorder, rectangle, backplane, starts_clear);
    const Rect window_bounds{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    detail::FrameState::BackplaneChunk made{};
    made.rectangle = rectangle;
    made.chunk = recorder.finish(frame_.cycle.display_generation(), PaintPlane::backplane, window_bounds);
    // A few rectangles kept: a frame's damage seldom has more.
    if (frame_.backplane_chunks.size() >= 8U) {
        frame_.backplane_chunks.erase(frame_.backplane_chunks.begin());
    }
    frame_.backplane_chunks.push_back(made);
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
    if (!content_wash_group(bounds, group)) {
        return false;
    }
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
    if (!model_sign_ || !(*model_sign_).veil_shown || presentation_settings().high_contrast) {
        return;
    }
    // Drawing sub-plan 9: written as items, with no recorder.
    std::shared_ptr<const detail::DisplayChunk> written = veil_items_chunk(painted);
    if (written) {
        frame_.veil_recorded.reset();
        batch_window_chunk(written);
        return;
    }
    // Recorded, materials baked by the recorder (LEGACY_INVENTORY R1), the
    // last recording's rasters taken again where they match.
    detail::RecordingPainter recorder(text_metrics_provider_, DeviceScale{window_recording_scale()});
    if (frame_.veil_recorded) {
        recorder.inherit_caches(frame_.veil_recorded);
    }
    paint_model_veil(recorder, painted);
    const Rect window_bounds{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    frame_.veil_recorded = recorder.finish(frame_.cycle.display_generation(), PaintPlane::overlay, window_bounds);
    batch_window_chunk(frame_.veil_recorded);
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
    if (!reserved) {
        return;
    }
    // Drawing sub-plan 9: written as items, with no recorder, unless the
    // band is textured (its material is painted through the recorder).
    std::shared_ptr<const detail::DisplayChunk> written = band_items_chunk(painted);
    if (written) {
        frame_.band_recorded.reset();
        batch_window_chunk(written);
        return;
    }
    // A textured band: recorded, its material baked by the recorder (a
    // pixels item, LEGACY_INVENTORY R1). It is recorded each frame it draws,
    // so the last recording's raster is taken again when the material, its
    // box and the scale match (inherit_caches): one bake, not one a frame.
    detail::RecordingPainter recorder(text_metrics_provider_, DeviceScale{window_recording_scale()});
    if (frame_.band_recorded) {
        recorder.inherit_caches(frame_.band_recorded);
    }
    paint_band(recorder, painted);
    const Rect window_bounds{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    frame_.band_recorded = recorder.finish(frame_.cycle.display_generation(), PaintPlane::overlay, window_bounds);
    batch_window_chunk(frame_.band_recorded);
}

bool SurfaceRoot::has_plane_damage() const noexcept {
    for (const DamageRegion& damage : plane_damage_) {
        if (!damage.empty()) {
            return true;
        }
    }
    return false;
}

bool SurfaceRoot::paint_pending() const noexcept {
    if (frame_.cycle.dirty_after_render()) {
        return true;
    }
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
        (segment_.descriptions_pending(detail::tracker::DescribeState::owed) ||
         segment_.presentations_pending() ||
         segment_.descriptions_pending(detail::tracker::DescribeState::next))) {
        return true;
    }
    if (!frame_.next_frame_damage.empty()) {
        return true;
    }
    const bool damaged = has_plane_damage();
    return damaged;
}


void SurfaceRoot::note_inline_with_theme(const Control& control) {
    if (frame_.inline_with_theme_reported) {
        return;
    }
    frame_.inline_with_theme_reported = true;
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
    if (specifying_parts_ != nullptr) {
        note_specification_painted_at_once();
    }
    // By owner key and part identity (stage B, 2.4): the subject's slot, so
    // that a fixed part's lookup builds no text.
    const bool indexed = detail::ControlTreeAccess::indexed_by(control, segment_);
    const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(control);
    const PartOwnerKey owner{slot.index, slot.generation};
    const PartRecordAcquisition acquired = indexed ? engine_parts_.acquire(owner, control.stable_id().value(), key)
                                                   : engine_parts_.acquire(control.stable_id().value(), key);
    if (acquired.created) {
        metrics_.record_engine_part_created(key.index_fallback(), engine_parts_.record_count());
    }
    if (acquired.evicted > 0U) {
        metrics_.record_engine_parts_evicted(acquired.evicted, engine_parts_.record_count());
    }
    EnginePartRecord* const record = engine_parts_.record(acquired.handle);
    if (record == nullptr) {
        return stxlib::Optional<PartRecordHandle>::none();
    }
    // time_in_state counts from the paint that first shows new states.
    if (acquired.created || !((*record).states == states)) {
        (*record).state_entered = motion_clock_.now();
    }
    (*record).states = states;
    // The paint in progress, counted as the paints completed before it.
    (*record).last_painted = frame_.paint_leases_completed;
    const stxlib::Optional<PartRecordHandle> result = stxlib::Optional<PartRecordHandle>::of(acquired.handle);
    return result;
}

PartRasterResult SurfaceRoot::engine_part_raster(PartRecordHandle handle, const PartRasterRequest& request) {
    const PartRasterResult result = engine_parts_.raster_for(handle, request, frame_.paint_leases_completed);
    // A procedural pattern it asked for is generated in an idle frame (E10).
    if (engine_parts_.patterns_waiting()) {
        arm_engine_idle();
    }
    return result;
}

std::shared_ptr<const PartRaster> SurfaceRoot::engine_finish_tile(PartRecordHandle waiter, const FinishTileKey& key) {
    std::shared_ptr<const PartRaster> tile = engine_parts_.finish_tile(key, waiter, frame_.paint_leases_completed);
    // A tile not held is painted in an idle frame.
    if (engine_parts_.finish_tiles_waiting()) {
        arm_engine_idle();
    }
    return tile;
}

void SurfaceRoot::engine_queue_keyframe(const PartRasterRequest& request) {
    engine_parts_.queue_idle_keyframe(request);
    if (engine_parts_.idle_keyframes_waiting()) {
        arm_engine_idle();
    }
}

void SurfaceRoot::arm_engine_idle() {
    for (const std::shared_ptr<gui_forms::detail::ScheduledFrameRequest>& scheduled : frame_requests_) {
        if ((*scheduled).connected() && (*scheduled).kind == detail::FrameRequestKind::engine_idle) {
            return;
        }
    }
    compact_frame_requests();
    if (frame_requests_.full()) {
        return;
    }
    const FrameTime first = motion_clock_.now() + motion_frame_interval;
    std::shared_ptr<gui_forms::detail::ScheduledFrameRequest> idle = gui_forms::detail::make_library_shared<detail::ScheduledFrameRequest>(
        detail::FrameRequestKind::engine_idle, Control::WeakPtr{}, first, motion_frame_interval);
    frame_requests_.admit(std::move(idle));
    metrics_.record_frame_request();
    // Usually armed while painting, after the host armed its wake.
    request_schedule_wake();
}

PartRasterResult SurfaceRoot::engine_unkeyed_raster(const PartRasterRequest& request) {
    const std::uint64_t awaits = engine_parts_.unrecorded_awaits();
    const PartRasterResult result = engine_parts_.raster_without_record(request, frame_.paint_leases_completed);
    // Who drew a ground awaiting a pattern (invalidation study C7): the
    // control being recorded, repainted alone when the pattern is made.
    if (engine_parts_.unrecorded_awaits() != awaits) {
        note_pattern_drawer(recording_control_);
    }
    if (engine_parts_.patterns_waiting()) {
        arm_engine_idle();
    }
    return result;
}

void SurfaceRoot::paint_backplane_rectangle(Painter& candidate, const Rect rectangle,
                                       const SurfaceMaterial& backplane, const bool starts_clear) {
    const Rect window_bounds{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    // The material is painted over the window's bounds, so a rectangle
    // that holds them clips nothing: no state calls are issued for it. The
    // transaction issues the same calls as the batch, whose list item for
    // the backplane carries no scope of its own.
    const bool clips = !(rectangle.x <= window_bounds.x && rectangle.y <= window_bounds.y &&
                         rectangle.right() >= window_bounds.right() && rectangle.bottom() >= window_bounds.bottom());
    if (clips) {
        candidate.save();
        candidate.clip_rect(rectangle);
    }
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
    if (clips) {
        candidate.restore();
    }
}

const SurfaceRoot::BakedBackplane* SurfaceRoot::bake_backplane(const Rect window_bounds,
                                                               const SurfaceMaterial& backplane) {
    const bool bakes = !window_bounds.empty() && valid_surface_material(backplane) && backplane.finish == 0.0 &&
                       detail::material_painting(backplane) == detail::MaterialPainting::kernel;
    if (!bakes) {
        return nullptr;
    }
    const std::optional<SurfaceMaterial> stripped = detail::material_as_painted(backplane);
    const SurfaceMaterial& material = stripped ? *stripped : backplane;
    const Size size{window_bounds.width, window_bounds.height};
    if (backplane_baked_) {
        const BakedBackplane& held = *backplane_baked_;
        const bool kept = *held.material == material && held.size == size &&
                          (*held.raster).scale() == DeviceScale{scale_};
        if (kept) {
            return &held;
        }
    }
    backplane_baked_.reset();
    const double outset = detail::material_raster_outset(material);
    std::shared_ptr<const PartRaster> raster = detail::bake_material_raster(material, size, DeviceScale{scale_}, outset);
    if (!raster) {
        return nullptr;
    }
    backplane_baked_ = BakedBackplane{gui_forms::detail::make_library_shared<const SurfaceMaterial>(material),
                                      std::move(raster), size, outset};
    return &*backplane_baked_;
}

void SurfaceRoot::paint_backplane_material(Painter& candidate, const Rect window_bounds,
                                           const SurfaceMaterial& backplane) {
    const BakedBackplane* const baked = bake_backplane(window_bounds, backplane);
    if (baked == nullptr) {
        paint_surface_material(candidate, window_bounds, backplane);
        return;
    }
    candidate.draw_baked_surface_material(window_bounds, (*baked).material, (*baked).raster, (*baked).outset);
}

std::size_t SurfaceRoot::covering_plane(const Rect rectangle, const bool explicit_request,
                                   std::vector<Control::Ptr>& path) const {
    for (std::size_t index = paint_plane_count; index > 0U; --index) {
        const std::size_t plane_index = index - 1U;
        // A plane paints the whole rectangle when asked to or when its
        // damage holds it (plane_paint_bounds).
        const bool whole =
            explicit_request || device_aligned(plane_damage_[plane_index].bounds(), scale_).contains(rectangle);
        if (!whole) {
            continue;
        }
        path.clear();
        if (find_paint_cover(root_, parent_frame_of(*root_), rectangle, static_cast<PaintPlane>(plane_index), path)) {
            return plane_index;
        }
    }
    return paint_plane_count;
}

void SurfaceRoot::paint_plane_rectangle(const std::size_t index, const Rect rectangle,
                                   const bool explicit_request, std::vector<Control::Ptr>& path,
                                   std::uint64_t& visited_nodes, std::uint64_t& painted_controls,
                                   std::uint64_t& consumed_invalidations, std::uint64_t& chunks_rebuilt,
                                   std::uint64_t& chunks_reused) {
    const Rect plane_bounds = plane_paint_bounds(index, rectangle, explicit_request);
    if (plane_bounds.empty()) {
        return;
    }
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


void SurfaceRoot::count_blend_frame(const detail::DisplayChunk& transaction, Painter& painter,
                                    const std::span<const Rect> painted, const Rect window_bounds) noexcept {
    BlendFrameCounters counted{};
    try {
        if (!blend_planes_) {
            blend_planes_ = std::make_unique<BlendStudyPlanes>();
        }
        // The window's device extent, as its raster is sized: whole device
        // pixels, outward. Beyond the study's limit begin_frame refuses.
        const double device_width = std::ceil(client_extent_.width() * scale_);
        const double device_height = std::ceil(client_extent_.height() * scale_);
        const bool representable = device_width >= 0.0 && device_height >= 0.0 && device_width <= 65536.0 &&
                                   device_height <= 65536.0;
        const std::uint32_t width =
            representable ? gui_forms::detail::saturating_cast<std::uint32_t>(device_width) : 0U;
        const std::uint32_t height =
            representable ? gui_forms::detail::saturating_cast<std::uint32_t>(device_height) : 0U;
        blend_painted_.clear();
        for (const Rect rectangle : painted) {
            blend_painted_.push_back(detail::device_outward(rectangle, scale_));
        }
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
    if (blend_study_mode() == BlendStudyMode::off) {
        blend_planes_.reset();
    }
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
    if (!heat || !blend_planes_) {
        return BlendHeatMapView{};
    }
    const BlendStudyPlanes& planes = *blend_planes_;
    const BlendHeatMapView view = planes.heat_map(mode);
    return view;
}

void SurfaceRoot::recording_report_cover(const Control& control, const Painter& painter, const Rect local) noexcept {
    // A control declared clear covers nothing, so that the backdrop is drawn
    // beneath it; one that reports a cover painted a full face of its own,
    // which is warned of once (the flag is the presenter's, in its slot).
    if (control.declares_clarity()) {
        if (!detail::ControlTreeAccess::indexed_by(control, segment_)) {
            return;
        }
        detail::tracker::PresenterRecords* records = nullptr;
        try {
            records = &detail::tracker::ensure_presenter_records(segment_, control.surface_slot());
        } catch (const std::exception&) {
            // No records for the slot (std::bad_alloc, or the segment's
            // std::logic_error for a slot it cannot hold): the warning is
            // advice; painting goes on.
            return;
        }
        if (!(*records).take_clear_face_warning()) {
            detail::ControlTreeAccess::write_clear_face_warning(control);
        }
        return;
    }
    note_opaque_cover(control, painter, local);
}

double SurfaceRoot::recording_surface_scale() const noexcept {
    return scale_;
}

engine_light::LightPlaneRaster* SurfaceRoot::recording_light_raster(const Control& control,
                                                                     const std::string_view part) {
    if (!detail::ControlTreeAccess::indexed_by(control, segment_)) {
        return nullptr;
    }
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
    if (recording_control_ != &control || recorder != &painter) {
        return;
    }
    (*recording_painter_).mark_opaque_cover(local);
    // In a specification run the cover is also an entry at its place, so
    // that a recording from the entries reports it where the routine did.
    if (specifying_parts_ != nullptr) {
        note_specified_cover(local);
    }
}

void SurfaceRoot::open_frame() {
    if (frame_.cycle.frame_open()) {
        return;
    }
    advance_frame_bits();
    frame_.cycle.open_frame();
}






void SurfaceRoot::settle_for_presenting() {
    settle_dirty();
    gather_model_veil_if_due();
    // A capture at another scale, and the reference path (retained
    // presenting off), record as the walk paints: no handover. In retained
    // presenting the engines described what is owed before the pass
    // (prepare_frame).
    if (frame_.transient_recording_scale > 0.0 || !detail::retained_presenting()) {
        return;
    }
    if (detail::published_checking()) {
        check_presenting_validity();
    }
    frame_.cycle.begin_presenting();
}


void SurfaceRoot::check_presenting_validity() {
    if (segment_.any_pending()) {
        detail::fail_fast("surface_root.published_checking",
                          "published checking: a touch is still pending at the handover to presenting");
    }
    stx::Vector<Control*> subtrees{};
    subtrees.append_or_throw(root_.get());
    for (const std::shared_ptr<detail::OverlayAttachment>& overlay : overlays_) {
        const Control::Ptr overlay_root = (*overlay).overlay();
        if (overlay_root) {
            subtrees.append_or_throw(overlay_root.get());
        }
    }
    for (Control* const subtree : subtrees.view()) {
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
    note_draw_presented();
    // The copy happened whether or not the receipt is newer (a tick that only
    // presents live frames repeats the presented revision).
    metrics_.record_screen_copy(presented.copy_nanoseconds);
    const bool current_epoch = receipt.surface_epoch == frame_.surface_epoch;
    const bool complete_revision = receipt.rendered_revision != 0U &&
        receipt.rendered_revision <= frame_.cycle.rendered_revision();
    const bool monotonic = receipt.rendered_revision > frame_.cycle.presented_revision();
    // The live frames the latest paint drew from controls' paint are on the
    // screen now: their producers' pacers hear of them as of a direct
    // present. A paint that drew only a new live frame leaves the tree's
    // revision where it was, so its receipt repeats the presented revision
    // and is not newer; its live frames were presented all the same. Only a
    // receipt older than the presented one (a stale present) reports nothing.
    const bool repeats_presented = receipt.rendered_revision == frame_.cycle.presented_revision();
    if (current_epoch && complete_revision && (monotonic || repeats_presented)) {
        report_painted_live_frames(receipt);
    }
    if (!current_epoch || !complete_revision || !monotonic) {
        ++frame_.presentation_receipts_rejected;
        return false;
    }
    frame_.cycle.presented(receipt.rendered_revision);
    ++frame_.presentation_receipts_accepted;
    metrics_.record_present(duration_nanoseconds, presented.device_pixels,
                            presented.rectangles);
    // Layout records, present acts: a native size the layout recorded is
    // asked of the host once the frame laid out for it is presented.
    apply_owed_host_client_size();
    return true;
}

void SurfaceRoot::report_painted_live_frames(PaintReceipt receipt) {
    if (receipt.rendered_revision == painted_live_revision_ && !painted_live_frames_.empty()) {
        const LiveDisplayTiming timing = live_display_timing(display_timing_, FrameClock::now());
        std::vector<PaintedLiveFrame> shown;
        shown.swap(painted_live_frames_);
        for (const PaintedLiveFrame& frame : shown) {
            if (!frame.surface) {
                continue;
            }
            // Once per surface and present: a host that presented this
            // generation directly has reported it already (LiveSurface::
            // notify_presented also folds a second report of the same
            // generation in the same refresh into the first).
            if ((*frame.surface).presentation_record().presented_generation >= frame.generation) {
                continue;
            }
            (*frame.surface).notify_presented(frame.generation, timing);
        }
    }
}

void SurfaceRoot::notify_presented(std::uint64_t duration_nanoseconds) {
    static_cast<void>(notify_presented(
        PaintReceipt{frame_.cycle.rendered_revision(), frame_.surface_epoch}, duration_nanoseconds));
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
    return {paint_lease_state(), frame_.cycle.content_revision(), frame_.cycle.rendered_revision(),
            frame_.cycle.presented_revision(), frame_.surface_epoch, frame_.paint_leases_started,
            frame_.paint_leases_completed, frame_.paint_leases_abandoned,
            frame_.reentrant_paint_requests_deferred, frame_.paint_wakes_queued,
            frame_.paint_wakes_coalesced, frame_.presentation_receipts_accepted,
            frame_.presentation_receipts_rejected, paint_wake_.pending(),
            frame_.cycle.dirty_after_render(), present_held_, frame_.paints_held,
            frame_.present_holds_shown, frame_.present_holds_released};
}

void SurfaceRoot::hold_for_present() {
    require_root_thread("present hold");
    // A hidden window's surface shows nothing it would wait for.
    if (occluded_ || present_held_) {
        return;
    }
    present_held_ = true;
    paints_held_at_hold_ = frame_.paints_held;
}

void SurfaceRoot::show_held_present() {
    require_root_thread("present hold shown");
    if (!present_held_) {
        return;
    }
    ++frame_.present_holds_shown;
    end_present_hold();
}

void SurfaceRoot::release_held_present() {
    require_root_thread("present hold release");
    if (!present_held_) {
        return;
    }
    ++frame_.present_holds_released;
    end_present_hold();
}

void SurfaceRoot::end_present_hold() {
    present_held_ = false;
    // What waited during the hold: the damage kept, here or by a host whose
    // paint the hold declined (a paint wake), and the frame requests
    // next_wake did not report (a schedule wake).
    if (paint_pending() || frame_.paints_held != paints_held_at_hold_) {
        request_paint_wake();
    }
    if (schedule_wake_.installed() && next_wake().present()) {
        request_schedule_wake();
    }
}

void SurfaceRoot::set_schedule_wake_handler(std::function<void()> wake) {
    require_root_thread("schedule wake-handler mutation");
    schedule_wake_.install(std::move(wake));
    if (schedule_wake_.installed() && next_wake().present()) {
        request_schedule_wake();
    }
}

void SurfaceRoot::set_paint_wake_handler(std::function<void()> wake) {
    require_root_thread("paint wake-handler mutation");
    paint_wake_.install(std::move(wake));
    if (paint_wake_.installed() && paint_pending() && !occluded_) {
        request_paint_wake();
    }
}



void SurfaceRoot::apply_frame_end_fills() noexcept {
    if (resources_) {
        (*resources_).apply_deferred_image_fills();
    }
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
    if (!frame_.cycle.may_present_unchanged()) {
        return;
    }
    if (paint_pending()) {
        return;
    }
    frame_.cycle.present_unchanged();
}


} // namespace gui_forms
