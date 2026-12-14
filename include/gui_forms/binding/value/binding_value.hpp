#pragma once

#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/component.hpp"
#include "gui_forms/binding/property_range/property_range.hpp"
#include "gui_forms/binding/value/binding_value_kind/binding_value_kind.hpp"
#include "gui_forms/binding/value/property_collection_value/property_collection_value.hpp"
#include "gui_forms/binding/value/property_object_value/property_object_value.hpp"
#include "gui_forms/dirty.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/types.hpp"

#include <stxlib/optional.hpp>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace gui_forms {

struct GUI_FORMS_API PropertyEnumValue final {
    std::string type_name;
    std::string name;
    std::int64_t value{};
    friend bool operator==(const PropertyEnumValue& left,
                           const PropertyEnumValue& right) noexcept(noexcept(
        left.type_name == right.type_name && left.name == right.name &&
        left.value == right.value)) {
        return left.type_name == right.type_name && left.name == right.name &&
               left.value == right.value;
    }
};

struct PropertyObjectMember;
struct PropertyObjectData;
struct PropertyCollectionData;
struct PropertyEnumDescriptor;

using BindingValue = std::variant<std::monostate, bool, std::int64_t,
                                  std::uint64_t, double, std::string,
                                  Point, Size, Rect, Insets, Color, FontSpec,
                                  ImageId, PropertyEnumValue,
                                  PropertyObjectValue, PropertyCollectionValue>;

struct GUI_FORMS_API PropertyObjectMember final {
    std::string name;
    std::string description;
    BindingValue value;
    bool writable{true};
    // Optional schema is required when a member's current value is null and
    // may also pin conversion/editor services independently of its owner.
    stxlib::Optional<BindingValueKind> declared_kind{};
    bool nullable{};
    std::shared_ptr<const PropertyEnumDescriptor> enumeration{};
    std::vector<BindingValue> standard_values{};
    bool standard_values_exclusive{};
    std::string converter_name{};
    std::string editor_name{};
    friend bool operator==(const PropertyObjectMember& left,
                           const PropertyObjectMember& right) noexcept(noexcept(
        left.name == right.name && left.description == right.description &&
        left.value == right.value && left.writable == right.writable &&
        left.declared_kind == right.declared_kind &&
        left.nullable == right.nullable &&
        left.enumeration == right.enumeration &&
        left.standard_values == right.standard_values &&
        left.standard_values_exclusive == right.standard_values_exclusive &&
        left.converter_name == right.converter_name &&
        left.editor_name == right.editor_name)) {
        return left.name == right.name &&
               left.description == right.description &&
               left.value == right.value && left.writable == right.writable &&
               left.declared_kind == right.declared_kind &&
               left.nullable == right.nullable &&
               left.enumeration == right.enumeration &&
               left.standard_values == right.standard_values &&
               left.standard_values_exclusive ==
                   right.standard_values_exclusive &&
               left.converter_name == right.converter_name &&
               left.editor_name == right.editor_name;
    }
};

struct GUI_FORMS_API PropertyObjectData final {
    std::string type_name;
    std::vector<PropertyObjectMember> members;
};

struct GUI_FORMS_API PropertyCollectionData final {
    std::string item_type_name;
    BindingValueKind item_kind{BindingValueKind::text};
    std::vector<BindingValue> items;
};

inline constexpr std::size_t maximum_property_value_depth = 8U;
inline constexpr std::size_t maximum_property_object_members = 256U;
inline constexpr std::size_t maximum_property_collection_items = 4096U;
inline constexpr std::size_t maximum_property_value_nodes = 8192U;

[[nodiscard]] GUI_FORMS_API PropertyObjectValue make_property_object(
    std::string type_name, std::vector<PropertyObjectMember> members);
[[nodiscard]] GUI_FORMS_API PropertyCollectionValue make_property_collection(
    std::string item_type_name, BindingValueKind item_kind,
    std::vector<BindingValue> items);
[[nodiscard]] GUI_FORMS_API std::span<const BindingValue> property_collection_items(
    const PropertyCollectionValue& value GUI_FORMS_LIFETIMEBOUND) noexcept;
[[nodiscard]] GUI_FORMS_API bool valid_property_value_tree(const BindingValue& value) noexcept;

[[nodiscard]] GUI_FORMS_API BindingValueKind binding_value_kind(
    const BindingValue& value) noexcept;
[[nodiscard]] GUI_FORMS_API std::string binding_value_to_string(const BindingValue& value);
[[nodiscard]] GUI_FORMS_API stxlib::Optional<bool> binding_value_to_bool(
    const BindingValue& value) noexcept;
[[nodiscard]] GUI_FORMS_API stxlib::Optional<std::int64_t> binding_value_to_signed(
    const BindingValue& value) noexcept;
[[nodiscard]] GUI_FORMS_API stxlib::Optional<std::uint64_t> binding_value_to_unsigned(
    const BindingValue& value) noexcept;
[[nodiscard]] GUI_FORMS_API stxlib::Optional<double> binding_value_to_number(
    const BindingValue& value) noexcept;
[[nodiscard]] GUI_FORMS_API std::optional<BindingValue> convert_binding_value(
    const BindingValue& value, BindingValueKind target_kind);

enum class PropertySerializationVisibility : std::uint8_t {
    hidden,
    visible,
    content,
};

// The current value's authorship is distinct from ShouldSerialize. An
// inherited or ambient value can differ from a default without becoming a
// local assignment.
enum class PropertyValueOrigin : std::uint8_t {
    defaulted,
    local,
    inherited,
    ambient,
    computed,
};

[[nodiscard]] GUI_FORMS_API std::string_view property_value_origin_name(
    PropertyValueOrigin origin) noexcept;

struct GUI_FORMS_API PropertyEnumChoice final {
    std::string name;
    std::int64_t value{};
    friend bool operator==(const PropertyEnumChoice& left,
                           const PropertyEnumChoice& right) noexcept(noexcept(
        left.name == right.name && left.value == right.value)) {
        return left.name == right.name && left.value == right.value;
    }
};

struct GUI_FORMS_API PropertyEnumDescriptor final {
    std::string type_name;
    std::vector<PropertyEnumChoice> choices{};
    bool flags{};
    friend bool operator==(const PropertyEnumDescriptor& left,
                           const PropertyEnumDescriptor& right) noexcept(noexcept(
        left.type_name == right.type_name && left.choices == right.choices &&
        left.flags == right.flags)) {
        return left.type_name == right.type_name &&
               left.choices == right.choices && left.flags == right.flags;
    }
};

inline constexpr std::size_t maximum_property_enum_choices = 256U;
inline constexpr std::size_t maximum_property_enum_text_bytes = 256U;
inline constexpr std::size_t maximum_property_standard_values = 256U;

[[nodiscard]] GUI_FORMS_API bool valid_property_enum_descriptor(
    const PropertyEnumDescriptor& descriptor) noexcept;

// Which way a form binding of a property flows unless the document narrows
// it (owner ruling FD-6 R1, 2026-11-07): `one_way`, from the source to the
// property only; `two_way`, also from the property back to the source, for
// a property the user changes through the control (a check box's checked
// state, a range's value, a text box's text). A document narrows a two-way
// default with `mode="one-way"` on its `bind` element and cannot widen a
// one-way one.
enum class PropertyBindingDirection : std::uint8_t {
    one_way,
    two_way,
};

// Renderer- and language-neutral metadata for one retained property. This is
// deliberately a value snapshot: inspection/DML/designer consumers never gain
// access to a control's executable callbacks.
struct GUI_FORMS_API PropertyDescriptor final {
    PropertyDescriptor() = default;
    PropertyDescriptor(std::string authored_name, BindingValueKind value_kind,
                       std::string authored_category,
                       std::string authored_description,
                       std::optional<BindingValue> authored_default,
                       Dirty authored_effects,
                       bool authored_subtree_effect = false)
        : name(std::move(authored_name)), kind(value_kind),
          category(std::move(authored_category)),
          description(std::move(authored_description)),
          default_value(std::move(authored_default)),
          invalidation_effects(authored_effects),
          invalidates_subtree(authored_subtree_effect) {}

    std::string name;
    BindingValueKind kind{BindingValueKind::text};
    std::string category{"Behavior"};
    std::string description;
    std::optional<BindingValue> default_value;
    Dirty invalidation_effects{Dirty::none};
    bool invalidates_subtree{};
    PropertySerializationVisibility serialization_visibility{
        PropertySerializationVisibility::visible};
    bool readable{true};
    bool writable{true};
    bool browsable{true};
    bool bindable{true};
    bool resettable{};
    bool change_notifications{};
    // `kind` is the non-null payload kind. A nullable property may hold the
    // ordinary BindingValue monostate without weakening that declared schema.
    bool nullable{};
    // Whether the value is the control's content although its kind is a
    // presentation kind (color, font): a typography specimen's font is
    // what it shows. A form document may set such a property; it refuses
    // other color and font properties (form_presentation_property) and
    // leaves them to the project theme (owner ruling of 2026-11-04).
    bool content_value{};
    // A form binding's default direction (PropertyBindingDirection).
    PropertyBindingDirection binding_direction{PropertyBindingDirection::one_way};
    // Whether the declaring class has a public cell or view member named
    // `name` whose assignment is the property's table write, given the value
    // converted with PropertyValueTraits (assigned_property_value); for a
    // child property, the container's child view subscripted by the child.
    // The form generator assigns such a property (`(*control).text = ...`,
    // CLOSURE P-6) and writes any other through set_property_value.
    bool assignable_member{};
    std::shared_ptr<const PropertyEnumDescriptor> enumeration;
    // A numeric or index property's sane values (STXC H2): its table spec's
    // declared range. Read by the schema and the property-range engine; no
    // write checks it. Undeclared for other kinds.
    PropertyRange range{};
    // Static standard values are inert typed snapshots. Dynamic/contextual
    // providers remain named services rather than executable descriptor data.
    std::vector<BindingValue> standard_values;
    bool standard_values_exclusive{};
    std::string standard_values_provider_name;
    // Stable, language-neutral service names. Descriptors remain inert: the
    // executable converter/editor factories live in an inspection service
    // registry owned by the consumer (for example PropertyGrid), never in the
    // property snapshot itself.
    std::string converter_name;
    std::string editor_name;
};

// Descriptor-aware conversion is the property/DML seam. In particular, enum
// names and flags require their declared finite choice set; the scalar helper
// above intentionally has no authority to guess an enum type.
[[nodiscard]] GUI_FORMS_API std::optional<BindingValue> convert_property_value(
    const BindingValue& value, const PropertyDescriptor& descriptor);

namespace detail {
// A retained enumerator outside its property's enumeration, found where a
// property's read converts it (the property tables' enumeration getters).
// Every write is checked against the same enumeration, so such a value can
// only come from corrupted storage: a defect. It fails fast, naming the
// enumeration, instead of the read throwing on every later call while the
// control goes on half alive (bit-flip run 7, F3).
[[noreturn]] GUI_FORMS_API void fail_retained_enumerator(const PropertyDescriptor& descriptor) noexcept;
} // namespace detail

// A custom retained control registers these executable definitions once
// during construction. Binding never uses C++ RTTI, native handles, or managed
// reflection: name resolution yields explicit typed get/set/change behavior.
// Public inspection receives only the PropertyDescriptor above.
struct GUI_FORMS_API PropertyRegistration final {
    using Getter = std::function<BindingValue()>;
    using Setter = std::function<void(const BindingValue&)>;
    using ChangeConnector = std::function<SubscriptionToken(
        Component&, std::function<void()>)>;
    using Resetter = std::function<void()>;
    using ShouldSerialize = std::function<bool()>;
    using OriginProvider = std::function<PropertyValueOrigin()>;

    PropertyRegistration() = default;
    PropertyRegistration(PropertyDescriptor authored_descriptor,
                         Getter authored_get,
                         Setter authored_set,
                         ChangeConnector authored_change = {},
                         Resetter authored_reset = {},
                         ShouldSerialize authored_should_serialize = {},
                         OriginProvider authored_origin = {})
        : descriptor(std::move(authored_descriptor)),
          get(std::move(authored_get)), set(std::move(authored_set)),
          connect_changed(std::move(authored_change)),
          reset(std::move(authored_reset)),
          should_serialize(std::move(authored_should_serialize)),
          origin(std::move(authored_origin)) {}

    PropertyDescriptor descriptor;
    Getter get;
    Setter set;
    ChangeConnector connect_changed;
    Resetter reset;
    ShouldSerialize should_serialize;
    OriginProvider origin;
};

// Compatibility spelling retained for 0.x custom controls. New code should
// use PropertyRegistration; this alias does not expose callbacks through the
// Control inspection API.
using BindableProperty = PropertyRegistration;

// Data members, service names and categories compare ignoring case.
[[nodiscard]] GUI_FORMS_API std::string canonical_binding_name(std::string_view name);

// Property names are registered names (gui_forms/schema): one stored
// snake_case spelling, found by any of its three spellings through
// registered_name().

} // namespace gui_forms
