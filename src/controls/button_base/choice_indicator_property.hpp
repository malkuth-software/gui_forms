#pragma once

#include "gui_forms/binding/value/binding_value.hpp"

#include "gui_forms/controls/button_base.hpp"

#include <memory>

namespace gui_forms::button_base_detail {

// Both controls place the well one unit from the edge and begin
// the padded label one unit beyond it. A toggle travels one diameter.
[[nodiscard]] inline double choice_well_width(const ChoiceIndicatorStyle style) noexcept {
    return style == ChoiceIndicatorStyle::toggle ? 30.0 : 15.0;
}

// The `indicator_style` enumeration CheckBox and RadioButton share:
// classic, modern and toggle, numbered as ChoiceIndicatorStyle. Static
// storage; any thread may read it.
[[nodiscard]] std::shared_ptr<const PropertyEnumDescriptor> choice_indicator_style_enum();

} // namespace gui_forms::button_base_detail
