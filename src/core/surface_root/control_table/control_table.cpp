#include "gui_forms/surface_root/control_table/control_table.hpp"

#include "gui_forms/control/control/control.hpp"
#include "../../failure/proven_calls.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace gui_forms::detail {
namespace {

constexpr std::size_t word_bits = 64U;

// The words needed for `count` bits.
[[nodiscard]] std::size_t words_for(std::size_t count) noexcept {
    const std::size_t words = (count + word_bits - 1U) / word_bits;
    return words;
}

// The capacity to reserve for `count` elements: at least double the
// current one, so a table grown one slot at a time reallocates a
// logarithmic number of times (an exact reserve per slot copied the
// whole table on every attach).
[[nodiscard]] std::size_t grown_capacity(std::size_t capacity, std::size_t count) noexcept {
    if (count <= capacity) return capacity;
    const std::size_t doubled = capacity > std::numeric_limits<std::size_t>::max() / 2U ? count : capacity * 2U;
    const std::size_t result = doubled > count ? doubled : count;
    return result;
}

} // namespace

bool dirty_reaches(Dirty dirty, DirtyKind kind) noexcept {
    switch (kind) {
    case DirtyKind::layout: return has_dirty(dirty, Dirty::measure) || has_dirty(dirty, Dirty::arrange);
    case DirtyKind::paint: return has_dirty(dirty, Dirty::paint);
    case DirtyKind::other: {
        const Dirty rest = dirty & (Dirty::hit_test | Dirty::semantics | Dirty::accessibility);
        return rest != Dirty::none;
    }
    case DirtyKind::subtree: return false;
    case DirtyKind::count: return false;
    }
    return false;
}

void DirtyBitset::reserve(std::size_t capacity) {
    const std::size_t words = words_for(capacity);
    if (words <= words_.size()) return;
    words_.resize(words, 0U);
    summary_.resize(words_for(words), 0U);
}

void DirtyBitset::set(std::uint32_t index) noexcept {
    const std::size_t word = index / word_bits;
    words_[word] |= std::uint64_t{1} << (index % word_bits);
    summary_[word / word_bits] |= std::uint64_t{1} << (word % word_bits);
}

void DirtyBitset::reset(std::uint32_t index) noexcept {
    const std::size_t word = index / word_bits;
    words_[word] &= ~(std::uint64_t{1} << (index % word_bits));
    if (words_[word] == 0U) summary_[word / word_bits] &= ~(std::uint64_t{1} << (word % word_bits));
}

bool DirtyBitset::test(std::uint32_t index) const noexcept {
    const std::size_t word = index / word_bits;
    if (word >= words_.size()) return false;
    const bool set_bit = (words_[word] >> (index % word_bits) & 1U) != 0U;
    return set_bit;
}

bool DirtyBitset::any() const noexcept {
    for (const std::uint64_t summary : summary_) {
        if (summary != 0U) return true;
    }
    return false;
}

std::size_t DirtyBitset::take(std::vector<std::uint32_t>& indices) {
    std::size_t appended = 0U;
    for (std::size_t group = 0U; group < summary_.size(); ++group) {
        std::uint64_t summary = summary_[group];
        while (summary != 0U) {
            const std::size_t word = group * word_bits + static_cast<std::size_t>(std::countr_zero(summary));
            summary &= summary - 1U;
            std::uint64_t bits = words_[word];
            while (bits != 0U) {
                const std::size_t bit = static_cast<std::size_t>(std::countr_zero(bits));
                bits &= bits - 1U;
                indices.push_back(static_cast<std::uint32_t>(word * word_bits + bit));
                ++appended;
            }
            words_[word] = 0U;
        }
        summary_[group] = 0U;
    }
    return appended;
}

void DirtyBitset::clear() noexcept {
    for (std::size_t group = 0U; group < summary_.size(); ++group) {
        std::uint64_t summary = summary_[group];
        while (summary != 0U) {
            const std::size_t word = group * word_bits + static_cast<std::size_t>(std::countr_zero(summary));
            summary &= summary - 1U;
            words_[word] = 0U;
        }
        summary_[group] = 0U;
    }
}

ControlSlot ControlTable::assign(Control& control) {
    if (!free_.empty()) {
        const std::uint32_t index = free_.back();
        // The map entry first: a failed insert leaves the table as it was.
        runtime_indices_.insert_or_assign(control.runtime_id().value, index);
        free_.pop_back();
        controls_[index] = &control;
        ++live_;
        const ControlSlot reused{index, generations_[index]};
        return reused;
    }
    // The last index stays unassigned's sentinel.
    if (controls_.size() >= static_cast<std::size_t>(ControlSlot::unassigned)) {
        throw std::length_error("GUI.Forms control table is full");
    }
    const std::uint32_t index = static_cast<std::uint32_t>(controls_.size());
    const std::size_t count = controls_.size() + 1U;
    // Reserve every bitset before the table grows, so a failed allocation
    // leaves the table as it was.
    const std::size_t capacity = grown_capacity(controls_.capacity(), count);
    for (DirtyBitset& bits : pending_) bits.reserve(capacity);
    controls_.reserve(capacity);
    generations_.reserve(capacity);
    responses_.reserve(capacity);
    touches_.reserve(capacity);
    free_.reserve(capacity);
    runtime_indices_.insert_or_assign(control.runtime_id().value, index);
    controls_.push_back(&control);
    generations_.push_back(0U);
    responses_.push_back(ResizeAxes::none);
    touches_.push_back(PendingTouch{});
    ++live_;
    const ControlSlot made{index, 0U};
    return made;
}

bool ControlTable::live(ControlSlot slot) const noexcept {
    if (!slot.assigned() || slot.index >= controls_.size()) return false;
    const bool current = controls_[slot.index] != nullptr && generations_[slot.index] == slot.generation;
    return current;
}

void ControlTable::release(ControlSlot slot) noexcept {
    if (!live(slot)) return;
    for (DirtyBitset& bits : pending_) bits.reset(slot.index);
    const std::unordered_map<std::uint64_t, std::uint32_t>::const_iterator indexed =
        runtime_indices_.find((*controls_[slot.index]).runtime_id().value);
    if (indexed != runtime_indices_.end() && (*indexed).second == slot.index) runtime_indices_.erase(indexed);
    controls_[slot.index] = nullptr;
    responses_[slot.index] = ResizeAxes::none;
    touches_[slot.index] = PendingTouch{};
    // A generation that wraps reuses an old one only after 2^32 reuses of
    // this one index.
    ++generations_[slot.index];
    --live_;
    // assign() reserved room for every index, so this does not allocate.
    push_within_capacity(free_, slot.index, "control_table.release");
}

Control* ControlTable::control_at(ControlSlot slot) const noexcept {
    if (!live(slot)) return nullptr;
    return controls_[slot.index];
}

Control* ControlTable::control_with_runtime_id(std::uint64_t runtime_id) const noexcept {
    const std::unordered_map<std::uint64_t, std::uint32_t>::const_iterator found = runtime_indices_.find(runtime_id);
    if (found == runtime_indices_.end()) return nullptr;
    return controls_[(*found).second];
}

Control* ControlTable::control_at_index(std::uint32_t index) const noexcept {
    if (index >= controls_.size()) return nullptr;
    return controls_[index];
}

void ControlTable::touch(ControlSlot slot, Dirty dirty, PendingTouch owed) noexcept {
    if (!live(slot)) return;
    for (std::size_t kind = 0U; kind < dirty_kind_count; ++kind) {
        if (dirty_reaches(dirty, static_cast<DirtyKind>(kind))) pending_[kind].set(slot.index);
    }
    if (owed.subtree != Dirty::none) pending_[static_cast<std::size_t>(DirtyKind::subtree)].set(slot.index);
    PendingTouch& pending_touch = touches_[slot.index];
    pending_touch.subtree |= owed.subtree;
    pending_touch.requested |= owed.requested;
    pending_touch.marks_layout_ancestors = pending_touch.marks_layout_ancestors || owed.marks_layout_ancestors;
    pending_touch.damages_bounds = pending_touch.damages_bounds || owed.damages_bounds;
}

PendingTouch ControlTable::take_touch(std::uint32_t index) noexcept {
    if (index >= controls_.size() || controls_[index] == nullptr) return PendingTouch{};
    const PendingTouch taken = touches_[index];
    touches_[index] = PendingTouch{};
    return taken;
}

PendingTouch ControlTable::pending_touch(ControlSlot slot) const noexcept {
    if (!live(slot)) return PendingTouch{};
    return touches_[slot.index];
}

void ControlTable::forget(ControlSlot slot) noexcept {
    if (!live(slot)) return;
    for (DirtyBitset& bits : pending_) bits.reset(slot.index);
    touches_[slot.index] = PendingTouch{};
}

bool ControlTable::any_pending() const noexcept {
    for (const DirtyBitset& bits : pending_) {
        if (bits.any()) return true;
    }
    return false;
}

bool ControlTable::pending(DirtyKind kind) const noexcept {
    const bool any = pending_[static_cast<std::size_t>(kind)].any();
    return any;
}

bool ControlTable::pending(ControlSlot slot, DirtyKind kind) const noexcept {
    if (!live(slot)) return false;
    const bool set_bit = pending_[static_cast<std::size_t>(kind)].test(slot.index);
    return set_bit;
}

std::size_t ControlTable::take(DirtyKind kind, std::vector<std::uint32_t>& indices) {
    const std::size_t appended = pending_[static_cast<std::size_t>(kind)].take(indices);
    return appended;
}

ResizeAxes ControlTable::resize_response(ControlSlot slot) const noexcept {
    if (!live(slot)) return ResizeAxes::none;
    return responses_[slot.index];
}

void ControlTable::set_resize_response(ControlSlot slot, ResizeAxes axes) noexcept {
    if (!live(slot)) return;
    responses_[slot.index] = axes;
}

} // namespace gui_forms::detail
