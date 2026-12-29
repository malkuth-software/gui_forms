#pragma once

// A composite's rule on a child's typed interaction (`committed(@field)`,
// CompositeTrigger::child_interaction): what each connector of the
// generated composite_interaction_catalog.hpp subscribes to the child's
// event. The composite's member CompositeControl::child_interaction_raised
// drops the payload (a rule reads the composite's properties and its
// children, never an event's fields) and fires the rule. Internal to
// src/controls/composite_control.

#include "composite_internal.hpp"

#include "gui_forms/composites/composite_control/composite_control.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/event.hpp"

#include <cstddef>
#include <string_view>

namespace gui_forms {

// Subscribes the composite to `event` for rule `rule`: each emission fires
// the rule once, after the child raised it. The subscription is the
// composite's (gui_forms::on), so it ends with the composite or the child.
template <typename... Arguments>
void subscribe_composite_interaction(Event<Arguments...>& event, CompositeControl& control, const std::size_t rule) {
    CompositeInstanceAccess::subscribe_interaction(event, control, rule);
}

// A connector: subscribes `control`'s rule `rule` to the interaction of
// `source`; false, subscribing nothing, when `source` is not of the
// declaring type.
using CompositeInteractionConnect = bool (*)(Control& source, CompositeControl& control, std::size_t rule);

struct CompositeInteractionConnector final {
    std::string_view name{};
    CompositeInteractionConnect connect{};
};

} // namespace gui_forms
