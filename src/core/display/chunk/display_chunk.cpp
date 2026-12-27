#include "display_chunk.hpp"
#include "../extent/display_extent.hpp"
#include "../paint_list/paint_list_compare.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace gui_forms::detail {

std::uint64_t next_preparation_epoch() noexcept {
    static std::atomic<std::uint64_t> next{1U};
    const std::uint64_t epoch = next.fetch_add(1U, std::memory_order_relaxed);
    return epoch;
}

namespace {

// One open save while searching (find_live_surface_placement): the
// translation recorded in it, the clip it adds (in the chunk's
// coordinates) and whether it holds a rounded, mask or path clip or is a
// paint or transform group.
struct OpenSave final {
    Point offset{};
    bool clipped{};
    Rect clip{};
    bool disqualified{};
};

// One pass over the commands (LiveSurfacePlacement states the rules),
// keeping the top level as the stack's first entry and the open saves
// after it, on a stack reserved once. An unbalanced recording has none.
std::optional<LiveSurfacePlacement> find_live_surface_placement(const DisplayCommandList& commands) {
    std::optional<LiveSurfacePlacement> found;
    std::vector<OpenSave> open;
    open.reserve(8U);
    open.push_back(OpenSave{});
    for (std::size_t index = 0U; index < commands.size(); ++index) {
        const DisplayCommand& command = commands[index];
        const DisplayOperation operation = command.operation;
        if (operation == DisplayOperation::save || operation == DisplayOperation::begin_group ||
            operation == DisplayOperation::begin_transform) {
            // Under a transform the destination is not a rectangle in the
            // chunk's coordinates, and a group composites what it holds.
            OpenSave level{};
            level.disqualified = operation != DisplayOperation::save;
            open.push_back(level);
            continue;
        }
        if (operation == DisplayOperation::restore || operation == DisplayOperation::end_group ||
            operation == DisplayOperation::end_transform) {
            if (open.size() <= 1U) {
                return std::nullopt;
            }
            open.pop_back();
            continue;
        }
        // The translation in force here, from the chunk's coordinates.
        Point offset{};
        for (const OpenSave& level : open) {
            offset.x += level.offset.x;
            offset.y += level.offset.y;
        }
        if (operation == DisplayOperation::translate) {
            open.back().offset.x += command.first.x;
            open.back().offset.y += command.first.y;
            continue;
        }
        // A rounded or path clip cuts the rectangle's edge or holes in it.
        if (operation == DisplayOperation::clip_rounded_rect ||
            operation == DisplayOperation::clip_rounded_rect_corners || operation == DisplayOperation::clip_path) {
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
        if (operation != DisplayOperation::draw_live_surface || !command.live_surface) {
            continue;
        }
        bool disqualified = false;
        LiveSurfacePlacement placement{};
        placement.command = index;
        placement.offset = offset;
        for (const OpenSave& level : open) {
            disqualified = disqualified || level.disqualified;
            if (!level.clipped) {
                continue;
            }
            placement.clip = placement.clipped ? Rect::intersection(placement.clip, level.clip) : level.clip;
            placement.clipped = true;
        }
        // The last draw decides: an earlier surface lies beneath it.
        found = disqualified ? std::nullopt : std::optional<LiveSurfacePlacement>(placement);
    }
    if (open.size() != 1U) {
        return std::nullopt;
    }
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
      live_surface_placement_(draws_live_surface ? find_live_surface_placement(commands_) : std::nullopt),
      extent_(extent), state_commands_(state_commands), draws_live_surface_(draws_live_surface),
      draws_prepared_text_(draws_prepared_text) {}

// Recurses once: an overlay holds no overlay (DisplayChunk::overlay).
// recursion-bound: 2; stack 64 bytes per level
bool DisplayChunk::draws_same_as(const DisplayChunk& other) const noexcept {
    const bool same = plane_ == other.plane_ && logical_bounds_ == other.logical_bounds_ &&
                      opaque_cover_ == other.opaque_cover_ && opaque_cover_seamed_ == other.opaque_cover_seamed_ &&
                      same_display_commands(commands_, other.commands_) &&
                      same_paint_lists(paint_list_, other.paint_list_);
    if (!same) {
        return false;
    }
    // The overlays: both none, or both drawing the same.
    if (!overlay_ || !other.overlay_) {
        return !overlay_ && !other.overlay_;
    }
    const bool same_overlay = (*overlay_).draws_same_as(*other.overlay_);
    return same_overlay;
}

DisplayChunkInfo DisplayChunk::info() const noexcept {
    return {generation_, plane_, logical_bounds_, commands_.size()};
}

} // namespace gui_forms::detail
