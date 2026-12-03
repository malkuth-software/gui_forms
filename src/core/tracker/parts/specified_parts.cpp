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
