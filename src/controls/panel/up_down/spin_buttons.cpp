#include "spin_buttons.hpp"
#include "../../disclosure_geometry.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "gui_forms/basic_controls.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace gui_forms {

SpinHalves spin_halves(Rect column) noexcept {
    const double middle = std::floor(std::max(0.0, column.height) * 0.5);
    SpinHalves halves;
    halves.upper = {column.x, column.y, column.width, middle};
    halves.lower = {column.x, column.y + middle, column.width,
                    std::max(0.0, column.height - middle)};
    return halves;
}

SpinPartGeometry spin_part_geometry(const SpinButtons& spin) {
    const SpinHalves halves = spin_halves(spin.committed_arranged_bounds());
    SpinPartGeometry parts;
    parts.upper_arrow = PartGeometry::from_bounds(halves.upper);
    parts.lower_arrow = PartGeometry::from_bounds(halves.lower);
    // The lower hit half can be taller by almost two units. Give
    // the two arrows the same span, governed by the shorter half.
    const double span = std::min(halves.upper.width * 0.48, halves.upper.height * 0.61);
    parts.upper_glyph = PartGeometry::from_bounds(detail::disclosure_ink(halves.upper, span));
    parts.lower_glyph = PartGeometry::from_bounds(detail::disclosure_ink(halves.lower, span));
    parts.upper_arrow.states = spin.half_states(SpinHalf::upper);
    parts.lower_arrow.states = spin.half_states(SpinHalf::lower);
    parts.upper_glyph.states = parts.upper_arrow.states;
    parts.lower_glyph.states = parts.lower_arrow.states;
    return parts;
}

SpinButtons::SpinButtons(StableId stable_id) : Control(std::move(stable_id)) {
    focusable = false;
    cursor = stxlib::Optional<CursorKind>::of(CursorKind::hand);
    // Its routine draws nothing (its owner paints the halves).
    follow_framework_states(typeid(SpinButtons));
}

AnatomyStateSet SpinButtons::half_states(SpinHalf half) const noexcept {
    AnatomyStateSet states;
    if (half == SpinHalf::none) {
        return states;
    }
    if (hot_ == half) {
        states.insert(AnatomyState::hot);
    }
    if (pressed_ == half) {
        states.insert(AnatomyState::pressed);
    }
    return states;
}

namespace {

// One half as `owner`'s parts: its actuator, then its glyph.
void paint_spin_half(Painter& painter, const Control& owner, const PartGeometry& half, const PartGeometry& mark,
                     PartMark arrow, std::string_view arrow_part, std::string_view glyph_part) {
    PartPaint actuator;
    actuator.role = PartRole::actuator;
    actuator.bounds = half.bounds;
    actuator.states = half.states;
    actuator.family = ControlVisualRole::button;
    actuator.key.set(PartKey{arrow_part, {}, {}});
    paint_part(painter, owner, actuator);
    PartPaint glyph = actuator;
    glyph.role = PartRole::glyph;
    glyph.bounds = mark.bounds;
    glyph.mark = arrow;
    glyph.key.set(PartKey{glyph_part, {}, {}});
    paint_part(painter, owner, glyph);
}

} // namespace

void paint_spin_parts(Painter& painter, const Control& owner, const SpinButtons& spin, const SpinPartNames& names) {
    if (!spin.effectively_visible()) {
        return;
    }
    const SpinPartGeometry parts = spin_part_geometry(spin);
    paint_spin_half(painter, owner, parts.upper_arrow, parts.upper_glyph, PartMark::arrow_up,
                    names.upper_arrow, names.upper_glyph);
    paint_spin_half(painter, owner, parts.lower_arrow, parts.lower_glyph, PartMark::arrow_down,
                    names.lower_arrow, names.lower_glyph);
}

// The owner paints the halves (paint_spin_parts): the column draws nothing.
void SpinButtons::on_paint(Painter&, Rect) {}

SpinHalf SpinButtons::half_at(Point window_position) const {
    const Rect bounds = absolute_bounds();
    if (!bounds.contains(window_position)) {
        return SpinHalf::none;
    }
    const SpinHalves halves = spin_halves(client_rectangle());
    const double local_y = point_from_window(window_position).y;
    const SpinHalf half = local_y < halves.lower.y ? SpinHalf::upper : SpinHalf::lower;
    return half;
}

void SpinButtons::show(SpinHalf hot, SpinHalf pressed) {
    if (hot_ == hot && pressed_ == pressed) {
        return;
    }
    hot_ = hot;
    pressed_ = pressed;
    invalidate(Dirty::paint);
    // The owning up-down control paints and publishes these states on its
    // arrow parts.
    const Control::Ptr owner = parent();
    if (owner) {
        (*owner).invalidate(Dirty::paint | Dirty::semantics);
    }
}

void SpinButtons::handle_pointer(PointerEvent& event) {
    if (!eligible_for_input()) {
        return;
    }
    if (event.action == PointerAction::leave) {
        show(SpinHalf::none, pressed_);
        return;
    }
    const SpinHalf half = half_at(event.position);
    if (event.action == PointerAction::move || event.action == PointerAction::enter) {
        show(half, pressed_);
        return;
    }
    if (event.button != PointerButton::primary) {
        return;
    }
    if (event.action == PointerAction::down && half != SpinHalf::none) {
        show(half, half);
        const std::int32_t step = half == SpinHalf::upper ? 1 : -1;
        if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this), stepped_, step)) {
            return;
        }
        event.handled = true;
    } else if (event.action == PointerAction::up) {
        show(half, SpinHalf::none);
        event.handled = true;
    }
}

// The mouse raisers hand the target phase to handle_pointer, whose
// handling predates the raisers and reads the routed form.
void SpinButtons::on_mouse_down(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_down(arguments);
}

void SpinButtons::on_mouse_up(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_up(arguments);
}

void SpinButtons::on_mouse_move(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_move(arguments);
}

void SpinButtons::on_mouse_wheel(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_wheel(arguments);
}

void SpinButtons::on_mouse_leave() {
    PointerEvent leave{};
    leave.action = PointerAction::leave;
    handle_pointer(leave);
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_leave();
}

} // namespace gui_forms
