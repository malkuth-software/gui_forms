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
// Lifetime. Rows borrow declarations from the compiled rules they were
// made from, and are found only through those rules' serials, which no
// later compilation takes. A root clears its rows when a rule set it uses
// goes away (clear), and they clear themselves at maximum_rows. A returned
// reference is good until the next call on the same StyleRows.
//
// Execution: the root's thread only. Not copied, not moved.

#include "gui_forms/engine/theme_rules/theme_rules.hpp"

#include <stxlib/hash_map.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace gui_forms::detail {

class StyleRows final {
public:
    // Kept rows, of both kinds together, before everything is cleared.
    static constexpr std::size_t maximum_rows = 2048U;

    // A control as the rules see it. `id` 0 is a control no key could be
    // made for; its asks are answered afresh. A subject from before the
    // last clear is found again by the next ask that carries it.
    struct Subject final {
        std::uint32_t id{};
        std::uint32_t generation{};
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

    // The subject of the control `facts` describe: `rules` and the facts'
    // user theme, look and inline style, and the facts' control type,
    // stable ID, classes, media and ancestors. The facts' part, role,
    // states, surface, family and item are not read.
    [[nodiscard]] Subject subject_of(const CompiledThemeRules& rules,
                                     const CompiledThemeRules::PartFacts& facts) noexcept;

    // rules.resolve(facts), kept. `control` is the facts' control's subject; it is
    // brought up to date when it is from before a clear.
    [[nodiscard]] const CompiledThemeRules::Resolution& part(const CompiledThemeRules& rules, Subject& control,
                                                             const CompiledThemeRules::PartFacts& facts) noexcept;
    // rules.resolve_recipe_fields(facts), kept likewise.
    [[nodiscard]] const CompiledThemeRules::RecipeResolution& recipe(
        const CompiledThemeRules& rules, Subject& control, const CompiledThemeRules::PartFacts& facts) noexcept;

    // Forgets every row, entry, subject and name.
    void clear() noexcept;

    [[nodiscard]] const Counters& counters() const noexcept { return counters_; }
    [[nodiscard]] std::size_t row_count() const noexcept { return parts_.count() + recipes_.count(); }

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
    // The number of the pair (`from`, `word`), or no_key.
    [[nodiscard]] std::uint32_t step(std::uint32_t from, std::uint32_t word) noexcept;
    [[nodiscard]] std::uint32_t step_wide(std::uint32_t from, std::uint64_t word) noexcept;
    // The entry of the part `facts` name under the subject `control`, made on its
    // first ask; null where no key can be made.
    [[nodiscard]] const Entry* entry(const CompiledThemeRules& rules, std::uint32_t control,
                                     const CompiledThemeRules::PartFacts& facts) noexcept;
    // A row's key under `found`: the entry, the facts' states under its
    // tested bits, and whether forced high contrast holds.
    [[nodiscard]] static std::uint64_t row_key(const Entry& found,
                                               const CompiledThemeRules::PartFacts& facts) noexcept;
    // Brings `control` up to date and clears at the row bound.
    void prepare(const CompiledThemeRules& rules, Subject& control, const CompiledThemeRules::PartFacts& facts) noexcept;

    stxlib::HashTextIndex symbols_{};
    stxlib::HashIndex chain_{};
    stxlib::HashMap<Entry> entries_{};
    stxlib::HashMap<CompiledThemeRules::Resolution> parts_{};
    stxlib::HashMap<CompiledThemeRules::RecipeResolution> recipes_{};
    std::array<SeenName, 64> seen_{};
    std::uint32_t next_entry_{1U};
    std::uint32_t generation_{1U};
    Counters counters_{};
    // Where an ask that cannot keep its row puts it.
    CompiledThemeRules::Resolution scratch_part_{};
    CompiledThemeRules::RecipeResolution scratch_recipe_{};
};

} // namespace gui_forms::detail
