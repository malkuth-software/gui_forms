#pragma once

// The pieces the four bridge panels share (avionics-panel, naval-panel,
// radio-panel and engine-room-panel): the Lodestar theme on the panel, the
// readouts' number texts and the lamp states the composites declare.

#include "gui_forms/composites/composite_control/composite_control.hpp"
#include "gui_forms/control/control/control.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace gui_forms::gallery::pages {

// Sets the Lodestar theme package's sheet (demo/themes/lodestar) as the
// theme sheet of `panel` (Control::set_theme_sheet): it compiles into the
// window's resources when the panel is attached, and the panel's subtree
// draws in it, in the window's colour scheme.
void set_lodestar_theme(Control& panel);

// `value` with `decimals` digits after the point ("8.4"), then `suffix`.
[[nodiscard]] std::string fixed_text(double value, std::size_t decimals, std::string_view suffix);

// The four lamp states the composites' lamp properties declare (off, on,
// error, fault), in their declared order, as IndicatorLamp's.
enum class BridgeLamp : std::uint8_t { off, on, error, fault };

// Writes the lamp property `property` (its registered name, as
// `lamp_state`) of `composite`; nothing when the composite has no such
// enumeration property.
void write_lamp(CompositeControl& composite, std::string_view property, BridgeLamp lamp);

} // namespace gui_forms::gallery::pages
