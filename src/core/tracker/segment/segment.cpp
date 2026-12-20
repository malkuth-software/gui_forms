#include "gui_forms/tracker/segment/segment.hpp"

#include "../../failure/proven_calls.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace gui_forms::detail::tracker {
namespace {

// The capacity to reserve for `count` elements: at least double the
// current one, so a segment grown one slot at a time reallocates a
// logarithmic number of times (an exact reserve per slot copied the
// whole segment on every attach).
[[nodiscard]] std::size_t grown_capacity(std::size_t capacity, std::size_t count) noexcept {
    if (count <= capacity) {
        return capacity;
    }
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
        // Dirty::style too: a style mark without paint or layout (a
        // recorded media change) owes the settle its layout decision
        // (settle_style_layout), and a touch that reached no kind would
        // never be taken.
        const Dirty rest = dirty & (Dirty::hit_test | Dirty::semantics | Dirty::accessibility | Dirty::style);
        return rest != Dirty::none;
    }
    case DirtyKind::subtree: return false;
    case DirtyKind::states: return false;
    case DirtyKind::count: return false;
    }
    return false;
}

Slot Segment::assign(Record& record, std::uint64_t runtime_id) {
    if (!free_.empty()) {
        const std::uint32_t index = free_.back();
        // The map entry first: a failed insert leaves the segment as it was.
        runtime_indices_.insert_or_assign(runtime_id, index);
        free_.pop_back();
        records_[index] = &record;
        runtime_ids_[index] = runtime_id;
        ++live_;
        const Slot reused{index, generations_[index]};
        return reused;
    }
    // The last index stays unassigned's sentinel.
    if (records_.size() >= static_cast<std::size_t>(Slot::unassigned)) {
        throw std::length_error("GUI.Forms segment is full");
    }
    const std::uint32_t index = static_cast<std::uint32_t>(records_.size());
    const std::size_t count = records_.size() + 1U;
    // Reserve every bitset and vector before the segment grows, so a failed
    // allocation leaves the segment as it was.
    const std::size_t capacity = grown_capacity(records_.capacity(), count);
    for (DirtyBitset& bits : pending_) {
        bits.reserve(capacity);
    }
    for (DirtyBitset& bits : marks_) {
        bits.reserve(capacity);
    }
    for (DirtyBitset& bits : describe_index_) {
        bits.reserve(capacity);
    }
    present_index_.reserve(capacity);
    resolve_owed_.reserve(capacity);
    for (DirtyBitset& bits : shown_bits_) {
        bits.reserve(capacity);
    }
    describe_.reserve(capacity);
    present_.reserve(capacity);
    records_.reserve(capacity);
    generations_.reserve(capacity);
    runtime_ids_.reserve(capacity);
    responses_.reserve(capacity);
    touches_.reserve(capacity);
    free_.reserve(capacity);
    runtime_indices_.insert_or_assign(runtime_id, index);
    records_.push_back(&record);
    generations_.push_back(0U);
    runtime_ids_.push_back(runtime_id);
    responses_.push_back(ResizeAxes::none);
    touches_.push_back(PendingTouch{});
    describe_.push_back(DescribeState::current);
    present_.push_back(PresentRequest::none);
    ++live_;
    const Slot made{index, 0U};
    return made;
}

bool Segment::live(Slot slot) const noexcept {
    if (!slot.assigned() || slot.index >= records_.size()) {
        return false;
    }
    const bool current = records_[slot.index] != nullptr && generations_[slot.index] == slot.generation;
    return current;
}

void Segment::refresh_pending_kinds() noexcept {
    std::uint8_t kinds = 0U;
    for (std::size_t kind = 0U; kind < dirty_kind_count; ++kind) {
        if (pending_[kind].any()) {
            kinds = static_cast<std::uint8_t>(kinds | (1U << kind));
        }
    }
    pending_kinds_ = kinds;
}

namespace {

// The index bitset of a description state other than current.
[[nodiscard]] constexpr std::size_t describe_index_of(const DescribeState state) noexcept {
    switch (state) {
    case DescribeState::owed: return 0U;
    case DescribeState::deferred: return 1U;
    case DescribeState::next: return 2U;
    case DescribeState::current: return 3U;
    }
    return 3U;
}

} // namespace

void Segment::set_describe(const std::uint32_t index, const DescribeState state) noexcept {
    const DescribeState was = describe_[index];
    if (was == state) {
        return;
    }
    const std::size_t from = describe_index_of(was);
    if (from < describe_index_.size()) {
        describe_index_[from].reset(index);
    }
    const std::size_t to = describe_index_of(state);
    if (to < describe_index_.size()) {
        describe_index_[to].set(index);
    }
    describe_[index] = state;
}

void Segment::set_present(const std::uint32_t index, const PresentRequest request) noexcept {
    if (request == PresentRequest::none) {
        present_index_.reset(index);
    } else {
        present_index_.set(index);
    }
    present_[index] = request;
}

void Segment::release(Slot slot) noexcept {
    if (!live(slot)) {
        return;
    }
    for (DirtyBitset& bits : pending_) {
        bits.reset(slot.index);
    }
    refresh_pending_kinds();
    for (DirtyBitset& bits : marks_) {
        bits.reset(slot.index);
    }
    // No frame owes a released slot anything, and it is no one's to show.
    set_describe(slot.index, DescribeState::current);
    set_present(slot.index, PresentRequest::none);
    resolve_owed_.reset(slot.index);
    for (DirtyBitset& bits : shown_bits_) {
        bits.reset(slot.index);
    }
    // What the presenter kept goes with the slot (stage C, 2.7).
    presenter_objects_.erase(slot.index);
    const std::unordered_map<std::uint64_t, std::uint32_t>::const_iterator indexed =
        runtime_indices_.find(runtime_ids_[slot.index]);
    if (indexed != runtime_indices_.end() && (*indexed).second == slot.index) {
        runtime_indices_.erase(indexed);
    }
    records_[slot.index] = nullptr;
    runtime_ids_[slot.index] = 0U;
    responses_[slot.index] = ResizeAxes::none;
    touches_[slot.index] = PendingTouch{};
    --live_;
    // Retire an exhausted index. Wrapping would revive generation zero.
    if (generations_[slot.index] == std::numeric_limits<std::uint32_t>::max()) {
        return;
    }
    ++generations_[slot.index];
    // assign() reserved room for every index, so this does not allocate.
    push_within_capacity(free_, slot.index, "segment.release");
}

Record* Segment::record_at(Slot slot) const noexcept {
    if (!live(slot)) {
        return nullptr;
    }
    return records_[slot.index];
}

Record* Segment::record_with_runtime_id(std::uint64_t runtime_id) const noexcept {
    const std::unordered_map<std::uint64_t, std::uint32_t>::const_iterator found = runtime_indices_.find(runtime_id);
    if (found == runtime_indices_.end()) {
        return nullptr;
    }
    return records_[(*found).second];
}

std::uint64_t Segment::runtime_id_at(Slot slot) const noexcept {
    if (!live(slot)) {
        return 0U;
    }
    return runtime_ids_[slot.index];
}

Record* Segment::record_at_index(std::uint32_t index) const noexcept {
    if (index >= records_.size()) {
        return nullptr;
    }
    return records_[index];
}

void Segment::touch(Slot slot, Dirty dirty, PendingTouch owed) noexcept {
    if (!live(slot)) {
        return;
    }
    for (std::size_t kind = 0U; kind < dirty_kind_count; ++kind) {
        if (dirty_reaches(dirty, static_cast<DirtyKind>(kind))) {
            pending_[kind].set(slot.index);
            pending_kinds_ = static_cast<std::uint8_t>(pending_kinds_ | (1U << kind));
        }
    }
    if (owed.subtree != Dirty::none) {
        const std::size_t subtree = static_cast<std::size_t>(DirtyKind::subtree);
        pending_[subtree].set(slot.index);
        pending_kinds_ = static_cast<std::uint8_t>(pending_kinds_ | (1U << subtree));
    }
    if (owed.states) {
        const std::size_t states = static_cast<std::size_t>(DirtyKind::states);
        pending_[states].set(slot.index);
        pending_kinds_ = static_cast<std::uint8_t>(pending_kinds_ | (1U << states));
    }
    PendingTouch& pending_touch = touches_[slot.index];
    if (owed.subtree != Dirty::none) {
        if (pending_touch.subtree == Dirty::none) {
            pending_touch.subtree_states_only = owed.subtree_states_only;
        } else if (pending_touch.subtree_states_only == StateOnlyMark::none ||
                   owed.subtree_states_only == StateOnlyMark::none) {
            pending_touch.subtree_states_only = StateOnlyMark::none;
        } else if (owed.subtree_states_only == StateOnlyMark::enablement) {
            pending_touch.subtree_states_only = StateOnlyMark::enablement;
        }
    }
    pending_touch.subtree |= owed.subtree;
    pending_touch.states = pending_touch.states || owed.states;
    pending_touch.requested |= owed.requested;
    pending_touch.marks_layout_ancestors = pending_touch.marks_layout_ancestors || owed.marks_layout_ancestors;
    pending_touch.damages_bounds = pending_touch.damages_bounds || owed.damages_bounds;
}

PendingTouch Segment::take_touch(std::uint32_t index) noexcept {
    if (index >= records_.size() || records_[index] == nullptr) {
        return PendingTouch{};
    }
    const PendingTouch taken = touches_[index];
    touches_[index] = PendingTouch{};
    return taken;
}

PendingTouch Segment::pending_touch(Slot slot) const noexcept {
    if (!live(slot)) {
        return PendingTouch{};
    }
    return touches_[slot.index];
}

void Segment::forget(Slot slot) noexcept {
    if (!live(slot)) {
        return;
    }
    for (DirtyBitset& bits : pending_) {
        bits.reset(slot.index);
    }
    refresh_pending_kinds();
    touches_[slot.index] = PendingTouch{};
}

bool Segment::any_pending() const noexcept {
    const bool any = pending_kinds_ != 0U;
    return any;
}

bool Segment::pending(DirtyKind kind) const noexcept {
    const bool any = (pending_kinds_ & (1U << static_cast<std::size_t>(kind))) != 0U;
    return any;
}

bool Segment::pending(Slot slot, DirtyKind kind) const noexcept {
    if (!live(slot)) {
        return false;
    }
    const bool set_bit = pending_[static_cast<std::size_t>(kind)].test(slot.index);
    return set_bit;
}

std::size_t Segment::take(DirtyKind kind, std::vector<std::uint32_t>& indices) {
    const std::size_t appended = pending_[static_cast<std::size_t>(kind)].take(indices);
    // take empties the kind's bitset.
    pending_kinds_ = static_cast<std::uint8_t>(pending_kinds_ & ~(1U << static_cast<std::size_t>(kind)));
    return appended;
}

std::size_t Segment::take(DirtyKind kind, stxlib::detail::BatchList<std::uint32_t>& indices) {
    const std::size_t appended = pending_[static_cast<std::size_t>(kind)].take(indices);
    pending_kinds_ = static_cast<std::uint8_t>(pending_kinds_ & ~(1U << static_cast<std::size_t>(kind)));
    return appended;
}

void Segment::set_mark(Slot slot, SlotMark mark) noexcept {
    if (!live(slot)) {
        return;
    }
    marks_[static_cast<std::size_t>(mark)].set(slot.index);
}

void Segment::reset_mark(Slot slot, SlotMark mark) noexcept {
    if (!live(slot)) {
        return;
    }
    marks_[static_cast<std::size_t>(mark)].reset(slot.index);
}

bool Segment::marked(Slot slot, SlotMark mark) const noexcept {
    if (!live(slot)) {
        return false;
    }
    const bool set_bit = marks_[static_cast<std::size_t>(mark)].test(slot.index);
    return set_bit;
}

void Segment::clear_marks(SlotMark mark) noexcept {
    marks_[static_cast<std::size_t>(mark)].clear();
}

void Segment::owe_description(Slot slot, const DescribeTiming timing) noexcept {
    if (!live(slot)) {
        return;
    }
    if (timing == DescribeTiming::this_frame) {
        set_describe(slot.index, DescribeState::owed);
        return;
    }
    // Owed this frame already: described after the mark, nothing more.
    if (describe_[slot.index] != DescribeState::owed) {
        set_describe(slot.index, DescribeState::next);
    }
}

void Segment::defer_description(Slot slot) noexcept {
    if (!live(slot)) {
        return;
    }
    set_describe(slot.index, DescribeState::deferred);
}

bool Segment::reveal_description(Slot slot, const DescribeTiming timing) noexcept {
    if (!live(slot) || describe_[slot.index] != DescribeState::deferred) {
        return false;
    }
    set_describe(slot.index, DescribeState::current);
    owe_description(slot, timing);
    return true;
}

void Segment::description_made(Slot slot) noexcept {
    if (!live(slot)) {
        return;
    }
    const DescribeState state = describe_[slot.index];
    if (state == DescribeState::owed || state == DescribeState::deferred) {
        set_describe(slot.index, DescribeState::current);
    }
}

DescribeState Segment::describe_state(Slot slot) const noexcept {
    if (!live(slot)) {
        return DescribeState::current;
    }
    return describe_[slot.index];
}

bool Segment::descriptions_pending(const DescribeState state) const noexcept {
    const std::size_t at = describe_index_of(state);
    const bool any = at < describe_index_.size() && describe_index_[at].any();
    return any;
}

std::size_t Segment::take_descriptions(const DescribeState state, std::vector<std::uint32_t>& indices) {
    const std::size_t at = describe_index_of(state);
    if (at >= describe_index_.size()) {
        return 0U;
    }
    const std::size_t first = indices.size();
    const std::size_t appended = describe_index_[at].take(indices);
    // The index is clear now; the values follow it.
    for (std::size_t position = first; position < indices.size(); ++position) {
        describe_[indices[position]] = DescribeState::current;
    }
    return appended;
}

void Segment::owe_presentation(Slot slot, const PresentRequest request) noexcept {
    if (!live(slot) || request == PresentRequest::none) {
        return;
    }
    const PresentRequest held = present_[slot.index];
    set_present(slot.index, static_cast<std::uint8_t>(request) > static_cast<std::uint8_t>(held) ? request : held);
}

void Segment::drop_presentation(Slot slot) noexcept {
    if (!live(slot)) {
        return;
    }
    set_present(slot.index, PresentRequest::none);
}

PresentRequest Segment::presentation(Slot slot) const noexcept {
    if (!live(slot)) {
        return PresentRequest::none;
    }
    return present_[slot.index];
}

bool Segment::presentations_pending() const noexcept { return present_index_.any(); }

std::size_t Segment::take_presentations(std::vector<std::uint32_t>& indices, std::vector<PresentRequest>& kinds) {
    const std::size_t first = indices.size();
    kinds.resize(first);
    kinds.reserve(first + present_index_.count());
    const std::size_t appended = present_index_.take(indices);
    for (std::size_t position = first; position < indices.size(); ++position) {
        kinds.push_back(present_[indices[position]]);
        present_[indices[position]] = PresentRequest::none;
    }
    return appended;
}

void Segment::owe_resolve(Slot slot) noexcept {
    if (!live(slot)) {
        return;
    }
    resolve_owed_.set(slot.index);
}

bool Segment::resolve_owed(Slot slot) const noexcept {
    const bool owed = live(slot) && resolve_owed_.test(slot.index);
    return owed;
}

bool Segment::resolves_pending() const noexcept { return resolve_owed_.any(); }

std::size_t Segment::take_resolves(std::vector<std::uint32_t>& indices) {
    const std::size_t appended = resolve_owed_.take(indices);
    return appended;
}

void Segment::set_shown_bit(Slot slot, ShownBit bit, const bool value) noexcept {
    if (!live(slot)) {
        return;
    }
    DirtyBitset& bits = shown_bits_[static_cast<std::size_t>(bit)];
    if (value) {
        bits.set(slot.index);
    } else {
        bits.reset(slot.index);
    }
}

bool Segment::shown_bit(Slot slot, ShownBit bit) const noexcept {
    if (!live(slot)) {
        return false;
    }
    const bool set_bit = shown_bits_[static_cast<std::size_t>(bit)].test(slot.index);
    return set_bit;
}

void* Segment::presenter_object(Slot slot) const noexcept {
    if (!live(slot)) {
        return nullptr;
    }
    const std::unordered_map<std::uint32_t, SlotObject>::const_iterator found = presenter_objects_.find(slot.index);
    if (found == presenter_objects_.end()) {
        return nullptr;
    }
    return (*found).second.get();
}

void Segment::adopt_presenter_object(Slot slot, SlotObject object) {
    if (!live(slot)) {
        return;
    }
    presenter_objects_.insert_or_assign(slot.index, std::move(object));
}

ResizeAxes Segment::resize_response(Slot slot) const noexcept {
    if (!live(slot)) {
        return ResizeAxes::none;
    }
    return responses_[slot.index];
}

void Segment::set_resize_response(Slot slot, ResizeAxes axes) noexcept {
    if (!live(slot)) {
        return;
    }
    responses_[slot.index] = axes;
}

} // namespace gui_forms::detail::tracker
