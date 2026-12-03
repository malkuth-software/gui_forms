#include "gui_forms/tracker/segment/segment.hpp"

#include "gui_forms/control/control/control.hpp"
#include "../../failure/proven_calls.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace gui_forms::detail::tracker {
namespace {

// The capacity to reserve for `count` elements: at least double the
// current one, so a segment grown one slot at a time reallocates a
// logarithmic number of times (an exact reserve per slot copied the
// whole segment on every attach).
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

Slot Segment::assign(Control& control) {
    if (!free_.empty()) {
        const std::uint32_t index = free_.back();
        // The map entry first: a failed insert leaves the segment as it was.
        runtime_indices_.insert_or_assign(control.runtime_id().value, index);
        free_.pop_back();
        controls_[index] = &control;
        ++live_;
        const Slot reused{index, generations_[index]};
        return reused;
    }
    // The last index stays unassigned's sentinel.
    if (controls_.size() >= static_cast<std::size_t>(Slot::unassigned)) {
        throw std::length_error("GUI.Forms segment is full");
    }
    const std::uint32_t index = static_cast<std::uint32_t>(controls_.size());
    const std::size_t count = controls_.size() + 1U;
    // Reserve every bitset before the segment grows, so a failed allocation
    // leaves the segment as it was.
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
    const Slot made{index, 0U};
    return made;
}

bool Segment::live(Slot slot) const noexcept {
    if (!slot.assigned() || slot.index >= controls_.size()) return false;
    const bool current = controls_[slot.index] != nullptr && generations_[slot.index] == slot.generation;
    return current;
}

void Segment::release(Slot slot) noexcept {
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
    push_within_capacity(free_, slot.index, "segment.release");
}

Control* Segment::control_at(Slot slot) const noexcept {
    if (!live(slot)) return nullptr;
    return controls_[slot.index];
}

Control* Segment::control_with_runtime_id(std::uint64_t runtime_id) const noexcept {
    const std::unordered_map<std::uint64_t, std::uint32_t>::const_iterator found = runtime_indices_.find(runtime_id);
    if (found == runtime_indices_.end()) return nullptr;
    return controls_[(*found).second];
}

Control* Segment::control_at_index(std::uint32_t index) const noexcept {
    if (index >= controls_.size()) return nullptr;
    return controls_[index];
}

void Segment::touch(Slot slot, Dirty dirty, PendingTouch owed) noexcept {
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

PendingTouch Segment::take_touch(std::uint32_t index) noexcept {
    if (index >= controls_.size() || controls_[index] == nullptr) return PendingTouch{};
    const PendingTouch taken = touches_[index];
    touches_[index] = PendingTouch{};
    return taken;
}

PendingTouch Segment::pending_touch(Slot slot) const noexcept {
    if (!live(slot)) return PendingTouch{};
    return touches_[slot.index];
}

void Segment::forget(Slot slot) noexcept {
    if (!live(slot)) return;
    for (DirtyBitset& bits : pending_) bits.reset(slot.index);
    touches_[slot.index] = PendingTouch{};
}

bool Segment::any_pending() const noexcept {
    for (const DirtyBitset& bits : pending_) {
        if (bits.any()) return true;
    }
    return false;
}

bool Segment::pending(DirtyKind kind) const noexcept {
    const bool any = pending_[static_cast<std::size_t>(kind)].any();
    return any;
}

bool Segment::pending(Slot slot, DirtyKind kind) const noexcept {
    if (!live(slot)) return false;
    const bool set_bit = pending_[static_cast<std::size_t>(kind)].test(slot.index);
    return set_bit;
}

std::size_t Segment::take(DirtyKind kind, std::vector<std::uint32_t>& indices) {
    const std::size_t appended = pending_[static_cast<std::size_t>(kind)].take(indices);
    return appended;
}

ResizeAxes Segment::resize_response(Slot slot) const noexcept {
    if (!live(slot)) return ResizeAxes::none;
    return responses_[slot.index];
}

void Segment::set_resize_response(Slot slot, ResizeAxes axes) noexcept {
    if (!live(slot)) return;
    responses_[slot.index] = axes;
}

} // namespace gui_forms::detail::tracker
