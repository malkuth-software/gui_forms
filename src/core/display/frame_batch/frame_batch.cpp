// Painter::draw_frame's default (the draw engine, D-3): a frame batch
// executed item by item through the painter's single calls, as the window's
// draw walk issued them before the batch. Defined here, beside the replay
// it calls, rather than with the rest of Painter's defaults.

#include "gui_forms/types/painter/painter.hpp"

#include "../replay/replay_display_chunk.hpp"

#include <cstddef>
#include <cstdint>

namespace gui_forms {

std::uint64_t Painter::draw_frame(const FrameBatch& batch) {
    std::uint64_t replayed = 0U;
    for (std::size_t index = 0U; index < batch.items.size(); ++index) {
        const FrameBatchItem& item = batch.items[index];
        bool stale = false;
        switch (item.kind) {
        case FrameBatchItemKind::chunk:
            if (item.chunk == nullptr) break;
            if (item.frame.scale == 1.0) {
                save();
                translate(item.frame.origin);
                clip_rect(item.local_clip);
                replayed += detail::replay_display_chunk_drawn(*item.chunk, *this, stale);
                restore();
            } else {
                // A scoped transform, clipped to the damage in the chunk's
                // own coordinates.
                PaintTransformGroup scaled{};
                scaled.bounds = item.local_clip;
                scaled.transform = PaintTransform{item.frame.scale, 0.0, 0.0, item.frame.scale, item.frame.origin.x,
                                                  item.frame.origin.y};
                begin_transform(scaled);
                replayed += detail::replay_display_chunk_drawn(*item.chunk, *this, stale);
                end_transform();
            }
            break;
        case FrameBatchItemKind::window_chunk:
            if (item.chunk == nullptr) break;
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
