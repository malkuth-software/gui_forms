#include "style_rows.hpp"

#include "../../../platform/stxlib_bridge.hpp"

#include <stxlib/result.hpp>
#include <stxlib/text_view.hpp>

#include <bit>
#include <cstring>
#include <span>
#include <string>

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
        if ((value & lowest) != 0U) {
            packed = packed | (std::uint32_t{1} << place);
        }
        place = place + 1U;
        mask = mask ^ lowest;
    }
    return packed;
}

} // namespace

std::uint32_t StyleRows::symbol(const std::string_view name) noexcept {
    if (name.empty()) {
        return first_key;
    }
    // The same text at the same address is the usual ask: a part's name is
    // a literal. The bytes are compared all the same, since an address
    // may hold another name later.
    const std::uintptr_t address = std::bit_cast<std::uintptr_t>(name.data());
    const std::size_t slot = ((address >> 3U) ^ (name.size() * 0x9E3779B1U)) % seen_.size();
    SeenName& seen = seen_[slot];
    if (seen.data == name.data() && seen.size == name.size() && seen.symbol != no_key) {
        const stxlib::TextView kept = symbols_.key_at(seen.symbol - 2U);
        if (kept.count() == name.size() && std::memcmp(kept.data(), name.data(), name.size()) == 0) {
            return seen.symbol;
        }
    }
    const stxlib::OperationResult<stxlib::TextView> text = platform::validated_text(name);
    if (!text.succeeded()) {
        return no_key;
    }
    const stxlib::HashInserted put = symbols_.insert(*text.value());
    // Symbols start at 2: 0 is no key and 1 the empty name. One past the
    // limit cannot share an entry's word, and is no key. Either way the
    // names are full (names_full).
    if (put.outcome == stxlib::HashInsertion::refused || put.slot >= symbol_limit - 2U) {
        names_full_ = true;
        return no_key;
    }
    const std::uint32_t made = put.slot + 2U;
    seen.data = name.data();
    seen.size = name.size();
    seen.symbol = made;
    return made;
}

std::uint32_t StyleRows::step(stxlib::HashIndex& chain, const std::uint32_t from, const std::uint32_t word) noexcept {
    if (from == no_key) {
        return no_key;
    }
    const std::uint64_t key = (std::uint64_t{from} << 32U) | word;
    const stxlib::HashInserted put = chain.insert(key);
    if (put.outcome == stxlib::HashInsertion::refused) {
        return no_key;
    }
    // Numbers start at 2, as symbols do; the last slots are left unused so
    // that the sum cannot wrap.
    if (put.slot >= 0xFFFF'FFF0U) {
        return no_key;
    }
    return put.slot + 2U;
}

std::uint32_t StyleRows::step_wide(stxlib::HashIndex& chain, const std::uint32_t from,
                                   const std::uint64_t word) noexcept {
    const std::uint32_t low = step(chain, from, static_cast<std::uint32_t>(word & 0xFFFF'FFFFU));
    return step(chain, low, static_cast<std::uint32_t>(word >> 32U));
}

// A context's number is the number of its states' words, stepped from the
// two serials: equal states under the same rule sets are one context,
// whatever controls led to them.
StyleRows::Context StyleRows::context_of(const ContextStates& states) noexcept {
    Context result{};
    result.generation = context_generation_;
    if (context_generation_ == last_generation) {
        return result;
    }
    std::uint32_t key = first_key;
    key = step_wide(context_chain_, key, states.theme_serial);
    key = step_wide(context_chain_, key, states.user_serial);
    const std::size_t theme_count = states.theme_count;
    for (std::size_t index = 0U; index < theme_count; ++index) {
        key = step(context_chain_, key, states.theme[index]);
    }
    const std::size_t user_count = states.user_count;
    for (std::size_t index = 0U; index < user_count; ++index) {
        key = step(context_chain_, key, states.user[index]);
    }
    if (key == no_key) {
        return result;
    }
    if (contexts_.find(key) == nullptr) {
        if (contexts_.count() >= maximum_contexts) {
            return result;
        }
        const stxlib::HashPut<ContextStates> put = contexts_.insert(key, states);
        if (put.value == nullptr) {
            return result;
        }
    }
    result.id = key;
    return result;
}

StyleRows::Context StyleRows::root_context(const CompiledThemeRules& rules,
                                           const CompiledThemeRules* const user) noexcept {
    ContextStates states{};
    states.theme_serial = rules.serial();
    std::size_t user_count = 0U;
    if (user != nullptr) {
        states.user_serial = (*user).serial();
        user_count = (*user).ancestor_rule_count();
    }
    if (rules.ancestor_rule_count() > maximum_context_rules || user_count > maximum_context_rules) {
        return Context{};
    }
    states.theme_count = static_cast<std::uint8_t>(rules.ancestor_rule_count());
    states.user_count = static_cast<std::uint8_t>(user_count);
    return context_of(states);
}

StyleRows::Context StyleRows::child_context(const CompiledThemeRules& rules, const CompiledThemeRules* const user,
                                            const Context above, const AncestorFacts& control) noexcept {
    if (!current(above)) {
        return Context{};
    }
    const ContextStates* const held = contexts_.find(above.id);
    if (held == nullptr) {
        return Context{};
    }
    const std::uint64_t user_serial = user == nullptr ? 0U : (*user).serial();
    if ((*held).theme_serial != rules.serial() || (*held).user_serial != user_serial) {
        return Context{};
    }
    // No rule looks above a part: every place is the one context.
    if ((*held).theme_count == 0U && (*held).user_count == 0U) {
        return above;
    }

    // The step from `above` by this control's names, remembered.
    const std::uint32_t type = symbol(control.control_type);
    const std::uint32_t id = symbol(control.stable_id);
    if (type == no_key || id == no_key) {
        return Context{};
    }
    std::uint32_t taken = step(context_chain_, above.id, 0xFFFF'FFFFU);
    taken = step(context_chain_, taken, type);
    taken = step(context_chain_, taken, id);
    taken = step(context_chain_, taken, static_cast<std::uint32_t>(control.classes.size()));
    for (const std::string& name : control.classes) {
        const std::uint32_t named = symbol(name);
        if (named == no_key) {
            return Context{};
        }
        taken = step(context_chain_, taken, named);
    }
    if (taken == no_key) {
        return Context{};
    }
    const std::uint32_t* const led = context_steps_.find(taken);
    if (led != nullptr) {
        Context result{};
        result.id = *led;
        result.generation = context_generation_;
        return result;
    }

    ContextStates states{};
    states.theme_serial = (*held).theme_serial;
    states.user_serial = (*held).user_serial;
    states.theme_count = (*held).theme_count;
    states.user_count = (*held).user_count;
    const std::size_t theme_count = states.theme_count;
    const std::size_t user_count = states.user_count;
    rules.step_ancestor_states(std::span<const std::uint8_t>((*held).theme.data(), theme_count), control,
                               std::span<std::uint8_t>(states.theme.data(), theme_count));
    if (user != nullptr) {
        (*user).step_ancestor_states(std::span<const std::uint8_t>((*held).user.data(), user_count), control,
                                     std::span<std::uint8_t>(states.user.data(), user_count));
    }
    // `held` is not read past here: keeping a context may move nothing
    // (HashMap values stay put), but the step is finished with it anyway.
    const Context made = context_of(states);
    if (made.id == no_key) {
        return made;
    }
    // A step that cannot be remembered is taken again next time.
    static_cast<void>(context_steps_.insert(taken, made.id));
    return made;
}

bool StyleRows::context_serves(const Context context, const CompiledThemeRules& rules,
                               const CompiledThemeRules* const user) noexcept {
    if (!current(context)) {
        return false;
    }
    const ContextStates* const states = contexts_.find(context.id);
    if (states == nullptr) {
        return false;
    }
    const std::uint64_t user_serial = user == nullptr ? 0U : (*user).serial();
    return (*states).theme_serial == rules.serial() && (*states).user_serial == user_serial;
}

const CompiledThemeRules::PartFacts& StyleRows::placed(const CompiledThemeRules& rules, const Subject& control,
                                                       const CompiledThemeRules::PartFacts& facts,
                                                       Placed& held) noexcept {
    if (!current(control.above)) {
        return facts;
    }
    const ContextStates* const states = contexts_.find(control.above.id);
    if (states == nullptr) {
        return facts;
    }
    const std::uint64_t user_serial = facts.user_rules == nullptr ? 0U : (*facts.user_rules).serial();
    if ((*states).theme_serial != rules.serial() || (*states).user_serial != user_serial) {
        return facts;
    }
    held.facts = facts;
    held.states = CompiledThemeRules::AncestorStates{};
    held.states.sets[0] = std::span<const std::uint8_t>((*states).theme.data(), (*states).theme_count);
    held.states.given[0] = true;
    held.states.sets[1] = std::span<const std::uint8_t>((*states).user.data(), (*states).user_count);
    held.states.given[1] = true;
    held.facts.ancestor_states = &held.states;
    return held.facts;
}

std::uint32_t StyleRows::sets_number(const RuleSets& sets) noexcept {
    SeenSets asked{};
    for (std::size_t index = 0U; index < sets.size(); ++index) {
        if (sets[index] == nullptr) {
            continue;
        }
        asked.present = asked.present | (std::uint32_t{1} << index);
        asked.serials[index] = (*sets[index]).serial();
    }
    for (const SeenSets& seen : sets_seen_) {
        if (seen.number != no_key && seen.present == asked.present && seen.serials == asked.serials) {
            return seen.number;
        }
    }
    std::uint32_t key = step(sets_chain_, first_key, asked.present);
    for (std::size_t index = 0U; index < sets.size(); ++index) {
        if ((asked.present & (std::uint32_t{1} << index)) != 0U) {
            key = step_wide(sets_chain_, key, asked.serials[index]);
        }
    }
    if (key == no_key) {
        return no_key;
    }
    asked.number = key;
    sets_seen_[sets_next_] = asked;
    sets_next_ = (sets_next_ + 1U) % sets_seen_.size();
    return key;
}

std::uint32_t StyleRows::fold_names(const std::uint32_t from, const CompiledThemeRules& rules,
                                    const CompiledThemeRules::PartFacts& facts, const std::string_view type,
                                    const std::string_view id, const std::span<const std::string> classes) noexcept {
    const RuleSets sets{&rules, facts.user_rules, facts.look_rules, facts.inline_rules};
    const std::uint32_t sets_key = sets_number(sets);
    if (sets_key == no_key) {
        return no_key;
    }
    std::uint32_t key = step(chain_, from, sets_key);
    for (const CompiledThemeRules* const set : sets) {
        // An absent set is named by the sets' number alone.
        if (set == nullptr) {
            continue;
        }
        // The classes the set knows, sorted and once each: selectors test
        // only whether a class is held.
        std::array<std::uint32_t, maximum_folded_classes> known{};
        std::size_t count = 0U;
        bool numbered = (*set).names_numbered();
        if (numbered) {
            for (const std::string& name : classes) {
                const std::uint32_t number = (*set).number_of_name(name);
                if (number == 0U) {
                    continue;
                }
                std::size_t place = 0U;
                while (place < count && known[place] < number) {
                    place = place + 1U;
                }
                if (place < count && known[place] == number) {
                    continue;
                }
                if (count == maximum_folded_classes) {
                    numbered = false;
                    break;
                }
                for (std::size_t moved = count; moved > place; --moved) {
                    known[moved] = known[moved - 1U];
                }
                known[place] = number;
                count = count + 1U;
            }
        }
        if (numbered) {
            key = step(chain_, key, 1U);
            key = step(chain_, key, (*set).number_of_name(type));
            key = step(chain_, key, (*set).number_of_name(id));
            key = step(chain_, key, static_cast<std::uint32_t>(count));
            for (std::size_t index = 0U; index < count; ++index) {
                key = step(chain_, key, known[index]);
            }
            continue;
        }
        // The names themselves.
        const std::uint32_t type_symbol = symbol(type);
        const std::uint32_t id_symbol = symbol(id);
        if (type_symbol == no_key || id_symbol == no_key) {
            return no_key;
        }
        key = step(chain_, key, 2U);
        key = step(chain_, key, type_symbol);
        key = step(chain_, key, id_symbol);
        key = step(chain_, key, static_cast<std::uint32_t>(classes.size()));
        for (const std::string& name : classes) {
            const std::uint32_t named = symbol(name);
            if (named == no_key) {
                return no_key;
            }
            key = step(chain_, key, named);
        }
    }
    return key;
}

StyleRows::Subject StyleRows::subject_of(const CompiledThemeRules& rules, const CompiledThemeRules::PartFacts& facts,
                                         const Context above) noexcept {
    Subject result{};
    result.generation = generation_;
    result.above = above;
    // At the last generation nothing more is keyed (clear).
    if (generation_ == last_generation) {
        return result;
    }
    // Every list is preceded by its length, so that no two different
    // facts fold to the same sequence of words.
    std::uint32_t key = fold_names(first_key, rules, facts, facts.control_type, facts.stable_id, facts.classes);
    if (key == no_key) {
        return result;
    }
    std::uint32_t media = 0U;
    if (facts.media.dark_scheme) {
        media = media | 1U;
    }
    if (facts.media.forced_colours) {
        media = media | 2U;
    }
    if (facts.media.reduced_motion) {
        media = media | 4U;
    }
    key = step(chain_, key, media);
    key = step_wide(chain_, key, std::bit_cast<std::uint64_t>(facts.media.resolution));
    // The place: a context for the theme's and the user theme's rules,
    // or the ancestors. A look or an inline style with ancestor compounds
    // reads the ancestors beside a context. Each form starts with a word
    // of its own.
    bool by_context = current(above);
    if (by_context) {
        const ContextStates* const states = contexts_.find(above.id);
        const std::uint64_t user_serial = facts.user_rules == nullptr ? 0U : (*facts.user_rules).serial();
        by_context = states != nullptr && (*states).theme_serial == rules.serial() &&
                     (*states).user_serial == user_serial;
    }
    const bool look_reads = facts.look_rules != nullptr && (*facts.look_rules).uses_ancestors();
    const bool inline_reads = facts.inline_rules != nullptr && (*facts.inline_rules).uses_ancestors();
    if (by_context) {
        key = step(chain_, key, 1U);
        key = step(chain_, key, above.id);
        // Context numbers are not reused within a context generation.
        key = step(chain_, key, above.generation);
    } else {
        key = step(chain_, key, 0U);
    }
    if (!by_context || look_reads || inline_reads) {
        key = step(chain_, key, static_cast<std::uint32_t>(facts.ancestors.size()));
        for (const AncestorFacts& ancestor : facts.ancestors) {
            const std::uint32_t above_type = symbol(ancestor.control_type);
            const std::uint32_t above_id = symbol(ancestor.stable_id);
            if (above_type == no_key || above_id == no_key) {
                return result;
            }
            key = step(chain_, key, above_type);
            key = step(chain_, key, above_id);
            key = step(chain_, key, static_cast<std::uint32_t>(ancestor.classes.size()));
            for (const std::string& name : ancestor.classes) {
                const std::uint32_t named = symbol(name);
                if (named == no_key) {
                    return result;
                }
                key = step(chain_, key, named);
            }
        }
    }
    // A refused step leaves the chain at no_key.
    result.id = key;
    return result;
}

const StyleRows::Entry* StyleRows::entry(const CompiledThemeRules& rules, const Subject& control,
                                         const CompiledThemeRules::PartFacts& facts) noexcept {
    if (control.id == no_key) {
        return nullptr;
    }
    const std::uint32_t part = symbol(facts.part);
    if (part == no_key) {
        return nullptr;
    }
    // A part with a family or an item is an entry of a number of its own,
    // stepped from the subject by them.
    std::uint32_t from = control.id;
    const bool itemed = !facts.item_id.empty() || !facts.item_classes.empty();
    if (!facts.family.empty() || itemed) {
        const std::uint32_t family = symbol(facts.family);
        if (family == no_key) {
            return nullptr;
        }
        // An odd count for these chains, so that none is a subject's.
        from = step(chain_, from, 0xFFFF'FFFFU);
        from = step(chain_, from, family);
        // The item's names as the rule sets see them, as a control's are.
        from = fold_names(from, rules, facts, std::string_view{}, facts.item_id, facts.item_classes);
        if (from == no_key) {
            return nullptr;
        }
    }
    const std::uint32_t role = static_cast<std::uint32_t>(facts.role);
    const std::uint32_t surface = static_cast<std::uint32_t>(facts.surface);
    // The word: the symbol, then two bits of surface, then the role.
    if (role >= (std::uint32_t{1} << (32U - symbol_bits - 2U)) || surface >= 4U) {
        return nullptr;
    }
    const std::uint32_t word = part | (surface << symbol_bits) | (role << (symbol_bits + 2U));
    const std::uint64_t key = (std::uint64_t{from} << 32U) | word;
    const Entry* const kept = entries_.find(key);
    if (kept != nullptr) {
        return kept;
    }
    if (next_entry_ == 0xFFFF'FFFFU) {
        return nullptr;
    }
    Placed held{};
    const CompiledThemeRules::TestedStates tested = rules.tested_states(placed(rules, control, facts, held));
    Entry made{};
    made.number = next_entry_;
    made.standard = tested.standard;
    made.custom = tested.custom;
    const std::uint32_t count = static_cast<std::uint32_t>(std::popcount(tested.standard)) +
                                static_cast<std::uint32_t>(std::popcount(tested.custom));
    made.wide = !tested.complete || count > row_state_bits;
    const stxlib::HashPut<Entry> put = entries_.insert(key, made);
    if (put.value == nullptr) {
        return nullptr;
    }
    next_entry_ = next_entry_ + 1U;
    return put.value;
}

std::uint64_t StyleRows::row_key(const Entry& found, const CompiledThemeRules::PartFacts& facts) noexcept {
    std::uint32_t place = 0U;
    std::uint32_t packed = packed_under(facts.states.standard_bits(), found.standard, place);
    packed = packed | packed_under(facts.states.custom_bits(), found.custom, place);
    if (facts.forced_high_contrast) {
        packed = packed | (std::uint32_t{1} << row_state_bits);
    }
    return (std::uint64_t{found.number} << 32U) | packed;
}

void StyleRows::prepare(const CompiledThemeRules& rules, Subject& control,
                        const CompiledThemeRules::PartFacts& facts) noexcept {
    // Rows only: a context an asker holds stays good through an ask.
    if (row_count() >= maximum_rows) {
        forget_rows();
    }
    if (control.generation != generation_) {
        control = subject_of(rules, facts, control.above);
    }
}

const CompiledThemeRules::Resolution& StyleRows::part(const CompiledThemeRules& rules, Subject& control,
                                                      const CompiledThemeRules::PartFacts& facts) noexcept {
    prepare(rules, control, facts);
    const Entry* const found = entry(rules, control, facts);
    if (found == nullptr || (*found).wide) {
        counters_.unkept = counters_.unkept + 1U;
        Placed held{};
        scratch_part_ = rules.resolve(placed(rules, control, facts, held));
        return scratch_part_;
    }
    const std::uint64_t key = row_key(*found, facts);
    const CompiledThemeRules::Resolution* const kept = parts_.find(key);
    if (kept != nullptr) {
        counters_.kept = counters_.kept + 1U;
        return *kept;
    }
    Placed held{};
    scratch_part_ = rules.resolve(placed(rules, control, facts, held));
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
    const Entry* const found = entry(rules, control, facts);
    if (found == nullptr || (*found).wide) {
        counters_.unkept = counters_.unkept + 1U;
        Placed held{};
        scratch_recipe_ = rules.resolve_recipe_fields(placed(rules, control, facts, held));
        return scratch_recipe_;
    }
    const std::uint64_t key = row_key(*found, facts);
    const CompiledThemeRules::RecipeResolution* const kept = recipes_.find(key);
    if (kept != nullptr) {
        counters_.kept = counters_.kept + 1U;
        return *kept;
    }
    Placed held{};
    scratch_recipe_ = rules.resolve_recipe_fields(placed(rules, control, facts, held));
    const stxlib::HashPut<CompiledThemeRules::RecipeResolution> put = recipes_.insert(key, scratch_recipe_);
    if (put.value == nullptr) {
        counters_.unkept = counters_.unkept + 1U;
        return scratch_recipe_;
    }
    counters_.produced = counters_.produced + 1U;
    return *put.value;
}

void StyleRows::forget_rows() noexcept {
    parts_.clear();
    recipes_.clear();
    entries_.clear();
    chain_.clear();
    sets_chain_.clear();
    sets_seen_ = {};
    sets_next_ = 0U;
    next_entry_ = 1U;
    // A generation is never used twice: at the last one no subject is
    // made any more (subject_of), and every ask is answered afresh.
    if (generation_ != last_generation) {
        generation_ = generation_ + 1U;
    }
}

void StyleRows::clear() noexcept {
    forget_rows();
    symbols_.clear();
    seen_ = {};
    contexts_.clear();
    context_steps_.clear();
    context_chain_.clear();
    names_full_ = false;
    // Likewise for contexts: at the last generation none is made
    // (context_of), and every ask carries its ancestors.
    if (context_generation_ != last_generation) {
        context_generation_ = context_generation_ + 1U;
    }
}

} // namespace gui_forms::detail
