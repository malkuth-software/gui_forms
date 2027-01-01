// The composite control (cp34, phase 2): properties, geometry, painting,
// input, rules, commands, drags and semantics over a compiled definition.
// The children and loading are in composite_children.cpp, the
// expressions in composite_evaluator.cpp.

#include "../../core/collections/vector.hpp"
#include "gui_forms/composites/composite_control/composite_control.hpp"
#include "gui_forms/binding/form_binding/form_binding.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "composite_internal.hpp"

#include "gui_forms/controls/combo_box.hpp"
#include "gui_forms/controls/date_time_picker.hpp"
#include "gui_forms/controls/drop_down_button.hpp"
#include "gui_forms/controls/popup_container_box.hpp"
#include "gui_forms/controls/scroll_bar_metrics.hpp"
#include "gui_forms/detail/property_binding_adapters.hpp"
#include "gui_forms/engine/part_shape/part_shape.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>

namespace gui_forms {

namespace {

// Whether `activated(self)` follows a double click rather than a click.
[[nodiscard]] bool activates_on_double_click(const control_language::CompositeActivation activation) noexcept {
    const bool doubled = activation == control_language::CompositeActivation::two_click ||
                         activation == control_language::CompositeActivation::standard;
    return doubled;
}

using control_language::CompositeActionDefinition;
using control_language::CompositeDragDefinition;
using control_language::CompositeExpression;
using control_language::CompositePartDefinition;
using control_language::CompositePropertyDefinition;
using control_language::CompositeRuleDefinition;
using control_language::CompositeTrigger;
using control_language::ControlActionKind;
using control_language::ControlDragMode;
using control_language::ControlKeyPhase;
using control_language::ControlPartHit;
using control_language::ControlPartShape;
using control_language::ControlPress;
using control_language::ControlPropertyKind;
using control_language::ExpressionNode;
using control_language::ExpressionNodeIndex;
using control_language::ExpressionNodeKind;

// Named apart from Control::validated() (the event), which a call inside a
// member would find first.
std::shared_ptr<const CompositeDefinition> required_definition(std::shared_ptr<const CompositeDefinition> definition) {
    if (definition == nullptr) {
        throw std::invalid_argument("CompositeControl: a null definition");
    }
    return definition;
}

bool pressing(const CompositePartDefinition& part, const ControlPress press) noexcept {
    const bool set = (part.press & static_cast<std::uint8_t>(press)) != 0U;
    return set;
}

PartShape shape_of(const CompositePartDefinition& part) noexcept {
    PartShape shape{};
    switch (part.shape) {
    case ControlPartShape::pill: shape.kind = PartShapeKind::pill; break;
    case ControlPartShape::circle: shape.kind = PartShapeKind::circle; break;
    case ControlPartShape::cap_start: shape.kind = PartShapeKind::cap_start; break;
    case ControlPartShape::cap_end: shape.kind = PartShapeKind::cap_end; break;
    case ControlPartShape::rounded_rectangle:
    case ControlPartShape::unspecified:
    default: shape.kind = PartShapeKind::rounded_rectangle; break;
    }
    if (!part.corner_radius.empty()) {
        shape.corner_radius = part.corner_radius[0];
    }
    return shape;
}

// A part as a target of the hit partition: its box, its shape for a shaped
// hit, a box's rectangle otherwise, and its authored `hit-expand` as reach.
HitTarget part_hit_target(const CompositePartDefinition& part, const Rect box) noexcept {
    HitTarget target{};
    target.bounds = box;
    if (part.hit == ControlPartHit::shape) {
        target.shape = shape_of(part);
    }
    if (part.hit == ControlPartHit::expand) {
        target.reach = part.hit_expand;
    }
    return target;
}

// The radius a part is painted with: its declared radius, or the shape's
// for a pill or a circle (the recipe has no shape kinds of its own yet).
stxlib::Optional<double> paint_radius(const CompositePartDefinition& part, const Rect box) noexcept {
    if (!part.corner_radius.empty()) {
        return stxlib::Optional<double>::of(part.corner_radius[0]);
    }
    const bool round = part.shape == ControlPartShape::pill || part.shape == ControlPartShape::circle ||
                       part.shape == ControlPartShape::cap_start || part.shape == ControlPartShape::cap_end;
    if (!round) {
        return stxlib::Optional<double>::none();
    }
    const stxlib::Optional<double> radius = stxlib::Optional<double>::of(std::min(box.width, box.height) * 0.5);
    return radius;
}

bool text_role(const PartRole role) noexcept {
    const bool shows = role == PartRole::label || role == PartRole::caption || role == PartRole::content;
    return shows;
}

// Restores a counter on every exit from a scope.
// Lends the states being decided to nested reads for a scope, and takes them
// back on every exit.
class DecidingStatesScope final {
public:
    DecidingStatesScope(AnatomyStateSet*& deciding, AnatomyStateSet& states) noexcept : deciding_(deciding) {
        deciding_ = &states;
    }
    ~DecidingStatesScope() { deciding_ = nullptr; }
    DecidingStatesScope(const DecidingStatesScope&) = delete;
    DecidingStatesScope& operator=(const DecidingStatesScope&) = delete;

private:
    AnatomyStateSet*& deciding_;
};

class DepthScope final {
public:
    explicit DepthScope(std::size_t& depth) noexcept : depth_(depth) { ++depth_; }
    ~DepthScope() { --depth_; }
    DepthScope(const DepthScope&) = delete;
    DepthScope& operator=(const DepthScope&) = delete;

private:
    std::size_t& depth_;
};

// The registration's operations: named functions over the control and a
// property's index (PropertyRegistration's callables).
struct CompositePropertyGetter final {
    const CompositeControl* control;
    std::size_t index;
    BindingValue operator()() const { return CompositeInstanceAccess::read(*control, index); }
};

struct CompositePropertySetter final {
    CompositeControl* control;
    std::size_t index;
    void operator()(const BindingValue& value) const { CompositeInstanceAccess::write(*control, index, value); }
};

// An alias's change notification is its child property's.
struct AliasChangeConnector final {
    const CompositeControl* control;
    std::string_view child;
    std::string_view property;
    SubscriptionToken operator()(Component& owner, std::function<void()> changed) const {
        const Control::Ptr target = (*control).child(child);
        if (!target) {
            return SubscriptionToken{};
        }
        SubscriptionToken token = (*target).subscribe_property_changed(property, owner, std::move(changed));
        return token;
    }
};

// The repetition of a held part (the scroll bar's timing), observing the
// control so a destroyed one stops it.
struct CompositeRepeatTick final {
    std::weak_ptr<CompositeControl> control;
    void operator()(FrameTime now) const {
        static_cast<void>(now);
        const std::shared_ptr<CompositeControl> live = control.lock();
        if (live) {
            CompositeInstanceAccess::repeat(*live);
        }
    }
};

} // namespace

// -- construction and properties ---------------------------------------------------

CompositeControl::CompositeControl(StableId stable_id, std::shared_ptr<const CompositeDefinition> definition)
    : CompositeControl(std::move(stable_id), std::move(definition), FormConverters{}) {}

CompositeControl::CompositeControl(StableId stable_id, std::shared_ptr<const CompositeDefinition> definition,
                                   const FormConverters& converters)
    : UserControl(std::move(stable_id)), definition_(required_definition(std::move(definition))),
      converters_(detail::make_library_shared<FormConverters>(converters)) {
    // The converters first: the children made later are written through them.
    binding_converters_.reserve((*definition_).child_bindings.size());
    for (const control_language::CompositeChildBinding& binding : (*definition_).child_bindings) {
        FormConverter* found = nullptr;
        if (!binding.converter.empty()) {
            found = converters.find(binding.converter);
            if (found == nullptr) {
                throw std::invalid_argument("CompositeControl: no converter named " + binding.converter);
            }
        }
        binding_converters_.push_back(found);
    }
    const std::size_t count = (*definition_).properties.size();
    values_.reserve(count);
    changed_events_.reserve(count);
    for (const CompositePropertyDefinition& property : (*definition_).properties) {
        values_.push_back(property.initial);
        std::unique_ptr<Event<>> changed{};
        // An alias (of a child's property, or of another of the
        // composite's) raises its target's change, so it has none of its own.
        if (!property.presentational && !property.command && property.alias_child.empty() && !property.alias_of) {
            changed = std::make_unique<Event<>>();
        }
        changed_events_.push_back(std::move(changed));
    }
    commands_.assign(count, nullptr);
    // The definition compiled its look once, for every instance.
    statistics_.look_compiles = (*definition_).look_compiles;
    register_properties();
    if ((*definition_).focus.target == control_language::ControlFocusTarget::self) {
        focusable = true;
        // `tab-stop="no"`: focusable by pointer and mnemonic, skipped by Tab.
        tab_stop = (*definition_).focus.tab_stop;
    }
    // `activation="two-click"` (and `standard`, a double click on every
    // platform): the second press of a double click is a double click.
    if (activates_on_double_click((*definition_).focus.activation)) {
        set_style(ControlStyles::standard_double_click, true);
    }
    if (!(*definition_).drags.empty()) {
        drag_ = std::make_unique<DragTracker>(*this);
        (*drag_).callbacks.plan = Delegate<DragPlan&>::bind<CompositeControl, &CompositeControl::plan_drag>(*this);
        (*drag_).callbacks.preview =
            Delegate<const DragTrackerFrame&>::bind<CompositeControl, &CompositeControl::preview_drag>(*this);
        (*drag_).callbacks.finished =
            Delegate<const DragTrackerFrame&>::bind<CompositeControl, &CompositeControl::finish_drag>(*this);
    }
}

CompositeControl::~CompositeControl() = default;

void CompositeControl::initialize_control_tree() {
    make_children();
    write_bound_children(stxlib::Optional<std::size_t>::none());
    apply_look();
}

// The definition's look on the composite and on the controls its
// definition made, walked over an explicit stack (the depth rule). Each
// holds it through an alias of the definition, which the look's anatomies
// borrow. A nested composite that set its own look keeps it, with its
// subtree; slot content is added later and takes none.
void CompositeControl::apply_look() {
    detail::CompositeLook* const compiled = (*definition_).compiled_look.get();
    if (compiled == nullptr) {
        return;
    }
    const std::shared_ptr<detail::CompositeLook> look(definition_, compiled);
    set_composite_look(look);
    stx::Vector<Control*> pending{};
    for (const Control::Ptr& child : children()) {
        pending.append_or_throw(child.get());
    }
    while (!pending.empty()) {
        Control* const current = pending.take_last();
        if (current == nullptr || (*current).has_composite_look()) {
            continue;
        }
        (*current).set_composite_look(look);
        for (const Control::Ptr& child : (*current).children()) {
            pending.append_or_throw(child.get());
        }
    }
}

const CompositeStatistics& CompositeControl::statistics() const noexcept {
    // The look's counts are its definition's, read when asked.
    const detail::CompositeLook* const look = (*definition_).compiled_look.get();
    if (look != nullptr) {
        statistics_.look_theme_compiles = (*look).theme_compiles();
        statistics_.look_theme_refusals = (*look).theme_refusals();
        statistics_.look_theme_reuses = (*look).theme_reuses();
        statistics_.look_missing = (*look).missing();
    }
    return statistics_;
}

std::string_view CompositeControl::type_name() const noexcept {
    return (*definition_).registered;
}

void CompositeControl::register_properties() {
    // Presentational and command properties are not registered: they are
    // not values a binding, a form or the property grid reaches.
    for (std::size_t index = 0U; index < (*definition_).properties.size(); ++index) {
        const CompositePropertyDefinition& property = (*definition_).properties[index];
        if (property.presentational || property.command) {
            continue;
        }
        PropertyRegistration registration{};
        registration.descriptor = property.descriptor;
        registration.get = CompositePropertyGetter{this, index};
        registration.set = CompositePropertySetter{this, index};
        if (!property.alias_child.empty()) {
            registration.connect_changed = AliasChangeConnector{this, property.alias_child, property.alias_property};
        } else if (property.alias_of) {
            // A second name for another property: its change is the target's.
            const CompositePropertyDefinition& aliased = (*definition_).properties[*property.alias_of];
            if (!aliased.alias_child.empty()) {
                registration.connect_changed =
                    AliasChangeConnector{this, aliased.alias_child, aliased.alias_property};
            } else {
                registration.connect_changed = detail::EventChangeConnector<>(*changed_events_[*property.alias_of]);
            }
        } else {
            registration.connect_changed = detail::EventChangeConnector<>(*changed_events_[index]);
        }
        define_bindable_property(std::move(registration));
    }
}

BindingValue CompositeControl::read_property(const std::size_t index) const {
    const CompositePropertyDefinition& property = (*definition_).properties[index];
    if (property.alias_of) {
        // The definition resolved alias_of to a property that is no
        // self alias (its own, or a child's alias).
        return read_property(*property.alias_of);
    }
    if (!property.alias_child.empty()) {
        const Control::Ptr target = child(property.alias_child);
        if (!target) {
            return property.descriptor.default_value.value_or(BindingValue{});
        }
        const std::optional<BindingValue> read = (*target).property_value(property.alias_property);
        return read.value_or(BindingValue{});
    }
    return values_[index];
}

// recursion-bound: maximum_composite_rule_depth; stack 336 bytes per level
CompositeControl::WriteOutcome CompositeControl::write_property(const std::size_t index, const BindingValue& value) {
    const CompositePropertyDefinition& property = (*definition_).properties[index];
    if (property.command) {
        ++statistics_.refused_writes;
        return WriteOutcome::refused;
    }
    if (property.alias_of) {
        // One value under two names: the target converts, clamps and
        // notifies (alias_of names a property that is no alias).
        return write_property(*property.alias_of, value);
    }
    if (!property.alias_child.empty()) {
        const Control::Ptr target = child(property.alias_child);
        if (!target) {
            ++statistics_.refused_writes;
            return WriteOutcome::refused;
        }
        (*target).set_property_value(property.alias_property, value);
        return WriteOutcome::written;
    }
    BindingValue stored{};
    if (property.presentational && std::holds_alternative<std::monostate>(value)) {
        stored = value;
    } else {
        const std::optional<BindingValue> converted = convert_property_value(value, property.descriptor);
        if (!converted) {
            ++statistics_.refused_writes;
            return WriteOutcome::refused;
        }
        stored = *converted;
    }
    // A number with a range is clamped to it (design note 3.6).
    if (!property.range.empty() && property.range.parsed.terms.size() == 2U) {
        if (double* number = std::get_if<double>(&stored)) {
            const CompositeEvaluator evaluator(*this, CompositeFiring{});
            const double low = evaluator.evaluate(property.range, property.range.parsed.terms[0]).number;
            const double high = evaluator.evaluate(property.range, property.range.parsed.terms[1]).number;
            if (low <= high) {
                *number = std::clamp(*number, low, high);
            }
        }
    }
    if (stored == values_[index]) {
        return WriteOutcome::unchanged;
    }
    values_[index] = std::move(stored);
    property_changed(index);
    return WriteOutcome::written;
}

// recursion-bound: maximum_composite_rule_depth; stack 160 bytes per level
void CompositeControl::property_changed(const std::size_t index) {
    const CompositePropertyDefinition& property = (*definition_).properties[index];
    invalidate_geometry();
    invalidate(property.affects | Dirty::paint | Dirty::hit_test);
    if (property.presentational) {
        return;
    }
    publish_change(*changed_events_[index]);
    if (!is_alive()) {
        return;
    }
    if (property.changed_event) {
        const control_language::CompositeEventDefinition& event = (*definition_).events[*property.changed_event];
        raise(*property.changed_event, event.payload ? values_[index] : BindingValue{});
        if (!is_alive()) {
            return;
        }
    }
    CompositeInstanceAccess::fire_trigger(*this, CompositeTrigger::changed, {}, index, 0.0);
    if (!is_alive()) {
        return;
    }
    write_bound_children(stxlib::Optional<std::size_t>::of(index));
    // The property's aliases changed with it: their `changed(<alias>)`
    // rules fire and the children bound to them follow, in declaration
    // order.
    for (std::size_t alias = 0U; alias < (*definition_).properties.size(); ++alias) {
        if (!is_alive()) {
            return;
        }
        const std::optional<std::size_t> aliased = (*definition_).properties[alias].alias_of;
        if (!aliased || *aliased != index) {
            continue;
        }
        CompositeInstanceAccess::fire_trigger(*this, CompositeTrigger::changed, {}, alias, 0.0);
        if (!is_alive()) {
            return;
        }
        write_bound_children(stxlib::Optional<std::size_t>::of(alias));
    }
}

void CompositeControl::raise(const std::size_t event, BindingValue payload) {
    CompositeEvent raised{};
    raised.name = (*definition_).events[event].name;
    raised.payload = std::move(payload);
    gui_forms::detail::call_out_last(raised_, raised);
}

BindingValue CompositeControl::presentational_value(const std::string_view name) const {
    for (std::size_t index = 0U; index < (*definition_).properties.size(); ++index) {
        const CompositePropertyDefinition& property = (*definition_).properties[index];
        if (property.name == name && property.presentational) {
            return values_[index];
        }
    }
    return BindingValue{};
}

void CompositeControl::bind_command(const std::string_view name, Command* command) {
    for (std::size_t index = 0U; index < (*definition_).properties.size(); ++index) {
        const CompositePropertyDefinition& property = (*definition_).properties[index];
        // As the document writes it (`action-command`), or as a form's
        // binding names it, registered (`action_command`).
        const bool named = property.name == name || property.descriptor.name == name;
        if (!named) {
            continue;
        }
        if (!property.command) {
            throw std::invalid_argument("CompositeControl::bind_command: not a command property");
        }
        commands_[index] = command;
        if (command == nullptr) {
            return;
        }
        // The children that bind it take the command (a button's
        // bind(Command&), through their schema type's binder).
        for (const control_language::CompositeChildBinding& binding : (*definition_).child_bindings) {
            if (binding.source != index) {
                continue;
            }
            for (const MadeChild& made : children_) {
                if (made.local_id != binding.child) {
                    continue;
                }
                const form_language::FormSchemaType& type = (*definition_).schema.types[made.schema_type];
                if (type.bind_command != nullptr) {
                    (*type.bind_command)(*made.control, *command);
                }
            }
        }
        return;
    }
    throw std::invalid_argument("CompositeControl::bind_command: no such property");
}

// -- commands and rules ------------------------------------------------------------

// recursion-bound: maximum_composite_condition_depth * maximum_expression_depth; stack 96 bytes per level
bool CompositeControl::command_enabled_at(const std::size_t command) const {
    if (!effectively_enabled()) {
        return false;
    }
    const CompositeEvaluator evaluator(*this, CompositeFiring{});
    return evaluator.holds((*definition_).commands[command].enabled);
}

bool CompositeControl::command_enabled(const std::string_view name) const {
    for (std::size_t index = 0U; index < (*definition_).commands.size(); ++index) {
        if ((*definition_).commands[index].name == name) {
            return command_enabled_at(index);
        }
    }
    return false;
}

// A command run by a rule or by another command's run(...) counts in the rule
// depth, so a command that runs itself ends (A-gf-controls-02-F2).
// recursion-bound: maximum_composite_rule_depth; stack 96 bytes per level
bool CompositeControl::run_command(const std::size_t command) {
    if (firing_depth_ >= maximum_composite_rule_depth) {
        ++statistics_.refused_firings;
        return false;
    }
    if (!command_enabled_at(command)) {
        ++statistics_.commands_refused;
        return false;
    }
    const DepthScope depth(firing_depth_);
    ++statistics_.commands_run;
    CompositeInstanceAccess::run_calls(*this, (*definition_).commands[command].run, CompositeFiring{});
    return true;
}

bool CompositeControl::perform(const std::string_view name) {
    for (std::size_t index = 0U; index < (*definition_).commands.size(); ++index) {
        if ((*definition_).commands[index].name == name) {
            return run_command(index);
        }
    }
    return false;
}

// recursion-bound: maximum_composite_rule_depth; stack 112 bytes per level
void CompositeControl::fire(const std::size_t rule, const double wheel_notches) {
    const CompositeRuleDefinition& declared = (*definition_).rules[rule];
    if (firing_depth_ >= maximum_composite_rule_depth) {
        ++statistics_.refused_firings;
        return;
    }
    const DepthScope depth(firing_depth_);
    CompositeFiring firing{};
    firing.wheel_notches = wheel_notches;
    const CompositeEvaluator evaluator(*this, firing);
    if (!evaluator.holds(declared.when)) {
        return;
    }
    ++statistics_.rule_firings;
    CompositeInstanceAccess::run_actions(*this, declared.first_action, declared.action_count, firing);
}

// recursion-bound: maximum_composite_rule_depth; stack 192 bytes per level
void CompositeInstanceAccess::fire_trigger(CompositeControl& control, const CompositeTrigger trigger,
                                           const std::string_view child, const std::optional<std::size_t> property,
                                           const double wheel_notches) {
    const CompositeDefinition& definition = *control.definition_;
    for (std::size_t index = 0U; index < definition.rules.size(); ++index) {
        const CompositeRuleDefinition& rule = definition.rules[index];
        if (rule.trigger != trigger || rule.child != child) {
            continue;
        }
        if (trigger == CompositeTrigger::changed && rule.property != property) {
            continue;
        }
        control.fire(index, wheel_notches);
        if (!control.is_alive()) {
            return;
        }
    }
}

std::optional<BindingValue> CompositeInstanceAccess::property_value_of(const CompositeControl& control,
                                                                       const std::size_t index,
                                                                       const CompositeValue& value) {
    const CompositePropertyDefinition& property = (*control.definition_).properties[index];
    switch (property.kind) {
    case ControlPropertyKind::boolean: return BindingValue{CompositeEvaluator::truthy(value)};
    case ControlPropertyKind::number:
    case ControlPropertyKind::signed_integer:
    case ControlPropertyKind::unsigned_integer: {
        if (value.kind != CompositeValueKind::number && value.kind != CompositeValueKind::boolean) {
            return std::nullopt;
        }
        const double number = value.kind == CompositeValueKind::boolean ? (value.boolean ? 1.0 : 0.0) : value.number;
        return convert_property_value(BindingValue{number}, property.descriptor);
    }
    case ControlPropertyKind::text:
        if (value.kind == CompositeValueKind::text || value.kind == CompositeValueKind::word) {
            return BindingValue{value.text};
        }
        return std::nullopt;
    case ControlPropertyKind::enumeration: {
        if (value.kind != CompositeValueKind::word && value.kind != CompositeValueKind::text) {
            return std::nullopt;
        }
        if (!property.descriptor.enumeration) {
            return std::nullopt;
        }
        for (const PropertyEnumChoice& choice : (*property.descriptor.enumeration).choices) {
            if (choice.name != value.text) {
                continue;
            }
            PropertyEnumValue chosen{};
            chosen.type_name = (*property.descriptor.enumeration).type_name;
            chosen.name = choice.name;
            chosen.value = choice.value;
            return BindingValue{chosen};
        }
        return std::nullopt;
    }
    // The other kinds hold no binding value; only a presentational number passes through.
    default:
        if (property.presentational && value.kind == CompositeValueKind::number) {
            return BindingValue{value.number};
        }
        return std::nullopt;
    }
}

// recursion-bound: maximum_composite_rule_depth; stack 448 bytes per level
void CompositeInstanceAccess::run_actions(CompositeControl& control, const std::size_t first, const std::size_t count,
                                          const CompositeFiring firing) {
    const CompositeDefinition& definition = *control.definition_;
    for (std::size_t offset = 0U; offset < count; ++offset) {
        // Disposed inside a firing: the remaining actions are dropped
        // (ADR-003 rule 5).
        if (!control.is_alive()) {
            return;
        }
        const CompositeActionDefinition& action = definition.actions[first + offset];
        const CompositeEvaluator evaluator(control, firing);
        if (!action.base_property.empty()) {
            // set, toggle or step of a base type's property (`enabled`),
            // through its registered property.
            write_base(control, action.kind, action.base_property, evaluator, action.value);
            continue;
        }
        switch (action.kind) {
        case ControlActionKind::set: {
            const std::optional<BindingValue> value =
                property_value_of(control, action.target, evaluator.first(action.value));
            if (value) {
                static_cast<void>(control.write_property(action.target, *value));
            }
            break;
        }
        case ControlActionKind::toggle: {
            const BindingValue current = control.read_property(action.target);
            const bool* truth = std::get_if<bool>(&current);
            if (truth != nullptr) {
                static_cast<void>(control.write_property(action.target, BindingValue{!*truth}));
            }
            break;
        }
        case ControlActionKind::step: {
            const CompositeValue current = CompositeEvaluator::value_of(control.read_property(action.target));
            CompositeValue stepped{};
            stepped.kind = CompositeValueKind::number;
            stepped.number = current.number + evaluator.number(action.value);
            const std::optional<BindingValue> value = property_value_of(control, action.target, stepped);
            if (value) {
                static_cast<void>(control.write_property(action.target, *value));
            }
            break;
        }
        case ControlActionKind::run: static_cast<void>(control.run_command(action.target)); break;
        case ControlActionKind::raise: control.raise(action.target, BindingValue{}); break;
        case ControlActionKind::focus: {
            const BorrowedPointer<SurfaceRoot> root = control.surface_root();
            if (root == nullptr) {
                break;
            }
            const Control::Ptr target = action.child.empty() ? control.shared_from_this() : control.child(action.child);
            if (target) {
                static_cast<void>((*root).request_focus(target));
            }
            break;
        }
        case ControlActionKind::invoke: {
            Command* const command = control.commands_[action.target];
            if (command != nullptr) {
                static_cast<void>((*command).execute(control.stable_id().value()));
            }
            break;
        }
        case ControlActionKind::open:
        case ControlActionKind::close:
            open_overlay(control, action.child, action.kind == ControlActionKind::open);
            break;
        default:
            // Refused by the definition compiler.
            break;
        }
    }
}

void CompositeInstanceAccess::open_overlay(CompositeControl& control, const std::string_view child, const bool open) {
    const Control::Ptr target = control.child(child);
    if (!target) {
        return;
    }
    // The overlay types (form_catalog.hpp, form_overlay_types), each
    // through its own opening: a popup closes as cancelled, as Escape does.
    PopupContainerBox* const popup = dynamic_cast<PopupContainerBox*>(target.get());
    DropDownButton* const drop_down = dynamic_cast<DropDownButton*>(target.get());
    ComboBox* const combo = dynamic_cast<ComboBox*>(target.get());
    DateTimePicker* const picker = dynamic_cast<DateTimePicker*>(target.get());
    if (popup != nullptr && open) {
        (*popup).show_popup();
    } else if (popup != nullptr) {
        static_cast<void>((*popup).close_popup(PopupCloseReason::cancelled));
    } else if (drop_down != nullptr) {
        (*drop_down).set_drop_down_open(open);
    } else if (combo != nullptr) {
        (*combo).dropped_down = open;
    } else if (picker != nullptr) {
        (*picker).dropped_down = open;
    }
}

void CompositeInstanceAccess::write_base_call(CompositeControl& control, const std::string_view call,
                                              const std::string& written_name, const CompositeEvaluator& evaluator,
                                              const CompositeExpression& calls, const ExpressionNodeIndex value_node) {
    const std::string name = control_language::composite_registered_name(written_name);
    const std::optional<BindingValue> current = control.property_value(name);
    if (!current) {
        ++control.statistics_.refused_writes;
        return;
    }
    std::optional<BindingValue> written{};
    if (call == "toggle") {
        const bool* truth = std::get_if<bool>(&*current);
        if (truth != nullptr) {
            written = BindingValue{!*truth};
        }
    } else {
        const CompositeValue given = evaluator.evaluate(calls, value_node);
        if (call == "step") {
            written = BindingValue{CompositeEvaluator::value_of(*current).number + given.number};
        } else if (given.kind == CompositeValueKind::boolean) {
            written = BindingValue{given.boolean};
        } else if (given.kind == CompositeValueKind::number) {
            written = BindingValue{given.number};
        } else if (given.kind == CompositeValueKind::text || given.kind == CompositeValueKind::word) {
            written = BindingValue{given.text};
        }
    }
    if (!written) {
        ++control.statistics_.refused_writes;
        return;
    }
    try {
        control.set_property_value(name, *written);
    } catch (const std::logic_error&) {
        ++control.statistics_.refused_writes;
    }
}

void CompositeInstanceAccess::write_base(CompositeControl& control, const ControlActionKind kind,
                                         const std::string& name, const CompositeEvaluator& evaluator,
                                         const CompositeExpression& value) {
    const std::optional<BindingValue> current = control.property_value(name);
    if (!current) {
        ++control.statistics_.refused_writes;
        return;
    }
    std::optional<BindingValue> written{};
    if (kind == ControlActionKind::toggle) {
        const bool* truth = std::get_if<bool>(&*current);
        if (truth != nullptr) {
            written = BindingValue{!*truth};
        }
    } else if (kind == ControlActionKind::step) {
        const CompositeValue held = CompositeEvaluator::value_of(*current);
        written = BindingValue{held.number + evaluator.number(value)};
    } else if (kind == ControlActionKind::set) {
        const CompositeValue given = evaluator.first(value);
        if (given.kind == CompositeValueKind::boolean) {
            written = BindingValue{given.boolean};
        } else if (given.kind == CompositeValueKind::number) {
            written = BindingValue{given.number};
        } else if (given.kind == CompositeValueKind::text || given.kind == CompositeValueKind::word) {
            written = BindingValue{given.text};
        }
    }
    if (!written) {
        ++control.statistics_.refused_writes;
        return;
    }
    // The registered property converts (a number to an integer, a word to
    // an enumeration choice); a value it refuses changes nothing.
    try {
        control.set_property_value(name, *written);
    } catch (const std::logic_error&) {
        ++control.statistics_.refused_writes;
    }
}

// recursion-bound: maximum_composite_rule_depth; stack 464 bytes per level
void CompositeInstanceAccess::run_calls(CompositeControl& control, const CompositeExpression& calls,
                                        const CompositeFiring firing) {
    const CompositeDefinition& definition = *control.definition_;
    for (const ExpressionNodeIndex term : calls.parsed.terms) {
        if (!control.is_alive()) {
            return;
        }
        const ExpressionNode& node = calls.parsed.nodes[term.value];
        if (node.kind != ExpressionNodeKind::call || node.argument_count == 0U) {
            continue;
        }
        const ExpressionNode& named = calls.parsed.nodes[calls.parsed.arguments[node.first_argument].value];
        const std::string_view target = named.kind == ExpressionNodeKind::self_reference ? std::string_view(named.member)
                                                                                         : std::string_view(named.text);
        const CompositeEvaluator evaluator(control, firing);
        std::optional<std::size_t> property{};
        for (std::size_t index = 0U; index < definition.properties.size(); ++index) {
            if (definition.properties[index].name == target) {
                property = index;
            }
        }
        const ExpressionNodeIndex value_node =
            node.argument_count >= 2U ? calls.parsed.arguments[node.first_argument + 1U] : ExpressionNodeIndex{};
        const bool writes = node.text == "set" || node.text == "toggle" || node.text == "step";
        if (writes && !property) {
            // A base type's property (the definition compiler admitted only
            // a declared one or the base's): through its registered property.
            write_base_call(control, node.text, std::string(target), evaluator, calls, value_node);
            continue;
        }
        if (node.text == "set" && property && node.argument_count >= 2U) {
            const std::optional<BindingValue> value =
                property_value_of(control, *property, evaluator.evaluate(calls, value_node));
            if (value) {
                static_cast<void>(control.write_property(*property, *value));
            }
        } else if (node.text == "toggle" && property) {
            const BindingValue current = control.read_property(*property);
            const bool* truth = std::get_if<bool>(&current);
            if (truth != nullptr) {
                static_cast<void>(control.write_property(*property, BindingValue{!*truth}));
            }
        } else if (node.text == "step" && property && node.argument_count >= 2U) {
            const CompositeValue current = CompositeEvaluator::value_of(control.read_property(*property));
            CompositeValue stepped{};
            stepped.kind = CompositeValueKind::number;
            stepped.number = current.number + evaluator.evaluate(calls, value_node).number;
            const std::optional<BindingValue> value = property_value_of(control, *property, stepped);
            if (value) {
                static_cast<void>(control.write_property(*property, *value));
            }
        } else if (node.text == "run") {
            for (std::size_t index = 0U; index < definition.commands.size(); ++index) {
                if (definition.commands[index].name == target) {
                    static_cast<void>(control.run_command(index));
                }
            }
        } else if (node.text == "raise") {
            for (std::size_t index = 0U; index < definition.events.size(); ++index) {
                if (definition.events[index].name == target) {
                    control.raise(index, BindingValue{});
                }
            }
        } else if (node.text == "focus") {
            const BorrowedPointer<SurfaceRoot> root = control.surface_root();
            const std::string_view local = target.starts_with("@") ? target.substr(1U) : target;
            const Control::Ptr focused = local == "self" ? control.shared_from_this() : control.child(local);
            if (root != nullptr && focused) {
                static_cast<void>((*root).request_focus(focused));
            }
        }
    }
}

BindingValue CompositeInstanceAccess::read(const CompositeControl& control, const std::size_t index) {
    BindingValue value = control.read_property(index);
    return value;
}

void CompositeInstanceAccess::write(CompositeControl& control, const std::size_t index, const BindingValue& value) {
    if (control.write_property(index, value) == CompositeControl::WriteOutcome::refused) {
        throw std::invalid_argument("the composite's property refuses the value");
    }
}

// -- geometry and painting ---------------------------------------------------------

void CompositeControl::invalidate_geometry() noexcept {
    geometry_.valid = false;
}

// recursion-bound: maximum_composite_condition_depth * maximum_expression_depth; stack 128 bytes per level
void CompositeControl::ensure_geometry() const {
    if (geometry_.valid) {
        return;
    }
    const CompositeEvaluator evaluator(*this, CompositeFiring{});
    evaluator.evaluate_geometry(client_rectangle(), geometry_);
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    const Rect client = client_rectangle();
    // The count, the definition and the running hit count are locals: each
    // box stored into geometry_ could alias them, so read through `this`
    // they would be loaded again for every part.
    const std::size_t count = geometry_.count;
    const std::span<const CompositePartDefinition> parts((*definition_).parts);
    for (std::size_t index = 0U; index < count; ++index) {
        Rect published = geometry_.logical[index];
        if (mirrored) {
            published.x = client.x + client.right() - published.right();
        }
        geometry_.published[index] = published;
    }
    // The hit partition's targets, topmost (last declared) first, and their
    // touch regions in the client area.
    std::size_t hits = 0U;
    for (std::size_t offset = count; offset > 2U; --offset) {
        const std::size_t index = offset - 1U;
        const CompositePartDefinition& part = parts[index];
        if (part.hit == ControlPartHit::none || !geometry_.present[index]) {
            continue;
        }
        geometry_.hit_targets[hits] = part_hit_target(part, geometry_.published[index]);
        geometry_.hit_parts[hits] = index;
        ++hits;
    }
    geometry_.hit_count = hits;
    const std::span<const HitTarget> targets(geometry_.hit_targets.data(), geometry_.hit_count);
    const std::span<HitRegion> regions(geometry_.hit_regions.data(), geometry_.hit_count);
    static_cast<void>(assign_hit_regions(targets, client, regions));
    geometry_.valid = true;
    ++statistics_.geometry_passes;
}

Size CompositeControl::parts_extent() const {
    // The parts' own extent: their boxes evaluated over an empty client,
    // where only fixed widths, heights and text extents take room.
    Geometry probe{};
    const CompositeEvaluator evaluator(*this, CompositeFiring{});
    evaluator.evaluate_geometry(Rect{}, probe);
    double left = 0.0;
    double top = 0.0;
    double right = 0.0;
    double bottom = 0.0;
    for (std::size_t index = 2U; index < probe.count; ++index) {
        if (!probe.present[index]) {
            continue;
        }
        const Rect box = probe.logical[index];
        left = std::min(left, box.x);
        top = std::min(top, box.y);
        right = std::max(right, box.right());
        bottom = std::max(bottom, box.bottom());
    }
    const Size parts{right - left, bottom - top};
    return parts;
}

Control* CompositeControl::content_root() const noexcept {
    Control* found = nullptr;
    for (const Control::Ptr& child : children()) {
        if (!(*child).visible.read()) {
            continue;
        }
        if (found != nullptr || (*child).dock.read() != DockStyle::fill) {
            return nullptr;
        }
        found = child.get();
    }
    return found;
}

namespace {

// One axis of a query with `inset` taken off a definite or at-most extent;
// the content kinds pass through.
AvailableExtent deflated_extent(const AvailableExtent extent, const double inset) noexcept {
    if (extent.kind != AvailableExtentKind::definite && extent.kind != AvailableExtentKind::at_most) {
        return extent;
    }
    const AvailableExtent deflated{extent.kind, LogicalLength{std::max(0.0, extent.extent.value() - inset)}};
    return deflated;
}

// A measure(Size) extent as a finite at-most extent.
AvailableExtent at_most_of(const double available) noexcept {
    const double finite = std::isfinite(available) ? std::clamp(available, 0.0, practical_unbounded_extent)
                                                   : practical_unbounded_extent;
    return at_most_extent(LogicalLength{finite});
}

} // namespace

// recursion-bound: maximum_control_tree_depth; stack 160 bytes per level
Size CompositeControl::measure_through_content(Control& content, const LayoutConstraint& constraint) {
    const Insets own = padding.read();
    const Insets margin = content.margin.read();
    const double horizontal = own.left + own.right + margin.left + margin.right;
    const double vertical = own.top + own.bottom + margin.top + margin.bottom;
    const LayoutConstraint inner{deflated_extent(constraint.width, horizontal),
                                 deflated_extent(constraint.height, vertical)};
    const Size measured = content.measure_for_layout(inner);
    const Size parts = parts_extent();
    Size result{std::max(measured.width + horizontal, parts.width),
                std::max(measured.height + vertical, parts.height)};
    const Rect requested = requested_bounds();
    if (!auto_size.read() && requested.width > 0.0) {
        result.width = requested.width;
    }
    if (!auto_size.read() && requested.height > 0.0) {
        result.height = requested.height;
    }
    return result;
}

// recursion-bound: maximum_control_tree_depth; stack 96 bytes per level
Size CompositeControl::measure(const Size available) {
    Control* const content = content_root();
    if (content != nullptr) {
        const LayoutConstraint constraint{at_most_of(available.width), at_most_of(available.height)};
        const Size through = measure_through_content(*content, constraint);
        return through;
    }
    const Size base = UserControl::measure(available);
    const Size parts = parts_extent();
    const Size measured{std::max(base.width, parts.width), std::max(base.height, parts.height)};
    return measured;
}

// recursion-bound: maximum_control_tree_depth; stack 96 bytes per level
Size CompositeControl::measure_intrinsic(const LayoutConstraint& constraint) {
    Control* const content = content_root();
    if (content == nullptr) {
        const Size base = UserControl::measure_intrinsic(constraint);
        return base;
    }
    Size measured = measure_through_content(*content, constraint);
    if (constraint.width.kind == AvailableExtentKind::definite) {
        measured.width = constraint.width.extent.value();
    }
    if (constraint.height.kind == AvailableExtentKind::definite) {
        measured.height = constraint.height.extent.value();
    }
    return measured;
}

// recursion-bound: maximum_control_tree_depth; stack 64 bytes per level
stxlib::Optional<double> CompositeControl::first_baseline(const double width) {
    stxlib::Optional<double> baseline{};
    Control* const content = content_root();
    if (content == nullptr) {
        return baseline;
    }
    const Insets own = padding.read();
    const Insets margin = (*content).margin.read();
    const double inner = std::max(0.0, width - own.left - own.right - margin.left - margin.right);
    const stxlib::Optional<double> inside = (*content).first_baseline(inner);
    if (inside.present()) {
        baseline.set(own.top + margin.top + *inside.value());
    }
    return baseline;
}

// recursion-bound: maximum_control_tree_depth; stack 64 bytes per level
stxlib::Optional<double> CompositeControl::last_baseline(const double width) {
    stxlib::Optional<double> baseline{};
    Control* const content = content_root();
    if (content == nullptr) {
        return baseline;
    }
    const Insets own = padding.read();
    const Insets margin = (*content).margin.read();
    const double inner = std::max(0.0, width - own.left - own.right - margin.left - margin.right);
    const stxlib::Optional<double> inside = (*content).last_baseline(inner);
    if (inside.present()) {
        baseline.set(own.top + margin.top + *inside.value());
    }
    return baseline;
}

void CompositeControl::arrange(const Rect final_bounds) {
    UserControl::arrange(final_bounds);
    invalidate_geometry();
}

const ControlAnatomy& CompositeControl::anatomy() const noexcept {
    return (*definition_).anatomy;
}

// A nested call while the declared states are evaluated answers from the
// states decided so far (deciding_states_), so a `when` reading the
// composite's own states does not recurse (A-gf-controls-02-F1).
AnatomyStateSet CompositeControl::anatomy_states() const {
    if (deciding_states_ != nullptr) {
        return *deciding_states_;
    }
    AnatomyStateSet states = base_anatomy_states();
    if (pressed_part_.present() && pressed_inside_) {
        states.insert(AnatomyState::pressed);
    }
    if (drag_ != nullptr && (*drag_).running()) {
        states.insert(AnatomyState::captured);
    }
    const DecidingStatesScope deciding(deciding_states_, states);
    const CompositeEvaluator evaluator(*this, CompositeFiring{});
    for (const control_language::CompositeStateDefinition& state : (*definition_).states) {
        if (!evaluator.holds(state.when)) {
            continue;
        }
        if (state.standard) {
            states.insert(*state.standard);
        }
        if (state.custom_index) {
            states.insert(*state.custom_index);
        }
    }
    return states;
}

AnatomyStateSet CompositeControl::part_states(const std::size_t part) const {
    AnatomyStateSet states{};
    const CompositePartDefinition& declared = (*definition_).parts[part];
    const bool captured = drag_ != nullptr && (*drag_).running() && drag_state_.part == stxlib::Optional<std::size_t>::of(part);
    for (const AnatomyState state : declared.states) {
        const bool active = (state == AnatomyState::hot && hot_part_ == stxlib::Optional<std::size_t>::of(part)) ||
                            (state == AnatomyState::pressed && pressed_part_ == stxlib::Optional<std::size_t>::of(part) && pressed_inside_) ||
                            (state == AnatomyState::captured && captured) ||
                            (state == AnatomyState::disabled && geometry_.disabled[part]);
        if (active) {
            states.insert(state);
        }
    }
    return states;
}

void CompositeControl::publish_part_geometry(const std::span<PartGeometry> geometry) const {
    ensure_geometry();
    const AnatomyStateSet control_states = anatomy_states();
    const std::size_t count = std::min(geometry.size(), geometry_.count);
    for (std::size_t index = 0U; index < count; ++index) {
        PartGeometry record{};
        record.bounds = geometry_.present[index] ? geometry_.published[index] : Rect{};
        record.present = geometry_.present[index] && !record.bounds.empty();
        record.states = part_states(index);
        // Drawn facts (stage C, 2.10): a part is drawn with the control's
        // states, its own hot and pressed replacing the control's for a part
        // that lists them (a stepper's arrows are hot one at a time), and
        // disabled where its rule disables it; the focus cue (part 1) over
        // the part the document names.
        AnatomyStateSet drawn_states = control_states;
        if (index >= 2U) {
            const CompositePartDefinition& part = (*definition_).parts[index];
            for (const AnatomyState state : part.states) {
                drawn_states.erase(state);
                if (record.states.contains(state)) {
                    drawn_states.insert(state);
                }
            }
            if (geometry_.disabled[index]) {
                drawn_states.erase(AnatomyState::enabled);
                drawn_states.insert(AnatomyState::disabled);
            }
        }
        record.drawn_states.set(drawn_states);
        const bool cue_named = (*definition_).focus.visible_cue.has_value();
        if (index == 1U && cue_named && *(*definition_).focus.visible_cue < geometry_.count) {
            // The window's overlay reads the published box. The local
            // painter uses the same cue, even when it omits the label.
            const std::size_t cue = *(*definition_).focus.visible_cue;
            record.bounds = geometry_.published[cue];
            record.present = geometry_.present[cue] && !record.bounds.empty();
            record.drawn.set(record.bounds);
        }
        geometry[index] = record;
    }
}

Rect CompositeControl::part_bounds(const std::string_view part) const {
    ensure_geometry();
    for (std::size_t index = 0U; index < geometry_.count; ++index) {
        const bool named = (*definition_).parts[index].name == part;
        if (named && geometry_.present[index]) {
            return geometry_.published[index];
        }
    }
    return Rect{};
}

void CompositeControl::on_paint(Painter& painter, const Rect local_damage) {
    UserControl::on_paint(painter, local_damage);
    ensure_geometry();
    const PartGeometryBuffer declared = published_part_geometry();
    const AnatomyStateSet control_states = anatomy_states();
    const FontSpec font = text_font(FontSpec{});
    for (std::size_t index = 2U; index < geometry_.count; ++index) {
        if (!geometry_.present[index]) {
            continue;
        }
        const CompositePartDefinition& part = (*definition_).parts[index];
        const PartGeometry& declared_part = declared.geometry[index];
        if (part.paint_hook) {
            std::string hooked{};
            if (part.text_property) {
                const BindingValue value = read_property(*part.text_property);
                const std::string* text = std::get_if<std::string>(&value);
                if (text != nullptr) {
                    hooked = *text;
                }
            }
            CompositePaintHook hook{};
            hook.part = part.name;
            hook.bounds = declared_part.drawn_bounds();
            hook.states = declared_part.drawn_state_set();
            hook.text = hooked;
            paint_hook(painter, hook);
            continue;
        }
        PartPaint paint{.role = part.role,
                        .bounds = declared_part.drawn_bounds(),
                        .states = declared_part.drawn_state_set(),
                        .family = (*definition_).family};
        paint.mark = part.mark;
        paint.corner_radius = paint_radius(part, paint.bounds);
        paint.font = font;
        paint.key.set(PartKey{part.registered, {}, {}});
        std::string shown{};
        if (part.text_property && text_role(part.role)) {
            const BindingValue value = read_property(*part.text_property);
            const std::string* text = std::get_if<std::string>(&value);
            if (text != nullptr) {
                shown = *text;
            }
            paint.text = lend_paint_text(shown);
        }
        paint_part(painter, *this, paint);
    }
    // The focus cue, where the document names one.
    const bool cue = (*definition_).focus.visible_cue.has_value() && control_states.contains(AnatomyState::focus_visible);
    if (cue && *(*definition_).focus.visible_cue < geometry_.count) {
        PartPaint focus{.role = PartRole::focus,
                        .bounds = declared.geometry[1].drawn_bounds(),
                        .states = declared.geometry[1].drawn_state_set(),
                        .family = (*definition_).family};
        focus.key.set(PartKey{"focus", {}, {}});
        paint_part(painter, *this, focus);
    }
}

void CompositeControl::paint_hook(Painter&, const CompositePaintHook&) {}

// The hit partition over the composite's parts (part_shape.hpp,
// hit_region_at): a click hits the topmost part painting the point, or an
// authored hit-expand; a touch is selected with the parts' owned padding
// (select_touch_target), laid out with the geometry (ensure_geometry).
stxlib::Optional<std::size_t> CompositeControl::part_at(const Point local_point, const PointerSource source) const {
    ensure_geometry();
    const std::span<const HitTarget> targets(geometry_.hit_targets.data(), geometry_.hit_count);
    const std::span<const HitRegion> regions(geometry_.hit_regions.data(), geometry_.hit_count);
    const stxlib::Optional<std::size_t> hit = hit_region_at(targets, regions, local_point, source);
    const std::size_t* const position = hit.value();
    if (position == nullptr) {
        return stxlib::Optional<std::size_t>::none();
    }
    return stxlib::Optional<std::size_t>::of(geometry_.hit_parts[*position]);
}

// -- input -------------------------------------------------------------------------

void CompositeControl::activate_part(const std::size_t part) {
    const std::optional<std::size_t> command = (*definition_).parts[part].activates;
    if (!command || geometry_.disabled[part]) {
        return;
    }
    static_cast<void>(run_command(*command));
}

void CompositeControl::on_mouse_down(MouseEventArgs& arguments) {
    if (arguments.button == PointerButton::primary) {
        released_part_.reset();
        const stxlib::Optional<std::size_t> part = part_at(arguments.location, pointer_source(arguments.pointer_id));
        if (part.present()) {
            const CompositePartDefinition& declared = (*definition_).parts[(*part.value())];
            pressed_part_ = part;
            pressed_inside_ = true;
            invalidate(Dirty::paint);
            // A press on a part that presses is the composite's.
            if (declared.press != 0U) {
                arguments.handled = true;
            }
            if (pressing(declared, ControlPress::drag) && drag_ != nullptr && declared.drag) {
                const ScaleFrame own_frame = window_frame();
                const Rect box = geometry_.published[(*part.value())];
                DragStart start{};
                start.key = static_cast<std::uint64_t>((*part.value()));
                start.source.set(frame_to_outer(own_frame, box));
                start.threshold = (*definition_).drags[*declared.drag].threshold;
                drag_state_ = DragState{};
                drag_state_.part = part;
                const DragStartResult result = (*drag_).press(pointer_event_of(arguments), start);
                if (result == DragStartResult::armed || result == DragStartResult::started) {
                    arguments.handled = true;
                }
            }
            if (pressing(declared, ControlPress::down)) {
                activate_part((*part.value()));
            }
            if (pressing(declared, ControlPress::repeat)) {
                activate_part((*part.value()));
                begin_repeat((*part.value()));
            }
            if (!is_alive()) {
                return;
            }
        }
        CompositeInstanceAccess::fire_trigger(*this, CompositeTrigger::mouse_down, {}, std::nullopt, 0.0);
        if (!is_alive()) {
            return;
        }
    }
    UserControl::on_mouse_down(arguments);
}

void CompositeControl::on_mouse_move(MouseEventArgs& arguments) {
    if (drag_ != nullptr && (*drag_).running()) {
        const bool taken = (*drag_).pointer(pointer_event_of(arguments));
        if (taken) {
            arguments.handled = true;
        }
    }
    const stxlib::Optional<std::size_t> part = part_at(arguments.location, pointer_source(arguments.pointer_id));
    const bool inside = pressed_part_.present() && part == pressed_part_;
    if (part != hot_part_ || inside != pressed_inside_) {
        hot_part_ = part;
        pressed_inside_ = inside;
        invalidate(Dirty::paint);
    }
    UserControl::on_mouse_move(arguments);
}

void CompositeControl::on_mouse_up(MouseEventArgs& arguments) {
    if (arguments.button == PointerButton::primary) {
        if (drag_ != nullptr && (*drag_).running()) {
            const bool planned = drag_state_.planned;
            const bool taken = (*drag_).pointer(pointer_event_of(arguments));
            if (taken) {
                arguments.handled = true;
            }
            // The release of a drag is no click.
            if (planned) {
                arguments.suppress_click = true;
            }
        }
        const stxlib::Optional<std::size_t> part = part_at(arguments.location, pointer_source(arguments.pointer_id));
        if (pressed_part_.present() && part == pressed_part_ && !arguments.suppress_click) {
            released_part_ = pressed_part_;
        }
        pressed_part_.reset();
        pressed_inside_ = false;
        repeat_frames_.disconnect();
        invalidate(Dirty::paint);
        CompositeInstanceAccess::fire_trigger(*this, CompositeTrigger::mouse_up, {}, std::nullopt, 0.0);
        if (!is_alive()) {
            return;
        }
    }
    UserControl::on_mouse_up(arguments);
}

void CompositeControl::on_mouse_click(MouseEventArgs& arguments) {
    const stxlib::Optional<std::size_t> part = released_part_;
    released_part_.reset();
    if (part.present() && pressing((*definition_).parts[(*part.value())], ControlPress::click)) {
        activate_part((*part.value()));
        if (!is_alive()) {
            return;
        }
    }
    CompositeInstanceAccess::fire_trigger(*this, CompositeTrigger::click, {}, std::nullopt, 0.0);
    if (!is_alive()) {
        return;
    }
    // The composite's own activation (`activated(self)`) is its click, as
    // a child's that is no button (composite_children.cpp), unless its
    // `activation` takes a double click.
    if (!activates_on_double_click((*definition_).focus.activation)) {
        CompositeInstanceAccess::fire_trigger(*this, CompositeTrigger::activated, {}, std::nullopt, 0.0);
        if (!is_alive()) {
            return;
        }
    }
    UserControl::on_mouse_click(arguments);
}

void CompositeControl::on_mouse_double_click(MouseEventArgs& arguments) {
    if (activates_on_double_click((*definition_).focus.activation) && arguments.button == PointerButton::primary) {
        CompositeInstanceAccess::fire_trigger(*this, CompositeTrigger::activated, {}, std::nullopt, 0.0);
        if (!is_alive()) {
            return;
        }
    }
    UserControl::on_mouse_double_click(arguments);
}

void CompositeControl::on_mouse_leave() {
    if (hot_part_.present()) {
        hot_part_.reset();
        invalidate(Dirty::paint);
    }
    UserControl::on_mouse_leave();
}

double CompositeInstanceAccess::wheel_notches(const MouseEventArgs& arguments) noexcept {
    double notches = arguments.wheel_delta.y;
    if (arguments.wheel_unit == WheelDeltaUnit::pixels && notches != 0.0) {
        notches = notches > 0.0 ? 1.0 : -1.0;
    }
    return notches;
}

void CompositeControl::on_mouse_wheel(MouseEventArgs& arguments) {
    const double notches = CompositeInstanceAccess::wheel_notches(arguments);
    const std::uint64_t before = statistics_.rule_firings;
    CompositeInstanceAccess::fire_trigger(*this, CompositeTrigger::mouse_wheel, {}, std::nullopt, notches);
    if (!is_alive()) {
        return;
    }
    if (statistics_.rule_firings != before) {
        arguments.handled = true;
    }
    UserControl::on_mouse_wheel(arguments);
}

bool CompositeControl::claims_key(const std::uint32_t physical_key, const Modifier modifiers) const noexcept {
    for (const CompositeRuleDefinition& rule : (*definition_).rules) {
        if (rule.trigger == CompositeTrigger::key && rule.key == physical_key && rule.modifiers == modifiers) {
            return true;
        }
    }
    for (const CompositeDragDefinition& drag : (*definition_).drags) {
        if (drag.keyboard_key != 0U && drag.keyboard_key == physical_key && drag.keyboard_modifiers == modifiers) {
            return true;
        }
    }
    return false;
}

void CompositeControl::on_preview_key_down(PreviewKeyDownEventArgs& arguments) {
    // A handled key is claimed as an input key, so dialog keys do not take
    // it first. Tab is never declared (the checker refused it).
    if (claims_key(arguments.physical_key, arguments.modifiers)) {
        arguments.is_input_key = true;
    }
    UserControl::on_preview_key_down(arguments);
}

bool CompositeControl::handle_key(const KeyEventArgs& arguments, const bool key_up) {
    const ControlKeyPhase phase = key_up ? ControlKeyPhase::key_up : ControlKeyPhase::key_down;
    bool handled = false;
    for (std::size_t index = 0U; index < (*definition_).rules.size(); ++index) {
        const CompositeRuleDefinition& rule = (*definition_).rules[index];
        if (rule.trigger != CompositeTrigger::key || rule.key != arguments.physical_key ||
            rule.modifiers != arguments.modifiers) {
            continue;
        }
        // The other phase of a claimed key is still handled, so it goes
        // nowhere else.
        handled = true;
        if (rule.phase != phase) {
            continue;
        }
        fire(index, 0.0);
        if (!is_alive()) {
            return true;
        }
    }
    return handled;
}

void CompositeControl::on_key_down(KeyEventArgs& arguments) {
    if (!arguments.handled && handle_key(arguments, false)) {
        arguments.handled = true;
    }
    if (!is_alive()) {
        return;
    }
    if (!arguments.handled && drag_ != nullptr) {
        for (const CompositeDragDefinition& drag : (*definition_).drags) {
            if (drag.keyboard_key != 0U && drag.keyboard_key == arguments.physical_key &&
                drag.keyboard_modifiers == arguments.modifiers) {
                arguments.handled = begin_keyboard_drag();
                break;
            }
        }
    }
    UserControl::on_key_down(arguments);
}

void CompositeControl::on_key_up(KeyEventArgs& arguments) {
    if (!arguments.handled && handle_key(arguments, true)) {
        arguments.handled = true;
    }
    if (!is_alive()) {
        return;
    }
    UserControl::on_key_up(arguments);
}

void CompositeControl::on_got_focus() {
    CompositeInstanceAccess::fire_trigger(*this, CompositeTrigger::focus_gained, {}, std::nullopt, 0.0);
    if (!is_alive()) {
        return;
    }
    UserControl::on_got_focus();
}

void CompositeControl::on_lost_focus() {
    CompositeInstanceAccess::fire_trigger(*this, CompositeTrigger::focus_lost, {}, std::nullopt, 0.0);
    if (!is_alive()) {
        return;
    }
    UserControl::on_lost_focus();
}

void CompositeControl::on_detaching_from_window(SurfaceRoot& former_root) noexcept {
    // The tracker ends its session without a callback (subject_gone).
    if (drag_ != nullptr) {
        (*drag_).owner_detaching(former_root);
    }
    repeat_frames_.disconnect();
    drag_state_ = DragState{};
    pressed_part_.reset();
    hot_part_.reset();
    UserControl::on_detaching_from_window(former_root);
}

// The mnemonic is the one marked in the text of the property `<focus
// mnemonic="property(...)">` names, as a button's is in its text. A text
// that cannot be read (its copy refused, or read off the window's thread)
// marks no mnemonic.
bool CompositeControl::mnemonic_matches(const char32_t character) const noexcept {
    const std::optional<std::size_t> index = (*definition_).focus.mnemonic;
    if (!index || *index >= (*definition_).properties.size()) {
        return false;
    }
    try {
        const BindingValue value = read_property(*index);
        const std::string* const text = std::get_if<std::string>(&value);
        return text != nullptr && is_mnemonic(character, *text);
    } catch (const std::bad_alloc&) {
        // A refused copy of the value: no match this time.
        return false;
    }
}

// The mnemonic gives the focus to the composite's focus target.
bool CompositeControl::process_mnemonic_self(const char32_t character) {
    if (!mnemonic_matches(character)) {
        return false;
    }
    const Control::Ptr target = focus_target();
    SurfaceRoot* const root = attached_surface_root();
    if (target && root != nullptr) {
        static_cast<void>((*root).request_focus(target));
    }
    return true;
}

Control::Ptr CompositeControl::focus_target() const {
    if ((*definition_).focus.target == control_language::ControlFocusTarget::child) {
        const Control::Ptr target = child((*definition_).focus.child);
        if (target) {
            return target;
        }
    }
    return UserControl::focus_target();
}

// -- press repetition and drags ----------------------------------------------------

void CompositeControl::begin_repeat(const std::size_t part) {
    repeat_frames_.disconnect();
    // The part is read again at each step (pressed_part_).
    static_cast<void>(part);
    const BorrowedPointer<SurfaceRoot> root = surface_root();
    if (root == nullptr) {
        return;
    }
    const FrameTime now = FrameClock::now();
    const std::shared_ptr<CompositeControl> self = std::static_pointer_cast<CompositeControl>(shared_from_this());
    repeat_frames_ = (*root).schedule_ui_timer(*this, scroll_repeat_interval_default, now + scroll_repeat_delay_default, CompositeRepeatTick{self});
}

void CompositeControl::repeat_step() {
    // Repeats while the pressed part is held under the pointer; a part
    // that became disabled (its command no longer enabled) stops it.
    if (pressed_part_.absent() || !has_pointer_capture()) {
        repeat_frames_.disconnect();
        return;
    }
    if (!pressed_inside_) {
        return;
    }
    const std::optional<std::size_t> command = (*definition_).parts[(*pressed_part_.value())].activates;
    if (!command || !run_command(*command)) {
        repeat_frames_.disconnect();
    }
}

void CompositeInstanceAccess::repeat(CompositeControl& control) {
    control.repeat_step();
}

double CompositeControl::drag_fraction(const double value) const noexcept {
    const double extent = drag_state_.range_end - drag_state_.range_start;
    if (extent <= 0.0) {
        return 0.0;
    }
    const double fraction = std::clamp((value - drag_state_.range_start) / extent, 0.0, 1.0);
    return fraction;
}

void CompositeControl::plan_drag(DragPlan& plan) {
    if (drag_state_.part.absent()) {
        plan.refused = true;
        return;
    }
    const CompositePartDefinition& part = (*definition_).parts[(*drag_state_.part.value())];
    const CompositeDragDefinition& drag = (*definition_).drags[*part.drag];
    // A definition built by a program skips the compiler's check that the
    // drag maps to a declared property (audit H3): refused here, so preview
    // and finish never index past the properties.
    if (drag.maps_to >= (*definition_).properties.size()) {
        drag_state_ = DragState{};
        plan.refused = true;
        return;
    }
    ensure_geometry();
    drag_state_.pressed_value = read_property(drag.maps_to);
    drag_state_.planned = true;
    plan.settles = drag.settles;
    if (drag.kind == control_language::ControlDragKind::placement) {
        CompositeInstanceAccess::plan_placement(*this, drag, plan);
        return;
    }
    if (drag.kind == control_language::ControlDragKind::reorder) {
        CompositeInstanceAccess::plan_reorder(*this, drag, plan);
        return;
    }
    const Rect box = geometry_.logical[(*drag_state_.part.value())];
    const bool block = drag.axis == control_language::ControlDragAxis::block_axis;
    const CompositeEvaluator evaluator(*this, CompositeFiring{});
    double start = 0.0;
    double end = 0.0;
    if (drag.range.parsed.terms.size() == 2U) {
        start = evaluator.evaluate(drag.range, drag.range.parsed.terms[0]).number;
        end = evaluator.evaluate(drag.range, drag.range.parsed.terms[1]).number;
    }
    // The dragged point is the part's centre, which travels between the
    // range's ends less half the part.
    const double half = (block ? box.height : box.width) * 0.5;
    drag_state_.range_start = std::min(start, end) + half;
    drag_state_.range_end = std::max(start, end) - half;
    const bool mirrored = !block && effective_layout_direction() == LayoutDirection::right_to_left;
    plan.kind = DragKind::value;
    plan.value.axis = block ? DragAxis::y : DragAxis::x;
    plan.value.origin_value = block ? box.y + half : box.x + half;
    plan.value.scale = mirrored ? -1.0 : 1.0;
    plan.value.minimum = drag_state_.range_start;
    plan.value.maximum = std::max(drag_state_.range_end, drag_state_.range_start);
    plan.value.keyboard_step = std::max((plan.value.maximum - plan.value.minimum) / 10.0, 1.0);
}

// The window rectangle of a drag's place: a child's bounds, or a part's
// published box; empty for a part that is absent or not declared.
Rect CompositeInstanceAccess::place_bounds(const CompositeControl& control,
                                           const control_language::CompositeDragPlace& place) {
    if (!place.child.empty()) {
        const Control::Ptr child = control.child(place.child);
        if (!child) {
            return Rect{};
        }
        const Rect bounds = (*child).absolute_bounds();
        return bounds;
    }
    if (!place.part || *place.part >= control.geometry_.count || !control.geometry_.present[*place.part]) {
        return Rect{};
    }
    const Rect bounds = frame_to_outer(control.window_frame(), control.geometry_.published[*place.part]);
    return bounds;
}

void CompositeInstanceAccess::plan_placement(CompositeControl& control, const CompositeDragDefinition& drag,
                                             DragPlan& plan) {
    // The box the subject is held in: the range's box (a part named alone,
    // or a box expression), else the client area; published, then in the
    // window's coordinates, as the tracker takes them.
    Rect held = control.client_rectangle();
    if (drag.range.parsed.terms.size() == 1U) {
        const ExpressionNode& term = drag.range.parsed.nodes[drag.range.parsed.terms[0].value];
        std::optional<std::size_t> part{};
        for (std::size_t index = 0U; index < (*control.definition_).parts.size(); ++index) {
            if (term.kind == ExpressionNodeKind::word && (*control.definition_).parts[index].name == term.text) {
                part = index;
            }
        }
        if (part && *part < control.geometry_.count) {
            held = control.geometry_.logical[*part];
        } else {
            const CompositeEvaluator evaluator(control, CompositeFiring{});
            held = evaluator.box(drag.range, control.client_rectangle());
        }
    }
    if (control.effective_layout_direction() == LayoutDirection::right_to_left) {
        const Rect client = control.client_rectangle();
        held.x = client.x + client.right() - held.right();
    }
    plan.kind = DragKind::placement;
    plan.placement.bounds = frame_to_outer(control.window_frame(), held);
    // inline and block lock the other axis; free moves on both; dominant
    // follows the larger travel.
    switch (drag.axis) {
    case control_language::ControlDragAxis::inline_axis: plan.placement.axis_lock = DragAxisLock::horizontal; break;
    case control_language::ControlDragAxis::block_axis: plan.placement.axis_lock = DragAxisLock::vertical; break;
    case control_language::ControlDragAxis::dominant: plan.placement.axis_lock = DragAxisLock::dominant; break;
    case control_language::ControlDragAxis::free:
    default: plan.placement.axis_lock = DragAxisLock::none; break;
    }
    plan.placement.grid = Size{.width = drag.grid, .height = drag.grid};
    plan.placement.grid_by_default = drag.grid > 0.0;
    control.drag_state_.targets.clear();
    for (std::size_t index = 0U; index < drag.targets.size(); ++index) {
        DragTarget target{};
        target.bounds = place_bounds(control, drag.targets[index]);
        target.id = static_cast<std::uint32_t>(index);
        control.drag_state_.targets.push_back(target);
    }
    plan.placement.targets = std::span<const DragTarget>(control.drag_state_.targets);
    // Without targets every release places; with them, a release off every
    // target places too (the point follows the pointer either way).
    plan.placement.free_drop = true;
}

void CompositeInstanceAccess::plan_reorder(CompositeControl& control, const CompositeDragDefinition& drag,
                                           DragPlan& plan) {
    control.drag_state_.slots.clear();
    for (const control_language::CompositeDragPlace& place : drag.slots) {
        control.drag_state_.slots.push_back(place_bounds(control, place));
    }
    plan.kind = DragKind::reorder;
    plan.reorder.axis = drag.axis == control_language::ControlDragAxis::inline_axis ? DragAxis::x : DragAxis::y;
    plan.reorder.slots = std::span<const Rect>(control.drag_state_.slots);
    // The dragged item is the slot the property names now.
    const CompositeValue current = CompositeEvaluator::value_of(control.drag_state_.pressed_value);
    const double last = control.drag_state_.slots.empty()
        ? 0.0
        : static_cast<double>(control.drag_state_.slots.size() - 1U);
    plan.reorder.subject = static_cast<std::size_t>(std::clamp(current.number, 0.0, last));
    if (control.drag_state_.slots.empty()) {
        plan.refused = true;
    }
}

// A drag's mapped value: the fraction of the range's travel `fraction`
// over the property's range (its start plus the fraction of its extent),
// or the frame's value for a property without one; with a grid, snapped to
// start + k * grid of that range (start 0 without one), and held inside it.
double CompositeInstanceAccess::mapped_drag_value(const CompositeControl& control, const CompositeDragDefinition& drag,
                                                  const double fraction, const double frame_value,
                                                  const CompositeFiring firing) {
    const CompositePropertyDefinition& target = (*control.definition_).properties[drag.maps_to];
    double mapped = frame_value;
    double start = 0.0;
    std::optional<double> end{};
    if (!target.range.empty() && target.range.parsed.terms.size() == 2U) {
        const CompositeEvaluator evaluator(control, firing);
        const double low = evaluator.evaluate(target.range, target.range.parsed.terms[0]).number;
        const double high = evaluator.evaluate(target.range, target.range.parsed.terms[1]).number;
        mapped = low + (high - low) * fraction;
        start = std::min(low, high);
        end = std::max(low, high);
    }
    if (drag.grid > 0.0) {
        mapped = start + std::round((mapped - start) / drag.grid) * drag.grid;
        if (end && mapped > *end) {
            // The last whole step inside the range.
            mapped = start + std::floor((*end - start) / drag.grid) * drag.grid;
        }
        mapped = std::max(mapped, start);
    }
    return mapped;
}

void CompositeControl::preview_drag(const DragTrackerFrame& frame) {
    if (drag_state_.part.absent()) {
        return;
    }
    const CompositePartDefinition& part = (*definition_).parts[(*drag_state_.part.value())];
    const CompositeDragDefinition& drag = (*definition_).drags[*part.drag];
    drag_state_.frame_value = frame.value;
    CompositeFiring firing{};
    firing.frame_value = frame.value;
    firing.frame_fraction = drag_fraction(frame.value);
    if (drag.mode == ControlDragMode::commit || drag.kind != control_language::ControlDragKind::value) {
        // A placement or a reorder writes its property once, at the drop;
        // its preview calls show the frame.
        CompositeInstanceAccess::run_calls(*this, drag.preview, firing);
        return;
    }
    // Live: the property follows every frame.
    const CompositePropertyDefinition& target = (*definition_).properties[drag.maps_to];
    if (target.kind == ControlPropertyKind::boolean) {
        static_cast<void>(write_property(drag.maps_to, BindingValue{firing.frame_fraction >= 0.5}));
        return;
    }
    // Without a range the property takes the fraction itself.
    const double unranged = target.range.empty() ? firing.frame_fraction : frame.value;
    CompositeValue value{};
    value.kind = CompositeValueKind::number;
    value.number =
        CompositeInstanceAccess::mapped_drag_value(*this, drag, firing.frame_fraction, unranged, firing);
    const std::optional<BindingValue> written = CompositeInstanceAccess::property_value_of(*this, drag.maps_to, value);
    if (written) {
        static_cast<void>(write_property(drag.maps_to, *written));
    }
}

void CompositeInstanceAccess::finish_placement(CompositeControl& control, const CompositeDragDefinition& drag,
                                               const DragTrackerFrame& frame, const double subject_width) {
    // The subject's top-left, back in the composite's logical coordinates
    // (the inline start mirrored under right-to-left), as expressions read
    // it.
    Point local = frame_to_inner(control.window_frame(), frame.point);
    if (control.effective_layout_direction() == LayoutDirection::right_to_left) {
        const Rect client = control.client_rectangle();
        local.x = client.x + client.right() - (local.x + subject_width);
    }
    const BindingValue point{local};
    static_cast<void>(control.write_property(drag.maps_to, point));
}

void CompositeInstanceAccess::finish_reorder(CompositeControl& control, const CompositeDragDefinition& drag,
                                             const DragTrackerFrame& frame, const BindingValue& pressed) {
    if (frame.hit != DragHit::slot || frame.target >= drag.slots.size()) {
        return;
    }
    const std::size_t landed = frame.target;
    const CompositeValue before = CompositeEvaluator::value_of(pressed);
    const std::size_t subject = static_cast<std::size_t>(
        std::clamp(before.number, 0.0, static_cast<double>(drag.slots.size() - 1U)));
    // Children among the slots move in their parent: the dragged one takes
    // the landed one's place, those between shift by one (the list rule).
    const control_language::CompositeDragPlace& moved = drag.slots[subject];
    const control_language::CompositeDragPlace& onto = drag.slots[landed];
    if (!moved.child.empty() && !onto.child.empty() && subject != landed) {
        const Control::Ptr dragged = control.child(moved.child);
        const Control::Ptr target = control.child(onto.child);
        const Control::Ptr parent = dragged ? (*dragged).parent() : Control::Ptr{};
        if (dragged && target && parent && (*target).parent() == parent) {
            const stxlib::Optional<std::size_t> place = (*parent).child_index_from_top((*target).runtime_id());
            const std::size_t* const from_top = place.value();
            if (from_top != nullptr) {
                static_cast<void>((*parent).set_child_index_from_top((*dragged).runtime_id(), *from_top));
            }
        }
    }
    CompositeValue index{};
    index.kind = CompositeValueKind::number;
    index.number = static_cast<double>(landed);
    const std::optional<BindingValue> written = property_value_of(control, drag.maps_to, index);
    if (written) {
        static_cast<void>(control.write_property(drag.maps_to, *written));
    }
}

void CompositeControl::finish_drag(const DragTrackerFrame& frame) {
    if (drag_state_.part.absent()) {
        return;
    }
    const CompositePartDefinition& part = (*definition_).parts[(*drag_state_.part.value())];
    const CompositeDragDefinition& drag = (*definition_).drags[*part.drag];
    const bool commits = drag_end_commits(frame.end);
    const std::size_t dragged_part = *drag_state_.part.value();
    const double subject_width = dragged_part < geometry_.count ? geometry_.published[dragged_part].width : 0.0;
    const DragState ended = drag_state_;
    drag_state_ = DragState{};
    pressed_part_.reset();
    pressed_inside_ = false;
    const bool value_drag = drag.kind == control_language::ControlDragKind::value;
    if (drag.mode == ControlDragMode::commit || !value_drag) {
        // The in-progress picture goes; the property is written once.
        for (std::size_t index = 0U; index < (*definition_).properties.size(); ++index) {
            if ((*definition_).properties[index].presentational) {
                static_cast<void>(write_property(index, BindingValue{}));
            }
        }
    }
    if (commits && drag.kind == control_language::ControlDragKind::placement) {
        CompositeInstanceAccess::finish_placement(*this, drag, frame, subject_width);
    } else if (commits && drag.kind == control_language::ControlDragKind::reorder) {
        CompositeInstanceAccess::finish_reorder(*this, drag, frame, ended.pressed_value);
    } else if (drag.mode == ControlDragMode::commit && commits) {
        const double fraction = (ended.range_end - ended.range_start) > 0.0
            ? std::clamp((frame.value - ended.range_start) / (ended.range_end - ended.range_start), 0.0, 1.0)
            : 0.0;
        const CompositePropertyDefinition& target = (*definition_).properties[drag.maps_to];
        if (target.kind == ControlPropertyKind::boolean) {
            static_cast<void>(write_property(drag.maps_to, BindingValue{fraction >= 0.5}));
        } else {
            // The mapped value, as a live drag writes it every frame.
            CompositeValue value{};
            value.kind = CompositeValueKind::number;
            value.number = CompositeInstanceAccess::mapped_drag_value(*this, drag, fraction, frame.value,
                                                                      CompositeFiring{});
            const std::optional<BindingValue> written =
                CompositeInstanceAccess::property_value_of(*this, drag.maps_to, value);
            if (written) {
                static_cast<void>(write_property(drag.maps_to, *written));
            }
        }
    } else if (!commits && value_drag && drag.mode == ControlDragMode::live) {
        // Live: Escape means as it was.
        static_cast<void>(write_property(drag.maps_to, ended.pressed_value));
    }
    if (commits) {
        ++statistics_.drags_committed;
    } else {
        ++statistics_.drags_restored;
    }
    // Geometry transitions are the theme's (phase 3): nothing settles yet.
    if (frame.animate && drag_ != nullptr) {
        (*drag_).finish_settling();
    }
    invalidate(Dirty::paint);
}

bool CompositeControl::begin_keyboard_drag() {
    if (drag_ == nullptr) {
        return UserControl::begin_keyboard_drag();
    }
    for (std::size_t index = 2U; index < (*definition_).parts.size(); ++index) {
        if (!(*definition_).parts[index].drag) {
            continue;
        }
        drag_state_ = DragState{};
        drag_state_.part.set(index);
        DragStart start{};
        start.key = static_cast<std::uint64_t>(index);
        const DragStartResult result = (*drag_).begin_keyboard(start);
        return result == DragStartResult::started;
    }
    return false;
}

// -- semantics ---------------------------------------------------------------------

SemanticDescriptor CompositeControl::semantic_descriptor() const {
    SemanticDescriptor descriptor = UserControl::semantic_descriptor();
    if (!(*definition_).semantics) {
        return descriptor;
    }
    const control_language::CompositeSemanticsDefinition& semantics = *(*definition_).semantics;
    if (!semantics.from_child.empty()) {
        // The focus target's node stands for the composite: the composite
        // publishes none, and its children's nodes take its place, the
        // focus target's (with its text, selection and actions, reached
        // by its own runtime ID) among them.
        descriptor.exposed = false;
        descriptor.include_descendants = true;
        return descriptor;
    }
    const CompositeEvaluator evaluator(*this, CompositeFiring{});
    descriptor.exposed = true;
    descriptor.role = semantics.role;
    if (!semantics.name.empty()) {
        // `a or b` reads the first that is not empty.
        const CompositeValue name = evaluator.first(semantics.name);
        if (name.kind == CompositeValueKind::text || name.kind == CompositeValueKind::word) {
            descriptor.name = name.text;
        }
        if (name.kind == CompositeValueKind::boolean) {
            // An `or` of texts evaluates to a truth; read its operands.
            const ExpressionNode& term = semantics.name.parsed.nodes[semantics.name.parsed.terms[0].value];
            for (std::uint32_t operand = 0U; operand < term.argument_count && descriptor.name.empty(); ++operand) {
                const CompositeValue read =
                    evaluator.evaluate(semantics.name, semantics.name.parsed.arguments[term.first_argument + operand]);
                if (read.kind == CompositeValueKind::text || read.kind == CompositeValueKind::word) {
                    descriptor.name = read.text;
                }
            }
        }
    }
    if (!semantics.value.empty()) {
        const CompositeValue value = evaluator.first(semantics.value);
        descriptor.value = evaluator.text(semantics.value);
        if (value.kind == CompositeValueKind::number) {
            descriptor.numeric_value.set(value.number);
        }
    }
    const std::vector<ExpressionNodeIndex>& range = semantics.range.parsed.terms;
    if (range.size() >= 1U) {
        descriptor.minimum_value.set(evaluator.evaluate(semantics.range, range[0]).number);
    }
    if (range.size() >= 2U) {
        descriptor.maximum_value.set(evaluator.evaluate(semantics.range, range[1]).number);
    }
    if (range.size() >= 3U) {
        descriptor.small_step.set(evaluator.evaluate(semantics.range, range[2]).number);
    }
    for (const control_language::CompositeSemanticState& state : semantics.states) {
        if (CompositeEvaluator::truthy(evaluator.evaluate(semantics.states_expression, state.condition))) {
            descriptor.states = descriptor.states | state.state;
        }
    }
    for (const control_language::CompositeSemanticAction& action : semantics.actions) {
        const bool listed =
            std::find(descriptor.actions.begin(), descriptor.actions.end(), action.action) != descriptor.actions.end();
        if (!listed) {
            descriptor.actions.push_back(action.action);
        }
    }
    descriptor.include_descendants = semantics.children_exposed;
    return descriptor;
}

bool CompositeControl::on_semantic_action(const SemanticAction action, const std::string_view value) {
    if ((*definition_).semantics) {
        for (const control_language::CompositeSemanticAction& mapped : (*(*definition_).semantics).actions) {
            if (mapped.action != action) {
                continue;
            }
            if (mapped.command) {
                return run_command(*mapped.command);
            }
            if (mapped.property) {
                const WriteOutcome outcome = write_property(*mapped.property, BindingValue{std::string(value)});
                return outcome != WriteOutcome::refused;
            }
        }
    }
    // A command declared with this semantic action (design note 3.7).
    for (std::size_t index = 0U; index < (*definition_).commands.size(); ++index) {
        if ((*definition_).commands[index].semantic_action == action) {
            return run_command(index);
        }
    }
    return UserControl::on_semantic_action(action, value);
}

void CompositeControl::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    UserControl::append_interactions(interactions);
    for (std::size_t index = 0U; index < (*definition_).events.size(); ++index) {
        InteractionDeclaration declaration{};
        declaration.name = (*definition_).interaction_names[index];
        declaration.payload = (*definition_).events[index].payload
            ? control_language::control_payload_type_name(*(*definition_).events[index].payload)
            : std::string_view{};
        interactions.push_back(declaration);
    }
}

} // namespace gui_forms
