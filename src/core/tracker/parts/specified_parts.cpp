#include "specified_parts.hpp"

#include <cstddef>
#include <memory>
#include <utility>
#include <string_view>

namespace gui_forms::detail::tracker {
namespace {

void destroy_specified_parts(void* object) noexcept {
    SpecifiedParts* const parts = static_cast<SpecifiedParts*>(object);
    delete parts;
}

} // namespace

void SpecifiedParts::begin() noexcept {
    entries_.clear();
    arena_.clear();
    commands_.clear();
    part_count_ = 0U;
    painted_at_once_ = false;
    deferred_materials_ = false;
    specified_ = false;
}

void SpecifiedParts::forget() noexcept {
    begin();
    drop_variants();
}

ArenaText SpecifiedParts::copy_text(std::string_view text) {
    ArenaText copied{};
    copied.offset = arena_.size();
    copied.length = text.size();
    arena_.insert(arena_.end(), text.begin(), text.end());
    return copied;
}

std::string_view SpecifiedParts::arena_view(ArenaText text) const noexcept {
    if (text.length == 0U) return std::string_view{};
    const std::string_view view{arena_.data() + text.offset, text.length};
    return view;
}

bool SpecifiedParts::append_part(const PartPaint& part, Slot subject, std::size_t command_index) {
    if (entries_.size() >= maximum_entries) {
        painted_at_once_ = true;
        return false;
    }
    SpecifiedEntry entry{};
    entry.kind = SpecifiedKind::part;
    entry.command_index = command_index;
    entry.part = part;
    entry.subject = subject;
    // The borrowed views become arena runs; the copy's views are cleared so
    // that nothing in the block points at the routine's memory.
    const std::string_view text = part.text;
    entry.text = copy_text(text);
    entry.part.text = BorrowedText{};
    entry.control_type = copy_text(part.control_type);
    entry.part.control_type = std::string_view{};
    if (part.key.present()) {
        const PartKey& key = *part.key.value();
        entry.key_part = copy_text(key.part);
        entry.key_item = copy_text(key.item);
        PartKey cleared = key;
        cleared.part = std::string_view{};
        cleared.item = std::string_view{};
        entry.part.key.set(cleared);
    }
    if (part.generator != nullptr) {
        entry.has_generator = true;
        entry.generator = *part.generator;
        entry.part.generator = nullptr;
    }
    entries_.push_back(std::move(entry));
    ++part_count_;
    return true;
}

bool SpecifiedParts::append_cover(Rect rect, std::size_t command_index) {
    if (entries_.size() >= maximum_entries) {
        painted_at_once_ = true;
        return false;
    }
    SpecifiedEntry entry{};
    entry.kind = SpecifiedKind::cover;
    entry.command_index = command_index;
    entry.part.bounds = rect;
    entries_.push_back(std::move(entry));
    return true;
}

PartPaint SpecifiedParts::part_at(std::size_t index) const {
    const SpecifiedEntry& entry = entries_[index];
    PartPaint part = entry.part;
    // Lent from the arena (in the checked build, stamped by the presenter's
    // paint scope): valid until the next begin.
    part.text = lend_paint_text(arena_view(entry.text));
    part.control_type = arena_view(entry.control_type);
    if (part.key.present()) {
        PartKey key = *part.key.value();
        key.part = arena_view(entry.key_part);
        key.item = arena_view(entry.key_item);
        part.key.set(key);
    }
    if (entry.has_generator) part.generator = &entry.generator;
    return part;
}

void SpecifiedParts::set_written_under(const std::uint8_t framework_key, const AnatomyStateSet states) noexcept {
    framework_key_ = framework_key;
    written_states_ = states;
}

void SpecifiedParts::swap_contents(SpecifiedParts& other) noexcept {
    entries_.swap(other.entries_);
    arena_.swap(other.arena_);
    commands_.swap(other.commands_);
    std::swap(part_count_, other.part_count_);
    std::swap(painted_at_once_, other.painted_at_once_);
    std::swap(deferred_materials_, other.deferred_materials_);
    std::swap(specified_, other.specified_);
    std::swap(framework_key_, other.framework_key_);
    std::swap(written_states_, other.written_states_);
}

std::size_t SpecifiedParts::find_variant(const std::uint8_t framework_key, const AnatomyStateSet states) const noexcept {
    for (std::size_t index = 0U; index < maximum_variants; ++index) {
        const RememberedVariant& held = variants_[index];
        if (!held.held) continue;
        const SpecifiedParts& parts = *held.parts;
        if (parts.framework_key_ == framework_key && parts.written_states_ == states) return index;
    }
    return maximum_variants;
}

void SpecifiedParts::make_variant_current(const std::size_t index) noexcept {
    if (index >= maximum_variants || !variants_[index].held) return;
    RememberedVariant& chosen = variants_[index];
    swap_contents(*chosen.parts);
    ++variant_clock_;
    chosen.recency = variant_clock_;
}

void SpecifiedParts::remember_current(const std::size_t spared) {
    if (!specified_) return;
    std::size_t target = find_variant(framework_key_, written_states_);
    if (target == spared) target = maximum_variants;
    for (std::size_t index = 0U; target == maximum_variants && index < maximum_variants; ++index) {
        if (!variants_[index].held && index != spared) target = index;
    }
    std::uint64_t oldest = ~std::uint64_t{0};
    for (std::size_t index = 0U; target == maximum_variants && index < maximum_variants; ++index) {
        if (index != spared && variants_[index].recency < oldest) {
            oldest = variants_[index].recency;
            target = index;
        }
    }
    if (target == maximum_variants) return;
    RememberedVariant& slot = variants_[target];
    if (!slot.parts) slot.parts = std::make_unique<SpecifiedParts>();
    (*slot.parts).begin();
    swap_contents(*slot.parts);
    slot.held = true;
    ++variant_clock_;
    slot.recency = variant_clock_;
    begin();
}

void SpecifiedParts::drop_variants() noexcept {
    for (RememberedVariant& held : variants_) {
        held.held = false;
        if (held.parts) (*held.parts).begin();
    }
}

const SpecifiedParts* SpecifiedParts::variant(const std::size_t index) const noexcept {
    if (index >= maximum_variants || !variants_[index].held) return nullptr;
    return variants_[index].parts.get();
}

namespace {

bool same_command(const DisplayCommand& left, const DisplayCommand& right) noexcept {
    const bool same = left.operation == right.operation && left.first == right.first &&
                      left.second == right.second && left.rect == right.rect && left.color == right.color &&
                      left.image == right.image && left.scalar == right.scalar &&
                      left.secondary_scalar == right.secondary_scalar && left.tertiary_scalar == right.tertiary_scalar &&
                      left.text == right.text && left.text_degrees == right.text_degrees &&
                      left.text_orientation == right.text_orientation && left.part_raster == right.part_raster &&
                      left.live_surface == right.live_surface;
    return same;
}

} // namespace

bool SpecifiedParts::same_specification(const SpecifiedParts& other) const noexcept {
    if (entries_.size() != other.entries_.size() || commands_.size() != other.commands_.size()) return false;
    for (std::size_t index = 0U; index < commands_.size(); ++index) {
        if (!same_command(commands_[index], other.commands_[index])) return false;
    }
    for (std::size_t index = 0U; index < entries_.size(); ++index) {
        const SpecifiedEntry& left = entries_[index];
        const SpecifiedEntry& right = other.entries_[index];
        if (left.kind != right.kind || left.command_index != right.command_index ||
            !(left.subject == right.subject)) {
            return false;
        }
        const PartPaint& a = left.part;
        const PartPaint& b = right.part;
        const bool same_fields = a.role == b.role && a.bounds == b.bounds && a.states == b.states &&
                                 a.family == b.family && a.mark == b.mark && a.image == b.image &&
                                 a.alignment == b.alignment && a.tone == b.tone && a.frame == b.frame &&
                                 a.text_angle == b.text_angle && a.raster == b.raster &&
                                 a.live_surface == b.live_surface;
        if (!same_fields) return false;
        if (arena_view(left.text) != other.arena_view(right.text)) return false;
        if (arena_view(left.key_part) != other.arena_view(right.key_part)) return false;
        if (arena_view(left.key_item) != other.arena_view(right.key_item)) return false;
    }
    return true;
}

SpecifiedParts* specified_parts_of(const Record& record) noexcept {
    void* const held = parts_slot(record).get();
    SpecifiedParts* const parts = static_cast<SpecifiedParts*>(held);
    return parts;
}

SpecifiedParts& ensure_specified_parts(const Record& record) {
    SpecifiedParts* const held = specified_parts_of(record);
    if (held != nullptr) return *held;
    std::unique_ptr<SpecifiedParts> made = std::make_unique<SpecifiedParts>();
    SpecifiedParts& parts = *made;
    parts_slot(record).adopt(made.release(), &destroy_specified_parts);
    return parts;
}

} // namespace gui_forms::detail::tracker
