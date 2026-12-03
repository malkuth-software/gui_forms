#include "style_rows.hpp"

#include "../../../platform/stxlib_bridge.hpp"

#include <stxlib/result.hpp>
#include <stxlib/text_view.hpp>

#include <bit>
#include <cstring>

namespace gui_forms::detail {

namespace {

// A name's symbol and a part's role and surface share one word of an
// entry's key: the symbol below this bit, the role and surface above.
constexpr std::uint32_t symbol_bits = 20U;
constexpr std::uint32_t symbol_limit = std::uint32_t{1} << symbol_bits;
// A row's key holds this many tested states.
constexpr std::uint32_t row_state_bits = 16U;

// The bits of `value` under `mask`, packed to the low end in the mask's
// order.
[[nodiscard]] std::uint32_t packed_under(std::uint64_t value, std::uint64_t mask, std::uint32_t& place) noexcept {
    std::uint32_t packed = 0U;
    while (mask != 0U) {
        const std::uint64_t lowest = mask & (~mask + 1U);
        if ((value & lowest) != 0U) packed = packed | (std::uint32_t{1} << place);
        place = place + 1U;
        mask = mask ^ lowest;
    }
    return packed;
}

} // namespace

std::uint32_t StyleRows::symbol(const std::string_view name) noexcept {
    if (name.empty()) return first_key;
    // The same text at the same address is the usual ask: a part's name is
    // a literal. The bytes are compared all the same, since an address
    // may hold another name later.
    const std::uintptr_t address = std::bit_cast<std::uintptr_t>(name.data());
    const std::size_t slot = ((address >> 3U) ^ (name.size() * 0x9E3779B1U)) % seen_.size();
    SeenName& seen = seen_[slot];
    if (seen.data == name.data() && seen.size == name.size() && seen.symbol != no_key) {
        const stxlib::TextView kept = symbols_.key_at(seen.symbol - 2U);
        if (kept.count() == name.size() && std::memcmp(kept.data(), name.data(), name.size()) == 0) return seen.symbol;
    }
    const stxlib::OperationResult<stxlib::TextView> text = platform::validated_text(name);
    if (!text.succeeded()) return no_key;
    const stxlib::HashInserted put = symbols_.insert(*text.value());
    if (put.outcome == stxlib::HashInsertion::refused) return no_key;
    // Symbols start at 2: 0 is no key and 1 the empty name. One past the
    // limit cannot share an entry's word, and is no key.
    if (put.slot >= symbol_limit - 2U) return no_key;
    const std::uint32_t made = put.slot + 2U;
    seen.data = name.data();
    seen.size = name.size();
    seen.symbol = made;
    return made;
}

std::uint32_t StyleRows::step(const std::uint32_t from, const std::uint32_t word) noexcept {
    if (from == no_key) return no_key;
    const std::uint64_t key = (std::uint64_t{from} << 32U) | word;
    const stxlib::HashInserted put = chain_.insert(key);
    if (put.outcome == stxlib::HashInsertion::refused) return no_key;
    // Numbers start at 2, as symbols do; the last slots are left unused so
    // that the sum cannot wrap.
    if (put.slot >= 0xFFFF'FFF0U) return no_key;
    return put.slot + 2U;
}

std::uint32_t StyleRows::step_wide(const std::uint32_t from, const std::uint64_t word) noexcept {
    const std::uint32_t low = step(from, static_cast<std::uint32_t>(word & 0xFFFF'FFFFU));
    return step(low, static_cast<std::uint32_t>(word >> 32U));
}

StyleRows::Subject StyleRows::subject_of(const CompiledThemeRules& rules,
                                         const CompiledThemeRules::PartFacts& facts) noexcept {
    Subject result{};
    result.generation = generation_;
    // At the last generation nothing more is keyed (clear).
    if (generation_ == last_generation) return result;
    const std::uint32_t type = symbol(facts.control_type);
    const std::uint32_t id = symbol(facts.stable_id);
    if (type == no_key || id == no_key) return result;
    // Every list is preceded by its length, so that no two different
    // facts fold to the same sequence of words.
    std::uint32_t key = first_key;
    key = step_wide(key, rules.serial());
    key = step_wide(key, facts.user_rules == nullptr ? 0U : (*facts.user_rules).serial());
    key = step_wide(key, facts.look_rules == nullptr ? 0U : (*facts.look_rules).serial());
    key = step_wide(key, facts.inline_rules == nullptr ? 0U : (*facts.inline_rules).serial());
    key = step(key, type);
    key = step(key, id);
    key = step(key, static_cast<std::uint32_t>(facts.classes.size()));
    for (const std::string& name : facts.classes) {
        const std::uint32_t named = symbol(name);
        if (named == no_key) return result;
        key = step(key, named);
    }
    std::uint32_t media = 0U;
    if (facts.media.dark_scheme) media = media | 1U;
    if (facts.media.forced_colours) media = media | 2U;
    if (facts.media.reduced_motion) media = media | 4U;
    key = step(key, media);
    key = step_wide(key, std::bit_cast<std::uint64_t>(facts.media.resolution));
    key = step(key, static_cast<std::uint32_t>(facts.ancestors.size()));
    for (const AncestorFacts& ancestor : facts.ancestors) {
        const std::uint32_t above_type = symbol(ancestor.control_type);
        const std::uint32_t above_id = symbol(ancestor.stable_id);
        if (above_type == no_key || above_id == no_key) return result;
        key = step(key, above_type);
        key = step(key, above_id);
        key = step(key, static_cast<std::uint32_t>(ancestor.classes.size()));
        for (const std::string& name : ancestor.classes) {
            const std::uint32_t named = symbol(name);
            if (named == no_key) return result;
            key = step(key, named);
        }
    }
    // A refused step leaves the chain at no_key.
    result.id = key;
    return result;
}

const StyleRows::Entry* StyleRows::entry(const CompiledThemeRules& rules, const std::uint32_t control,
                                         const CompiledThemeRules::PartFacts& facts) noexcept {
    if (control == no_key) return nullptr;
    const std::uint32_t part = symbol(facts.part);
    if (part == no_key) return nullptr;
    // A part with a family or an item is an entry of a number of its own,
    // stepped from the subject by them.
    std::uint32_t from = control;
    const bool itemed = !facts.item_id.empty() || !facts.item_classes.empty();
    if (!facts.family.empty() || itemed) {
        const std::uint32_t family = symbol(facts.family);
        const std::uint32_t item = symbol(facts.item_id);
        if (family == no_key || item == no_key) return nullptr;
        // An odd count for these chains, so that none is a subject's.
        from = step(from, 0xFFFF'FFFFU);
        from = step(from, family);
        from = step(from, item);
        from = step(from, static_cast<std::uint32_t>(facts.item_classes.size()));
        for (const std::string& name : facts.item_classes) {
            const std::uint32_t named = symbol(name);
            if (named == no_key) return nullptr;
            from = step(from, named);
        }
        if (from == no_key) return nullptr;
    }
    const std::uint32_t role = static_cast<std::uint32_t>(facts.role);
    const std::uint32_t surface = static_cast<std::uint32_t>(facts.surface);
    // The word: the symbol, then two bits of surface, then the role.
    if (role >= (std::uint32_t{1} << (32U - symbol_bits - 2U)) || surface >= 4U) return nullptr;
    const std::uint32_t word = part | (surface << symbol_bits) | (role << (symbol_bits + 2U));
    const std::uint64_t key = (std::uint64_t{from} << 32U) | word;
    const Entry* const kept = entries_.find(key);
    if (kept != nullptr) return kept;
    if (next_entry_ == 0xFFFF'FFFFU) return nullptr;
    const CompiledThemeRules::TestedStates tested = rules.tested_states(facts);
    Entry made{};
    made.number = next_entry_;
    made.standard = tested.standard;
    made.custom = tested.custom;
    const std::uint32_t count = static_cast<std::uint32_t>(std::popcount(tested.standard)) +
                                static_cast<std::uint32_t>(std::popcount(tested.custom));
    made.wide = !tested.complete || count > row_state_bits;
    const stxlib::HashPut<Entry> put = entries_.insert(key, made);
    if (put.value == nullptr) return nullptr;
    next_entry_ = next_entry_ + 1U;
    return put.value;
}

std::uint64_t StyleRows::row_key(const Entry& found, const CompiledThemeRules::PartFacts& facts) noexcept {
    std::uint32_t place = 0U;
    std::uint32_t packed = packed_under(facts.states.standard_bits(), found.standard, place);
    packed = packed | packed_under(facts.states.custom_bits(), found.custom, place);
    if (facts.forced_high_contrast) packed = packed | (std::uint32_t{1} << row_state_bits);
    return (std::uint64_t{found.number} << 32U) | packed;
}

void StyleRows::prepare(const CompiledThemeRules& rules, Subject& control,
                        const CompiledThemeRules::PartFacts& facts) noexcept {
    if (row_count() >= maximum_rows) clear();
    if (control.generation != generation_) control = subject_of(rules, facts);
}

const CompiledThemeRules::Resolution& StyleRows::part(const CompiledThemeRules& rules, Subject& control,
                                                      const CompiledThemeRules::PartFacts& facts) noexcept {
    prepare(rules, control, facts);
    const Entry* const found = entry(rules, control.id, facts);
    if (found == nullptr || (*found).wide) {
        counters_.unkept = counters_.unkept + 1U;
        scratch_part_ = rules.resolve(facts);
        return scratch_part_;
    }
    const std::uint64_t key = row_key(*found, facts);
    const CompiledThemeRules::Resolution* const kept = parts_.find(key);
    if (kept != nullptr) {
        counters_.kept = counters_.kept + 1U;
        return *kept;
    }
    scratch_part_ = rules.resolve(facts);
    const stxlib::HashPut<CompiledThemeRules::Resolution> put = parts_.insert(key, scratch_part_);
    if (put.value == nullptr) {
        counters_.unkept = counters_.unkept + 1U;
        return scratch_part_;
    }
    counters_.produced = counters_.produced + 1U;
    return *put.value;
}

const CompiledThemeRules::RecipeResolution& StyleRows::recipe(const CompiledThemeRules& rules, Subject& control,
                                                              const CompiledThemeRules::PartFacts& facts) noexcept {
    prepare(rules, control, facts);
    const Entry* const found = entry(rules, control.id, facts);
    if (found == nullptr || (*found).wide) {
        counters_.unkept = counters_.unkept + 1U;
        scratch_recipe_ = rules.resolve_recipe_fields(facts);
        return scratch_recipe_;
    }
    const std::uint64_t key = row_key(*found, facts);
    const CompiledThemeRules::RecipeResolution* const kept = recipes_.find(key);
    if (kept != nullptr) {
        counters_.kept = counters_.kept + 1U;
        return *kept;
    }
    scratch_recipe_ = rules.resolve_recipe_fields(facts);
    const stxlib::HashPut<CompiledThemeRules::RecipeResolution> put = recipes_.insert(key, scratch_recipe_);
    if (put.value == nullptr) {
        counters_.unkept = counters_.unkept + 1U;
        return scratch_recipe_;
    }
    counters_.produced = counters_.produced + 1U;
    return *put.value;
}

void StyleRows::clear() noexcept {
    parts_.clear();
    recipes_.clear();
    entries_.clear();
    chain_.clear();
    symbols_.clear();
    seen_ = {};
    next_entry_ = 1U;
    // A generation is never used twice: at the last one no subject is
    // made any more (subject_of), and every ask is answered afresh.
    if (generation_ != last_generation) generation_ = generation_ + 1U;
}

} // namespace gui_forms::detail
