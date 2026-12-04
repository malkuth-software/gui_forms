// Painter::draw_frame's default (the draw engine, D-3): a frame batch
// executed item by item through the painter's single calls, as the window's
// draw walk issued them before the batch. Defined here, beside the replay
// it calls, rather than with the rest of Painter's defaults.

#include "gui_forms/types/painter/painter.hpp"

#include "../chunk/display_chunk.hpp"
#include "../frame_plan/generate_paint_item.hpp"
#include "../paint_list/paint_list_writer.hpp"
#include "../replay/replay_display_chunk.hpp"

#include <cstddef>
#include <cstdint>

namespace gui_forms {
namespace {

// Two paint items of one chunk under one frame and clip share a scope.
[[nodiscard]] bool same_paint_scope(const FrameBatchItem& first, const FrameBatchItem& second) noexcept {
    return first.kind == FrameBatchItemKind::paint_item && second.kind == FrameBatchItemKind::paint_item &&
           first.chunk == second.chunk && first.frame == second.frame && first.local_clip == second.local_clip;
}

// The chunk item's placement: save, translate and clip_rect at frame scale
// 1, a scoped transform clipped to the damage in the chunk's coordinates
// otherwise. Undone by close_chunk_scope.
void open_chunk_scope(Painter& painter, const FrameBatchItem& item) {
    if (item.frame.scale == 1.0) {
        painter.save();
        painter.translate(item.frame.origin);
        painter.clip_rect(item.local_clip);
        return;
    }
    PaintTransformGroup scaled{};
    scaled.bounds = item.local_clip;
    scaled.transform =
        PaintTransform{item.frame.scale, 0.0, 0.0, item.frame.scale, item.frame.origin.x, item.frame.origin.y};
    painter.begin_transform(scaled);
}

void close_chunk_scope(Painter& painter, const FrameBatchItem& item) {
    if (item.frame.scale == 1.0) {
        painter.restore();
    } else {
        painter.end_transform();
    }
}

// The recorded call a mapped item came from: the list's source command
// (an item the recorder wrote from one call outside every transform
// group), else a kept text's or kept shadow's call, whose coverage the
// painter holds in the call's cache; no_paint_index for a producer's item.
[[nodiscard]] std::uint32_t source_command(const detail::PaintList& list, const std::size_t index) noexcept {
    const std::uint32_t source = list.source_command(index);
    if (source != detail::no_paint_index) return source;
    const detail::PaintItem& item = list.item(index);
    if (item.kind == detail::PaintItemKind::coverage) return list.coverage(item).command;
    if (item.kind == detail::PaintItemKind::pixels) return list.pixels(item).command;
    return detail::no_paint_index;
}

// An item drawn by its recorded call: replayed alone as a one-command
// legacy range in the state the item was written under (the recorder names
// a call only for items outside transform groups, so the map is the
// picture's scale and the translation in force). False for an item with no
// call behind it.
[[nodiscard]] bool replay_source_command(Painter& painter, const detail::DisplayChunk& chunk,
                                         const detail::PaintList& list, const std::size_t index,
                                         const double picture_scale, std::uint64_t& replayed, bool& stale) {
    const detail::PaintItem& item = list.item(index);
    const std::uint32_t command = source_command(list, index);
    if (command == detail::no_paint_index || command >= chunk.commands().size()) return false;
    // The state the recorder followed to the call, exactly as a legacy range
    // carries it.
    const detail::PaintSourceCall* const call = list.source_call(index);
    if (call != nullptr) {
        detail::LegacyPayload legacy{};
        legacy.first = command;
        legacy.end = command + 1U;
        legacy.state_offset = (*call).offset;
        legacy.state_clipped = (*call).clipped;
        legacy.state_clip = (*call).clip;
        replayed += detail::replay_legacy_commands(chunk, legacy, painter, stale);
        return true;
    }
    if (!(picture_scale > 0.0) || !item.map.axis_aligned()) return false;
    const double inverse = 1.0 / picture_scale;
    detail::LegacyPayload legacy{};
    legacy.first = command;
    legacy.end = command + 1U;
    legacy.state_offset = Point{item.map.e * inverse, item.map.f * inverse};
    legacy.state_clipped =
        item.clip.width < detail::maximum_paint_extent && item.clip.height < detail::maximum_paint_extent;
    if (legacy.state_clipped) {
        // In the translated coordinates, as replay_legacy_commands issues it.
        legacy.state_clip = Rect{item.clip.x * inverse - legacy.state_offset.x, item.clip.y * inverse - legacy.state_offset.y,
                                 item.clip.width * inverse, item.clip.height * inverse};
    }
    replayed += detail::replay_legacy_commands(chunk, legacy, painter, stale);
    return true;
}

// A window chunk the window wrote as items with no recorder (drawing
// sub-plan 9: the backplane, the veil, the band): its list, item by item,
// in the window's coordinates at the batch's scale.
void draw_window_items(Painter& painter, const detail::DisplayChunk& chunk, const FrameBatch& batch) {
    const detail::PaintList& list = chunk.paint_list();
    for (std::size_t index = 0U; index < list.size(); ++index) {
        const detail::PaintItem& paint = list.item(index);
        const bool drawn = paint.kind != detail::PaintItemKind::legacy &&
                           detail::generate_paint_item(painter, list, paint, batch.scale);
        if (!drawn && batch.generated != nullptr) ++(*batch.generated).dropped;
    }
}

} // namespace

std::uint64_t Painter::draw_frame(const FrameBatch& batch) {
    std::uint64_t replayed = 0U;
    for (std::size_t index = 0U; index < batch.items.size(); ++index) {
        const FrameBatchItem& item = batch.items[index];
        bool stale = false;
        switch (item.kind) {
        case FrameBatchItemKind::chunk:
            if (item.chunk == nullptr) break;
            open_chunk_scope(*this, item);
            replayed += detail::replay_display_chunk_drawn(*item.chunk, *this, stale);
            close_chunk_scope(*this, item);
            break;
        case FrameBatchItemKind::paint_item: {
            if (item.chunk == nullptr) break;
            const detail::PaintList& list = (*item.chunk).paint_list();
            // A run of one chunk's items under one frame and clip opens its
            // scope at its first item and closes it after its last.
            const bool opens = index == 0U || !same_paint_scope(batch.items[index - 1U], item);
            const bool closes = index + 1U == batch.items.size() || !same_paint_scope(item, batch.items[index + 1U]);
            if (opens) open_chunk_scope(*this, item);
            if (item.paint_index < list.size()) {
                const detail::PaintItem& paint = list.item(item.paint_index);
                // A run: consecutive items of one kind in one level.
                bool new_run = opens;
                if (!new_run) {
                    const FrameBatchItem& previous = batch.items[index - 1U];
                    new_run = previous.level != item.level || previous.paint_index >= list.size() ||
                              list.item(previous.paint_index).kind != paint.kind;
                }
                if (paint.kind == detail::PaintItemKind::legacy) {
                    const std::uint64_t commands =
                        detail::replay_legacy_commands(*item.chunk, list.legacy(paint), *this, stale);
                    replayed += commands;
                    if (batch.generated != nullptr) {
                        ++(*batch.generated).legacy_items;
                        (*batch.generated).legacy_commands += commands;
                    }
                } else {
                    // An item mapped from one recorded call is drawn by that
                    // call, as the painter drew it before the list: this
                    // default is the route of every painter without kernels
                    // for the kind (and of a raster's items its kernels do
                    // not take), and the Painter contract is that it sees
                    // the calls a control made. A producer's item is drawn
                    // from its payload.
                    const double picture_scale = batch.scale * item.frame.scale;
                    const bool by_call = list.source_command(item.paint_index) != detail::no_paint_index;
                    const bool drawn =
                        (by_call && replay_source_command(*this, *item.chunk, list, item.paint_index, picture_scale,
                                                          replayed, stale)) ||
                        detail::generate_paint_item(*this, list, paint, picture_scale) ||
                        replay_source_command(*this, *item.chunk, list, item.paint_index, picture_scale, replayed,
                                              stale);
                    if (!drawn && batch.generated != nullptr) ++(*batch.generated).dropped;
                }
                if (new_run && batch.generated != nullptr) ++(*batch.generated).runs;
            } else if (batch.generated != nullptr) {
                ++(*batch.generated).dropped;
            }
            if (closes) close_chunk_scope(*this, item);
            break;
        }
        case FrameBatchItemKind::window_chunk:
            if (item.chunk == nullptr) break;
            if ((*item.chunk).commands().empty()) {
                draw_window_items(*this, *item.chunk, batch);
                break;
            }
            replayed += detail::replay_display_chunk_drawn(*item.chunk, *this, stale);
            break;
        case FrameBatchItemKind::group_begin: {
            if (item.clipped) {
                save();
                clip_rect(item.clip);
            }
            PaintGroup group{};
            group.bounds = item.bounds;
            group.composite = item.composite;
            group.isolated = item.isolated;
            if (item.effect < batch.effects.size()) group.effect = batch.effects[item.effect];
            begin_group(group);
            break;
        }
        case FrameBatchItemKind::group_end:
            end_group();
            // The begin this end closes says whether it saved.
            if (item.clipped) restore();
            break;
        default:
            break;
        }
        if (stale && index < batch.stale.size()) batch.stale[index] = 1U;
    }
    return replayed;
}

} // namespace gui_forms
