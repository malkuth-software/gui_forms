// Composite controls in form documents (cp34). See composite_forms.hpp.

#include "composite_forms.hpp"

#include "../../core/control_language/composite_definition/composite_definition.hpp"
#include "gui_forms/binding/form_binding/form_binding.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms {

namespace {

// The stable ID of the prototype a composite's form type is described from.
constexpr std::string_view prototype_stable_id = "prototype";

} // namespace

Component::Ptr create_composite_form_object(const std::shared_ptr<const CompositeDefinition>& definition,
                                            StableId stable_id, const FormConverters& converters) {
    const std::shared_ptr<CompositeControl> made =
        make_control<CompositeControl>(std::move(stable_id), definition, converters);
    return made;
}

void bind_composite_form_command(Component& owner, const std::string_view property, Command& command) {
    CompositeControl* const composite = dynamic_cast<CompositeControl*>(&owner);
    if (composite == nullptr) {
        throw std::invalid_argument("a named command binds a composite control");
    }
    (*composite).bind_command(property, &command);
}

Control::Ptr find_composite_slot(Control& owner) {
    CompositeControl* const composite = dynamic_cast<CompositeControl*>(&owner);
    if (composite == nullptr) {
        return nullptr;
    }
    Control::Ptr found = (*composite).slot();
    return found;
}

std::vector<std::string> composite_converter_names(const CompositeDefinition& definition) {
    std::vector<std::string> names{};
    for (const control_language::CompositeChildBinding& binding : definition.child_bindings) {
        const bool listed = std::find(names.begin(), names.end(), binding.converter) != names.end();
        if (!binding.converter.empty() && !listed) {
            names.push_back(binding.converter);
        }
    }
    return names;
}

form_language::FormSchemaType composite_form_type(const std::shared_ptr<const CompositeDefinition>& definition) {
    std::vector<std::string> converter_names = composite_converter_names(*definition);
    // The prototype is described, never shown: each converter it names is
    // the base, which converts nothing. Declared before the prototype, so
    // it outlives it.
    FormConverter unconverted{};
    FormConverters prototype_converters{};
    for (const std::string& name : converter_names) {
        prototype_converters.add(name, unconverted);
    }
    form_language::FormSchemaType type{};
    {
        const std::shared_ptr<CompositeControl> prototype = make_control<CompositeControl>(
            StableId(std::string(prototype_stable_id)), definition, prototype_converters);
        type = form_language::describe_form_type((*definition).registered, *prototype);
    }
    type.composite = definition;
    type.composite_converters = std::move(converter_names);
    type.create_composite = &create_composite_form_object;
    type.final_type = false;
    const bool slotted = !(*definition).slot.empty();
    type.child_placement =
        slotted ? form_language::FormChildPlacement::slot : form_language::FormChildPlacement::refused;
    type.find_slot = &find_composite_slot;
    // The command properties, which the prototype does not register: a
    // form binds each to a Command, as a button's `command`.
    for (const control_language::CompositePropertyDefinition& property : (*definition).properties) {
        if (property.command) {
            form_language::add_form_command_property(type, property.descriptor.name);
        }
    }
    type.bind_named_command = &bind_composite_form_command;
    return type;
}

} // namespace gui_forms
