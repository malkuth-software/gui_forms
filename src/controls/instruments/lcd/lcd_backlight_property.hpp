#pragma once

#include "gui_forms/binding/value/binding_value.hpp"
#include "gui_forms/controls/lcd_values.hpp"

#include <memory>

namespace gui_forms::lcd_detail {

// The `lcd_backlight` enumeration: off, on, timed, slow_blink and flash,
// numbered as LcdBacklight. LcdPane's and LcdGauge's tables name it, and
// the shared PropertyValueTraits<LcdBacklight>
// (gui_forms/controls/shared_property_enums.hpp) read it. Static storage;
// any thread may read it.
[[nodiscard]] std::shared_ptr<const PropertyEnumDescriptor> lcd_backlight_enum();

// Whether `mode` is one of LcdBacklight's values.
[[nodiscard]] bool lcd_backlight_known(LcdBacklight mode) noexcept;

} // namespace gui_forms::lcd_detail
