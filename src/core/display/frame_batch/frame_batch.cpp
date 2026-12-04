// Painter::draw_frame's default (the draw engine, D-3): a frame batch
// executed item by item through the painter's single calls, as the window's
// draw walk issued them before the batch. Defined here, beside the replay
// it calls, rather than with the rest of Painter's defaults.

#include "gui_forms/types/painter/painter.hpp"

#include "../replay/replay_display_chunk.hpp"
#include "frame_sweep.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace gui_forms {

std::uint64_t Painter::draw_frame(const FrameBatch& batch) {
    // What a later opaque item hides whole is skipped (K-4), when the
    // window lends the sweep its storage.
    if (batch.sweep != nullptr) static_cast<void>(detail::sweep_hidden_commands(batch, *this, *batch.sweep));
    std::uint64_t replayed = 0U;
    for (std::size_t index = 0U; index < batch.items.size(); ++index) {
        const FrameBatchItem& item = batch.items[index];
        // The item's skip bytes, or none.
        std::span<const std::uint8_t> skipped{};
        if (batch.sweep != nullptr && index < (*batch.sweep).first.size() && item.chunk != nullptr) {
            const std::size_t first = (*batch.sweep).first[index];
            const std::size_t count = (*item.chunk).commands().size();
            if (first + count <= (*batch.sweep).skipped.size()) {
                skipped = std::span<const std::uint8_t>((*batch.sweep).skipped).subspan(first, count);
            }
        }
        bool stale = false;
        switch (item.kind) {
        case FrameBatchItemKind::chunk:
            if (item.chunk == nullptr) break;
            if (item.frame.scale == 1.0) {
                save();
                translate(item.frame.origin);
                clip_rect(item.local_clip);
                replayed += detail::replay_display_chunk_skipping(*item.chunk, *this, stale, skipped);
                restore();
            } else {
                // A scoped transform, clipped to the damage in the chunk's
                // own coordinates.
                PaintTransformGroup scaled{};
                scaled.bounds = item.local_clip;
                scaled.transform = PaintTransform{item.frame.scale, 0.0, 0.0, item.frame.scale, item.frame.origin.x,
                                                  item.frame.origin.y};
                begin_transform(scaled);
                replayed += detail::replay_display_chunk_skipping(*item.chunk, *this, stale, skipped);
                end_transform();
            }
            break;
        case FrameBatchItemKind::window_chunk:
            if (item.chunk == nullptr) break;
            replayed += detail::replay_display_chunk_skipping(*item.chunk, *this, stale, skipped);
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
