#pragma once

#include "gui_forms/drawing/image_attributes/image_attributes.hpp"
#include <stxlib/vector.hpp>
#include <bit>
#include <cstdint>
#include <span>

namespace gui_drawing::detail {

// One immutable remap table for the duration of a bitmap operation.
// Larger palettes use one allocation, with the heads followed by next
// links. The original order and first-match rule are preserved. For a
// short palette or a tiny image the direct walk needs no scratch.
class RemapLookup final {
    using Entry = ImageAttributesSnapshot::ColorRemap;
public:
    explicit RemapLookup(std::span<const Entry> entries, std::size_t pixels) noexcept : entries_(entries) {
        if (entries.size() < 16U || entries.size() > 4096U || pixels < entries.size()) { return; }
        const std::size_t buckets = std::bit_ceil(2U * entries.size());
        if (links_.resize(buckets + entries.size()).failed()) { return; }
        mask_ = buckets - 1U;
        std::uint16_t* const heads = links_.mutable_view().data();
        for (std::size_t i = entries.size(); i != 0U; --i) {
            const std::size_t key = bucket(entries[i - 1U].old_color.argb());
            heads[buckets + i - 1U] = heads[key];
            heads[key] = static_cast<std::uint16_t>(i);
        }
    }

    [[nodiscard]] const Color* find(Color input) const& noexcept {
        const std::uint32_t argb = input.argb();
        if (mask_ != 0U) {
            const std::uint16_t* const heads = links_.view().data();
            for (std::size_t link = heads[bucket(argb)]; link != 0; link = heads[mask_ + link]) {
                const Entry& entry = entries_[link - 1U];
                if (entry.old_color.argb() == argb) { return &entry.new_color; }
            }
            return nullptr;
        }
        for (const Entry& entry : entries_) {
            if (entry.old_color.argb() == argb) { return &entry.new_color; }
        }
        return nullptr;
    }
    const Color* find(Color) const&& = delete;

    [[nodiscard]] Color apply(Color input) const noexcept {
        const Color* const replacement = find(input);
        return replacement != nullptr ? *replacement : input;
    }

private:
    [[nodiscard]] std::size_t bucket(std::uint32_t argb) const noexcept {
        // A widened product mixes all four channels without overflow.
        const std::uint64_t product = static_cast<std::uint64_t>(argb) * 0x9e3779b9U;
        return (product >> 19U) & mask_;
    }
    std::span<const Entry> entries_;
    stxlib::Vector<std::uint16_t> links_{};
    std::size_t mask_{};
};

} // namespace gui_drawing::detail
