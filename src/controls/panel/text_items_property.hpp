#pragma once

// The `items` property of a control that holds an ordered list of text
// items (ListBox, CheckedListBox, DomainUpDown; owner decision FD6-4): a
// collection of "String" text values, as ComboBox's `items` is. Internal to
// the controls library.

#include "gui_forms/binding/property_spec/property_spec.hpp"
#include "gui_forms/binding/value/binding_value.hpp"
#include "gui_forms/binding/value/property_collection_value/property_collection_value.hpp"
#include "gui_forms/dirty.hpp"

#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::text_items_property {

// The default: no items.
[[nodiscard]] inline BindingValue no_items() {
    BindingValue value{make_property_collection("String", BindingValueKind::text, {})};
    return value;
}

// The table data: a content-serialized, non-bindable collection whose
// default is empty; a change remeasures, repaints and republishes semantics.
// The default's maker is named in a constant (a table entry the
// registry calls, never a call made here).
[[nodiscard]] constexpr PropertySpec spec(std::string_view description) noexcept {
    constexpr PropertyDefault made_default = PropertyDefault::made(&no_items);
    const PropertySpec items{
        .name = "items",
        .kind = BindingValueKind::collection,
        .category = "Data",
        .description = description,
        .default_value = made_default,
        .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
        .operations = {true, true, true, false},
        .bindable = false,
        .serialization_visibility = PropertySerializationVisibility::content,
    };
    return items;
}

// The property's value of `items`.
[[nodiscard]] inline BindingValue value_of(std::span<const std::string> items) {
    std::vector<BindingValue> values{};
    values.reserve(items.size());
    for (const std::string& item : items) {
        values.emplace_back(item);
    }
    BindingValue value{make_property_collection("String", BindingValueKind::text, std::move(values))};
    return value;
}

// The items `value` holds. Throws std::invalid_argument, naming `owner`,
// when it is not a collection of text.
[[nodiscard]] inline std::vector<std::string> items_of(const BindingValue& value, std::string_view owner) {
    const PropertyCollectionValue* collection = std::get_if<PropertyCollectionValue>(&value);
    if (collection == nullptr || !*collection || (*collection).item_kind() != BindingValueKind::text) {
        throw std::invalid_argument(std::string(owner) + ".Items requires a homogeneous text collection");
    }
    const std::span<const BindingValue> values = property_collection_items(*collection);
    std::vector<std::string> items{};
    items.reserve(values.size());
    for (const BindingValue& item : values) {
        items.push_back(std::get<std::string>(item));
    }
    return items;
}

} // namespace gui_forms::text_items_property
