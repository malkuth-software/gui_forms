#include "raster_reuse.hpp"

#include "gui_forms/anatomy/types/anatomy_types.hpp"
#include "gui_forms/types/part_raster/part_raster.hpp"

#include <algorithm>
#include <functional>
#include <span>
#include <tuple>

namespace gui_forms::gallery {
namespace {

struct ControlKind final {
    std::string_view stable_id{};
    std::string_view kind{};
};

// One record's raster, with the key its group shares.
struct HeldRaster final {
    std::string_view kind{};
    std::string_view part{};
    DeviceExtent extent{};
    AnatomyStateSet states{};
    std::string_view control{};
    const PartRaster* storage{};
    std::uint64_t picture{};
    std::size_t bytes{};
};

using GroupKey = std::tuple<std::string_view, std::string_view, std::uint32_t, std::uint32_t, std::uint64_t,
                            std::uint16_t>;

[[nodiscard]] GroupKey group_key(const HeldRaster& held) noexcept {
    const GroupKey key{held.kind,          held.part,
                       held.extent.width,  held.extent.height,
                       held.states.standard_bits(), held.states.custom_bits()};
    return key;
}

[[nodiscard]] bool id_less(const ControlKind& left, const ControlKind& right) noexcept {
    return left.stable_id < right.stable_id;
}

[[nodiscard]] bool storage_less(const HeldRaster& left, const HeldRaster& right) noexcept {
    return std::less<const PartRaster*>{}(left.storage, right.storage);
}

[[nodiscard]] bool picture_less(const HeldRaster& left, const HeldRaster& right) noexcept {
    return left.picture < right.picture;
}

[[nodiscard]] bool control_less(const HeldRaster& left, const HeldRaster& right) noexcept {
    return left.control < right.control;
}

[[nodiscard]] bool group_less(const HeldRaster& left, const HeldRaster& right) noexcept {
    return group_key(left) < group_key(right);
}

[[nodiscard]] bool more_bytes(const SeparateRasters& left, const SeparateRasters& right) noexcept {
    return left.bytes > right.bytes;
}

// Every control under `root`, by stable id.
[[nodiscard]] stx::Vector<ControlKind> control_kinds(const Control::Ptr& root) {
    stx::Vector<ControlKind> kinds{};
    stx::Vector<Control::Ptr> pending{};
    pending.append_or_throw(root);
    while (!pending.empty()) {
        const Control::Ptr control = pending.take_last();
        kinds.append_or_throw({(*control).stable_id().value(), (*control).anatomy().control_id});
        for (const Control::Ptr& child : (*control).children()) {
            pending.append_or_throw(child);
        }
    }
    const stx::Vector<ControlKind>::Write order = kinds.mutable_view();
    std::sort(order.begin(), order.end(), &id_less);
    return kinds;
}

// How many different values `less` tells apart in `held`, which it sorts.
[[nodiscard]] std::size_t count_different(const std::span<HeldRaster> held,
                                          bool (*less)(const HeldRaster&, const HeldRaster&) noexcept) {
    std::sort(held.begin(), held.end(), less);
    std::size_t different = 0U;
    const HeldRaster* last = nullptr;
    for (const HeldRaster& each : held) {
        if (last == nullptr || less(*last, each)) {
            ++different;
        }
        last = &each;
    }
    return different;
}

// One group's row; `group` is sorted again.
[[nodiscard]] SeparateRasters describe_group(const std::span<HeldRaster> group) {
    SeparateRasters row{};
    row.kind = group.front().kind;
    row.part = group.front().part;
    row.extent = group.front().extent;
    row.controls = count_different(group, &control_less);
    row.pictures = count_different(group, &picture_less);
    row.rasters = count_different(group, &storage_less);
    const PartRaster* last = nullptr;
    for (const HeldRaster& held : group) {
        if (held.storage != last) {
            row.bytes += held.bytes;
        }
        last = held.storage;
    }
    return row;
}

} // namespace

RasterReuse read_raster_reuse(const EnginePartTable& table, const Control::Ptr& root) {
    RasterReuse reuse{};
    const stx::Vector<ControlKind> kinds = control_kinds(root);
    const stx::Vector<ControlKind>::Read kinds_view = kinds.view();
    const std::span<const ControlKind> known = kinds_view.unchecked_span();
    stx::Vector<HeldRaster> held{};
    for (std::size_t slot = 0U; slot < table.slot_count(); ++slot) {
        const EnginePartRecord* const record = table.record_in_slot(slot);
        if (record == nullptr) {
            continue;
        }
        const ControlKind wanted{(*record).control, {}};
        const std::span<const ControlKind>::iterator found =
            std::lower_bound(known.begin(), known.end(), wanted, &id_less);
        if (found == known.end() || (*found).stable_id != wanted.stable_id) {
            continue;
        }
        reuse.draws_served += (*record).raster_hits;
        if (!(*record).cached || !(*(*record).cached).raster) {
            continue;
        }
        const PartRaster& raster = *(*(*record).cached).raster;
        const PartRaster& storage = raster.sliced() ? *raster.slice_reference() : raster;
        held.append_or_throw({.kind = (*found).kind,
                              .part = (*record).part,
                              .extent = raster.extent(),
                              .states = (*record).states,
                              .control = (*record).control,
                              .storage = &storage,
                              .picture = storage.content_digest(),
                              .bytes = storage.held_bytes()});
    }
    reuse.parts = held.size();
    const stx::Vector<HeldRaster>::Write held_view = held.mutable_view();
    const std::span<HeldRaster> all = held_view.unchecked_span();
    std::sort(all.begin(), all.end(), &storage_less);
    const PartRaster* last = nullptr;
    for (const HeldRaster& each : all) {
        if (each.storage != last) {
            ++reuse.rasters;
            reuse.bytes += each.bytes;
        }
        last = each.storage;
    }

    std::sort(all.begin(), all.end(), &group_less);
    std::size_t start = 0U;
    while (start < all.size()) {
        std::size_t end = start + 1U;
        while (end < all.size() && group_key(all[end]) == group_key(all[start])) {
            ++end;
        }
        const SeparateRasters row = describe_group(all.subspan(start, end - start));
        if (row.controls > 1U && row.rasters > 1U) {
            reuse.separate.append_or_throw(row);
        }
        start = end;
    }
    const stx::Vector<SeparateRasters>::Write rows = reuse.separate.mutable_view();
    std::stable_sort(rows.begin(), rows.end(), &more_bytes);
    return reuse;
}

} // namespace gui_forms::gallery
