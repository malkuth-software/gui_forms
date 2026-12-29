#pragma once

// The remembered cascades of one surface root (style resolver, step 2).
//
// A part's cascade (CompiledThemeRules::resolve) is a function of what the
// part is: its rules, its control's type, ID, classes, media and ancestors,
// its own name, role and item, and its states. StyleRows keeps each
// cascade it is asked for and gives the kept one back, by reference, to
// every later ask with the same facts. Nothing is kept by address or by
// control: two controls the rules cannot tell apart share their rows.
//
// The key is built in steps, each one exact lookup of two numbers
// (stxlib::HashIndex; no collision can make two keys one):
// - a name is a number (its symbol);
// - a subject is a control as the rules see it. It is found when the
//   control's facts change, not at every ask, and the caller keeps it;
// - an entry is a subject's part: its name, role, surface, family and item.
//   It holds the states the part's matching can turn on (tested_states);
// - a row is an entry in one setting of those states.
// So an ask for a kept row is one name, one entry and one row lookup.
//
// An ask always gets the cascade of its facts. Where a key cannot be made
// (a name that is not UTF-8, storage refused, more tested states than a
// row key holds, rules that could not be indexed), the cascade is found
// afresh into a scratch row: slower, and the same answer.
//
// Ancestry (step 3). A control's place under its ancestors is a context:
// the ancestor states of the theme's and the user theme's rules
// (CompiledThemeRules::step_ancestor_states), kept once for every place
// the rules cannot tell apart. A control's context is found from its
// parent's and its own type, ID and classes, one remembered step; with no
// ancestor rules there is one context. A subject made under a context
// holds it in place of the chain of ancestors, and a cascade run for it
// reads the context's states, so nothing walks up the tree.
// The rule for an asker: an ask's subject carries either a current context
// (current()), or facts whose `ancestors` are filled. Contexts answer the
// theme's and the user theme's rules only: where the facts' look or
// inline style has ancestor compounds, `ancestors` are filled as well.
//
// Lifetime. Rows borrow declarations from the compiled rules they were
// made from, and are found only through those rules' serials, which no
// later compilation takes. A root clears its rows when a rule set it uses
// goes away (clear). At maximum_rows the rows, entries and subjects are
// forgotten, and the names and contexts are kept: a context goes only by
// clear, which the owner calls (also when names_full). A returned
// reference is good until the next call on the same StyleRows.
//
// Execution: the root's thread only. Not copied, not moved.

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/engine/theme_rules/theme_rules.hpp"

#include <stxlib/hash_map.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace gui_forms::detail {

class StyleRows final : public LibraryAllocated {
public:
    // Kept rows, of both kinds together, before everything is cleared.
    static constexpr std::size_t maximum_rows = 2048U;
    // Kept contexts; past it a new place has no context, and its asks
    // carry their ancestors.
    static constexpr std::size_t maximum_contexts = 4096U;
    // A rule set with more rules that have ancestor compounds has no
    // contexts.
    static constexpr std::size_t maximum_context_rules = 64U;

    // A place under ancestors. `id` 0 is no context.
    struct Context final {
        std::uint32_t id{};
        std::uint32_t generation{};
    };

    // A control as the rules see it. `id` 0 is a control no key could be
    // made for; its asks are answered afresh. A subject from before the
    // last clear is found again by the next ask that carries it.
    struct Subject final {
        std::uint32_t id{};
        std::uint32_t generation{};
        // The context of the control's parent (the root context for a
        // control with none), or no context.
        Context above{};
    };

    // How the asks were answered, since construction.
    struct Counters final {
        // Asks answered from a kept row.
        std::uint64_t kept{};
        // Asks that ran the cascade and kept its row.
        std::uint64_t produced{};
        // Asks that ran the cascade and could not keep it.
        std::uint64_t unkept{};
    };

    StyleRows() noexcept = default;
    StyleRows(const StyleRows&) = delete;
    StyleRows& operator=(const StyleRows&) = delete;
    StyleRows(StyleRows&&) = delete;
    StyleRows& operator=(StyleRows&&) = delete;
    ~StyleRows() = default;

    // Whether `context` can stand in for a chain of ancestors now.
    [[nodiscard]] bool current(Context context) const noexcept {
        return context.id != no_key && context.generation == context_generation_;
    }
    // The context above a control with no parent, under `rules` and the
    // user theme `user` (null for none); no context where none can be kept.
    [[nodiscard]] Context root_context(const CompiledThemeRules& rules, const CompiledThemeRules* user) noexcept;
    // The context below `control`, whose parent's is `above` (made under
    // the same `rules` and `user`): what its children are resolved under.
    // No context where `above` is not current or none can be kept.
    [[nodiscard]] Context child_context(const CompiledThemeRules& rules, const CompiledThemeRules* user,
                                        Context above, const AncestorFacts& control) noexcept;

    // Whether `context` is current and was made under `rules` and `user`:
    // a subject of theirs made under it holds it in place of ancestors.
    [[nodiscard]] bool context_serves(Context context, const CompiledThemeRules& rules,
                                      const CompiledThemeRules* user) noexcept;

    // The subject of the control `facts` describe: `rules` and the facts'
    // user theme, look and inline style, the facts' control type, stable
    // ID, classes and media, and its place: `above` where it is current,
    // else the facts' ancestors. The facts' part, role, states, surface,
    // family and item are not read.
    [[nodiscard]] Subject subject_of(const CompiledThemeRules& rules, const CompiledThemeRules::PartFacts& facts,
                                     Context above) noexcept;

    // rules.resolve(facts), kept. `control` is the facts' control's subject; it is
    // brought up to date when it is from before a clear.
    [[nodiscard]] const CompiledThemeRules::Resolution& part(const CompiledThemeRules& rules, Subject& control,
                                                             const CompiledThemeRules::PartFacts& facts) noexcept;
    // rules.resolve_recipe_fields(facts), kept likewise.
    [[nodiscard]] const CompiledThemeRules::RecipeResolution& recipe(
        const CompiledThemeRules& rules, Subject& control, const CompiledThemeRules::PartFacts& facts) noexcept;

    // Forgets every row, entry, subject, name and context. Contexts are
    // forgotten by this alone, never during an ask, so the owner can make
    // them again before the next one.
    void clear() noexcept;
    // Whether no more names can be numbered: asks that name a new one are
    // answered afresh until the owner clears.
    [[nodiscard]] bool names_full() const noexcept { return names_full_; }

    [[nodiscard]] const Counters& counters() const noexcept { return counters_; }
    [[nodiscard]] std::size_t row_count() const noexcept { return parts_.count() + recipes_.count(); }
    [[nodiscard]] std::size_t context_count() const noexcept { return contexts_.count(); }

private:
    // A subject's part. `number` names it in a row's key. `wide` is a part
    // whose rows are not kept: more tested states than a key holds, or
    // rules that could not be indexed for it.
    struct Entry final {
        std::uint32_t number{};
        std::uint64_t standard{};
        std::uint16_t custom{};
        bool wide{};
    };

    // One slot of the name cache: the text last seen at an address, and
    // its symbol.
    struct SeenName final {
        const char* data{};
        std::size_t size{};
        std::uint32_t symbol{};
    };

    // A step's result for "no key": storage refused, or a name not UTF-8.
    static constexpr std::uint32_t no_key = 0U;
    // The symbol of the empty name, and the start of every chain.
    static constexpr std::uint32_t first_key = 1U;
    static constexpr std::uint32_t last_generation = 0xFFFF'FFFFU;

    // The symbol of `name`: first_key for the empty name, no_key where it
    // cannot have one.
    [[nodiscard]] std::uint32_t symbol(std::string_view name) noexcept;
    // The number of the pair (`from`, `word`) in `chain`, or no_key.
    [[nodiscard]] static std::uint32_t step(stxlib::HashIndex& chain, std::uint32_t from,
                                            std::uint32_t word) noexcept;
    [[nodiscard]] static std::uint32_t step_wide(stxlib::HashIndex& chain, std::uint32_t from,
                                                 std::uint64_t word) noexcept;

    // `from` stepped by a control's or an item's names as the facts' four
    // rule sets see them: the sets' number (sets_number), then per set
    // present the numbers it knows the type, the ID and the classes by. A name no selector of a set writes
    // is no name to it, so parts that differ only in such names fold to
    // the same number, and share their rows. A set whose names are not
    // numbered, or more known classes than the fold holds, folds the names
    // themselves. no_key where a name cannot have a symbol.
    static constexpr std::size_t maximum_folded_classes = 16U;
    [[nodiscard]] std::uint32_t fold_names(std::uint32_t from, const CompiledThemeRules& rules,
                                           const CompiledThemeRules::PartFacts& facts, std::string_view type,
                                           std::string_view id, std::span<const std::string> classes) noexcept;

    // The number of four rule sets (the theme's, the user theme's, the
    // look's and the inline style's): which are present, then each present
    // set's serial, stepped in a chain of its own (sets_chain_). Every
    // control and item of a window folds under a few such tuples, so the
    // last ones are kept (sets_seen_) and a fold steps one word for its
    // sets, not two per set. no_key where it cannot be numbered.
    using RuleSets = std::array<const CompiledThemeRules*, 4>;
    [[nodiscard]] std::uint32_t sets_number(const RuleSets& sets) noexcept;
    struct SeenSets final {
        std::array<std::uint64_t, 4> serials{};
        std::uint32_t present{};
        std::uint32_t number{};
    };

    // A context's states: the theme's rules', then the user theme's.
    struct ContextStates final {
        std::uint64_t theme_serial{};
        std::uint64_t user_serial{};
        std::uint8_t theme_count{};
        std::uint8_t user_count{};
        std::array<std::uint8_t, maximum_context_rules> theme{};
        std::array<std::uint8_t, maximum_context_rules> user{};
    };
    // The context whose states are `states`, kept; no context where it
    // cannot be.
    [[nodiscard]] Context context_of(const ContextStates& states) noexcept;
    // The facts a cascade for `control` is run with: `facts`, and the
    // states of the subject's context where it has a current one made for
    // these rule sets.
    struct Placed final {
        CompiledThemeRules::PartFacts facts{};
        CompiledThemeRules::AncestorStates states{};
    };
    [[nodiscard]] const CompiledThemeRules::PartFacts& placed(const CompiledThemeRules& rules, const Subject& control,
                                                              const CompiledThemeRules::PartFacts& facts,
                                                              Placed& held) noexcept;
    // Forgets the rows, entries and subjects.
    void forget_rows() noexcept;
    // The entry of the part `facts` name under the subject `control`, made on its
    // first ask; null where no key can be made.
    [[nodiscard]] const Entry* entry(const CompiledThemeRules& rules, const Subject& control,
                                     const CompiledThemeRules::PartFacts& facts) noexcept;
    // A row's key under `found`: the entry, the facts' states under its
    // tested bits, and whether forced high contrast holds.
    [[nodiscard]] static std::uint64_t row_key(const Entry& found,
                                               const CompiledThemeRules::PartFacts& facts) noexcept;
    // Brings `control` up to date and clears at the row bound.
    void prepare(const CompiledThemeRules& rules, Subject& control, const CompiledThemeRules::PartFacts& facts) noexcept;

    stxlib::HashTextIndex symbols_{};
    stxlib::HashIndex chain_{};
    stxlib::HashIndex sets_chain_{};
    std::array<SeenSets, 8> sets_seen_{};
    std::size_t sets_next_{};
    stxlib::HashMap<Entry> entries_{};
    stxlib::HashMap<CompiledThemeRules::Resolution> parts_{};
    stxlib::HashMap<CompiledThemeRules::RecipeResolution> recipes_{};
    std::array<SeenName, 64> seen_{};
    std::uint32_t next_entry_{1U};
    std::uint32_t generation_{1U};
    // Contexts: their numbers and remembered steps, their states by
    // number, and the context a step leads to.
    stxlib::HashIndex context_chain_{};
    stxlib::HashMap<ContextStates> contexts_{};
    stxlib::HashMap<std::uint32_t> context_steps_{};
    std::uint32_t context_generation_{1U};
    bool names_full_{};
    Counters counters_{};
    // Where an ask that cannot keep its row puts it.
    CompiledThemeRules::Resolution scratch_part_{};
    CompiledThemeRules::RecipeResolution scratch_recipe_{};
};

} // namespace gui_forms::detail
