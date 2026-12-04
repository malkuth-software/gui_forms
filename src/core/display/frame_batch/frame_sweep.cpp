#include "frame_sweep.hpp"

#include "gui_forms/engine/part_raster/part_raster.hpp"

#include "../chunk/display_chunk.hpp"
#include "../extent/display_extent.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <vector>

namespace gui_forms::detail {

namespace {

// Where a chunk item's commands land: its frame (origin and scale in the
// batch's coordinates), its clip there (none for a window chunk) and the
// batch's device scale.
struct ItemPlace final {
    ScaleFrame frame{};
    bool clipped{};
    Rect clip{};
    double scale{1.0};
};

bool empty_box(const SweepBox& box) noexcept { return box.right <= box.left || box.bottom <= box.top; }

bool holds(const SweepBox& outer, const SweepBox& inner) noexcept {
    const bool inside = outer.left <= inner.left && outer.top <= inner.top && inner.right <= outer.right &&
                        inner.bottom <= outer.bottom;
    return inside;
}

std::uint64_t box_area(const SweepBox& box) noexcept {
    if (empty_box(box)) return 0U;
    const std::uint64_t area = static_cast<std::uint64_t>(box.right - box.left) *
                               static_cast<std::uint64_t>(box.bottom - box.top);
    return area;
}

// A logical rectangle's device pixels: every pixel it touches (outward) or
// only those it covers whole (inward). A rectangle that is empty or not
// finite gives an empty box.
SweepBox outward(const Rect area, const double scale) noexcept {
    SweepBox box{};
    if (area.empty() || !area.finite()) return box;
    box.left = static_cast<std::int64_t>(std::floor(area.x * scale));
    box.top = static_cast<std::int64_t>(std::floor(area.y * scale));
    box.right = static_cast<std::int64_t>(std::ceil(area.right() * scale));
    box.bottom = static_cast<std::int64_t>(std::ceil(area.bottom() * scale));
    return box;
}

SweepBox inward(const Rect area, const double scale) noexcept {
    SweepBox box{};
    if (area.empty() || !area.finite()) return box;
    box.left = static_cast<std::int64_t>(std::ceil(area.x * scale));
    box.top = static_cast<std::int64_t>(std::ceil(area.y * scale));
    box.right = static_cast<std::int64_t>(std::floor(area.right() * scale));
    box.bottom = static_cast<std::int64_t>(std::floor(area.bottom() * scale));
    return box;
}

// A rectangle of the chunk's coordinates in the batch's.
Rect placed_in_batch(const ItemPlace& place, const Rect area) noexcept {
    const Rect placed{place.frame.origin.x + area.x * place.frame.scale,
                      place.frame.origin.y + area.y * place.frame.scale, area.width * place.frame.scale,
                      area.height * place.frame.scale};
    return placed;
}

// A command's area (its own coordinates) in the batch's coordinates: moved
// by its folded translation, cut by its rectangle clip, placed by the item
// and cut by the item's clip.
Rect command_area(const ItemPlace& place, const DisplayCommand& command, const Rect area) noexcept {
    Rect chunk_area{area.x + command.state_offset.x, area.y + command.state_offset.y, area.width, area.height};
    if (command.state_clipped) chunk_area = Rect::intersection(chunk_area, command.state_clip);
    Rect placed = placed_in_batch(place, chunk_area);
    if (place.clipped) placed = Rect::intersection(placed, place.clip);
    return placed;
}

// Whether `value` device units is a whole device pixel.
bool whole(const double value) noexcept {
    return std::isfinite(value) && std::abs(value - std::round(value)) <= 1.0e-9;
}

// Adds `box` to the innermost scope's opaque rectangles, bounded.
void add_opaque(FrameSweepScratch& scratch, const SweepBox box) {
    if (empty_box(box)) return;
    const std::size_t start = scratch.scope_starts.empty() ? 0U : scratch.scope_starts.back();
    const std::size_t count = scratch.opaque.size() - start;
    if (count < maximum_sweep_opaque) {
        scratch.opaque.push_back(box);
        return;
    }
    std::size_t smallest = start;
    for (std::size_t index = start + 1U; index < scratch.opaque.size(); ++index) {
        if (box_area(scratch.opaque[index]) < box_area(scratch.opaque[smallest])) smallest = index;
    }
    if (box_area(box) > box_area(scratch.opaque[smallest])) scratch.opaque[smallest] = box;
}

// Whether one of the innermost scope's opaque rectangles holds `box`.
bool hidden(const FrameSweepScratch& scratch, const SweepBox& box) noexcept {
    const std::size_t start = scratch.scope_starts.empty() ? 0U : scratch.scope_starts.back();
    for (std::size_t index = start; index < scratch.opaque.size(); ++index) {
        if (holds(scratch.opaque[index], box)) return true;
    }
    return false;
}

void open_scope(FrameSweepScratch& scratch) { scratch.scope_starts.push_back(scratch.opaque.size()); }

void close_scope(FrameSweepScratch& scratch) {
    if (scratch.scope_starts.empty()) return;
    scratch.opaque.resize(scratch.scope_starts.back());
    scratch.scope_starts.pop_back();
}

// The opaque device rectangle a drawing command leaves, or an empty box
// (SKIA_DESIGN.md K-4's list): an opaque solid fill_rect; a part raster at
// opacity 1, at the batch's scale, on a whole device pixel, over its opaque
// interior or whole; an image the painter draws opaque at opacity 1.
SweepBox opaque_left_by(const ItemPlace& place, const DisplayCommand& command, Painter& measurer) {
    switch (command.operation) {
    case DisplayOperation::fill_rect:
        if (command.color.alpha != 255U) return SweepBox{};
        return inward(command_area(place, command, command.rect), place.scale);
    case DisplayOperation::draw_image: {
        if (!(command.scalar >= 1.0)) return SweepBox{};
        const ImageDrawOpacity opacity = measurer.image_draw_opacity(command.image);
        if (!opacity.pixels_opaque) return SweepBox{};
        return inward(command_area(place, command, command.rect), place.scale);
    }
    case DisplayOperation::draw_part_raster: {
        if (!command.part_raster) return SweepBox{};
        // A baked material draws at one; a raster at its opacity.
        const double opacity = command.surface_material ? 1.0 : command.scalar;
        const PartRaster& raster = *command.part_raster;
        if (!(opacity >= 1.0) || raster.scale().value != place.scale) return SweepBox{};
        const double device_x = (place.frame.origin.x + command.first.x + command.state_offset.x) * place.scale;
        const double device_y = (place.frame.origin.y + command.first.y + command.state_offset.y) * place.scale;
        if (!whole(device_x) || !whole(device_y)) return SweepBox{};
        const std::int64_t left = static_cast<std::int64_t>(std::round(device_x));
        const std::int64_t top = static_cast<std::int64_t>(std::round(device_y));
        SweepBox box{};
        if (raster.opaque()) {
            box = SweepBox{left, top, left + static_cast<std::int64_t>(raster.extent().width),
                           top + static_cast<std::int64_t>(raster.extent().height)};
        } else {
            const PartRasterInterior interior = raster.opaque_interior();
            box = SweepBox{left + static_cast<std::int64_t>(interior.left), top + static_cast<std::int64_t>(interior.top),
                           left + static_cast<std::int64_t>(interior.right),
                           top + static_cast<std::int64_t>(interior.bottom)};
        }
        // Cut by the clips in force, whole pixels only.
        const SweepBox clip = inward(command_area(place, command, Rect{-1.0e9, -1.0e9, 2.0e9, 2.0e9}), place.scale);
        const SweepBox cut{std::max(box.left, clip.left), std::max(box.top, clip.top), std::min(box.right, clip.right),
                           std::min(box.bottom, clip.bottom)};
        return cut;
    }
    default:
        return SweepBox{};
    }
}

// One chunk item's commands, last first: each hidden whole by the innermost
// scope's opaque rectangles is marked; each opaque one adds its rectangle.
// Then the chunk's opaque cover hides what comes before it.
void sweep_chunk(const DisplayChunk& chunk, const ItemPlace& place, Painter& measurer,
                 const std::size_t first, FrameSweepScratch& scratch) {
    const DisplayCommandList& commands = chunk.commands();
    std::size_t transforms = 0U;
    std::size_t shaped = 0U;
    for (std::size_t position = commands.size(); position > 0U; --position) {
        const std::size_t index = position - 1U;
        const DisplayCommand& command = commands[index];
        switch (command.operation) {
        case DisplayOperation::end_group: open_scope(scratch); continue;
        case DisplayOperation::begin_group: close_scope(scratch); continue;
        case DisplayOperation::end_transform: ++transforms; continue;
        case DisplayOperation::begin_transform:
            if (transforms > 0U) --transforms;
            continue;
        case DisplayOperation::end_clip: ++shaped; continue;
        case DisplayOperation::clip_rounded_rect:
        case DisplayOperation::clip_rounded_rect_corners:
        case DisplayOperation::clip_path:
            if (shaped > 0U) --shaped;
            continue;
        case DisplayOperation::draw_live_surface: continue;
        default: break;
        }
        // Nothing inside a transform scope is skipped or counted.
        if (transforms > 0U) continue;
        bool known = true;
        Rect reach{};
        try {
            reach = display_command_reach(command, measurer, known);
        } catch (const std::exception&) {
            known = false;
        }
        if (!known || reach.empty()) continue;
        if (command.operation == DisplayOperation::draw_text_utf8) {
            const double rise = command.font.size * 0.5;
            reach = Rect{reach.x - rise, reach.y - rise, reach.width + rise + rise, reach.height + rise + rise};
        }
        const SweepBox box = outward(command_area(place, command, reach), place.scale);
        if (empty_box(box)) continue;
        if (hidden(scratch, box)) {
            scratch.skipped[first + index] = 1U;
            ++scratch.counts.commands_skipped;
            scratch.counts.pixels_skipped += box_area(box);
            continue;
        }
        // Opaque only at frame scale 1, outside every shaped clip.
        if (shaped == 0U && place.frame.scale == 1.0) add_opaque(scratch, opaque_left_by(place, command, measurer));
    }
    // The chunk's cover: opaque over it once it has drawn.
    const std::optional<Rect>& cover = chunk.opaque_cover();
    if (!cover || place.frame.scale != 1.0) return;
    const bool aligned = whole(place.frame.origin.x * place.scale) && whole(place.frame.origin.y * place.scale);
    if (chunk.opaque_cover_seamed() && !aligned) return;
    Rect placed = placed_in_batch(place, *cover);
    if (place.clipped) placed = Rect::intersection(placed, place.clip);
    add_opaque(scratch, inward(placed, place.scale));
}

} // namespace

FrameSweepCounts sweep_hidden_commands(const FrameBatch& batch, Painter& measurer, FrameSweepScratch& scratch) {
    scratch.first.clear();
    scratch.skipped.clear();
    scratch.opaque.clear();
    scratch.scope_starts.clear();
    scratch.counts = FrameSweepCounts{};
    // Each chunk item's first command's place; any unfolded chunk stops the
    // sweep (a root with a live surface keeps its path).
    bool unfolded = false;
    std::size_t total = 0U;
    scratch.first.reserve(batch.items.size());
    for (const FrameBatchItem& item : batch.items) {
        scratch.first.push_back(total);
        const bool drawn = item.kind == FrameBatchItemKind::chunk || item.kind == FrameBatchItemKind::window_chunk;
        if (!drawn || item.chunk == nullptr) continue;
        if (!(*item.chunk).folded()) unfolded = true;
        total += (*item.chunk).commands().size();
    }
    scratch.skipped.assign(total, 0U);
    if (unfolded) return scratch.counts;
    for (std::size_t position = batch.items.size(); position > 0U; --position) {
        const std::size_t index = position - 1U;
        const FrameBatchItem& item = batch.items[index];
        if (item.kind == FrameBatchItemKind::group_end) {
            open_scope(scratch);
            continue;
        }
        if (item.kind == FrameBatchItemKind::group_begin) {
            close_scope(scratch);
            continue;
        }
        if (item.chunk == nullptr) continue;
        ItemPlace place{};
        place.scale = batch.scale;
        if (item.kind == FrameBatchItemKind::chunk) {
            place.frame = item.frame;
            place.clipped = true;
            place.clip = item.clip;
        }
        sweep_chunk(*item.chunk, place, measurer, scratch.first[index], scratch);
    }
    return scratch.counts;
}

void destroy_frame_sweep(FrameSweepScratch* const scratch) noexcept {
    std::unique_ptr<FrameSweepScratch> owned(scratch);
}

} // namespace gui_forms::detail
