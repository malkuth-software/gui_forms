#pragma once

// Declared with the control, which calls them from a style write
// (Control::refresh_text_font) and from the settle's decision
// (Control::settle_style_layout); defined in the resolver's area
// (src/core/resolver/style_values.cpp), as product::part_value is.

#include "gui_forms/control/control/control.hpp"

namespace gui_forms::detail {

// Records a style write of `control` for its arrangement answers: until the
// settle's decision (arrangement_answers_moved) a fresh answer
// product::part_value gives replaces none of those kept, so the decision
// compares the final state with the answers from before the first write.
// Nothing, at no cost, for a control that never asked for one: false, and
// true where answers were recorded.
bool record_arrangement_write(const Control& control) noexcept;

// The settle's decision: whether a fresh answer for one of `control`'s
// registered arrangement properties (StylePropertyUse::arrangement)
// differs from the one product::part_value last gave for its published
// states before the writes recorded, the kept answers then made the fresh
// ones and the record cleared: what a style change of the control owes a
// layout for, as a moved font does. False, at no cost, for a control whose
// type registers no arrangement property or which never asked for one. A
// failure to allocate fails fast ("resolver.arrangement_answers").
[[nodiscard]] bool arrangement_answers_moved(const Control& control) noexcept;

} // namespace gui_forms::detail
