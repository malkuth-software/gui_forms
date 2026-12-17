#include "../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/toast.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/presentation/presentation_types.hpp"

#include "gui_forms/controls/button.hpp"
#include "gui_forms/text/types/text_types.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

namespace gui_forms {
namespace {

// The toast's metrics, in logical units: the space inside the face around
// everything, the icon's and the close mark's side, the gap between
// neighbouring parts, and the widest the message runs before it is cut.
constexpr double inset = 10.0;
constexpr double icon_side = 16.0;
constexpr double close_side = 16.0;
constexpr double gap = 8.0;
constexpr double maximum_message_width = 420.0;

PartMark severity_mark(NoticeSeverity severity) noexcept {
    switch (severity) {
    case NoticeSeverity::information: return PartMark::information;
    case NoticeSeverity::warning: return PartMark::warning;
    case NoticeSeverity::success: return PartMark::success;
    case NoticeSeverity::error: return PartMark::error;
    default: break;
    }
    return PartMark::information;
}

constexpr stx::Array<AnatomyState, 2> close_part_states{{AnatomyState::hot, AnatomyState::pressed}};

constexpr stx::Array<PartField<Toast::Parts>, 6> toast_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &Toast::Parts::region},
    {.declaration = {.name = "face", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &Toast::Parts::face},
    {.declaration = {.name = "icon", .role = PartRole::glyph, .composed_from = {}, .states = {}},
     .member = &Toast::Parts::icon},
    {.declaration = {.name = "label", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &Toast::Parts::label},
    {.declaration = {.name = "actuator", .role = PartRole::actuator, .composed_from = "button", .states = {}},
     .member = &Toast::Parts::actuator},
    {.declaration = {.name = "close", .role = PartRole::glyph, .composed_from = {}, .states = close_part_states},
     .member = &Toast::Parts::close},
}};

constexpr stx::Array<PartDeclaration, 6> toast_parts = part_declarations(toast_part_fields);

constexpr stx::Array<AnatomyState, 3> toast_states{
    AnatomyState::normal, AnatomyState::enabled, AnatomyState::disabled,
};

// One custom state per severity, in NoticeSeverity's order, so a
// severity's number is its state's index (`:family(notice):state(error)`).
constexpr stx::Array<CustomStateDeclaration, 4> toast_custom_states{{
    {.name = "information"},
    {.name = "warning"},
    {.name = "success"},
    {.name = "error"},
}};

constexpr ControlAnatomy toast_anatomy{
    .control_id = "toast",
    .parts = toast_parts,
    .states = toast_states,
    .custom_states = toast_custom_states,
    .item_systems = {},
};

// The event Toast adds to those of Control.
constexpr stx::Array<InteractionDeclaration, 1> toast_interactions{{
    {.name = "action_invoked", .payload = "", .mutable_payload = false},
}};

ToastContent checked_content(ToastContent content) {
    if (content.message.empty() || !validate_utf8(content.message).valid() ||
        !validate_utf8(content.action_text).valid()) {
        throw std::invalid_argument("Toast message must be non-empty and its texts valid UTF-8");
    }
    // The severity is the custom state index painting reads
    // (A-gf-controls-14-F6).
    if (!notice_severity_known(content.severity)) {
        throw std::invalid_argument("Toast severity is outside NoticeSeverity");
    }
    return content;
}

} // namespace

Toast::Toast(StableId stable_id, ToastContent content)
    : Control(std::move(stable_id)), content_(checked_content(std::move(content))) {
    focusable = false;
    paint_declared_parts(typeid(Toast));
}

void Toast::initialize_control_tree() {
    if (content_.action_text.empty() || action_) {
        return;
    }
    std::string id(stable_id().value());
    id += ".action";
    std::shared_ptr<Button> button = make_control<Button>(StableId(id), content_.action_text);
    (*button).visual_style = ButtonVisualStyle::command;
    on((*button).clicked(), *this, &Toast::on_action_clicked);
    add_child(button);
    action_ = std::move(button);
}

bool Toast::dismiss(ToastDismissReason reason) {
    Window* const host = attached_window();
    if (host == nullptr) {
        return false;
    }
    const bool dismissed = (*host).dismiss_toast(*this, reason);
    return dismissed;
}

bool Toast::close() {
    require_mutable();
    const bool dismissed = dismiss(ToastDismissReason::closed);
    return dismissed;
}

// The action's handlers run first; the toast is dismissed after them,
// which takes it out of its window.
void Toast::on_action_clicked(ButtonBase&) {
    const Control::Ptr retained = shared_from_this();
    publish_change(action_invoked_);
    if (!is_alive()) {
        return;
    }
    static_cast<void>(dismiss(ToastDismissReason::action));
}

FontSpec Toast::message_font() const noexcept {
    const FontSpec font = text_font(product::typography(*this).control);
    return font;
}

Toast::Placement Toast::placement(Size size) const {
    Placement placed;
    placed.face = Rect{0.0, 0.0, size.width, size.height};
    const Size message = measure_text_extent_utf8(content_.message, message_font()).logical_size;
    const double message_width = std::ceil(std::min(message.width, maximum_message_width));
    const double message_height = std::ceil(message.height);
    double tallest = std::max(icon_side, message_height);
    if (action_) {
        tallest = std::max(tallest, action_size_.height);
    }
    double trailing_natural = inset;
    if (content_.closable) {
        trailing_natural += close_side + gap;
    }
    if (action_) {
        trailing_natural += action_size_.width + gap;
    }
    const double text_x = inset + icon_side + gap;
    placed.natural = Size{text_x + message_width + trailing_natural, inset + tallest + inset};

    const double centre = size.height * 0.5;
    placed.icon = Rect{inset, std::floor(centre - icon_side * 0.5), icon_side, icon_side};
    double trailing = size.width - inset;
    if (content_.closable) {
        placed.close = Rect{trailing - close_side, std::floor(centre - close_side * 0.5), close_side, close_side};
        trailing = placed.close.x - gap;
    }
    if (action_ && action_size_.width > 0.0) {
        const double width = std::min(action_size_.width, std::max(0.0, trailing - text_x));
        placed.actuator = Rect{trailing - width, std::floor(centre - action_size_.height * 0.5), width,
                               action_size_.height};
        trailing = placed.actuator.x - gap;
    }
    placed.label = Rect{text_x, std::floor(centre - message_height * 0.5), std::max(0.0, trailing - text_x),
                        message_height};
    return placed;
}

// The natural size within the space offered; a requested size wins on
// either axis. The action button is measured first.
Size Toast::measure(Size available) {
    const Rect requested = requested_bounds();
    action_size_ = Size{};
    const Control::Ptr retained = action_;
    if (retained && is_current_layout_child(retained)) {
        Size desired{};
        if (!detail::call_out_for(detail::CallOutCaller::of(*this), desired, &Control::measure, *retained, available) || !is_alive()) {
            return Size{};
        }
        action_size_ = desired;
    }
    const Placement placed = placement(Size{});
    double width = placed.natural.width;
    double height = placed.natural.height;
    if (requested.width > 0.0) {
        width = requested.width;
    }
    if (requested.height > 0.0) {
        height = requested.height;
    }
    const Size measured{std::min(available.width, width), std::min(available.height, height)};
    return measured;
}

// The action button is measured again against the arranged size, since a
// parent that places the toast by its requested bounds never measures it.
void Toast::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    const Control::Ptr retained = action_;
    if (!retained || !is_current_layout_child(retained)) {
        return;
    }
    const Rect client = client_rectangle();
    Size desired{};
    if (!detail::call_out_for(detail::CallOutCaller::of(*this), desired, &Control::measure, *retained, Size{client.width, client.height}) ||
        !is_alive()) {
        return;
    }
    action_size_ = desired;
    const Placement placed = placement(Size{client.width, client.height});
    set_child_layout(retained, placed.actuator);
}

void Toast::on_paint(Painter& painter, Rect) {
    const Rect client = client_rectangle();
    const Placement placed = placement(Size{client.width, client.height});
    const Toast::Parts declared = parts();
    const AnatomyStateSet states = anatomy_states();
    // The overlay shadow tooltips cast (RB-37), until T4 gives notices a
    // shadow of their own; then the notice face.
    PartPaint shadow{.role = PartRole::shadow, .bounds = placed.face, .states = states,
                     .family = ControlVisualRole::tool_tip};
    // No anatomy part: keyed outside the anatomy (stage C, 2.10).
    shadow.key.set(PartKey{"shadow", {}, {}});
    paint_part(painter, *this, shadow);
    PartPaint face{.role = PartRole::face, .bounds = declared.face.bounds, .states = declared.face.drawn_state_set(),
                   .family = ControlVisualRole::notice};
    face.key.set(PartKey{"face", {}, {}});
    paint_part(painter, *this, face);
    PartPaint icon{.role = PartRole::glyph, .bounds = declared.icon.bounds, .states = declared.icon.drawn_state_set(),
                   .family = ControlVisualRole::notice};
    icon.mark = severity_mark(content_.severity);
    icon.authored_foreground.set(notice_severity_colour(content_.severity));
    icon.key.set(PartKey{"icon", {}, {}});
    paint_part(painter, *this, icon);
    PartPaint label{.role = PartRole::label,
                    .bounds = declared.label.bounds,
                    .states = declared.label.drawn_state_set(),
                    .family = ControlVisualRole::notice};
    label.text = lend_paint_text(content_.message);
    label.font = message_font();
    label.key.set(PartKey{"label", {}, {}});
    paint_part(painter, *this, label);
    if (content_.closable) {
        PartPaint close{.role = PartRole::glyph,
                        .bounds = declared.close.bounds,
                        .states = declared.close.drawn_state_set(),
                        .family = ControlVisualRole::notice};
        close.mark = PartMark::close;
        close.key.set(PartKey{"close", {}, {}});
        paint_part(painter, *this, close);
    }
}

Insets Toast::visual_outsets() const noexcept {
    const Insets result = overlay_shadow_outsets(*this);
    return result;
}

// The close mark acts on release over it, as a button does.
void Toast::on_mouse_leave() {
    set_hot_close(false);
    Control::on_mouse_leave();
}

void Toast::on_mouse_move(MouseEventArgs& arguments) {
    if (eligible_for_input() && content_.closable) {
        set_hot_close(over_close(arguments.window_position));
    }
    Control::on_mouse_move(arguments);
}

void Toast::on_mouse_down(MouseEventArgs& arguments) {
    if (eligible_for_input() && content_.closable && arguments.button == PointerButton::primary &&
        over_close(arguments.window_position)) {
        pressed_close_ = true;
        set_pointer_capture(true);
        invalidate(Dirty::paint);
        arguments.handled = true;
    }
    Control::on_mouse_down(arguments);
}

// The window ends a primary press's capture after its release, when the
// press has already ended; any other loss forgets it (A-gf-controls-14-F4).
void Toast::on_mouse_capture_changed() {
    Control::on_mouse_capture_changed();
    if (!pressed_close_) {
        return;
    }
    pressed_close_ = false;
    invalidate(Dirty::paint);
}

void Toast::on_mouse_up(MouseEventArgs& arguments) {
    if (eligible_for_input() && content_.closable && arguments.button == PointerButton::primary &&
        pressed_close_) {
        pressed_close_ = false;
        set_pointer_capture(false);
        invalidate(Dirty::paint);
        arguments.handled = true;
        if (over_close(arguments.window_position)) {
            static_cast<void>(dismiss(ToastDismissReason::closed));
            if (!is_alive()) {
                return;
            }
        }
    }
    Control::on_mouse_up(arguments);
}

bool Toast::over_close(Point window_position) const {
    const Rect client = client_rectangle();
    const Placement placed = placement(Size{client.width, client.height});
    // The mark draws at close_side and takes the pointer at the minimum
    // target size.
    const bool over = pointer_target_around(placed.close).contains(window_position);
    return over;
}

void Toast::set_hot_close(bool hot) {
    if (hot == hot_close_) {
        return;
    }
    hot_close_ = hot;
    invalidate(Dirty::paint);
}

SemanticDescriptor Toast::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::live_region;
    descriptor.name = accessible_name.read().empty() ? content_.message : accessible_name.read();
    descriptor.description = accessible_description.read();
    if (content_.closable) {
        descriptor.actions = {SemanticAction::close};
    }
    // A polite live region spoken as it appears (owner ruling, 2026-11-08):
    // UI Automation's live-region event, AppKit's announcement request and
    // AT-SPI's object:announcement (semantic_announcement_due).
    descriptor.announces_on_appearance = true;
    // An error interrupts: assistive technology speaks it at once.
    descriptor.assertive = content_.severity == NoticeSeverity::error;
    // Beside the work, not part of it (gui-study item 9): a reader may
    // leave it out of a reading of the window.
    descriptor.peripheral = true;
    descriptor.exposed = true;
    return descriptor;
}

// Escape inside the toast (on its action button, the one Tab stop it has)
// closes it as the close mark does, while it is closable.
void Toast::on_key_bubble(KeyEvent& event) {
    Control::on_key_bubble(event);
    if (event.handled || event.action != KeyAction::down || event.physical_key != PhysicalKey::escape ||
        event.modifiers != Modifier::none || !content_.closable) {
        return;
    }
    if (dismiss(ToastDismissReason::closed)) {
        event.handled = true;
    }
}

bool Toast::on_semantic_action(SemanticAction action, std::string_view value) {
    if (action == SemanticAction::close && content_.closable) {
        const bool dismissed = dismiss(ToastDismissReason::closed);
        return dismissed;
    }
    const bool handled = Control::on_semantic_action(action, value);
    return handled;
}

const ControlAnatomy& Toast::anatomy() const noexcept {
    return toast_anatomy;
}

AnatomyStateSet Toast::anatomy_states() const {
    AnatomyStateSet states = base_anatomy_states();
    states.insert(CustomStateIndex{static_cast<std::uint8_t>(content_.severity)});
    return states;
}

void Toast::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Rect client = client_rectangle();
    const Placement placed = placement(Size{client.width, client.height});
    Parts record;
    record.region = PartGeometry::from_bounds(client);
    record.face = PartGeometry::from_bounds(placed.face);
    record.icon = PartGeometry::from_bounds(placed.icon);
    record.label = PartGeometry::from_bounds(placed.label);
    if (action_) {
        record.actuator = PartGeometry::from_bounds(placed.actuator);
    }
    if (content_.closable) {
        record.close = PartGeometry::from_bounds(placed.close);
        if (hot_close_) {
            record.close.states.insert(AnatomyState::hot);
        }
        if (pressed_close_) {
            record.close.states.insert(AnatomyState::pressed);
        }
    }
    const AnatomyStateSet drawn_states = anatomy_states();
    record.face.drawn_states.set(drawn_states);
    record.icon.drawn_states.set(drawn_states);
    record.label.drawn_states.set(drawn_states);
    AnatomyStateSet close_states = drawn_states;
    if (hot_close_) {
        close_states.insert(AnatomyState::hot);
    }
    if (pressed_close_) {
        close_states.insert(AnatomyState::pressed);
    }
    record.close.drawn_states.set(close_states);
    write_parts(anatomy(), toast_part_fields, record, geometry);
}

Toast::Parts Toast::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), toast_part_fields, published.parts(), record);
    return record;
}

void Toast::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), toast_interactions.begin(), toast_interactions.end());
}

} // namespace gui_forms
