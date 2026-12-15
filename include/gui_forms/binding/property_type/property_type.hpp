#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/binding/type_tag/type_tag.hpp"
#include "gui_forms/binding/value/binding_value.hpp"
#include "gui_forms/types.hpp"
#include <stxlib/optional.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <variant>

namespace gui_forms {

// A property's runtime type: the binding
// kind, whether empty is a value, and an enumeration's finite choice set.
// `(*c).visible.type()` returns it; `as_type(type)` converts to it.
struct GUI_FORMS_API PropertyType final {
    BindingValueKind kind{BindingValueKind::null};
    bool nullable{};
    std::shared_ptr<const PropertyEnumDescriptor> enumeration;
};

// Converts `value` to `target` with the property conversion rules
// (convert_property_value: the one conversion table). Nullopt when the
// value has no form of that type.
[[nodiscard]] GUI_FORMS_API std::optional<BindingValue> convert_to_property_type(const BindingValue& value,
                                                                   const PropertyType& target);

// One specialization per property value type: its PropertyType (type()),
// its BindingValue form (to_binding()) and back (from_binding(), given a
// value already converted to type(); a value outside a narrower type
// throws std::invalid_argument). There is no primary definition,
// so a value type without an entry still works as a cell's storage but not
// with type() or as_type(). Enumerations' entries live beside their
// declaring class (their choice sets are its descriptors).
template <typename Value>
struct PropertyValueTraits;

template <>
struct PropertyValueTraits<bool> {
    static PropertyType type() { return PropertyType{BindingValueKind::boolean, false, nullptr}; }
    static BindingValue to_binding(bool value) { return BindingValue{value}; }
    static bool from_binding(const BindingValue& value) { return std::get<bool>(value); }
};

template <>
struct PropertyValueTraits<std::int32_t> {
    static PropertyType type() { return PropertyType{BindingValueKind::signed_integer, false, nullptr}; }
    static BindingValue to_binding(std::int32_t value) { return BindingValue{std::int64_t{value}}; }
    static std::int32_t from_binding(const BindingValue& value) {
        const std::int64_t wide = std::get<std::int64_t>(value);
        if (wide < std::numeric_limits<std::int32_t>::min() || wide > std::numeric_limits<std::int32_t>::max()) {
            throw std::invalid_argument("GUI.Forms property value is outside int32");
        }
        return static_cast<std::int32_t>(wide);
    }
};

template <>
struct PropertyValueTraits<std::int64_t> {
    static PropertyType type() { return PropertyType{BindingValueKind::signed_integer, false, nullptr}; }
    static BindingValue to_binding(std::int64_t value) { return BindingValue{value}; }
    static std::int64_t from_binding(const BindingValue& value) { return std::get<std::int64_t>(value); }
};

template <>
struct PropertyValueTraits<std::uint8_t> {
    static PropertyType type() { return PropertyType{BindingValueKind::unsigned_integer, false, nullptr}; }
    static BindingValue to_binding(std::uint8_t value) { return BindingValue{std::uint64_t{value}}; }
    static std::uint8_t from_binding(const BindingValue& value) {
        const std::uint64_t wide = std::get<std::uint64_t>(value);
        if (wide > std::numeric_limits<std::uint8_t>::max()) {
            throw std::invalid_argument("GUI.Forms property value is outside uint8");
        }
        return static_cast<std::uint8_t>(wide);
    }
};

template <>
struct PropertyValueTraits<std::uint32_t> {
    static PropertyType type() { return PropertyType{BindingValueKind::unsigned_integer, false, nullptr}; }
    static BindingValue to_binding(std::uint32_t value) { return BindingValue{std::uint64_t{value}}; }
    static std::uint32_t from_binding(const BindingValue& value) {
        const std::uint64_t wide = std::get<std::uint64_t>(value);
        if (wide > std::numeric_limits<std::uint32_t>::max()) {
            throw std::invalid_argument("GUI.Forms property value is outside uint32");
        }
        return static_cast<std::uint32_t>(wide);
    }
};

template <>
struct PropertyValueTraits<std::uint64_t> {
    static PropertyType type() { return PropertyType{BindingValueKind::unsigned_integer, false, nullptr}; }
    static BindingValue to_binding(std::uint64_t value) { return BindingValue{value}; }
    static std::uint64_t from_binding(const BindingValue& value) { return std::get<std::uint64_t>(value); }
};

// std::size_t where it is a type of its own: macOS's unsigned long beside
// std::uint64_t's unsigned long long. A count property stores it
// (TextBox::maximum_length); where std::size_t is std::uint64_t (Linux,
// Windows) the constraint fails and the entry above serves it.
template <typename Value>
    requires(std::is_same_v<Value, std::size_t> && !std::is_same_v<Value, std::uint64_t>)
struct PropertyValueTraits<Value> {
    static PropertyType type() { return PropertyType{BindingValueKind::unsigned_integer, false, nullptr}; }
    static BindingValue to_binding(Value value) { return BindingValue{static_cast<std::uint64_t>(value)}; }
    static Value from_binding(const BindingValue& value) {
        const std::uint64_t wide = std::get<std::uint64_t>(value);
        // Only a narrower std::size_t can refuse; a 64-bit one holds every value.
        if constexpr (sizeof(Value) < sizeof(std::uint64_t)) {
            if (wide > std::numeric_limits<Value>::max()) {
                throw std::invalid_argument("GUI.Forms property value is outside size_t");
            }
        }
        return static_cast<Value>(wide);
    }
};

template <>
struct PropertyValueTraits<float> {
    static PropertyType type() { return PropertyType{BindingValueKind::number, false, nullptr}; }
    static BindingValue to_binding(float value) { return BindingValue{static_cast<double>(value)}; }
    static float from_binding(const BindingValue& value) {
        const double wide = std::get<double>(value);
        return static_cast<float>(wide);
    }
};

template <>
struct PropertyValueTraits<double> {
    static PropertyType type() { return PropertyType{BindingValueKind::number, false, nullptr}; }
    static BindingValue to_binding(double value) { return BindingValue{value}; }
    static double from_binding(const BindingValue& value) { return std::get<double>(value); }
};

template <>
struct PropertyValueTraits<std::string> {
    static PropertyType type() { return PropertyType{BindingValueKind::text, false, nullptr}; }
    static BindingValue to_binding(const std::string& value) { return BindingValue{value}; }
    static std::string from_binding(const BindingValue& value) { return std::get<std::string>(value); }
};

template <>
struct PropertyValueTraits<Point> {
    static PropertyType type() { return PropertyType{BindingValueKind::point, false, nullptr}; }
    static BindingValue to_binding(Point value) { return BindingValue{value}; }
    static Point from_binding(const BindingValue& value) { return std::get<Point>(value); }
};

template <>
struct PropertyValueTraits<Size> {
    static PropertyType type() { return PropertyType{BindingValueKind::size, false, nullptr}; }
    static BindingValue to_binding(Size value) { return BindingValue{value}; }
    static Size from_binding(const BindingValue& value) { return std::get<Size>(value); }
};

template <>
struct PropertyValueTraits<Rect> {
    static PropertyType type() { return PropertyType{BindingValueKind::rectangle, false, nullptr}; }
    static BindingValue to_binding(Rect value) { return BindingValue{value}; }
    static Rect from_binding(const BindingValue& value) { return std::get<Rect>(value); }
};

template <>
struct PropertyValueTraits<Insets> {
    static PropertyType type() { return PropertyType{BindingValueKind::insets, false, nullptr}; }
    static BindingValue to_binding(Insets value) { return BindingValue{value}; }
    static Insets from_binding(const BindingValue& value) { return std::get<Insets>(value); }
};

template <>
struct PropertyValueTraits<Color> {
    static PropertyType type() { return PropertyType{BindingValueKind::color, false, nullptr}; }
    static BindingValue to_binding(Color value) { return BindingValue{value}; }
    static Color from_binding(const BindingValue& value) { return std::get<Color>(value); }
};

template <>
struct PropertyValueTraits<FontSpec> {
    static PropertyType type() { return PropertyType{BindingValueKind::font, false, nullptr}; }
    static BindingValue to_binding(const FontSpec& value) { return BindingValue{value}; }
    static FontSpec from_binding(const BindingValue& value) { return std::get<FontSpec>(value); }
};

template <>
struct PropertyValueTraits<ImageId> {
    static PropertyType type() { return PropertyType{BindingValueKind::image, false, nullptr}; }
    static BindingValue to_binding(ImageId value) { return BindingValue{value}; }
    static ImageId from_binding(const BindingValue& value) { return std::get<ImageId>(value); }
};

// Milliseconds travel as a signed count.
template <>
struct PropertyValueTraits<std::chrono::milliseconds> {
    static PropertyType type() { return PropertyType{BindingValueKind::signed_integer, false, nullptr}; }
    static BindingValue to_binding(std::chrono::milliseconds value) {
        return BindingValue{static_cast<std::int64_t>(value.count())};
    }
    static std::chrono::milliseconds from_binding(const BindingValue& value) {
        const std::int64_t count = std::get<std::int64_t>(value);
        return std::chrono::milliseconds{count};
    }
};

// An optional value is its value's type, nullable; empty is null.
template <typename Value>
struct PropertyValueTraits<std::optional<Value>> {
    static PropertyType type() {
        PropertyType described = PropertyValueTraits<Value>::type();
        described.nullable = true;
        return described;
    }
    static BindingValue to_binding(const std::optional<Value>& value) {
        if (!value) {
            return BindingValue{};
        }
        const BindingValue present = PropertyValueTraits<Value>::to_binding(*value);
        return present;
    }
    static std::optional<Value> from_binding(const BindingValue& value) {
        if (std::holds_alternative<std::monostate>(value)) {
            return std::nullopt;
        }
        std::optional<Value> present = PropertyValueTraits<Value>::from_binding(value);
        return present;
    }
};

// STXlib's owned optional (D15), the same: its value's type, nullable;
// absent is null. The standard form above stays for values whose copy can
// throw (std::string), which cannot be held in stxlib::Optional yet.
template <typename Value>
struct PropertyValueTraits<stxlib::Optional<Value>> {
    static PropertyType type() {
        PropertyType described = PropertyValueTraits<Value>::type();
        described.nullable = true;
        return described;
    }
    static BindingValue to_binding(const stxlib::Optional<Value>& value) {
        const Value* present = value.value();
        if (present == nullptr) {
            return BindingValue{};
        }
        const BindingValue converted = PropertyValueTraits<Value>::to_binding(*present);
        return converted;
    }
    static stxlib::Optional<Value> from_binding(const BindingValue& value) {
        if (std::holds_alternative<std::monostate>(value)) {
            return stxlib::Optional<Value>::none();
        }
        Value converted = PropertyValueTraits<Value>::from_binding(value);
        stxlib::Optional<Value> present = stxlib::Optional<Value>::of(static_cast<Value&&>(converted));
        return present;
    }
};

namespace types {

inline constexpr TypeTag<bool> boolean{};
inline constexpr TypeTag<std::int32_t> int32{};
inline constexpr TypeTag<std::int64_t> int64{};
inline constexpr TypeTag<std::uint32_t> uint32{};
inline constexpr TypeTag<std::uint64_t> uint64{};
inline constexpr TypeTag<float> float32{};
inline constexpr TypeTag<double> float64{};
inline constexpr TypeTag<std::string> string{};
inline constexpr TypeTag<Point> point{};
inline constexpr TypeTag<Size> size{};
inline constexpr TypeTag<Rect> rect{};
inline constexpr TypeTag<Insets> insets{};
inline constexpr TypeTag<Color> color{};
inline constexpr TypeTag<FontSpec> font_spec{};
inline constexpr TypeTag<ImageId> image_id{};
inline constexpr TypeTag<std::chrono::milliseconds> milliseconds{};
inline constexpr TypeTag<BindingValue> binding_value{};
inline constexpr TypeTag<stxlib::Optional<Color>> optional_color{};

} // namespace types

namespace detail {

template <typename Value>
inline constexpr bool property_integer = std::is_same_v<Value, std::int32_t> ||
                                         std::is_same_v<Value, std::int64_t> ||
                                         std::is_same_v<Value, std::uint32_t> ||
                                         std::is_same_v<Value, std::uint64_t>;

// A value type whose binding form is a plain number (the index types in
// property_index.hpp): `Number` names that number and `number(value)`
// gives it. as_type converts such a value as its number, so a raw read of
// RequestedIndex is `as_type(types::uint32)` and of SelectionIndex
// `as_type(types::int64)`, the same path as any other property; there is
// no bespoke accessor. A type without a specialization has no number form.
template <typename Value>
struct PropertyNumberForm {
    static constexpr bool present = false;
};

// Whether From converts to To without a possible failure (study section
// 15): the identity, widening integers, an integer to float64, anything to
// string or to binding_value, an enumeration to int64.
template <typename From, typename To>
inline constexpr bool total_plain_property_conversion =
    std::is_same_v<From, To> ||
    (std::is_same_v<From, std::int32_t> && std::is_same_v<To, std::int64_t>) ||
    (std::is_same_v<From, std::uint32_t> && std::is_same_v<To, std::uint64_t>) ||
    (std::is_same_v<From, std::uint32_t> && std::is_same_v<To, std::int64_t>) ||
    (property_integer<From> && std::is_same_v<To, double>) ||
    std::is_same_v<To, std::string> || std::is_same_v<To, BindingValue> ||
    (std::is_enum_v<From> && std::is_same_v<To, std::int64_t>);

// A value with a number form converts as that number does.
template <typename From, typename To>
[[nodiscard]] consteval bool total_number_form_conversion() {
    if constexpr (PropertyNumberForm<From>::present) {
        using Number = typename PropertyNumberForm<From>::Number;
        return total_plain_property_conversion<Number, To>;
    } else {
        return false;
    }
}

template <typename From, typename To>
inline constexpr bool total_property_conversion =
    total_plain_property_conversion<From, To> || total_number_form_conversion<From, To>();

// The tag conversion: the same results as the descriptor conversion of the
// pair (property_type_tests compares them), without building a
// BindingValue where a cast is the rule.
template <typename To, typename From>
[[nodiscard]] To convert_property_total(const From& value) {
    static_assert(total_property_conversion<From, To>,
                  "this conversion can fail: use as_type(PropertyType), which returns an explicit result");
    if constexpr (std::is_same_v<From, To>) {
        return value;
    } else if constexpr (std::is_same_v<To, BindingValue>) {
        BindingValue converted = PropertyValueTraits<From>::to_binding(value);
        return converted;
    } else if constexpr (std::is_same_v<To, std::string>) {
        const BindingValue general = PropertyValueTraits<From>::to_binding(value);
        std::string text = binding_value_to_string(general);
        return text;
    } else if constexpr (PropertyNumberForm<From>::present) {
        using Number = typename PropertyNumberForm<From>::Number;
        const Number number = PropertyNumberForm<From>::number(value);
        To converted = convert_property_total<To, Number>(number);
        return converted;
    } else if constexpr (std::is_enum_v<From>) {
        const std::int64_t number = static_cast<std::int64_t>(value);
        return number;
    } else {
        const To widened = static_cast<To>(value);
        return widened;
    }
}

// Whether a value already converted to Target's PropertyType fits Target:
// false only for a narrower integer outside its range, the one case where
// PropertyValueTraits<Target>::from_binding throws.
template <typename Target>
struct PropertyValueFit {
    [[nodiscard]] static bool fits(const BindingValue& value) {
        if constexpr (std::is_same_v<Target, std::int32_t>) {
            const std::int64_t wide = std::get<std::int64_t>(value);
            const bool inside = wide >= std::numeric_limits<std::int32_t>::min() &&
                                wide <= std::numeric_limits<std::int32_t>::max();
            return inside;
        } else if constexpr (std::is_same_v<Target, std::uint8_t> || std::is_same_v<Target, std::uint32_t>) {
            const std::uint64_t wide = std::get<std::uint64_t>(value);
            const bool inside = wide <= std::numeric_limits<Target>::max();
            return inside;
        } else {
            return true;
        }
    }
};

template <typename Value>
struct PropertyValueFit<std::optional<Value>> {
    [[nodiscard]] static bool fits(const BindingValue& value) {
        const bool fitting = std::holds_alternative<std::monostate>(value) || PropertyValueFit<Value>::fits(value);
        return fitting;
    }
};

template <typename Value>
struct PropertyValueFit<stxlib::Optional<Value>> {
    [[nodiscard]] static bool fits(const BindingValue& value) {
        const bool fitting = std::holds_alternative<std::monostate>(value) || PropertyValueFit<Value>::fits(value);
        return fitting;
    }
};

} // namespace detail

// The one property-value conversion path (STXC H1), for a value that is
// not in a cell: a binding value read from a table, a form document, a
// data source or the C ABI. A cell's own as_type is the same conversion.
//
// To a runtime type: `as_type(value, (*c).visible.type())`. Nullopt when
// the value has no form of that type (convert_to_property_type).
[[nodiscard]] inline std::optional<BindingValue> as_type(const BindingValue& value, const PropertyType& target) {
    std::optional<BindingValue> converted = convert_to_property_type(value, target);
    return converted;
}

// To a value type named by its tag: `as_type(value, types::int32)`. A
// binding value can hold anything, so every conversion can fail: nullopt
// when the value has no form of Target's type or lies outside a narrower
// Target. Needs a PropertyValueTraits entry for Target.
template <typename Target>
[[nodiscard]] std::optional<Target> as_type(const BindingValue& value, TypeTag<Target>) {
    const std::optional<BindingValue> converted = convert_to_property_type(value, PropertyValueTraits<Target>::type());
    if (!converted || !detail::PropertyValueFit<Target>::fits(*converted)) {
        return std::nullopt;
    }
    std::optional<Target> read = PropertyValueTraits<Target>::from_binding(*converted);
    return read;
}

} // namespace gui_forms
