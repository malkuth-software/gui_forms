#pragma once

// Declared with the control, which calls it from a style change
// (Control::refresh_text_font); defined in the resolver's area
// (src/core/resolver/style_values.cpp), as product::part_value is.

#include "gui_forms/control/control/control.hpp"

namespace gui_forms::detail {

// Whether a fresh answer for one of `control`'s registered arrangement
// properties (StylePropertyUse::arrangement) differs from the one
// product::part_value last gave for its published states, the kept answers
// then made the fresh ones: what a style change of the control owes a
// layout for, as a moved font does. False, at no cost, for a control whose
// type registers no arrangement property or which never asked for one. A
// failure to allocate fails fast ("resolver.arrangement_answers").
[[nodiscard]] bool arrangement_answers_moved(const Control& control) noexcept;

} // namespace gui_forms::detail
