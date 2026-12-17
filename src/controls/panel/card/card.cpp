#include "../../../core/collections/array.hpp"
#include "gui_forms/controls/card.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "card_anatomy.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace gui_forms {
namespace {

bool valid_card_extent(double value) noexcept {
    return std::isfinite(value) && value >= 0.0 && value <= 4096.0;
}

bool valid_layout(const CardLayout& layout) noexcept {
    const double values[] = {layout.padding.left, layout.padding.top,
                             layout.padding.right, layout.padding.bottom,
                             layout.section_gap, layout.header_extent,
                             layout.footer_extent};
    return std::all_of(std::begin(values), std::end(values),
                       valid_card_extent);
}

// The header and footer are a control height high: a minimum control size,
// which the user's minimum-size factor scales (gui-study item 29).
CardLayout themed_card_layout(const ThemeStructureTokens& structure, double minimum_size_scale) noexcept {
    const double extent = structure.geometry.control_height * minimum_size_scale;
    return {{structure.spacing.large, structure.spacing.medium,
             structure.spacing.large, structure.spacing.medium},
            structure.spacing.medium,
            extent,
            extent};
}

} // namespace

Card::Card(StableId stable_id) : Panel(std::move(stable_id)) {
    visual_role = ControlVisualRole::card;
    paint_declared_parts(typeid(Card));
    // Its routines read the framework's facts and its published states;
    // its own hover and press marks are paint marks or state-only marks.
    follow_framework_states(typeid(Card));
}

Control::Ptr Card::replace_section(Control::Ptr& slot,
                                   Control::Ptr replacement) {
    require_mutable();
    if (replacement &&
        (replacement == header_ || replacement == body_ || replacement == footer_)) {
        if (replacement == slot) {
            return {};
        }
        throw std::logic_error("one control cannot occupy two card sections");
    }
    if (replacement && (*replacement).parent()) {
        throw std::logic_error("card section control already has a parent");
    }
    Control::Ptr previous = slot;
    if (replacement) {
        add_child(replacement);
    }
    // A refused removal (a lifecycle hook that throws) takes the replacement
    // out again, so it is never a child that no section holds.
    if (slot) {
        try {
            previous = remove_child((*slot).runtime_id());
        } catch (...) {
            if (replacement) {
                static_cast<void>(remove_child((*replacement).runtime_id()));
            }
            throw;
        }
    }
    slot = std::move(replacement);
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint |
               Dirty::hit_test | Dirty::semantics);
    return previous;
}

Control::Ptr Card::set_header(Control::Ptr control) {
    return replace_section(header_, std::move(control));
}

Control::Ptr Card::set_body(Control::Ptr control) {
    return replace_section(body_, std::move(control));
}

Control::Ptr Card::set_footer(Control::Ptr control) {
    return replace_section(footer_, std::move(control));
}

CardLayout Card::effective_card_layout() const noexcept {
    return uses_theme_layout_ ? themed_card_layout(product::structure(*this), effective_minimum_size_scale()) : layout_;
}

CardLayout Card::read_view(const decltype(card_layout)&) const {
    return layout_;
}

void Card::write_view(const decltype(card_layout)&, CardLayout incoming) {
    require_mutable();
    if (!valid_layout(incoming)) {
        throw std::invalid_argument("card layout values must be finite and bounded");
    }
    if (!uses_theme_layout_ && layout_ == incoming) {
        return;
    }
    layout_ = incoming;
    uses_theme_layout_ = false;
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint |
               Dirty::hit_test | Dirty::semantics);
}

void Card::reset_card_layout_to_theme() {
    require_mutable();
    if (uses_theme_layout_) {
        return;
    }
    uses_theme_layout_ = true;
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint |
               Dirty::hit_test | Dirty::semantics);
}

void Card::prepare_write(const decltype(interactive)&, bool&) {
    require_mutable();
}

// A card that stops being interactive drops its interaction visuals.
void Card::written(const decltype(interactive)&) {
    focusable = interactive.read();
    if (!interactive.read()) {
        hovered_ = false;
        pointer_pressed_ = false;
        focused_ = false;
        pressed_key_.reset();
    }
    invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

Size Card::measure(Size available) {
    const CardLayout layout = effective_card_layout();
    const double horizontal = layout.padding.left + layout.padding.right;
    const double vertical = layout.padding.top + layout.padding.bottom;
    const double inner_width = std::max(0.0, available.width - horizontal);
    double width{};
    double height = vertical;
    std::uint32_t sections{};
    const Control::Ptr retained_header = header_;
    const Control::Ptr retained_body = body_;
    const Control::Ptr retained_footer = footer_;
    if (retained_header && is_current_layout_child(retained_header)) {
        Size desired{};
        if (!detail::call_out_for(detail::CallOutCaller::of(*this), desired, &Control::measure, *retained_header,
                                  Size{inner_width, layout.header_extent}) ||
            !is_alive()) {
            return {};
        }
        if (header_ != retained_header ||
            !is_current_layout_child(retained_header)) {
            invalidate(Dirty::measure | Dirty::arrange);
        } else {
            width = std::max(width, desired.width);
            height += std::max(layout.header_extent, desired.height);
            ++sections;
        }
    }
    if (retained_body && is_current_layout_child(retained_body)) {
        Size desired{};
        if (!detail::call_out_for(detail::CallOutCaller::of(*this), desired, &Control::measure, *retained_body, Size{inner_width, available.height}) ||
            !is_alive()) {
            return {};
        }
        if (body_ != retained_body || !is_current_layout_child(retained_body)) {
            invalidate(Dirty::measure | Dirty::arrange);
        } else {
            width = std::max(width, desired.width);
            height += desired.height;
            ++sections;
        }
    }
    if (retained_footer && is_current_layout_child(retained_footer)) {
        Size desired{};
        if (!detail::call_out_for(detail::CallOutCaller::of(*this), desired, &Control::measure, *retained_footer,
                                  Size{inner_width, layout.footer_extent}) ||
            !is_alive()) {
            return {};
        }
        if (footer_ != retained_footer ||
            !is_current_layout_child(retained_footer)) {
            invalidate(Dirty::measure | Dirty::arrange);
        } else {
            width = std::max(width, desired.width);
            height += std::max(layout.footer_extent, desired.height);
            ++sections;
        }
    }
    if (sections > 1U) {
        height += layout.section_gap * (sections - 1U);
    }
    const Rect requested = requested_bounds();
    if (requested.width > 0.0) {
        width = requested.width - horizontal;
    }
    if (requested.height > 0.0) {
        height = requested.height;
    }
    return {std::min(available.width, std::max(0.0, width + horizontal)),
            std::min(available.height, std::max(0.0, height))};
}

void Card::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    const CardLayout layout = effective_card_layout();
    const double left = layout.padding.left;
    const double width = std::max(
        0.0, final_bounds.width - layout.padding.left - layout.padding.right);
    double top = layout.padding.top;
    double bottom = std::max(top, final_bounds.height - layout.padding.bottom);
    if (header_) {
        const double extent = std::min(layout.header_extent,
                                       std::max(0.0, bottom - top));
        set_child_layout(header_, {left, top, width, extent});
        top += extent + layout.section_gap;
    }
    if (footer_) {
        const double extent = std::min(layout.footer_extent,
                                       std::max(0.0, bottom - top));
        bottom -= extent;
        set_child_layout(footer_, {left, bottom, width, extent});
        bottom -= layout.section_gap;
    }
    if (body_) {
        set_child_layout(body_, {left, top, width, std::max(0.0, bottom - top)});
    }
}

ControlVisualContext Card::current_context() const noexcept {
    return visual_context({.hovered = hovered_, .pressed = pressed_visual(), .selected = selected.read(), .focused = focused_});
}

void Card::on_paint(Painter& painter, Rect local_damage) {
    if (has_background_override() || has_style_override()) {
        Panel::on_paint(painter, local_damage);
        return;
    }
    // The card's face and focus ring are parts the theme's engine draws, hot,
    // pressed and selected as the card is, at the rectangles and in the
    // states its part declaration gives them.
    const Panel::Parts declared = parts();
    const Rect bounds = declared.face.bounds;
    PartPaint face;
    face.family = ControlVisualRole::card;
    face.role = PartRole::face;
    face.bounds = bounds;
    face.states = declared.face.drawn_state_set();
    face.key.set(PartKey{"face", {}, {}});
    paint_part(painter, *this, face);
    if (focused_ && bounds.width > 8.0 && bounds.height > 8.0) {
        PartPaint ring;
        ring.family = ControlVisualRole::card;
        ring.role = PartRole::focus;
        ring.bounds = declared.scrollable.focus.drawn_bounds();
        ring.states = declared.scrollable.focus.drawn_state_set();
        ring.key.set(PartKey{"focus", {}, {}});
        paint_part(painter, *this, ring);
    }
}

Insets Card::visual_outsets() const noexcept {
    if (has_background_override() || has_style_override()) {
        return Panel::visual_outsets();
    }
    const Rect arranged = committed_arranged_bounds();
    return surface_material_visual_outsets(
        product::floor_recipe(*this, ControlVisualRole::card,
                                  current_context()).material,
        Size{arranged.width, arranged.height});
}

bool Card::hit_test_local(Point local_point) const {
    return interactive.read() && Control::hit_test_local(local_point);
}

void Card::on_mouse_enter() {
    if (interactive.read() && !hovered_) {
        hovered_ = true;
        invalidate(Dirty::paint);
    }
    Control::on_mouse_enter();
}

void Card::on_mouse_leave() {
    if (interactive.read() && hovered_) {
        hovered_ = false;
        invalidate(Dirty::paint);
    }
    Control::on_mouse_leave();
}

// The press and release are the card's: Panel's scroll-bar handling does
// not see them, as before the raisers.
void Card::on_mouse_down(MouseEventArgs& arguments) {
    if (interactive.read() && arguments.button == PointerButton::primary) {
        pointer_pressed_ = true;
        invalidate_states();
        arguments.handled = true;
    }
    Control::on_mouse_down(arguments);
}

void Card::on_mouse_up(MouseEventArgs& arguments) {
    if (interactive.read() && arguments.button == PointerButton::primary) {
        pointer_pressed_ = false;
        invalidate_states();
        arguments.handled = true;
    }
    Control::on_mouse_up(arguments);
}

void Card::on_key_down(KeyEventArgs& arguments) {
    Panel::on_key_down(arguments);
    if (arguments.handled || !interactive.read()) {
        return;
    }
    const bool activation = arguments.physical_key == PhysicalKey::space ||
                            arguments.physical_key == PhysicalKey::enter;
    if (!activation || arguments.repeat || pressed_key_.present()) {
        return;
    }
    pressed_key_.set(arguments.physical_key);
    invalidate_states();
    arguments.handled = true;
}

// pressed_key_ holds Space or Enter while that key is down; only its own
// release activates (the button's press and release do not touch it).
void Card::on_key_up(KeyEventArgs& arguments) {
    Panel::on_key_up(arguments);
    if (arguments.handled || arguments.released_by_deactivation || !interactive.read()) {
        return;
    }
    if (pressed_key_ != stxlib::Optional<std::uint32_t>::of(arguments.physical_key)) {
        return;
    }
    pressed_key_.reset();
    invalidate_states();
    arguments.handled = true;
    detail::call_out_last_to(&Card::on_activate, *this);
}

void Card::on_focus_changed(bool focused) {
    focused_ = focused;
    if (!focused_) {
        pointer_pressed_ = false;
        pressed_key_.reset();
    }
    invalidate(Dirty::paint | Dirty::semantics);
}

void Card::on_activate() {
    if (!interactive.read()) {
        return;
    }
    if (selection_behavior.read() == CardSelectionBehavior::select_on_activation) {
        selected = true;
    } else if (selection_behavior.read() ==
               CardSelectionBehavior::toggle_on_activation) {
        selected = !selected.read();
    }
    if (is_alive()) {
        gui_forms::detail::call_out_last(activated_, *this);
    }
}

SemanticDescriptor Card::semantic_descriptor() const {
    SemanticDescriptor descriptor = Panel::semantic_descriptor();
    descriptor.name = accessible_name.read();
    descriptor.description = accessible_description.read();
    descriptor.exposed = interactive.read() || !descriptor.name.empty() ||
                         !descriptor.description.empty();
    if (interactive.read()) {
        descriptor.role = SemanticRole::list_item;
        descriptor.actions = {SemanticAction::focus, SemanticAction::press,
                              SemanticAction::select};
        if (selected.read()) {
            descriptor.states |= SemanticState::selected;
        }
        if (visual_status() == ControlVisualStatus::pending) {
            descriptor.states |= SemanticState::busy;
        } else if (visual_status() == ControlVisualStatus::invalid) {
            descriptor.states |= SemanticState::invalid;
        }
    }
    return descriptor;
}

bool Card::on_semantic_action(SemanticAction action, std::string_view value) {
    if (interactive.read() && action == SemanticAction::press) {
        detail::call_out_last_to(&Card::on_activate, *this);
        return true;
    }
    if (interactive.read() && action == SemanticAction::select) {
        selected = true;
        return true;
    }
    return Panel::on_semantic_action(action, value);
}

namespace {

constexpr ControlAnatomy card_anatomy{
    .control_id = "card",
    .parts = panel_detail::parts,
    .states = card_detail::states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

const ControlAnatomy& Card::anatomy() const noexcept {
    return card_anatomy;
}

void Card::publish_part_geometry(std::span<PartGeometry> geometry) const {
    if (has_background_override() || has_style_override()) {
        Panel::publish_part_geometry(geometry);
        return;
    }
    Parts record;
    record.scrollable = scrollable_parts();
    record.face = PartGeometry::from_bounds(client_rectangle());
    // Drawn (on_paint) hot, pressed and selected as the card is; the focus
    // ring inset 2.5 in those states, focus visible.
    const Rect client = client_rectangle();
    AnatomyStateSet drawn_states{};
    if (hovered_) {
        drawn_states.insert(AnatomyState::hot);
    }
    if (pressed_visual()) {
        drawn_states.insert(AnatomyState::pressed);
    }
    if (selected.read()) {
        drawn_states.insert(AnatomyState::selected);
    }
    record.face.drawn_states.set(drawn_states);
    record.scrollable.focus.drawn.set(Rect{2.5, 2.5, client.width - 5.0, client.height - 5.0});
    AnatomyStateSet ring_states = drawn_states;
    ring_states.insert(AnatomyState::focus_visible);
    record.scrollable.focus.drawn_states.set(ring_states);
    write_parts(anatomy(), scrollable_detail::part_fields, record.scrollable, geometry);
    write_parts(anatomy(), panel_detail::extra_fields, record, geometry);
}

AnatomyStateSet Card::anatomy_states() const {
    AnatomyStateSet states = ScrollableControl::anatomy_states();
    if (pressed_visual()) {
        states.erase(AnatomyState::normal);
        states.insert(AnatomyState::pressed);
    }
    if (hovered_) {
        states.erase(AnatomyState::normal);
        states.insert(AnatomyState::hot);
    }
    if (selected.read()) {
        states.insert(AnatomyState::selected);
    }
    return states;
}

Card::States Card::states() const {
    States record;
    read_states(card_detail::state_fields, anatomy_states(), record);
    return record;
}

namespace {

// The events Card adds to those of Panel, in declaration order.
constexpr stx::Array<InteractionDeclaration, 2> card_interactions{{
    {.name = "activated", .payload = "Card", .mutable_payload = true},
    {.name = "selected_changed", .payload = "bool", .mutable_payload = false},
}};

} // namespace

void Card::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Panel::append_interactions(interactions);
    interactions.insert(interactions.end(), card_interactions.begin(), card_interactions.end());
}

// property_codemod begin Card (tools/property_families/card.json; generated, do not edit)

void Card::prepare_write(const decltype(selected)&, bool&) {
    require_mutable();
}

void Card::written(const decltype(selected)&) {
    // A state-only change (stage C, 2.6): the routines read it in step with
    // the published states.
    invalidate(Dirty::semantics);
    invalidate_states();
    publish_change(selected_changed_, selected.read());
}

void Card::prepare_write(const decltype(selection_behavior)&, CardSelectionBehavior& incoming) {
    require_mutable();
    switch (incoming) {
    case CardSelectionBehavior::manual:
    case CardSelectionBehavior::select_on_activation:
    case CardSelectionBehavior::toggle_on_activation:
        break;
    default:
        throw std::invalid_argument("card selection behavior is invalid");
    }
}

void Card::written(const decltype(selection_behavior)&) {
    invalidate(Dirty::semantics);
}

// property_codemod end Card

} // namespace gui_forms
