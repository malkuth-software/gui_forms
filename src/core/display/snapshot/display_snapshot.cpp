#include "display_snapshot.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "../paint_list/paint_list_writer.hpp"
#include "../replay/replay_display_chunk.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace gui_forms::detail {

DisplaySnapshot::DisplaySnapshot(std::shared_ptr<const DisplayChunk> chunk, const Size logical_size,
                                 const DeviceScale scale, const DeviceExtent extent)
    : chunk_(std::move(chunk)), logical_size_(logical_size), scale_(scale), extent_(extent) {}

namespace {

// What a command names that only the UI thread may read, or none.
DisplaySnapshotRefusal command_refusal(const DisplayCommand& command) noexcept {
    switch (command.operation) {
    case DisplayOperation::draw_live_surface: return DisplaySnapshotRefusal::live_surface;
    case DisplayOperation::draw_image:
    case DisplayOperation::draw_image_region:
    case DisplayOperation::draw_image_region_sampled:
    case DisplayOperation::draw_image_projected:
    case DisplayOperation::fill_image_pattern: return DisplaySnapshotRefusal::image;
    case DisplayOperation::draw_prepared_text: return DisplaySnapshotRefusal::prepared_text;
    default:
        // Every other operation reads nothing UI-thread-only by its kind;
        // the flags below cover what it may still carry.
        break;
    }
    if (command.live_surface) {
        return DisplaySnapshotRefusal::live_surface;
    }
    if (command.prepared_text) {
        return DisplaySnapshotRefusal::prepared_text;
    }
    return DisplaySnapshotRefusal::none;
}

// A raster the snapshot owns with `source`'s pixels, or null when the copy
// cannot be made (the source's own extent and scale were admitted once, so
// only allocation fails here).
std::shared_ptr<const PartRaster> copy_part_raster(const PartRaster& source) {
    std::shared_ptr<PartRaster> copy = PartRaster::create(source.extent(), source.scale());
    if (!copy) {
        return nullptr;
    }
    const PartRasterView target = (*copy).view();
    // A sliced raster's pixels, assembled for the copy alone.
    const PartRasterPixels leased = source.lease();
    if (leased.raster == nullptr) {
        return nullptr;
    }
    const BorrowedSpan<std::uint8_t> pixels = (*leased.raster).pixels();
    // Both are tight rows of the same extent (PartRaster: row_bytes is
    // width * 4), so the buffers have the same size.
    if (target.pixels.size() != pixels.size()) {
        return nullptr;
    }
    if (!pixels.empty()) {
        std::memcpy(target.pixels.data(), pixels.data(), pixels.size());
    }
    std::shared_ptr<const PartRaster> shared = std::move(copy);
    return shared;
}

// The device extent of `logical_size` at `scale`, or none past
// maximum_part_raster_side.
std::optional<DeviceExtent> device_extent_of(const Size logical_size, const DeviceScale scale) noexcept {
    const double width = std::ceil(logical_size.width * scale.value);
    const double height = std::ceil(logical_size.height * scale.value);
    const double side = static_cast<double>(maximum_part_raster_side);
    if (!(width >= 1.0 && height >= 1.0 && width <= side && height <= side)) {
        return std::nullopt;
    }
    const DeviceExtent extent{gui_forms::detail::saturating_cast<std::uint32_t>(width),
                              gui_forms::detail::saturating_cast<std::uint32_t>(height)};
    return extent;
}

} // namespace

DisplaySnapshotResult make_display_snapshot(const DisplayChunk& chunk, const Size logical_size,
                                            const DeviceScale scale) {
    DisplaySnapshotResult result{};
    result.refusal = DisplaySnapshotRefusal::empty;
    const bool sized = std::isfinite(logical_size.width) && std::isfinite(logical_size.height) &&
                       logical_size.width > 0.0 && logical_size.height > 0.0;
    const bool scaled = std::isfinite(scale.value) && scale.value >= minimum_device_scale &&
                        scale.value <= maximum_device_scale;
    if ((chunk.commands().empty() && chunk.paint_list().empty()) || !sized || !scaled) {
        return result;
    }
    const std::optional<DeviceExtent> extent = device_extent_of(logical_size, scale);
    if (!extent) {
        return result;
    }

    // Validated whole before anything is copied. A live placeholder in the
    // list names a surface only the UI thread may read.
    for (const DisplayCommand& command : chunk.commands()) {
        const DisplaySnapshotRefusal refusal = command_refusal(command);
        if (refusal != DisplaySnapshotRefusal::none) {
            result.refusal = refusal;
            return result;
        }
    }
    const PaintList& source_list = chunk.paint_list();
    if (source_list.count_of(PaintItemKind::live) > 0U) {
        result.refusal = DisplaySnapshotRefusal::live_surface;
        return result;
    }

    DisplayCommandList commands;
    commands.reserve(chunk.commands().size());
    // The copied rasters by command, for the list's items mapped from them.
    std::vector<std::shared_ptr<const PartRaster>> command_rasters(chunk.commands().size());
    for (std::size_t index = 0U; index < chunk.commands().size(); ++index) {
        const DisplayCommand& command = chunk.commands()[index];
        DisplayCommand copy = command;
        // Skipped: the window's painter fills it, and the baker's painter
        // keeps its own.
        copy.retained_cache.reset();
        if (command.part_raster) {
            copy.part_raster = copy_part_raster(*command.part_raster);
            if (!copy.part_raster) {
                return result;
            }
            command_rasters[index] = copy.part_raster;
        }
        if (command.surface_material) {
            copy.surface_material = gui_forms::detail::make_library_shared<const SurfaceMaterial>(*command.surface_material);
        }
        commands.push_back(std::move(copy));
    }
    std::shared_ptr<DisplayChunk> made = gui_forms::detail::make_library_shared<DisplayChunk>(
        chunk.generation(), chunk.plane(), chunk.logical_bounds(), std::move(commands), chunk.opaque_cover(),
        chunk.opaque_cover_seamed(), chunk.extent(), chunk.state_commands(), false, false);
    // Its paint list (drawing plan): the window's items copied, so that the
    // items written straight to the list with no command behind them
    // (direct emission) reach the bake, which draws the list
    // (draw_display_snapshot_list). A producer's raster or mask is
    // immutable once written and is shared, not copied.
    {
        PaintListWriter writer((*made).writable_paint_list(), chunk.plane());
        for (const PaintItem& item : source_list.items()) {
            static_cast<void>(writer.append_copy(source_list, item));
        }
        writer.own_snapshot_payloads(std::span<const std::shared_ptr<const PartRaster>>(command_rasters));
        static_cast<void>(writer.finish());
    }
    std::shared_ptr<const DisplayChunk> owned = std::move(made);
    result.snapshot =
        gui_forms::detail::make_library_shared<const DisplaySnapshot>(std::move(owned), logical_size, scale, *extent);
    result.refusal = DisplaySnapshotRefusal::none;
    return result;
}

std::uint64_t draw_display_snapshot(const DisplaySnapshot& snapshot, Painter& painter) {
    const DisplayChunk& chunk = snapshot.chunk();
    const PaintList& list = chunk.paint_list();
    if (list.empty()) {
        return replay_display_chunk(chunk, painter);
    }
    const Rect whole{0.0, 0.0, snapshot.logical_size().width, snapshot.logical_size().height};
    std::vector<FrameBatchItem> items(list.size());
    for (std::size_t index = 0U; index < list.size(); ++index) {
        FrameBatchItem& item = items[index];
        item.kind = FrameBatchItemKind::paint_item;
        item.chunk = &chunk;
        item.paint_index = static_cast<std::uint32_t>(index);
        item.clip = whole;
        item.local_clip = whole;
    }
    FrameBatch batch{};
    batch.items = std::span<const FrameBatchItem>(items.data(), items.size());
    batch.scale = snapshot.scale().value;
    const std::uint64_t replayed = painter.draw_frame(batch);
    return replayed;
}

} // namespace gui_forms::detail
