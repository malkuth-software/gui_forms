#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/binding/property_range/property_range.hpp"
#include "gui_forms/binding/property_table/property_table.hpp"
#include "gui_forms/binding/value/binding_value.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/dirty.hpp"
#include "gui_forms/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <variant>

namespace gui_forms {

// The table template (STXC H2, the clone de-duplication): one property's
// table data as one constexpr record, PropertySpec, and one function
// template, describe_property<Spec>, that builds and checks its descriptor
// on first use. It replaces the hand-written and generated
// `<type>_<property>_descriptor()` / `describe_<type>_<property>()` pairs:
// a table entry names `&describe_property<badge_count_spec>`.
// tools/property_codemod.py writes the specs from the family configs.
//
//   constexpr PropertySpec badge_count_spec{
//       .name = "count",
//       .kind = BindingValueKind::unsigned_integer,
//       .category = "Appearance",
//       .description = "The number the badge shows.",
//       .default_value = PropertyDefault::unsigned_integer(0U),
//       .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
//       .range = PropertyRange::whole_type(),
//       .operations = {true, true, false, false},
//       .assignable_member = true,
//   };
//
// The same for enumerations' choice sets (PropertyEnumerationSpec and
// property_enumeration<Spec>) and their PropertyValueTraits bodies
// (enumeration_to_binding and enumeration_from_binding).

// A default value as constexpr data. Text and enumerator names are string
// literals (static storage). A default with no literal form (a font, a
// collection) is `made`: a function building it, called once when the
// descriptor is built. `none` is no default at all; `null` is the null value
// of a nullable property.
struct GUI_FORMS_API PropertyNoDefault final {};
struct GUI_FORMS_API PropertyNullDefault final {};
struct GUI_FORMS_API PropertyTextDefault final {
    std::string_view text{};
};
struct GUI_FORMS_API PropertyEnumeratorDefault final {
    std::string_view type_name{};
    std::string_view name{};
    std::int64_t value{};
};
struct GUI_FORMS_API PropertyMadeDefault final {
    BindingValue (*make)(){};
};

class GUI_FORMS_API PropertyDefault final {
public:
    using Form = std::variant<PropertyNoDefault, PropertyNullDefault, bool, std::int64_t, std::uint64_t, double,
                              PropertyTextDefault, Point, Size, Rect, Insets, Color, ImageId, PropertyEnumeratorDefault,
                              PropertyMadeDefault>;

    constexpr PropertyDefault() noexcept : form_(PropertyNoDefault{}) {}

    [[nodiscard]] static constexpr PropertyDefault none() noexcept { return PropertyDefault{Form{PropertyNoDefault{}}}; }
    [[nodiscard]] static constexpr PropertyDefault null() noexcept { return PropertyDefault{Form{PropertyNullDefault{}}}; }
    [[nodiscard]] static constexpr PropertyDefault boolean(bool value) noexcept { return PropertyDefault{Form{value}}; }
    [[nodiscard]] static constexpr PropertyDefault signed_integer(std::int64_t value) noexcept {
        return PropertyDefault{Form{value}};
    }
    [[nodiscard]] static constexpr PropertyDefault unsigned_integer(std::uint64_t value) noexcept {
        return PropertyDefault{Form{value}};
    }
    [[nodiscard]] static constexpr PropertyDefault number(double value) noexcept { return PropertyDefault{Form{value}}; }
    [[nodiscard]] static constexpr PropertyDefault text(std::string_view value) noexcept {
        return PropertyDefault{Form{PropertyTextDefault{value}}};
    }
    [[nodiscard]] static constexpr PropertyDefault point(Point value) noexcept { return PropertyDefault{Form{value}}; }
    [[nodiscard]] static constexpr PropertyDefault size(Size value) noexcept { return PropertyDefault{Form{value}}; }
    [[nodiscard]] static constexpr PropertyDefault rectangle(Rect value) noexcept { return PropertyDefault{Form{value}}; }
    [[nodiscard]] static constexpr PropertyDefault insets(Insets value) noexcept { return PropertyDefault{Form{value}}; }
    [[nodiscard]] static constexpr PropertyDefault color(Color value) noexcept { return PropertyDefault{Form{value}}; }
    [[nodiscard]] static constexpr PropertyDefault image(ImageId value) noexcept { return PropertyDefault{Form{value}}; }
    [[nodiscard]] static constexpr PropertyDefault enumerator(std::string_view type_name, std::string_view name,
                                                              std::int64_t value) noexcept {
        return PropertyDefault{Form{PropertyEnumeratorDefault{type_name, name, value}}};
    }
    [[nodiscard]] static constexpr PropertyDefault made(BindingValue (*make)()) noexcept {
        return PropertyDefault{Form{PropertyMadeDefault{make}}};
    }

    // The stored form, for property_default_value.
    [[nodiscard]] constexpr const Form& form() const noexcept { return form_; }

private:
    explicit constexpr PropertyDefault(Form form) noexcept : form_(form) {}

    Form form_;
};

// The default as a descriptor holds it: nullopt for none.
[[nodiscard]] GUI_FORMS_API std::optional<BindingValue> property_default_value(const PropertyDefault& value);

// An enumeration's choice set getter, as PropertyDescriptor::enumeration's
// source: static storage, any thread.
using PropertyEnumerationSource = std::shared_ptr<const PropertyEnumDescriptor> (*)();

// One property's table data. Fields follow PropertyDescriptor's; each has
// the descriptor's default, so a spec names only what differs. `operations`
// says which table operations the entry has (property_table_descriptor
// derives resettable and change_notifications from it).
struct GUI_FORMS_API PropertySpec final {
    std::string_view name{};
    BindingValueKind kind{BindingValueKind::text};
    std::string_view category{"Behavior"};
    std::string_view description{};
    PropertyDefault default_value{};
    Dirty effects{Dirty::none};
    // The sane values of a numeric or index property (PropertyRange); the
    // gate requires one for every number, signed and unsigned integer.
    PropertyRange range{};
    PropertyOperations operations{true, true, false, false};
    PropertyEnumerationSource enumeration{};
    bool invalidates_subtree{};
    bool bindable{true};
    bool browsable{true};
    bool nullable{};
    bool content_value{};
    bool assignable_member{};
    PropertySerializationVisibility serialization_visibility{PropertySerializationVisibility::visible};
    PropertyBindingDirection binding_direction{PropertyBindingDirection::one_way};
};

// The checked descriptor of `spec` (property_table_descriptor's checks).
// Throws std::invalid_argument on a failed check, as that does.
[[nodiscard]] GUI_FORMS_API PropertyDescriptor property_spec_descriptor(const PropertySpec& spec);

// A table entry's describe(): the descriptor of `Spec`, built and checked
// once, on first use, and kept for the program's life. Spec: a constexpr
// PropertySpec with static storage. The descriptor and every text it holds
// are the process's (detail::ProcessStatic), whichever thread asks first.
template <const PropertySpec& Spec>
[[nodiscard]] const PropertyDescriptor& describe_property() {
    static const detail::ProcessStatic<const PropertyDescriptor> held{&property_spec_descriptor, Spec};
    const PropertyDescriptor& descriptor = held.get();
    return descriptor;
}

// One enumerator of an enumeration's choice set, as constexpr data.
struct GUI_FORMS_API PropertyEnumChoiceSpec final {
    std::string_view name{};
    std::int64_t value{};
};

// An enumeration's choice set as constexpr data: its registered type name,
// its choices (static storage) and whether it is a flags set.
struct GUI_FORMS_API PropertyEnumerationSpec final {
    std::string_view type_name{};
    std::span<const PropertyEnumChoiceSpec> choices{};
    bool flags{};
};

// The choice set of `spec` in its descriptor form, made in library memory.
[[nodiscard]] GUI_FORMS_API std::shared_ptr<const PropertyEnumDescriptor> make_property_enumeration(
    const PropertyEnumerationSpec& spec);

// An enumeration's choice set getter (a PropertyEnumerationSource): the
// descriptor of `Spec`, made once on first use and kept for the program's
// life, in the process's memory. Any thread may read it.
template <const PropertyEnumerationSpec& Spec>
[[nodiscard]] std::shared_ptr<const PropertyEnumDescriptor> property_enumeration() {
    static const detail::ProcessStatic<const std::shared_ptr<const PropertyEnumDescriptor>> held{
        &make_property_enumeration, Spec};
    std::shared_ptr<const PropertyEnumDescriptor> value = held.get();
    return value;
}

// An enumeration property's value in its BindingValue form: the
// enumerator of `enumeration` numbered `number`. A number outside the set
// can only come from corrupted storage (every write is checked against the
// set): it fails fast (detail::fail_retained_enumerator).
[[nodiscard]] GUI_FORMS_API BindingValue enumeration_to_binding(
    std::int64_t number, const std::shared_ptr<const PropertyEnumDescriptor>& enumeration);

// PropertyValueTraits<Enum>::to_binding's body.
template <typename Enum>
[[nodiscard]] BindingValue enumeration_value_to_binding(
    Enum value, const std::shared_ptr<const PropertyEnumDescriptor>& enumeration) {
    const std::int64_t number = static_cast<std::int64_t>(value);
    BindingValue general = enumeration_to_binding(number, enumeration);
    return general;
}

// PropertyValueTraits<Enum>::from_binding's body: `value` was already
// converted to the enumeration's kind.
template <typename Enum>
[[nodiscard]] Enum enumeration_value_from_binding(const BindingValue& value) {
    const PropertyEnumValue& choice = std::get<PropertyEnumValue>(value);
    const Enum typed = static_cast<Enum>(choice.value);
    return typed;
}

} // namespace gui_forms
