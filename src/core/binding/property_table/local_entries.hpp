#pragma once

#include "../../collections/array.hpp"
#include "gui_forms/binding/property_table/property_table.hpp"

#include <algorithm>

namespace gui_forms {

// The source records belong to a single class. Only the complete inherited
// table crosses the SDK seam, where its type and slot order are fixed.
template <std::size_t Count>
[[nodiscard]] consteval bool property_names_distinct(const stx::Array<PropertyEntry, Count>& entries) {
    stx::View<const PropertyEntry> suffix = entries.view();
    for (const PropertyEntry& entry : entries.view()) {
        // The prefix discards this entry, leaving each unordered pair once.
        static_cast<void>(suffix.take(1));
        for (const PropertyEntry& later : suffix) {
            if (entry.name == later.name) {
                return false;
            }
        }
    }
    return true;
}

template <std::size_t BaseCount, std::size_t OwnCount>
[[nodiscard]] constexpr std::array<PropertyEntry, BaseCount + OwnCount> join_property_tables(
    const std::array<PropertyEntry, BaseCount>& base, const stx::Array<PropertyEntry, OwnCount>& own) {
    static_assert(OwnCount <= SIZE_MAX - BaseCount);
    std::array<PropertyEntry, BaseCount + OwnCount> result{};
    const typename std::array<PropertyEntry, BaseCount + OwnCount>::iterator first =
        std::copy(base.begin(), base.end(), result.begin());
    std::copy(own.begin(), own.end(), first);
    return result;
}

template <std::size_t BaseCount, std::size_t OverrideCount>
[[nodiscard]] constexpr std::array<PropertyEntry, BaseCount> override_property_entries(
    const std::array<PropertyEntry, BaseCount>& base, const stx::Array<PropertyEntry, OverrideCount>& overrides) {
    std::array<PropertyEntry, BaseCount> result = base;
    for (const PropertyEntry& replacement : overrides.view()) {
        bool replaced = false;
        for (PropertyEntry& slot : result) {
            if (slot.name == replacement.name) {
                slot = replacement;
                replaced = true;
            }
        }
        if (!replaced) {
            detail::fail_property_override();
        }
    }
    return result;
}

} // namespace gui_forms
