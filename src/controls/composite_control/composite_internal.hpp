#pragma once

// The composite control's internal access (cp34, phase 2): what the
// control's translation units share that takes the definition's internal
// types, which the public header cannot name. Internal to
// src/controls/composite_control.

#include "composite_evaluator.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace gui_forms {

class CompositeInstanceAccess final {
public:
    // Fires every rule of `trigger` on `child` (empty: the composite) and,
    // for `changed`, on `property`, in document order.
    static void fire_trigger(CompositeControl& control, control_language::CompositeTrigger trigger,
                             std::string_view child, std::optional<std::size_t> property, double wheel_notches);
    // Runs the action calls of `calls` (a command's `run`, a drag's
    // `preview`): set, toggle, step, run, raise and focus.
    static void run_calls(CompositeControl& control, const control_language::CompositeExpression& calls,
                          CompositeFiring firing);
    // Runs rule actions [first, + count).
    static void run_actions(CompositeControl& control, std::size_t first, std::size_t count, CompositeFiring firing);
    // A value an expression gave, as property `index` holds it; none when
    // it does not convert.
    [[nodiscard]] static std::optional<BindingValue> property_value_of(const CompositeControl& control,
                                                                       std::size_t index, const CompositeValue& value);
    // A registered property's read and write (the registration's
    // getter and setter): the write throws std::invalid_argument when the
    // value is refused, changing nothing.
    [[nodiscard]] static BindingValue read(const CompositeControl& control, std::size_t index);
    static void write(CompositeControl& control, std::size_t index, const BindingValue& value);
    // A wheel event's movement in notches: lines are notches, and a pixel
    // delta counts one notch per event.
    [[nodiscard]] static double wheel_notches(const MouseEventArgs& arguments) noexcept;
    // One step of a held part's repetition.
    static void repeat(CompositeControl& control);
    // A child's property changed: two-way binding `binding` writes back,
    // and rule `rule` (a `*-changed(@child)` rule) fires.
    static void child_changed(CompositeControl& control, std::size_t binding);
    static void base_property_changed(CompositeControl& control, std::size_t binding);
    static void child_property_fired(CompositeControl& control, std::size_t rule);
    // Subscribes rule `rule` to a child's typed interaction `event`
    // (composite_interaction_forward.hpp): the composite's
    // child_interaction_raised, owned by the composite.
    template <typename... Arguments>
    static void subscribe_interaction(Event<Arguments...>& event, CompositeControl& control, const std::size_t rule) {
        on(event, control, &CompositeControl::child_interaction_raised<Arguments...>, rule);
    }
    // Placement and reorder drags (composite_control.cpp): the plan of
    // each kind, the window rectangle of a target or slot, the property's
    // mapped value of a value drag (range and grid applied), and the
    // drop's write.
    static void plan_placement(CompositeControl& control, const control_language::CompositeDragDefinition& drag,
                               DragPlan& plan);
    static void plan_reorder(CompositeControl& control, const control_language::CompositeDragDefinition& drag,
                             DragPlan& plan);
    [[nodiscard]] static Rect place_bounds(const CompositeControl& control,
                                           const control_language::CompositeDragPlace& place);
    [[nodiscard]] static double mapped_drag_value(const CompositeControl& control,
                                                  const control_language::CompositeDragDefinition& drag,
                                                  double fraction, double frame_value, CompositeFiring firing);
    static void finish_placement(CompositeControl& control, const control_language::CompositeDragDefinition& drag,
                                 const DragTrackerFrame& frame, double subject_width);
    static void finish_reorder(CompositeControl& control, const control_language::CompositeDragDefinition& drag,
                               const DragTrackerFrame& frame, const BindingValue& pressed);
    // Opens or closes the overlay child `child` (`<open>`, `<close>`).
    static void open_overlay(CompositeControl& control, std::string_view child, bool open);
    // A set, toggle or step of the base type's property `name` (registered
    // name): an action element's (`value` its `to` or `by`) and a call's
    // (`set(enabled, false)`, the value at `value_node`). The registered
    // property converts; a value it refuses, or a property it lacks,
    // changes nothing and counts a refused write.
    static void write_base(CompositeControl& control, control_language::ControlActionKind kind,
                           const std::string& name, const CompositeEvaluator& evaluator,
                           const control_language::CompositeExpression& value);
    static void write_base_call(CompositeControl& control, std::string_view call, const std::string& written_name,
                                const CompositeEvaluator& evaluator, const control_language::CompositeExpression& calls,
                                control_language::ExpressionNodeIndex value_node);
};

} // namespace gui_forms
