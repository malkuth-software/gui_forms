// GF_TABLE_PROPERTIES: properties by schema name. See gf_abi.h.

#include "abi_records.hpp"
#include "abi_tables.hpp"

#include "../registry/abi_registry.hpp"
#include "../../caller_buffer.hpp"
#include "../schema/abi_schema.hpp"
#include "../values/abi_values.hpp"
#include "../windows/abi_window_handle.hpp"
#include "../windows/abi_window_properties.hpp"
#include "../ic/abi_properties_ic_checks.hpp"

#include "gui_forms/binding.hpp"


#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace gui_forms::abi1 {
namespace {

constexpr SlotIdentity get_slot{GF_TABLE_PROPERTIES, 0U};
constexpr SlotIdentity set_slot{GF_TABLE_PROPERTIES, 1U};
constexpr SlotIdentity reset_slot{GF_TABLE_PROPERTIES, 2U};
constexpr SlotIdentity element_at_slot{GF_TABLE_PROPERTIES, 3U};
constexpr SlotIdentity read_elements_slot{GF_TABLE_PROPERTIES, 4U};
constexpr SlotIdentity get_at_slot{GF_TABLE_PROPERTIES, 5U};
constexpr SlotIdentity set_at_slot{GF_TABLE_PROPERTIES, 6U};

// What a property call acts on: a live control, or a window from
// windows.create (its chrome properties, abi_window_properties.hpp).
struct PropertyTarget final {
    Control::Ptr control;
    Window* window = nullptr;
};

// The target behind object, on the UI thread. Any other component is
// GF_STATUS_WRONG_HANDLE_KIND; a window that has been disposed or whose run
// has ended is GF_STATUS_DISPOSED.
gf_status enter_target(gf_object object, SlotIdentity slot, PropertyTarget& target) {
    Component::Ptr component;
    const gf_status found = registry().enter_component(object, slot, component);
    if (found != GF_STATUS_OK) {
        return found;
    }
    const WindowHandle* handle = dynamic_cast<const WindowHandle*>(component.get());
    if (handle != nullptr) {
        if (!(*handle).is_alive() || (*handle).window() == nullptr) {
            return fail(GF_STATUS_DISPOSED, slot, "the window has been disposed or its run has ended");
        }
        target.window = (*handle).window();
    } else {
        target.control = std::dynamic_pointer_cast<Control>(component);
        if (!target.control) {
            return fail(GF_STATUS_WRONG_HANDLE_KIND, slot, "the object is a component, not a control or a window");
        }
        if (!(*target.control).is_alive()) {
            return fail(GF_STATUS_DISPOSED, slot, "the object has been disposed");
        }
    }
    return GF_STATUS_OK;
}

// The target behind object and the property name, on the UI thread.
gf_status enter_property(gf_object object, gf_utf8_view name, SlotIdentity slot, PropertyTarget& target,
                         std::string_view& property) {
    const gf_status entered = enter_target(object, slot, target);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    const gf_status read = read_text(name, slot, property);
    if (read != GF_STATUS_OK) {
        return read;
    }
    if (property.empty()) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "a property name is not empty");
    }
    return GF_STATUS_OK;
}

// The name of the property at index in the target's schema type (N19): a
// window's chrome properties, or the properties of a control's nearest
// schema type (catalog_type_id_of), in the order schema.property_at lists
// them. The name lives in the schema, built once, so the view stays valid.
gf_status property_name_at(const PropertyTarget& target, std::uint64_t index, SlotIdentity slot,
                           std::string_view& property) {
    std::size_t type_index = catalog_type_count();
    if (target.window == nullptr) {
        const std::string_view type_id = catalog_type_id_of(*target.control);
        if (type_id.empty()) {
            return fail(GF_STATUS_NOT_FOUND, slot, "the control's type is not in the schema");
        }
        type_index = find_schema_type(type_id);
    }
    const Schema& built = schema();
    if (type_index >= built.types.size()) {
        return fail(GF_STATUS_NOT_FOUND, slot, "the object's type is not in the schema");
    }
    const std::vector<SchemaProperty>& listed = built.types[type_index].properties;
    if (index >= listed.size()) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "the index is past the type's properties");
    }
    property = listed[static_cast<std::size_t>(index)].name;
    return GF_STATUS_OK;
}

// Reads property of target into the caller's value (get and get_at).
gf_status get_value(const PropertyTarget& target, std::string_view property, gf_value* value, char* text_buffer,
                std::uint64_t text_capacity, std::uint64_t* text_required, SlotIdentity get_slot) {
    if (target.window != nullptr) {
        const WindowPropertyEntry* const chrome = find_window_property(property);
        if (chrome == nullptr) {
            return fail(GF_STATUS_NOT_FOUND, get_slot, "a window has no property of that name");
        }
        const BindingValue held = window_property_value(*target.window, *chrome);
        const gf_status written =
            write_value_output(held, value, text_buffer, text_capacity, text_required, get_slot);
        return written;
    }
    const Control::Ptr& control = target.control;
    const std::optional<BindingValue> current = (*control).property_value(property);
    if (!current) {
        return fail(GF_STATUS_NOT_FOUND, get_slot, "the control has no readable property of that name");
    }
    const gf_status written =
        write_value_output(*current, value, text_buffer, text_capacity, text_required, get_slot);
    return written;
}

// Converts value and writes it to property of target (set and set_at).
gf_status set_value(const PropertyTarget& target, std::string_view property, const gf_value* value,
                SlotIdentity set_slot) {
    BindingValue converted;
    const gf_status read = read_value(value, set_slot, converted);
    if (read != GF_STATUS_OK) {
        return read;
    }
    if (target.window != nullptr) {
        const WindowPropertyEntry* const chrome = find_window_property(property);
        if (chrome == nullptr) {
            return fail(GF_STATUS_NOT_FOUND, set_slot, "a window has no property of that name");
        }
        const gf_status written = set_window_property(*target.window, *chrome, converted, set_slot);
        return written;
    }
    const Control::Ptr& control = target.control;
    const std::optional<PropertyDescriptor> descriptor = (*control).property_descriptor(property);
    if (!descriptor) {
        return fail(GF_STATUS_NOT_FOUND, set_slot, "the control has no property of that name");
    }
    // A caller's collection takes the property's item type and kind.
    try {
        shape_collection(converted, (*descriptor).default_value);
    } catch (const std::invalid_argument&) {
        return fail(GF_STATUS_INVALID_ARGUMENT, set_slot,
                    "an element does not convert to the property collection's item kind");
    }
    (*control).set_property_value(property, std::move(converted));
    return GF_STATUS_OK;
}

gf_status properties_get_body(gf_object object, gf_utf8_view name, gf_value* value, char* text_buffer,
                              std::uint64_t text_capacity, std::uint64_t* text_required) {
    const gf_status checked = check_value_output(value, text_buffer, text_capacity, text_required, get_slot);
    if (checked != GF_STATUS_OK) {
        return checked;
    }
    PropertyTarget target;
    std::string_view property;
    const gf_status entered = enter_property(object, name, get_slot, target, property);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    const gf_status got = get_value(target, property, value, text_buffer, text_capacity, text_required, get_slot);
    return got;
}

gf_status GF_CALL properties_get(gf_object object, gf_utf8_view name, gf_value* value, char* text_buffer,
                                 std::uint64_t text_capacity, std::uint64_t* text_required) noexcept {
    return call_slot(get_slot, properties_get_body, object, name, value, text_buffer, text_capacity, text_required);
}

gf_status properties_set_body(gf_object object, gf_utf8_view name, const gf_value* value) {
    PropertyTarget target;
    std::string_view property;
    const gf_status entered = enter_property(object, name, set_slot, target, property);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    const gf_status written = set_value(target, property, value, set_slot);
    return written;
}

gf_status GF_CALL properties_set(gf_object object, gf_utf8_view name, const gf_value* value) noexcept {
    return call_slot(set_slot, properties_set_body, object, name, value);
}

gf_status properties_get_at_body(gf_object object, std::uint64_t index, gf_value* value, char* text_buffer,
                                 std::uint64_t text_capacity, std::uint64_t* text_required) {
    const gf_status checked = check_value_output(value, text_buffer, text_capacity, text_required, get_at_slot);
    if (checked != GF_STATUS_OK) {
        return checked;
    }
    PropertyTarget target;
    const gf_status entered = enter_target(object, get_at_slot, target);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    std::string_view property;
    const gf_status named = property_name_at(target, index, get_at_slot, property);
    if (named != GF_STATUS_OK) {
        return named;
    }
    const gf_status got =
        get_value(target, property, value, text_buffer, text_capacity, text_required, get_at_slot);
    return got;
}

gf_status GF_CALL properties_get_at(gf_object object, std::uint64_t index, gf_value* value, char* text_buffer,
                                    std::uint64_t text_capacity, std::uint64_t* text_required) noexcept {
    return call_slot(get_at_slot, properties_get_at_body,
                     object, index, value, text_buffer, text_capacity, text_required);
}

gf_status properties_set_at_body(gf_object object, std::uint64_t index, const gf_value* value) {
    PropertyTarget target;
    const gf_status entered = enter_target(object, set_at_slot, target);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    std::string_view property;
    const gf_status named = property_name_at(target, index, set_at_slot, property);
    if (named != GF_STATUS_OK) {
        return named;
    }
    const gf_status written = set_value(target, property, value, set_at_slot);
    return written;
}

gf_status GF_CALL properties_set_at(gf_object object, std::uint64_t index, const gf_value* value) noexcept {
    return call_slot(set_at_slot, properties_set_at_body, object, index, value);
}

gf_status properties_reset_body(gf_object object, gf_utf8_view name) {
    PropertyTarget target;
    std::string_view property;
    const gf_status entered = enter_property(object, name, reset_slot, target, property);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    if (target.window != nullptr) {
        const WindowPropertyEntry* const chrome = find_window_property(property);
        if (chrome == nullptr) {
            return fail(GF_STATUS_NOT_FOUND, reset_slot, "a window has no property of that name");
        }
        reset_window_property(*target.window, *chrome);
        return GF_STATUS_OK;
    }
    Control::Ptr control = target.control;
    if (!(*control).property_descriptor(property)) {
        return fail(GF_STATUS_NOT_FOUND, reset_slot, "the control has no property of that name");
    }
    if (!(*control).reset_property(property)) {
        return fail(GF_STATUS_UNSUPPORTED_CAPABILITY, reset_slot, "the property has no reset path");
    }
    return GF_STATUS_OK;
}

gf_status GF_CALL properties_reset(gf_object object, gf_utf8_view name) noexcept {
    return call_slot(reset_slot, properties_reset_body, object, name);
}

gf_status properties_element_at_body(gf_object object, gf_utf8_view name, std::uint64_t index, gf_value* value,
                                     char* text_buffer, std::uint64_t text_capacity,
                                     std::uint64_t* text_required) {
    const gf_status checked =
        check_value_output(value, text_buffer, text_capacity, text_required, element_at_slot);
    if (checked != GF_STATUS_OK) {
        return checked;
    }
    PropertyTarget target;
    std::string_view property;
    const gf_status entered = enter_property(object, name, element_at_slot, target, property);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    if (target.window != nullptr) {
        // No window property is a collection.
        if (find_window_property(property) == nullptr) {
            return fail(GF_STATUS_NOT_FOUND, element_at_slot, "a window has no property of that name");
        }
        return fail(GF_STATUS_INVALID_ARGUMENT, element_at_slot, "the property is not a collection");
    }
    Control::Ptr control = target.control;
    const std::optional<BindingValue> current = (*control).property_value(property);
    if (!current) {
        return fail(GF_STATUS_NOT_FOUND, element_at_slot, "the control has no readable property of that name");
    }
    if (!std::holds_alternative<PropertyCollectionValue>(*current)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, element_at_slot, "the property is not a collection");
    }
    const std::span<const BindingValue> items =
        property_collection_items(std::get<PropertyCollectionValue>(*current));
    if (index >= items.size()) {
        return fail(GF_STATUS_NOT_FOUND, element_at_slot, "the index is not below the collection's count");
    }
    const BindingValue& item = items[static_cast<std::size_t>(index)];
    const gf_status written =
        write_value_output(item, value, text_buffer, text_capacity, text_required, element_at_slot);
    return written;
}

gf_status GF_CALL properties_element_at(gf_object object, gf_utf8_view name, std::uint64_t index, gf_value* value,
                                        char* text_buffer, std::uint64_t text_capacity,
                                        std::uint64_t* text_required) noexcept {
    return call_slot(element_at_slot, properties_element_at_body,
                     object, name, index, value, text_buffer, text_capacity, text_required);
}

// N15: one build of the collection value per call, however many elements
// it reads, where element_at builds it once per element.
gf_status properties_read_elements_body(gf_object object, gf_utf8_view name, std::uint64_t first,
                                        std::uint64_t count, gf_value* values, char* text_buffer,
                                        std::uint64_t text_capacity, std::uint64_t* text_required) {
    if (!ic_properties::admits_read_elements_text_buffer(text_required, text_buffer, text_capacity)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, read_elements_slot,
                    "read_elements needs a text size output, and a buffer unless its capacity is zero");
    }
    if (count > GF_PROPERTY_MAXIMUM_ELEMENTS_PER_CALL) {
        return fail(GF_STATUS_LIMIT_EXCEEDED, read_elements_slot, "one call reads at most 65536 elements");
    }
    ArrayStride stride{};
    const gf_status checked = check_array(values, count, value_size_1_0, read_elements_slot, stride);
    if (checked != GF_STATUS_OK) {
        return checked;
    }
    PropertyTarget target;
    std::string_view property;
    const gf_status entered = enter_property(object, name, read_elements_slot, target, property);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    if (target.window != nullptr) {
        if (find_window_property(property) == nullptr) {
            return fail(GF_STATUS_NOT_FOUND, read_elements_slot, "a window has no property of that name");
        }
        return fail(GF_STATUS_INVALID_ARGUMENT, read_elements_slot, "the property is not a collection");
    }
    const std::optional<BindingValue> current = (*target.control).property_value(property);
    if (!current) {
        return fail(GF_STATUS_NOT_FOUND, read_elements_slot,
                    "the control has no readable property of that name");
    }
    if (!std::holds_alternative<PropertyCollectionValue>(*current)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, read_elements_slot, "the property is not a collection");
    }
    const std::span<const BindingValue> items =
        property_collection_items(std::get<PropertyCollectionValue>(*current));
    if (first > items.size() || count > items.size() - first) {
        return fail(GF_STATUS_NOT_FOUND, read_elements_slot, "the range is past the collection's count");
    }
    // First pass: every element has a form and the text fits. Nothing is
    // written until both hold.
    std::uint64_t total = 0U;
    std::uint64_t offset = 0U;
    for (offset = 0U; offset < count; ++offset) {
        const BindingValue& held = items[static_cast<std::size_t>(first + offset)];
        gf_value probe{};
        std::string_view text;
        if (!record_binding_value(held, probe, text)) {
            return fail(GF_STATUS_UNSUPPORTED_CAPABILITY, read_elements_slot,
                        "an element's value kind has no gf_value form in this library");
        }
        total += text.size();
    }
    *text_required = total;
    if (text_capacity < total) {
        return fail(GF_STATUS_BUFFER_TOO_SMALL, read_elements_slot,
                    "the text buffer is smaller than the elements' text");
    }
    // Second pass: the values, their text one after another, in a buffer of
    // the first pass's total (a value whose text changed between the passes
    // is refused at the append).
    CallerBuffer output(text_buffer, total);
    for (offset = 0U; offset < count; ++offset) {
        const BindingValue& held = items[static_cast<std::size_t>(first + offset)];
        gf_value complete{};
        complete.struct_size = value_size_1_0;
        std::string_view text;
        static_cast<void>(record_binding_value(held, complete, text));
        const CallerCopy copied = output.append(text);
        if (copied.refused) {
            return fail(GF_STATUS_INTERNAL, read_elements_slot, "an element's text changed while the elements were read");
        }
        complete.text.data = copied.data;
        complete.text.size = copied.size;
        write_value_fields(complete, mutable_element_at(values, stride, offset));
    }
    return GF_STATUS_OK;
}

gf_status GF_CALL properties_read_elements(gf_object object, gf_utf8_view name, std::uint64_t first,
                                           std::uint64_t count, gf_value* values, char* text_buffer,
                                           std::uint64_t text_capacity, std::uint64_t* text_required) noexcept {
    return call_slot(read_elements_slot, properties_read_elements_body,
                     object, name, first, count, values, text_buffer, text_capacity, text_required);
}

constexpr gf_properties_table table{
    .struct_size = sizeof(gf_properties_table),
    .abi_minor = GF_ABI_MINOR,
    .get = &properties_get,
    .set = &properties_set,
    .reset = &properties_reset,
    .element_at = &properties_element_at,
    .read_elements = &properties_read_elements,
    .get_at = &properties_get_at,
    .set_at = &properties_set_at,
};

} // namespace

const gf_properties_table& properties_table() noexcept {
    return table;
}

} // namespace gui_forms::abi1
