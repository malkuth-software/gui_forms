#include "display_chunk.hpp"
#include "../extent/display_extent.hpp"
#include "../paint_list/paint_list_compare.hpp"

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


// One open save while searching (find_occluder): where it began, the
// translation recorded in it, the clip it adds (in the chunk's
// coordinates) and whether it holds a rounded clip or is a paint or
// transform group.
struct OpenSave final {
    std::size_t start{};
    Point offset{};
    bool clipped{};
    Rect clip{};
    bool disqualified{};
};

// The unfolded form (a root with a live surface, K-1b), as before K-1:
// one pass over the commands (DisplayOccluder states the rules), keeping
// the open saves on a stack that is reserved once. An unbalanced recording
// has no occluder.
std::optional<DisplayOccluder> find_occluder_unfolded(const DisplayCommandList& commands) {
    std::optional<DisplayOccluder> found;
    std::vector<OpenSave> open;
    open.reserve(8U);
    bool searching = true;
    for (std::size_t index = 0U; index < commands.size(); ++index) {
        const DisplayCommand& command = commands[index];
        const DisplayOperation operation = command.operation;
        if (operation == DisplayOperation::save || operation == DisplayOperation::begin_group ||
            operation == DisplayOperation::begin_transform) {
            // Under a transform group the surface's cover is not a
            // rectangle in the chunk's coordinates: no occluder there.
            OpenSave level{};
            level.start = index;
            level.disqualified = operation != DisplayOperation::save;
            open.push_back(level);
            continue;
        }
        if (operation == DisplayOperation::restore || operation == DisplayOperation::end_group ||
            operation == DisplayOperation::end_transform) {
            if (open.empty()) return std::nullopt;
            open.pop_back();
            continue;
        }
        // The translation in force here, from the chunk's coordinates.
        Point offset{};
        for (const OpenSave& level : open) {
            offset.x += level.offset.x;
            offset.y += level.offset.y;
        }
        // A path clip is followed as a rounded one is: not a rectangle.
        const bool rounded_clip = operation == DisplayOperation::clip_rounded_rect ||
                                  operation == DisplayOperation::clip_rounded_rect_corners ||
                                  operation == DisplayOperation::clip_path;
        if (open.empty() && (operation == DisplayOperation::translate || operation == DisplayOperation::clip_rect ||
                             rounded_clip)) {
            // A surface found before it still hides what came before that.
            searching = false;
            continue;
        }
        if (operation == DisplayOperation::translate) {
            open.back().offset.x += command.first.x;
            open.back().offset.y += command.first.y;
            continue;
        }
        if (rounded_clip) {
            open.back().disqualified = true;
            continue;
        }
        if (operation == DisplayOperation::clip_rect) {
            const Rect moved{command.rect.x + offset.x, command.rect.y + offset.y, command.rect.width,
                             command.rect.height};
            OpenSave& level = open.back();
            level.clip = level.clipped ? Rect::intersection(level.clip, moved) : moved;
            level.clipped = true;
            continue;
        }
        if (!searching || operation != DisplayOperation::draw_live_surface || !command.live_surface) continue;
        bool disqualified = false;
        DisplayOccluder occluder{};
        occluder.command = index;
        occluder.group_start = open.empty() ? index : open.front().start;
        occluder.open_saves = open.size();
        occluder.offset = offset;
        for (const OpenSave& level : open) {
            disqualified = disqualified || level.disqualified;
            if (!level.clipped) continue;
            occluder.clip = occluder.clipped ? Rect::intersection(occluder.clip, level.clip) : level.clip;
            occluder.clipped = true;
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
        occluder.group_start = index;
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
                           bool draws_prepared_text,
                           DisplayStateLinks links,
                           bool folded)
    : generation_(generation), plane_(plane), logical_bounds_(logical_bounds),
      commands_(std::move(commands)), links_(std::move(links)), opaque_cover_(opaque_cover),
      opaque_cover_seamed_(opaque_cover && opaque_cover_seamed),
      occluder_(!draws_live_surface ? std::nullopt
                                    : (folded ? find_occluder(commands_) : find_occluder_unfolded(commands_))),
      extent_(extent), state_commands_(state_commands), draws_live_surface_(draws_live_surface),
      draws_prepared_text_(draws_prepared_text), folded_(folded) {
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
                      folded_ == other.folded_ && same_display_commands(commands_, other.commands_) &&
                      same_state_links(links_, other.links_) && same_paint_lists(paint_list_, other.paint_list_);
    return same;
}

DisplayChunkInfo DisplayChunk::info() const noexcept {
    return {generation_, plane_, logical_bounds_, commands_.size()};
}

} // namespace gui_forms::detail
