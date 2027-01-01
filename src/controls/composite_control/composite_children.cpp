// The composite control's children and loading (cp34, phase 2): the
// children made from the definition's form document under the instance's
// stable ID, their bindings to the composite's properties, the rules on
// their interactions, and load_composite_definition.

#include "../../core/collections/vector.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/composites/composite_control/composite_control.hpp"

#include "composite_forms.hpp"
#include "composite_interaction_catalog.hpp"
#include "composite_internal.hpp"

#include "../../core/control_language/control_model/control_model.hpp"
#include "../../core/form_language/form_loader/form_loader.hpp"
#include "../../core/form_language/form_model/form_model.hpp"
#include "../form_catalog/form_catalog.hpp"
#include "../../core/theme_language/diagnostics/theme_diagnostics.hpp"
#include "gui_forms/binding/form_binding/form_binding.hpp"
#include "gui_forms/controls/button_base.hpp"
#include "gui_forms/surface_root/surface_root.hpp"

#include <stxlib/optional.hpp>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace gui_forms {

namespace {

using control_language::CompositeChildBinding;
using control_language::CompositeChildExpression;
using control_language::CompositeRuleDefinition;
using control_language::CompositeTrigger;

// Sets a flag for a scope and clears it on every exit.
class FlagScope final {
public:
    explicit FlagScope(bool& flag) noexcept : flag_(flag) { flag_ = true; }
    ~FlagScope() { flag_ = false; }
    FlagScope(const FlagScope&) = delete;
    FlagScope& operator=(const FlagScope&) = delete;

private:
    bool& flag_;
};

// Names the two-way binding being read back for a scope, and restores the
// previous one on every exit.
class ReadingBindingScope final {
public:
    ReadingBindingScope(stxlib::Optional<std::size_t>& reading, std::size_t binding) noexcept
        : reading_(reading), previous_(reading) {
        reading_.set(binding);
    }
    ~ReadingBindingScope() { reading_ = previous_; }
    ReadingBindingScope(const ReadingBindingScope&) = delete;
    ReadingBindingScope& operator=(const ReadingBindingScope&) = delete;

private:
    stxlib::Optional<std::size_t>& reading_;
    const stxlib::Optional<std::size_t> previous_;
};

// A child's property change, for a two-way binding and for a
// `*-changed(@child)` rule. The subscriptions are held by the composite
// (child_subscriptions_), which they name as their owner, so neither
// outlives it.
struct CompositeChildChanged final {
    CompositeControl* control;
    std::size_t binding;
    void operator()() const { CompositeInstanceAccess::child_changed(*control, binding); }
};

struct CompositeChildRule final {
    CompositeControl* control;
    std::size_t rule;
    void operator()() const { CompositeInstanceAccess::child_property_fired(*control, rule); }
};

// A change of the base type's property a child binds to
// (`to="self.enabled"`): the binding's child follows it.
struct CompositeBaseChanged final {
    CompositeControl* control;
    std::size_t binding;
    void operator()() const { CompositeInstanceAccess::base_property_changed(*control, binding); }
};

// The child events the rules naming one child listen to.
struct ChildTriggers final {
    bool activated{};
    bool click{};
    bool mouse_down{};
    bool mouse_up{};
    bool mouse_wheel{};
    bool focus{};

    void add(const CompositeTrigger trigger) noexcept {
        switch (trigger) {
        case CompositeTrigger::activated: activated = true; break;
        case CompositeTrigger::click: click = true; break;
        case CompositeTrigger::mouse_down: mouse_down = true; break;
        case CompositeTrigger::mouse_up: mouse_up = true; break;
        case CompositeTrigger::mouse_wheel: mouse_wheel = true; break;
        case CompositeTrigger::focus_gained:
        case CompositeTrigger::focus_lost: focus = true; break;
        case CompositeTrigger::changed:
        case CompositeTrigger::child_property_changed:
        case CompositeTrigger::child_interaction:
        case CompositeTrigger::key:
        default: break;
        }
    }
};

// An expression's value as a property write takes it; none for no value.
std::optional<BindingValue> binding_value_of(const CompositeValue& value) {
    switch (value.kind) {
    case CompositeValueKind::boolean: return BindingValue{value.boolean};
    case CompositeValueKind::number: return BindingValue{value.number};
    case CompositeValueKind::text:
    case CompositeValueKind::word: return BindingValue{value.text};
    case CompositeValueKind::none:
    default: return std::nullopt;
    }
}

// The stable ID a definition's child takes in an instance: the
// definition's prefix (`composite`) replaced by the instance's own.
std::string instance_stable_id(const std::string& written, std::string_view own) {
    const std::string_view prefix = control_language::composite_child_prefix;
    std::string made(own);
    if (written == prefix) {
        return made;
    }
    made.append(std::string_view(written).substr(prefix.size()));
    return made;
}

} // namespace

// -- children ----------------------------------------------------------------------

Control::Ptr CompositeControl::child(const std::string_view local_id) const {
    for (const MadeChild& made : children_) {
        if (made.local_id == local_id) {
            return made.control;
        }
    }
    return nullptr;
}

Control::Ptr CompositeControl::slot() const {
    if ((*definition_).slot.empty()) {
        return nullptr;
    }
    return child((*definition_).slot);
}

void CompositeControl::make_children() {
    const CompositeDefinition& definition = *definition_;
    if (definition.children.objects.empty()) {
        return;
    }
    // The definition's model under this instance's stable IDs: object 0 is
    // the wrapper (`composite`), the rest `composite.<local>`.
    form_language::FormModel model = definition.children;
    const std::string_view own = stable_id().value();
    for (form_language::FormObject& object : model.objects) {
        object.stable_id = instance_stable_id(object.stable_id, own);
    }
    theme_language::ThemeSource source{};
    source.file = definition.children_file;
    source.text = definition.children_document;
    const form_language::FormSources sources{};
    form_language::LoadedForm loaded{};
    theme_language::ThemeDiagnosticList diagnostics{};
    // A composite among the children is made with this one's converters.
    const form_language::FormLoadOutcome outcome =
        form_language::load_form(source, definition.schema, model, sources, *converters_, loaded, diagnostics);
    // A converter a nested composite names and this one was not made with
    // refuses the make, naming it (E819 in a load).
    for (const theme_language::ThemeDiagnostic& record : diagnostics.records()) {
        if (record.code == theme_language::DiagnosticCode::form_binding_source_refused) {
            throw std::invalid_argument("CompositeControl: " + record.detail);
        }
    }
    // The definition compiled this document against this schema, so any
    // other refusal is a defect of the run time, not of the document.
    if (outcome != form_language::FormLoadOutcome::loaded || loaded.root == nullptr) {
        throw std::logic_error("CompositeControl: the definition's children could not be made");
    }
    children_.reserve(model.objects.size());
    for (std::size_t index = 1U; index < model.objects.size() && index < loaded.objects.size(); ++index) {
        const std::string& local = definition.local_ids[index];
        // A component child (one that is not a control) has no place in
        // the tree; phase 2 makes controls only.
        Control::Ptr control = std::dynamic_pointer_cast<Control>(loaded.objects[index]);
        if (local.empty() || control == nullptr) {
            continue;
        }
        MadeChild made{};
        made.local_id = local;
        made.control = std::move(control);
        made.schema_type = model.objects[index].schema_type;
        children_.push_back(std::move(made));
    }
    // The wrapper's top-level children move into the composite, in order.
    stx::Vector<Control::Ptr> top{};
    top.reserve_or_throw((*loaded.root).child_count());
    for (const Control::Ptr& held : (*loaded.root).children()) {
        top.append_or_throw(held);
    }
    for (const Control::Ptr& moved : top.view()) {
        const Control::Ptr released = (*loaded.root).remove_child((*moved).runtime_id());
        if (released) {
            add_child(released);
        }
    }
    // Two-way bindings write back; command bindings wait for bind_command.
    // A binding to a base type's property follows that property's change.
    for (std::size_t index = 0U; index < definition.child_bindings.size(); ++index) {
        const CompositeChildBinding& binding = definition.child_bindings[index];
        const bool base = !binding.base_property.empty();
        if (base) {
            child_subscriptions_.push_back(
                subscribe_property_changed(binding.base_property, *this, CompositeBaseChanged{this, index}));
        }
        if (!binding.two_way || (!base && definition.properties[binding.source].command)) {
            continue;
        }
        const Control::Ptr target = child(binding.child);
        if (!target) {
            continue;
        }
        child_subscriptions_.push_back(
            (*target).subscribe_property_changed(binding.property, *this, CompositeChildChanged{this, index}));
    }
    // A rule on a child's typed interaction (`committed(@field)`): the
    // most derived declaring type's connector the child is an instance of
    // (the generated catalog is ordered so), one subscription per rule.
    for (std::size_t index = 0U; index < definition.rules.size(); ++index) {
        const CompositeRuleDefinition& rule = definition.rules[index];
        if (rule.trigger != CompositeTrigger::child_interaction) {
            continue;
        }
        const Control::Ptr target = child(rule.child);
        if (!target) {
            continue;
        }
        bool connected = false;
        for (const CompositeInteractionConnector& connector : composite_interaction_connectors) {
            if (!connected && connector.name == rule.child_interaction) {
                connected = (*connector.connect)(*target, *this, index);
            }
        }
        if (!connected) {
            ++statistics_.refused_writes;
        }
    }
    for (std::size_t index = 0U; index < definition.rules.size(); ++index) {
        const CompositeRuleDefinition& rule = definition.rules[index];
        if (rule.trigger != CompositeTrigger::child_property_changed) {
            continue;
        }
        const Control::Ptr target = child(rule.child);
        if (!target) {
            continue;
        }
        child_subscriptions_.push_back(
            (*target).subscribe_property_changed(rule.child_property, *this, CompositeChildRule{this, index}));
    }
    // A child's activation fires the `activated(@child)` rules; one
    // subscription per child that has any. A button's activation is its
    // clicked event, raised by a click, the keyboard, a mnemonic, a
    // semantic press and perform_click alike (its click event follows the
    // mouse only); another control's is its click. The pointer and focus
    // rules that name a child (`click(@go)`, `focus-gained(@field)`) follow
    // the child's own events, one subscription per event a rule names.
    for (std::size_t index = 0U; index < children_.size(); ++index) {
        ChildTriggers triggers{};
        for (const CompositeRuleDefinition& rule : definition.rules) {
            if (rule.child == children_[index].local_id) {
                triggers.add(rule.trigger);
            }
        }
        Control& target = *children_[index].control;
        if (triggers.activated) {
            ButtonBase* const button = dynamic_cast<ButtonBase*>(&target);
            if (button != nullptr) {
                on((*button).clicked(), *this, &CompositeControl::child_activated, index);
            } else {
                on(target.click(), *this, &CompositeControl::child_activated, index);
            }
        }
        if (triggers.click) {
            on(target.click(), *this, &CompositeControl::child_clicked, index);
        }
        if (triggers.mouse_down) {
            on(target.mouse_down(), *this, &CompositeControl::child_mouse, index,
               static_cast<std::uint8_t>(CompositeTrigger::mouse_down));
        }
        if (triggers.mouse_up) {
            on(target.mouse_up(), *this, &CompositeControl::child_mouse, index,
               static_cast<std::uint8_t>(CompositeTrigger::mouse_up));
        }
        if (triggers.mouse_wheel) {
            on(target.mouse_wheel(), *this, &CompositeControl::child_mouse, index,
               static_cast<std::uint8_t>(CompositeTrigger::mouse_wheel));
        }
        if (triggers.focus || definition.focus.roving) {
            on(target.focus_observed(), *this, &CompositeControl::child_focus, index);
        }
    }
    // Roving focus: one tab stop among the focusable children, the first
    // in document order until another gains focus (child_focus).
    if (definition.focus.roving) {
        rove_to(roving_child());
    }
}

void CompositeControl::write_bound_children(const stxlib::Optional<std::size_t> changed) {
    if (writing_children_) {
        return;
    }
    const FlagScope writing(writing_children_);
    const CompositeDefinition& definition = *definition_;
    for (std::size_t index = 0U; index < definition.child_bindings.size(); ++index) {
        const CompositeChildBinding& binding = definition.child_bindings[index];
        const bool base = !binding.base_property.empty();
        // A base binding follows its own property's change
        // (base_property_changed), and every binding at the first write.
        if (changed.present() && (base || binding.source != (*changed.value()))) {
            continue;
        }
        // The child being read back already holds the value.
        if (reading_binding_.present() && (*reading_binding_.value()) == index) {
            continue;
        }
        if (!base && definition.properties[binding.source].command) {
            continue;
        }
        write_bound_child(index);
        if (!is_alive()) {
            return;
        }
    }
    // Expressions over self are evaluated again on every change: which
    // properties they read is not recorded.
    for (const CompositeChildExpression& expression : definition.child_expressions) {
        const Control::Ptr target = child(expression.child);
        if (!target) {
            continue;
        }
        const CompositeEvaluator evaluator(*this, CompositeFiring{});
        const std::optional<BindingValue> value = binding_value_of(evaluator.first(expression.expression));
        if (!value) {
            continue;
        }
        try {
            (*target).set_property_value(expression.property, *value);
        } catch (const std::logic_error&) {
            // std::invalid_argument (no conversion) or a read-only property.
            ++statistics_.refused_writes;
        }
        if (!is_alive()) {
            return;
        }
    }
}

void CompositeControl::write_bound_child(const std::size_t binding) {
    const CompositeChildBinding& declared = (*definition_).child_bindings[binding];
    const Control::Ptr target = child(declared.child);
    if (!target) {
        return;
    }
    std::optional<BindingValue> value{};
    if (declared.base_property.empty()) {
        value = read_property(declared.source);
    } else {
        value = property_value(declared.base_property);
    }
    if (!value) {
        return;
    }
    const BindingValue written = converted(binding, std::move(*value), true);
    // The child's own conversion decides; a refusal (its kind does not
    // take the value) changes nothing and is counted.
    try {
        (*target).set_property_value(declared.property, written);
    } catch (const std::logic_error&) {
        // std::invalid_argument (no conversion) or a read-only property.
        ++statistics_.refused_writes;
    }
}

void CompositeControl::base_property_changed(const std::size_t binding) {
    if (writing_children_ || (reading_binding_.present() && (*reading_binding_.value()) == binding)) {
        return;
    }
    const FlagScope writing(writing_children_);
    write_bound_child(binding);
}

void CompositeControl::child_changed(const std::size_t binding) {
    // A change the composite wrote does not flow back.
    if (writing_children_) {
        return;
    }
    const CompositeChildBinding& declared = (*definition_).child_bindings[binding];
    const Control::Ptr target = child(declared.child);
    if (!target) {
        return;
    }
    const std::optional<BindingValue> read = (*target).property_value(declared.property);
    if (!read) {
        return;
    }
    const BindingValue value = converted(binding, *read, false);
    // Only this binding is kept from writing back; the property's other
    // children, its expressions and what its rules set still follow
    // (A-gf-controls-02-F3).
    const ReadingBindingScope reading(reading_binding_, binding);
    if (!declared.base_property.empty()) {
        // The base type's property, through its registered property; a
        // value it refuses changes nothing and is counted.
        try {
            set_property_value(declared.base_property, value);
        } catch (const std::logic_error&) {
            ++statistics_.refused_writes;
        }
        return;
    }
    static_cast<void>(write_property(declared.source, value));
}

BindingValue CompositeControl::converted(const std::size_t binding, BindingValue value, const bool to_child) {
    const CompositeChildBinding& declared = (*definition_).child_bindings[binding];
    FormConverter* const found = binding_converters_[binding];
    // A binding without a converter, or one whose converter was disposed,
    // takes the standard conversion.
    if (found == nullptr || !(*found).is_alive()) {
        return value;
    }
    // The kind the value goes to: the child property's, or the
    // composite's (or its base's) property it comes back to.
    std::optional<PropertyDescriptor> descriptor{};
    if (to_child) {
        const Control::Ptr target = child(declared.child);
        if (target) {
            descriptor = (*target).property_descriptor(declared.property);
        }
    } else if (declared.base_property.empty()) {
        descriptor = (*definition_).properties[declared.source].descriptor;
    } else {
        descriptor = property_descriptor(declared.base_property);
    }
    BindingConvertEvent event{};
    event.value = std::move(value);
    event.desired_kind = descriptor ? (*descriptor).kind : BindingValueKind::null;
    if (to_child) {
        (*found).format(event);
    } else {
        (*found).parse(event);
    }
    return event.value;
}

void CompositeControl::child_activated(const std::size_t child_index) {
    if (child_index >= children_.size()) {
        return;
    }
    const std::string local = children_[child_index].local_id;
    CompositeInstanceAccess::fire_trigger(*this, CompositeTrigger::activated, local, std::nullopt, 0.0);
}

void CompositeControl::child_clicked(const std::size_t child_index) {
    if (child_index >= children_.size()) {
        return;
    }
    const std::string local = children_[child_index].local_id;
    CompositeInstanceAccess::fire_trigger(*this, CompositeTrigger::click, local, std::nullopt, 0.0);
}

// The child's press and release fire for the primary button only, and its
// wheel in notches, as the composite's own (composite_control.cpp).
void CompositeControl::child_mouse(const std::size_t child_index, const std::uint8_t trigger,
                                   const MouseEventArgs& arguments) {
    if (child_index >= children_.size()) {
        return;
    }
    const CompositeTrigger fired = static_cast<CompositeTrigger>(trigger);
    const bool wheel = fired == CompositeTrigger::mouse_wheel;
    if (!wheel && arguments.button != PointerButton::primary) {
        return;
    }
    const double notches = wheel ? CompositeInstanceAccess::wheel_notches(arguments) : 0.0;
    const std::string local = children_[child_index].local_id;
    CompositeInstanceAccess::fire_trigger(*this, fired, local, std::nullopt, notches);
}

void CompositeControl::child_focus(const std::size_t child_index, const bool gained) {
    if (child_index >= children_.size()) {
        return;
    }
    if (gained && (*definition_).focus.roving) {
        // The child focused last is where Tab enters next.
        rove_to(std::optional<std::size_t>(child_index));
    }
    const CompositeTrigger fired = gained ? CompositeTrigger::focus_gained : CompositeTrigger::focus_lost;
    const std::string local = children_[child_index].local_id;
    CompositeInstanceAccess::fire_trigger(*this, fired, local, std::nullopt, 0.0);
}

void CompositeControl::child_property_fired(const std::size_t rule) {
    fire(rule, 0.0);
}

// -- roving focus ------------------------------------------------------------------

bool CompositeControl::focusable_child(const std::size_t child_index) const {
    if (child_index >= children_.size()) {
        return false;
    }
    const Control& control = *children_[child_index].control;
    const bool takes_focus = control.focusable.read() || control.focus_target() != nullptr;
    const bool focusable = takes_focus && control.effectively_visible() && control.effectively_enabled();
    return focusable;
}

std::optional<std::size_t> CompositeControl::roving_child() const {
    if (roving_ && focusable_child(*roving_)) {
        return roving_;
    }
    for (std::size_t index = 0U; index < children_.size(); ++index) {
        if (focusable_child(index)) {
            return index;
        }
    }
    return std::nullopt;
}

void CompositeControl::rove_to(const std::optional<std::size_t> child_index) {
    roving_ = child_index;
    // One tab stop among the focusable children: Tab enters the composite
    // at `child_index` and the next Tab leaves it.
    for (std::size_t index = 0U; index < children_.size(); ++index) {
        if (focusable_child(index)) {
            (*children_[index].control).tab_stop = child_index && *child_index == index;
        }
    }
}

bool CompositeControl::rove_focus(const std::int32_t step) {
    const std::optional<std::size_t> current = roving_child();
    if (!current) {
        return false;
    }
    std::optional<std::size_t> next{};
    if (step > 0) {
        for (std::size_t index = *current + 1U; index < children_.size() && !next; ++index) {
            if (focusable_child(index)) {
                next = index;
            }
        }
    } else {
        for (std::size_t index = *current; index > 0U && !next; --index) {
            if (focusable_child(index - 1U)) {
                next = index - 1U;
            }
        }
    }
    const BorrowedPointer<SurfaceRoot> root = surface_root();
    if (!next || root == nullptr) {
        return false;
    }
    rove_to(next);
    // Focus moves last: the child's focus handlers may change the tree.
    const bool moved = (*root).request_focus(children_[*next].control);
    return moved;
}

void CompositeControl::on_key_bubble(KeyEvent& event) {
    const bool roving = (*definition_).focus.roving && event.action == KeyAction::down && !event.handled &&
                        event.modifiers == Modifier::none;
    if (roving) {
        // Up and Down go back and forth in document order; Left and Right
        // in reading order, so they swap under right-to-left.
        const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
        std::int32_t step = 0;
        if (event.physical_key == PhysicalKey::up) {
            step = -1;
        } else if (event.physical_key == PhysicalKey::down) {
            step = 1;
        } else if (event.physical_key == PhysicalKey::left) {
            step = mirrored ? 1 : -1;
        } else if (event.physical_key == PhysicalKey::right) {
            step = mirrored ? -1 : 1;
        }
        if (step != 0 && rove_focus(step)) {
            event.handled = true;
            return;
        }
    }
    UserControl::on_key_bubble(event);
}

void CompositeInstanceAccess::child_changed(CompositeControl& control, const std::size_t binding) {
    control.child_changed(binding);
}

void CompositeInstanceAccess::base_property_changed(CompositeControl& control, const std::size_t binding) {
    control.base_property_changed(binding);
}

void CompositeInstanceAccess::child_property_fired(CompositeControl& control, const std::size_t rule) {
    control.child_property_fired(rule);
}

// -- loading -----------------------------------------------------------------------

std::string_view composite_type_name(const CompositeDefinition& definition GUI_FORMS_LIFETIMEBOUND) noexcept {
    return definition.registered;
}

CompositeLoadResult load_composite_definition(const std::string_view file, const std::string_view document,
                                              const std::span<const CompositeChildType> child_types) {
    // The schema: the base, then each child type described from a
    // prototype it makes and releases.
    form_language::FormSchema schema{};
    schema.types.reserve(child_types.size() + 1U);
    schema.types.push_back(form_language::form_control_type<UserControl>("user_control"));
    schema.types.back().places_by_bounds = true;
    for (const CompositeChildType& type : child_types) {
        if (type.name.empty() || type.create == nullptr) {
            throw std::invalid_argument("load_composite_definition: a child type without a name or a creator");
        }
        // A composite type's prototype is described, never shown: each
        // converter it names is the base, which converts nothing, declared
        // before the prototype so that it outlives it.
        std::vector<std::string> converter_names{};
        if (type.definition != nullptr && type.create_converted != nullptr) {
            converter_names = composite_converter_names(*(*type.definition)());
        }
        FormConverter unconverted{};
        FormConverters prototype_converters{};
        for (const std::string& name : converter_names) {
            prototype_converters.add(name, unconverted);
        }
        const Component::Ptr prototype = type.create_converted != nullptr
            ? (*type.create_converted)(StableId(std::string("prototype")), prototype_converters)
            : (*type.create)(StableId(std::string("prototype")));
        if (prototype == nullptr) {
            throw std::invalid_argument("load_composite_definition: a creator made nothing");
        }
        form_language::FormSchemaType described = form_language::describe_form_type(std::string(type.name), *prototype);
        described.create = type.create;
        described.create_converted = type.create_converted;
        described.composite_converters = std::move(converter_names);
        described.places_by_bounds = form_catalog::form_places_by_bounds(type.name);
        described.opens_as_overlay = form_catalog::form_opens_as_overlay(type.name);
        // A composite child (a generated class) takes the definition's
        // children into its slot, as a form's composite does.
        const CompositeControl* const nested = dynamic_cast<const CompositeControl*>(&*prototype);
        if (nested != nullptr) {
            const bool slotted = (*nested).slot() != nullptr;
            described.child_placement =
                slotted ? form_language::FormChildPlacement::slot : form_language::FormChildPlacement::refused;
            described.find_slot = &find_composite_slot;
        }
        if (type.bind_command != nullptr) {
            described.bind_command = type.bind_command;
            form_language::add_form_command_slot(described);
        }
        schema.types.push_back(std::move(described));
    }
    theme_language::ThemeSource source{};
    source.file = file;
    source.text = document;
    control_language::ControlSyntax syntax{};
    control_language::ControlModel model{};
    theme_language::ThemeDiagnosticList diagnostics{};
    const control_language::ControlModelOutcome read =
        control_language::read_control_model(source, syntax, schema, model, diagnostics);
    CompositeLoadResult result{};
    if (read == control_language::ControlModelOutcome::model_built) {
        result.definition =
            control_language::compile_composite_definition(source, syntax, model, std::move(schema), diagnostics);
    }
    // The control reader's storage is free for the next composite.
    syntax.release();
    // One line per diagnostic, as the compilers print them.
    result.diagnostics.reserve(diagnostics.records().size());
    for (const theme_language::ThemeDiagnostic& record : diagnostics.records()) {
        const bool error =
            theme_language::diagnostic_severity(record.code) == theme_language::DiagnosticSeverity::error;
        std::string line = record.file;
        line += ':';
        line += std::to_string(record.position.line.value);
        line += ':';
        line += std::to_string(record.position.column.value);
        line += error ? ": error: " : ": warning: ";
        line += theme_language::diagnostic_code_label(record.code);
        line += ' ';
        line += theme_language::diagnostic_code_name(record.code);
        line += ": ";
        line += record.rule;
        if (!record.property.empty()) {
            line += ' ';
            line += record.property;
        }
        line += ": ";
        line += record.detail;
        result.diagnostics.push_back(std::move(line));
    }
    return result;
}

} // namespace gui_forms
