// The match index of the compiled rules (style resolver, step 1).
//
// Every cascade starts by asking which rules match a part. The reference
// answer tests every rule (CompiledThemeRules::matches), comparing the
// selector's names with the part's as text. The index gives the same
// answer from less work:
// - each name a selector writes has a number, so a match compares numbers;
// - each rule is filed under one of its names, so a part is tested only
//   against the rules filed under a name it holds and the rules that write
//   no name.
// A cascade finds its matches once (match) and every walk of it reads
// them (RuleWalk), where each walk used to test every rule again.
//
// The index is built once, when the rules are compiled, and never changes:
// any number of threads may read it, as they read the rules. It holds
// positions in rules_, not addresses, so a copy of the rules copies it.
//
// Bounds. The facts' classes that matter (IndexedFacts::maximum_classes),
// the rules tested for one part (candidate_capacity) and the rules that
// match it in one set (SetMatches::capacity) are bounded. Past any bound
// the set is scanned by the reference instead, so a bound costs time and
// never changes an answer.
//
// The reference stays: index_agrees compares the two for one part, and
// use_reference_matching runs every cascade on the reference.

#include "../../collections/array.hpp"
#include "gui_forms/engine/theme_rules/theme_rules.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms {

namespace {

// Whether every cascade is to use the reference (use_reference_matching).
constinit std::atomic<bool> reference_matching{false};

// The most rules an index numbers: a position is 32 bits.
constexpr std::size_t maximum_indexed_rules = 0xFFFF'FFFEU;

void note_name(std::vector<std::string>& names, const std::string& name) {
    if (!name.empty()) {
        names.push_back(name);
    }
}

[[nodiscard]] bool holds_number(const std::span<const std::uint32_t> held, const std::uint32_t wanted) noexcept {
    for (const std::uint32_t number : held) {
        if (number == wanted) {
            return true;
        }
    }
    return false;
}

// Adds the rules filed under `number` to the candidates; false when they
// do not fit.
template <std::size_t Capacity>
[[nodiscard]] bool take_filed(const std::vector<std::uint32_t>& filed_begin, const std::vector<std::uint32_t>& filed,
                              const std::uint32_t number, std::array<std::uint32_t, Capacity>& candidates,
                              std::size_t& count) noexcept {
    const std::size_t first = filed_begin[number];
    const std::size_t end = filed_begin[static_cast<std::size_t>(number) + 1U];
    if (end - first > Capacity - count) {
        return false;
    }
    for (std::size_t position = first; position < end; ++position) {
        candidates[count] = filed[position];
        count = count + 1U;
    }
    return true;
}

} // namespace

void CompiledThemeRules::use_reference_matching(const bool reference) noexcept {
    reference_matching.store(reference, std::memory_order_relaxed);
}

CompiledThemeRules::NameNumber CompiledThemeRules::name_number(const std::string_view name) const noexcept {
    // A binary search of the sorted names.
    std::size_t first = 0U;
    std::size_t end = index_names_.size();
    while (first < end) {
        const std::size_t middle = first + (end - first) / 2U;
        const std::int32_t order = std::string_view(index_names_[middle]).compare(name);
        if (order == 0) {
            return static_cast<NameNumber>(middle + 1U);
        }
        if (order < 0) {
            first = middle + 1U;
        } else {
            end = middle;
        }
    }
    return 0U;
}

std::uint32_t CompiledThemeRules::number_of_name(const std::string_view name) const noexcept {
    return name_number(name);
}

void CompiledThemeRules::index_rules() {
    // The rules with ancestor compounds, numbered (ancestor states). The
    // numbering holds whether or not the rest is indexed.
    ancestor_rule_count_ = 0U;
    for (CompiledRule& rule : rules_) {
        if (rule.selector.ancestors.empty()) {
            continue;
        }
        rule.ancestor_ordinal = static_cast<std::uint32_t>(ancestor_rule_count_);
        ancestor_rule_count_ = ancestor_rule_count_ + 1U;
    }
    index_names_.clear();
    index_selectors_.clear();
    index_classes_.clear();
    index_exclusions_.clear();
    index_filed_begin_.clear();
    index_filed_.clear();
    // Too many rules to number: every cascade scans (pick_matches).
    if (rules_.size() > maximum_indexed_rules) {
        return;
    }

    // The names, sorted and distinct.
    std::vector<std::string> names{};
    for (const CompiledRule& rule : rules_) {
        const RuleSelector& selector = rule.selector;
        note_name(names, selector.control_type);
        note_name(names, selector.stable_id);
        note_name(names, selector.part);
        note_name(names, selector.family);
        note_name(names, selector.item_id);
        for (const std::string& name : selector.classes) {
            note_name(names, name);
        }
        for (const std::string& name : selector.item_classes) {
            note_name(names, name);
        }
        for (const RuleExclusion& exclusion : selector.excluded) {
            note_name(names, exclusion.control_type);
            note_name(names, exclusion.stable_id);
            note_name(names, exclusion.family);
            for (const std::string& name : exclusion.classes) {
                note_name(names, name);
            }
        }
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    if (names.size() > maximum_indexed_rules) {
        return;
    }
    index_names_ = std::move(names);

    // Each rule's selector in numbers. A selector's empty name is no
    // name: name_number gives 0 for it, as for a name not held.
    std::vector<IndexedSelector> selectors{};
    selectors.reserve(rules_.size());
    for (const CompiledRule& rule : rules_) {
        const RuleSelector& selector = rule.selector;
        IndexedSelector indexed{};
        indexed.control_type = name_number(selector.control_type);
        indexed.stable_id = name_number(selector.stable_id);
        indexed.part = name_number(selector.part);
        indexed.family = name_number(selector.family);
        indexed.item_id = name_number(selector.item_id);
        indexed.classes_begin = static_cast<std::uint32_t>(index_classes_.size());
        indexed.class_count = static_cast<std::uint32_t>(selector.classes.size());
        indexed.item_class_count = static_cast<std::uint32_t>(selector.item_classes.size());
        for (const std::string& name : selector.classes) {
            index_classes_.push_back(name_number(name));
        }
        for (const std::string& name : selector.item_classes) {
            index_classes_.push_back(name_number(name));
        }
        indexed.exclusions_begin = static_cast<std::uint32_t>(index_exclusions_.size());
        indexed.exclusion_count = static_cast<std::uint32_t>(selector.excluded.size());
        for (const RuleExclusion& exclusion : selector.excluded) {
            IndexedExclusion excluded{};
            excluded.control_type = name_number(exclusion.control_type);
            excluded.stable_id = name_number(exclusion.stable_id);
            excluded.family = name_number(exclusion.family);
            AnatomyStateSet states{};
            for (const AnatomyState state : exclusion.states) {
                states.insert(state);
            }
            for (const CustomStateIndex state : exclusion.custom_states) {
                // A custom state the set cannot hold is never present
                // (AnatomyStateSet::contains), so the argument never
                // matches; inserting it would drop the condition.
                states.insert(state);
                if (!states.contains(state)) {
                    excluded.never = true;
                }
            }
            excluded.standard_states = states.standard_bits();
            excluded.custom_states = states.custom_bits();
            excluded.classes_begin = static_cast<std::uint32_t>(index_classes_.size());
            excluded.class_count = static_cast<std::uint32_t>(exclusion.classes.size());
            for (const std::string& name : exclusion.classes) {
                index_classes_.push_back(name_number(name));
            }
            index_exclusions_.push_back(excluded);
        }
        selectors.push_back(indexed);
    }
    if (index_classes_.size() > maximum_indexed_rules || index_exclusions_.size() > maximum_indexed_rules) {
        index_classes_.clear();
        index_exclusions_.clear();
        return;
    }

    // The filing: a count a number, then each number's first place, then
    // the rules in ascending position, so each number's rules ascend.
    const std::size_t numbers = index_names_.size() + 1U;
    std::vector<std::uint32_t> filed_begin(numbers + 1U, 0U);
    std::vector<NameNumber> filed_under{};
    filed_under.reserve(rules_.size());
    for (const IndexedSelector& indexed : selectors) {
        NameNumber under = indexed.stable_id;
        if (under == 0U) {
            under = indexed.control_type;
        }
        if (under == 0U) {
            under = indexed.part;
        }
        if (under == 0U && indexed.class_count != 0U) {
            under = index_classes_[indexed.classes_begin];
        }
        if (under == 0U) {
            under = indexed.family;
        }
        if (under == 0U) {
            under = indexed.item_id;
        }
        if (under == 0U && indexed.item_class_count != 0U) {
            under = index_classes_[static_cast<std::size_t>(indexed.classes_begin) + indexed.class_count];
        }
        filed_under.push_back(under);
        filed_begin[static_cast<std::size_t>(under) + 1U] = filed_begin[static_cast<std::size_t>(under) + 1U] + 1U;
    }
    for (std::size_t number = 0U; number < numbers; ++number) {
        filed_begin[number + 1U] = filed_begin[number + 1U] + filed_begin[number];
    }
    std::vector<std::uint32_t> filed(rules_.size(), 0U);
    std::vector<std::uint32_t> next(filed_begin.begin(), filed_begin.end() - 1);
    for (std::size_t position = 0U; position < filed_under.size(); ++position) {
        const std::size_t under = filed_under[position];
        filed[next[under]] = static_cast<std::uint32_t>(position);
        next[under] = next[under] + 1U;
    }
    index_filed_begin_ = std::move(filed_begin);
    index_filed_ = std::move(filed);
    // Last, so that a failure above leaves the rules unindexed
    // (pick_matches tests this size).
    index_selectors_ = std::move(selectors);
}

bool CompiledThemeRules::index_facts(const PartFacts& facts, IndexedFacts& indexed) const noexcept {
    indexed.control_type = name_number(facts.control_type);
    indexed.stable_id = name_number(facts.stable_id);
    indexed.part = name_number(facts.part);
    indexed.family = name_number(facts.family);
    indexed.item_id = name_number(facts.item_id);
    indexed.class_count = 0U;
    for (const std::string& name : facts.classes) {
        const NameNumber number = name_number(name);
        if (number == 0U) {
            continue;
        }
        if (indexed.class_count == IndexedFacts::maximum_classes) {
            return false;
        }
        indexed.classes[indexed.class_count] = number;
        indexed.class_count = indexed.class_count + 1U;
    }
    indexed.item_class_count = 0U;
    for (const std::string& name : facts.item_classes) {
        const NameNumber number = name_number(name);
        if (number == 0U) {
            continue;
        }
        if (indexed.item_class_count == IndexedFacts::maximum_classes) {
            return false;
        }
        indexed.item_classes[indexed.item_class_count] = number;
        indexed.item_class_count = indexed.item_class_count + 1U;
    }
    return true;
}

bool CompiledThemeRules::indexed_exclusion_matches(const IndexedExclusion& exclusion, const IndexedFacts& indexed,
                                                   const PartFacts& facts) const noexcept {
    if (exclusion.never) {
        return false;
    }
    if (exclusion.control_type != 0U && exclusion.control_type != indexed.control_type) {
        return false;
    }
    if (exclusion.stable_id != 0U && exclusion.stable_id != indexed.stable_id) {
        return false;
    }
    if (exclusion.family != 0U && exclusion.family != indexed.family) {
        return false;
    }
    if ((facts.states.standard_bits() & exclusion.standard_states) != exclusion.standard_states) {
        return false;
    }
    if ((facts.states.custom_bits() & exclusion.custom_states) != exclusion.custom_states) {
        return false;
    }
    const std::span<const NameNumber> held(indexed.classes.data(), indexed.class_count);
    for (std::size_t offset = 0U; offset < exclusion.class_count; ++offset) {
        const NameNumber wanted = index_classes_[static_cast<std::size_t>(exclusion.classes_begin) + offset];
        // A class with no number is one no rule writes; an exclusion's
        // own classes all have numbers.
        if (!holds_number(held, wanted)) {
            return false;
        }
    }
    return true;
}

// matches(), in its order, with the names compared as numbers. A name the
// facts hold that no rule writes has number 0, and a selector's name is
// never 0 where it writes one, so the two differ as the texts do.
bool CompiledThemeRules::indexed_match(const std::size_t position, const IndexedFacts& indexed,
                                       const PartFacts& facts, const bool states,
                                       const RuleSource source) const noexcept {
    const CompiledRule& rule = rules_[position];
    const RuleSelector& selector = rule.selector;
    const IndexedSelector& numbers = index_selectors_[position];
    if (!media_condition_holds(rule.media, facts.media)) {
        return false;
    }
    if (selector.surface != facts.surface) {
        return false;
    }
    if (numbers.control_type != 0U && numbers.control_type != indexed.control_type) {
        return false;
    }
    if (numbers.stable_id != 0U && numbers.stable_id != indexed.stable_id) {
        return false;
    }
    if (numbers.part != 0U && numbers.part != indexed.part) {
        return false;
    }
    if (selector.role.present() && *selector.role.value() != facts.role) {
        return false;
    }
    if (states) {
        const std::uint64_t needed = rule.states.standard_bits();
        if ((facts.states.standard_bits() & needed) != needed) {
            return false;
        }
        const std::uint16_t needed_custom = rule.states.custom_bits();
        if ((facts.states.custom_bits() & needed_custom) != needed_custom) {
            return false;
        }
    }
    const std::span<const NameNumber> held(indexed.classes.data(), indexed.class_count);
    for (std::size_t offset = 0U; offset < numbers.class_count; ++offset) {
        const NameNumber wanted = index_classes_[static_cast<std::size_t>(numbers.classes_begin) + offset];
        if (!holds_number(held, wanted)) {
            return false;
        }
    }
    if (numbers.family != 0U && numbers.family != indexed.family) {
        return false;
    }
    if (numbers.item_id != 0U && numbers.item_id != indexed.item_id) {
        return false;
    }
    const std::span<const NameNumber> item_held(indexed.item_classes.data(), indexed.item_class_count);
    const std::size_t item_classes_begin = static_cast<std::size_t>(numbers.classes_begin) + numbers.class_count;
    for (std::size_t offset = 0U; offset < numbers.item_class_count; ++offset) {
        if (!holds_number(item_held, index_classes_[item_classes_begin + offset])) {
            return false;
        }
    }
    for (std::size_t offset = 0U; offset < numbers.exclusion_count; ++offset) {
        const std::size_t place = static_cast<std::size_t>(numbers.exclusions_begin) + offset;
        const IndexedExclusion& exclusion = index_exclusions_[place];
        // An argument that names states excludes in some states only.
        if (!states && (exclusion.standard_states != 0U || exclusion.custom_states != 0U)) {
            continue;
        }
        if (indexed_exclusion_matches(exclusion, indexed, facts)) {
            return false;
        }
    }
    if (!selector.ancestors.empty() && !ancestors_hold(rule, facts, source)) {
        return false;
    }
    return true;
}

// The candidates: the rules filed under no name, and under each name the
// part holds. A rule is filed once, but two of the part's names may be one
// number (a part named as its control type is), so the sorted candidates
// may repeat a position.
bool CompiledThemeRules::gather_candidates(const IndexedFacts& indexed,
                                           std::array<std::uint32_t, candidate_capacity>& candidates,
                                           std::size_t& count) const noexcept {
    count = 0U;
    if (!take_filed(index_filed_begin_, index_filed_, 0U, candidates, count)) {
        return false;
    }
    const stx::Array<NameNumber, 5> single{indexed.stable_id, indexed.control_type, indexed.part, indexed.family,
                                           indexed.item_id};
    for (const NameNumber number : single.view()) {
        if (number == 0U) {
            continue;
        }
        if (!take_filed(index_filed_begin_, index_filed_, number, candidates, count)) {
            return false;
        }
    }
    for (std::size_t index = 0U; index < indexed.class_count; ++index) {
        if (!take_filed(index_filed_begin_, index_filed_, indexed.classes[index], candidates, count)) {
            return false;
        }
    }
    for (std::size_t index = 0U; index < indexed.item_class_count; ++index) {
        if (!take_filed(index_filed_begin_, index_filed_, indexed.item_classes[index], candidates, count)) {
            return false;
        }
    }
    std::sort(candidates.begin(), candidates.begin() + static_cast<std::ptrdiff_t>(count));
    return true;
}

void CompiledThemeRules::add_tested_states(const PartFacts& facts, TestedStates& tested,
                                           const RuleSource source) const noexcept {
    if (index_selectors_.size() != rules_.size()) {
        tested.complete = false;
        return;
    }
    if (rules_.empty()) {
        return;
    }
    IndexedFacts indexed{};
    std::array<std::uint32_t, candidate_capacity> candidates{};
    std::size_t count = 0U;
    if (!index_facts(facts, indexed) || !gather_candidates(indexed, candidates, count)) {
        tested.complete = false;
        return;
    }
    // A repeated position adds the same bits twice.
    for (std::size_t index = 0U; index < count; ++index) {
        const std::size_t position = candidates[index];
        if (!indexed_match(position, indexed, facts, false, source)) {
            continue;
        }
        tested.standard = tested.standard | rules_[position].states.standard_bits();
        tested.custom = static_cast<std::uint16_t>(tested.custom | rules_[position].states.custom_bits());
        const IndexedSelector& numbers = index_selectors_[position];
        for (std::size_t offset = 0U; offset < numbers.exclusion_count; ++offset) {
            const IndexedExclusion& exclusion =
                index_exclusions_[static_cast<std::size_t>(numbers.exclusions_begin) + offset];
            tested.standard = tested.standard | exclusion.standard_states;
            tested.custom = static_cast<std::uint16_t>(tested.custom | exclusion.custom_states);
        }
    }
}

CompiledThemeRules::TestedStates CompiledThemeRules::tested_states(const PartFacts& facts) const noexcept {
    TestedStates tested{};
    add_tested_states(facts, tested, RuleSource::theme);
    if (facts.user_rules != nullptr) {
        (*facts.user_rules).add_tested_states(facts, tested, RuleSource::user);
    }
    if (facts.look_rules != nullptr) {
        (*facts.look_rules).add_tested_states(facts, tested, RuleSource::look);
    }
    if (facts.inline_rules != nullptr) {
        (*facts.inline_rules).add_tested_states(facts, tested, RuleSource::inline_style);
    }
    return tested;
}

void CompiledThemeRules::pick_matches(const PartFacts& facts, SetMatches& picked,
                                      const RuleSource source) const noexcept {
    picked.count = 0U;
    picked.scan = true;
    // Unindexed (index_rules gave up): the reference.
    if (index_selectors_.size() != rules_.size()) {
        return;
    }
    if (rules_.empty()) {
        picked.scan = false;
        return;
    }
    IndexedFacts indexed{};
    if (!index_facts(facts, indexed)) {
        return;
    }

    std::array<std::uint32_t, candidate_capacity> candidates{};
    std::size_t count = 0U;
    if (!gather_candidates(indexed, candidates, count)) {
        return;
    }

    std::uint32_t previous = 0U;
    bool first = true;
    for (std::size_t index = 0U; index < count; ++index) {
        const std::uint32_t position = candidates[index];
        if (!first && position == previous) {
            continue;
        }
        first = false;
        previous = position;
        if (!indexed_match(position, indexed, facts, true, source)) {
            continue;
        }
        if (picked.count == SetMatches::capacity) {
            picked.count = 0U;
            return;
        }
        picked.picks[picked.count] = position;
        picked.count = picked.count + 1U;
    }
    picked.scan = false;
}

void CompiledThemeRules::match(const PartFacts& facts, Matches& found) const noexcept {
    for (SetMatches& set : found.sets) {
        set.count = 0U;
        set.scan = true;
    }
    if (reference_matching.load(std::memory_order_relaxed)) {
        return;
    }
    pick_matches(facts, found.sets[static_cast<std::size_t>(RuleSource::theme)], RuleSource::theme);
    if (facts.user_rules != nullptr) {
        (*facts.user_rules)
            .pick_matches(facts, found.sets[static_cast<std::size_t>(RuleSource::user)], RuleSource::user);
    }
    if (facts.look_rules != nullptr) {
        (*facts.look_rules)
            .pick_matches(facts, found.sets[static_cast<std::size_t>(RuleSource::look)], RuleSource::look);
    }
    if (facts.inline_rules != nullptr) {
        const std::size_t inline_set = static_cast<std::size_t>(RuleSource::inline_style);
        (*facts.inline_rules).pick_matches(facts, found.sets[inline_set], RuleSource::inline_style);
    }
}

bool CompiledThemeRules::index_agrees(const PartFacts& facts) const noexcept {
    const std::array<const CompiledThemeRules*, rule_source_count> sets{this, facts.user_rules, facts.look_rules,
                                                                      facts.inline_rules};
    for (std::size_t source_index = 0U; source_index < rule_source_count; ++source_index) {
        const CompiledThemeRules* const set = sets[source_index];
        if (set == nullptr) {
            continue;
        }
        const RuleSource source = static_cast<RuleSource>(source_index);
        SetMatches picked{};
        (*set).pick_matches(facts, picked, source);
        // A set past a bound is scanned by the reference itself.
        if (picked.scan) {
            continue;
        }
        std::size_t next = 0U;
        for (std::size_t position = 0U; position < (*set).rules_.size(); ++position) {
            const bool by_reference = matches((*set).rules_[position], facts, source);
            const bool by_index = next < picked.count && picked.picks[next] == position;
            if (by_reference != by_index) {
                return false;
            }
            if (by_index) {
                next = next + 1U;
            }
        }
        if (next != picked.count) {
            return false;
        }
    }
    return true;
}

bool CompiledThemeRules::ancestor_states_agree(const PartFacts& facts) const noexcept {
    if (facts.ancestor_states == nullptr) {
        return true;
    }
    const std::array<const CompiledThemeRules*, rule_source_count> sets{this, facts.user_rules, facts.look_rules,
                                                                      facts.inline_rules};
    for (std::size_t source_index = 0U; source_index < rule_source_count; ++source_index) {
        const CompiledThemeRules* const set = sets[source_index];
        if (set == nullptr || !(*facts.ancestor_states).given[source_index]) {
            continue;
        }
        const RuleSource source = static_cast<RuleSource>(source_index);
        for (const CompiledRule& rule : (*set).rules_) {
            if (rule.selector.ancestors.empty()) {
                continue;
            }
            if (ancestors_hold(rule, facts, source) != ancestors_match(rule, facts)) {
                return false;
            }
        }
    }
    return true;
}

} // namespace gui_forms
