#include "gui_forms/binding/property_spec/property_spec.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace gui_forms {

std::optional<BindingValue> property_default_value(const PropertyDefault& value) {
    const PropertyDefault::Form& form = value.form();
    if (std::holds_alternative<PropertyNoDefault>(form)) {
        return std::nullopt;
    }
    if (std::holds_alternative<PropertyNullDefault>(form)) {
        return BindingValue{};
    }
    if (const bool* flag = std::get_if<bool>(&form)) {
        return BindingValue{*flag};
    }
    if (const std::int64_t* whole = std::get_if<std::int64_t>(&form)) {
        return BindingValue{*whole};
    }
    if (const std::uint64_t* count = std::get_if<std::uint64_t>(&form)) {
        return BindingValue{*count};
    }
    if (const double* number = std::get_if<double>(&form)) {
        return BindingValue{*number};
    }
    if (const PropertyTextDefault* text = std::get_if<PropertyTextDefault>(&form)) {
        BindingValue literal{std::string((*text).text)};
        return literal;
    }
    if (const Point* point = std::get_if<Point>(&form)) {
        return BindingValue{*point};
    }
    if (const Size* size = std::get_if<Size>(&form)) {
        return BindingValue{*size};
    }
    if (const Rect* rect = std::get_if<Rect>(&form)) {
        return BindingValue{*rect};
    }
    if (const Insets* insets = std::get_if<Insets>(&form)) {
        return BindingValue{*insets};
    }
    if (const Color* color = std::get_if<Color>(&form)) {
        return BindingValue{*color};
    }
    if (const ImageId* image = std::get_if<ImageId>(&form)) {
        return BindingValue{*image};
    }
    if (const PropertyEnumeratorDefault* enumerator = std::get_if<PropertyEnumeratorDefault>(&form)) {
        BindingValue choice{PropertyEnumValue{std::string((*enumerator).type_name), std::string((*enumerator).name),
                                              (*enumerator).value}};
        return choice;
    }
    // The one form left: a default made by a function.
    const PropertyMadeDefault& made = std::get<PropertyMadeDefault>(form);
    BindingValue built = made.make();
    return built;
}

PropertyDescriptor property_spec_descriptor(const PropertySpec& spec) {
    PropertyDescriptor descriptor;
    descriptor.name = std::string(spec.name);
    descriptor.kind = spec.kind;
    descriptor.category = std::string(spec.category);
    descriptor.description = std::string(spec.description);
    descriptor.default_value = property_default_value(spec.default_value);
    descriptor.invalidation_effects = spec.effects;
    descriptor.invalidates_subtree = spec.invalidates_subtree;
    descriptor.bindable = spec.bindable;
    descriptor.browsable = spec.browsable;
    descriptor.nullable = spec.nullable;
    descriptor.content_value = spec.content_value;
    descriptor.assignable_member = spec.assignable_member;
    descriptor.serialization_visibility = spec.serialization_visibility;
    descriptor.binding_direction = spec.binding_direction;
    descriptor.range = spec.range;
    if (spec.enumeration != nullptr) {
        descriptor.enumeration = spec.enumeration();
    }
    PropertyDescriptor checked = property_table_descriptor(std::move(descriptor), spec.operations);
    return checked;
}

std::shared_ptr<const PropertyEnumDescriptor> make_property_enumeration(const PropertyEnumerationSpec& spec) {
    std::vector<PropertyEnumChoice> choices;
    choices.reserve(spec.choices.size());
    for (const PropertyEnumChoiceSpec& choice : spec.choices) {
        choices.push_back(PropertyEnumChoice{std::string(choice.name), choice.value});
    }
    PropertyEnumDescriptor described{std::string(spec.type_name), std::move(choices), spec.flags};
    std::shared_ptr<const PropertyEnumDescriptor> made =
        detail::make_library_shared<const PropertyEnumDescriptor>(std::move(described));
    return made;
}

BindingValue enumeration_to_binding(std::int64_t number,
                                    const std::shared_ptr<const PropertyEnumDescriptor>& enumeration) {
    PropertyDescriptor descriptor;
    descriptor.kind = BindingValueKind::enumeration;
    descriptor.enumeration = enumeration;
    const std::optional<BindingValue> converted = convert_property_value(BindingValue{number}, descriptor);
    if (!converted) {
        detail::fail_retained_enumerator(descriptor);
    }
    return *converted;
}

namespace {

// Whether `value` satisfies the lower numeric bound.
bool above_minimum(const PropertyRangeBounds& bounds, double value) noexcept {
    if (bounds.minimum_exclusive) {
        return value > bounds.minimum;
    }
    return value >= bounds.minimum;
}

bool below_maximum(const PropertyRangeBounds& bounds, double value) noexcept {
    if (bounds.maximum_exclusive) {
        return value < bounds.maximum;
    }
    return value <= bounds.maximum;
}

} // namespace

bool value_within_bounds(const PropertyRangeBounds& bounds, double value,
                         const std::optional<double> minimum_property_value,
                         const std::optional<double> maximum_property_value) noexcept {
    if (!std::isfinite(value)) {
        return false;
    }
    // `none`, where the property has one, is in range whatever the bounds say.
    if (bounds.none.has_value() && value == *bounds.none) {
        return true;
    }
    if (!above_minimum(bounds, value) || !below_maximum(bounds, value)) {
        return false;
    }
    const bool minimum_known = !bounds.minimum_property.empty() && minimum_property_value.has_value();
    if (minimum_known && value < *minimum_property_value) {
        return false;
    }
    // A requested index past the count is kept and read as the fallback.
    if (bounds.read_against_count) {
        return true;
    }
    const bool maximum_known = !bounds.maximum_property.empty() && maximum_property_value.has_value();
    if (!maximum_known) {
        return true;
    }
    if (bounds.maximum_property_exclusive) {
        const bool below = value < *maximum_property_value;
        return below;
    }
    const bool at_most = value <= *maximum_property_value;
    return at_most;
}

} // namespace gui_forms
