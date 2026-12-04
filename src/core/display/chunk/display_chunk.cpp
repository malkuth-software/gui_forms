#include "display_chunk.hpp"
#include "../extent/display_extent.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace gui_forms::detail {

namespace {

// The process's count of chunks drawing a live surface (live_surface_chunks).
std::atomic<std::size_t>& live_surface_chunk_count() noexcept {
    static std::atomic<std::size_t> count{};
    return count;
}

// One pass over the folded commands (DisplayOccluder states the rules),
// counting the scopes open. An unbalanced recording has no occluder.
std::optional<DisplayOccluder> find_occluder(const DisplayCommandList& commands) {
    std::optional<DisplayOccluder> found;
    std::size_t open = 0U;
    for (std::size_t index = 0U; index < commands.size(); ++index) {
        const DisplayCommand& command = commands[index];
        const DisplayOperation operation = command.operation;
        if (operation == DisplayOperation::begin_group || operation == DisplayOperation::begin_transform ||
            operation == DisplayOperation::clip_rounded_rect ||
            operation == DisplayOperation::clip_rounded_rect_corners || operation == DisplayOperation::clip_path) {
            ++open;
            continue;
        }
        if (operation == DisplayOperation::end_group || operation == DisplayOperation::end_transform ||
            operation == DisplayOperation::end_clip) {
            if (open == 0U) return std::nullopt;
            --open;
            continue;
        }
        // Inside a group, a transform or a shaped clip the surface's cover
        // is not a rectangle in the chunk's coordinates: no occluder there.
        if (open != 0U || operation != DisplayOperation::draw_live_surface || !command.live_surface) continue;
        DisplayOccluder occluder{};
        occluder.command = index;
        occluder.offset = command.state_offset;
        occluder.clipped = command.state_clipped;
        occluder.clip = command.state_clip;
        found = occluder;
    }
    if (open != 0U) return std::nullopt;
    return found;
}

} // namespace

DisplayChunk::DisplayChunk(std::uint64_t generation,
                           PaintPlane plane,
                           Rect logical_bounds,
                           DisplayCommandList commands,
                           std::optional<Rect> opaque_cover,
                           bool opaque_cover_seamed,
                           std::optional<Rect> extent,
                           std::size_t state_commands,
                           bool draws_live_surface,
                           bool draws_prepared_text)
    : generation_(generation), plane_(plane), logical_bounds_(logical_bounds),
      commands_(std::move(commands)), opaque_cover_(opaque_cover),
      opaque_cover_seamed_(opaque_cover && opaque_cover_seamed),
      occluder_(draws_live_surface ? find_occluder(commands_) : std::nullopt),
      extent_(extent), state_commands_(state_commands), draws_live_surface_(draws_live_surface),
      draws_prepared_text_(draws_prepared_text) {
    if (draws_live_surface_) live_surface_chunk_count().fetch_add(1U, std::memory_order_relaxed);
}

DisplayChunk::~DisplayChunk() {
    if (draws_live_surface_) live_surface_chunk_count().fetch_sub(1U, std::memory_order_relaxed);
}

std::size_t live_surface_chunks() noexcept {
    const std::size_t count = live_surface_chunk_count().load(std::memory_order_relaxed);
    return count;
}

bool DisplayChunk::draws_same_as(const DisplayChunk& other) const noexcept {
    const bool same = plane_ == other.plane_ && logical_bounds_ == other.logical_bounds_ &&
                      opaque_cover_ == other.opaque_cover_ && opaque_cover_seamed_ == other.opaque_cover_seamed_ &&
                      same_display_commands(commands_, other.commands_);
    return same;
}

DisplayChunkInfo DisplayChunk::info() const noexcept {
    return {generation_, plane_, logical_bounds_, commands_.size()};
}

} // namespace gui_forms::detail
