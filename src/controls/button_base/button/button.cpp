#include "../../../core/binding/property_table/local_entries.hpp"
#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/button.hpp"
#include "stxlib/math.hpp"
#include "../../basic/basic_control_rendering.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "button_ic_checks.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>
#include <typeinfo>

namespace gui_forms {
namespace ic = detail::ic::button;

namespace {

constexpr stx::Array<PropertyEnumChoiceSpec, 4U> visual_style_enum_choices{{{"standard", 0}, {"flat", 1}, {"accent", 2}, {"command", 3}}};
constexpr PropertyEnumerationSpec visual_style_enum_spec{"button_visual_style", visual_style_enum_choices, false};
constexpr PropertyEnumerationSource visual_style_enum = &property_enumeration<visual_style_enum_spec>;

} // namespace

Button::Button(StableId stable_id, std::string text)
    : ButtonBase(std::move(stable_id), std::move(text)) {
    // Its routines read hover and focus from the framework's facts and its
    // handlers mark no paint for them (stage B, SB-9). The danger glow
    // marks the button at each tick, so a danger button follows only at
    // rest.
    follow_framework_states(typeid(Button));
    // Its enablement restarts the danger glow (on_enabled_changed): an
    // enablement change is a paint mark, never a remembered variant
    // (stage C, 2.6).
    decline_enablement_following();
    // Its routine draws the parts its declaration gives (stage C, 2.10).
    paint_declared_parts(typeid(Button));
}

void Button::notify_default(bool value) { default_button = value; }

void Button::assign_cancel_dialog_result() {
    if (dialog_result.read() == DialogResult::none) {
        dialog_result = DialogResult::cancel;
    }
}

void Button::on_activate() {
    const Control::Ptr retained = weak_from_this().lock();
    Window* owner = attached_window();
    ButtonBase::on_activate();
    // Read the value after Click: a handler may deliberately replace or clear
    // DialogResult before the Form/Window observes it.
    if (dialog_result.read() != DialogResult::none && is_alive() &&
        attached_window() == owner && owner != nullptr) {
        (*owner).set_dialog_result(dialog_result.read());
    }
}

namespace {

constexpr stx::Array<PartField<Button::Parts>, 7> button_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &Button::Parts::region},
    {.declaration = {.name = "face", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &Button::Parts::face},
    {.declaration = {.name = "icon", .role = PartRole::icon, .composed_from = {}, .states = {}},
     .member = &Button::Parts::icon},
    {.declaration = {.name = "glyph", .role = PartRole::glyph, .composed_from = {}, .states = {}},
     .member = &Button::Parts::glyph},
    {.declaration = {.name = "label", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &Button::Parts::label},
    {.declaration = {.name = "preselect", .role = PartRole::preselect, .composed_from = {}, .states = {}},
     .member = &Button::Parts::preselect},
    {.declaration = {.name = "focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &Button::Parts::focus},
}};

constexpr stx::Array<StateField<Button::States>, 11> button_state_fields{{
    {.state = AnatomyState::normal, .member = &Button::States::normal},
    {.state = AnatomyState::hot, .member = &Button::States::hot},
    {.state = AnatomyState::pressed, .member = &Button::States::pressed},
    {.state = AnatomyState::preselect, .member = &Button::States::preselect},
    {.state = AnatomyState::selected, .member = &Button::States::selected},
    {.state = AnatomyState::enabled, .member = &Button::States::enabled},
    {.state = AnatomyState::disabled, .member = &Button::States::disabled},
    {.state = AnatomyState::focused, .member = &Button::States::focused},
    {.state = AnatomyState::focus_visible, .member = &Button::States::focus_visible},
    {.state = AnatomyState::open, .member = &Button::States::open},
    {.state = AnatomyState::closed, .member = &Button::States::closed},
}};

constexpr stx::Array<PartDeclaration, 7> button_parts =
    part_declarations(button_part_fields);
constexpr stx::Array<AnatomyState, 11> button_states =
    state_declarations(button_state_fields);

// "danger" names a button that marks a dangerous or irreversible action
// (Button::danger) for a theme's selectors
// (`button::part(face):state(danger)`).
constexpr stx::Array<CustomStateDeclaration, 1> button_custom_states{{
    {.name = "danger"},
}};
constexpr CustomStateIndex danger_state{0U};

constexpr ControlAnatomy button_anatomy{
    .control_id = "button",
    .parts = button_parts,
    .states = button_states,
    .custom_states = button_custom_states,
    .item_systems = {},
};

// The theme role a button of `style` is drawn with.
ControlVisualRole button_visual_role(ButtonVisualStyle style) noexcept {
    switch (style) {
    case ButtonVisualStyle::standard: return ControlVisualRole::button;
    case ButtonVisualStyle::flat: return ControlVisualRole::button;
    case ButtonVisualStyle::accent: return ControlVisualRole::accent_button;
    case ButtonVisualStyle::command: return ControlVisualRole::command_button;
    }
    // A style outside the enumeration is drawn as a plain button.
    return ControlVisualRole::button;
}

} // namespace

const ControlAnatomy& Button::anatomy() const noexcept {
    return button_anatomy;
}

Button::Parts Button::button_parts() const {
    // Paint passes the selection to the image lookup only on the themed path.
    const bool layout_selected = selected.read();
    const bool command_alignment = visual_style.read() == ButtonVisualStyle::command;
    ButtonBase::Parts base = push_button_parts(layout_selected, command_alignment);
    if (visual_style.read() == ButtonVisualStyle::flat) {
        declare_flat_drawn(base);
    } else {
        declare_themed_drawn(base, button_visual_role(visual_style.read()), default_button.read(),
                             command_alignment, layout_selected);
    }
    Parts record;
    record.region = base.region;
    record.face = base.face;
    record.icon = base.icon;
    record.glyph = base.icon;
    record.label = base.label;
    record.preselect = base.face;
    // The preselect cue is drawn with the focus cue, in the cues' states.
    record.preselect.drawn_states = base.focus.drawn_states;
    record.focus = base.focus;
    return record;
}

void Button::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Parts record = button_parts();
    write_parts(anatomy(), button_part_fields, record, geometry);
}

AnatomyStateSet Button::anatomy_states() const {
    AnatomyStateSet states = button_anatomy_states();
    if (default_button.read()) {
        states.insert(AnatomyState::preselect);
    }
    if (selected.read()) {
        states.insert(AnatomyState::selected);
    }
    if (danger.read()) {
        states.insert(danger_state);
    }
    return states;
}

ButtonBase::FaceLayer Button::face_layer() const noexcept {
    FaceLayer layer{};
    if (!danger.read()) {
        return layer;
    }
    layer.state.set(danger_state);
    layer.level = danger_level_;
    layer.leading_mark = PartMark::warning;
    return layer;
}

double Button::danger_glow_level(FrameInterval since) noexcept {
    const double period = std::chrono::duration<double>(danger_glow_period).count();
    const double seconds = std::chrono::duration<double>(since).count();
    const double turns = seconds / period;
    const double phase = (turns - std::floor(turns)) * 2.0 * 3.14159265358979323846;
    // A raised cosine: 1 at the start of each period, the floor half way.
    const double rise = 0.5 + 0.5 * stxlib::math::cos(phase);
    const double level = danger_glow_floor + (1.0 - danger_glow_floor) * rise;
    return level;
}

bool Button::danger_glowing() const noexcept {
    const bool running = danger_timer_.started();
    return running;
}

void Button::update_danger_glow() {
    const Window* const owner = attached_window();
    const bool reduced = surface_presentation().reduced_motion;
    const bool runs = danger.read() && owner != nullptr && effectively_enabled() && !reduced;
    if (!runs) {
        danger_timer_.stop();
        danger_since_.reset();
        danger_level_ = 1.0;
        return;
    }
    if (danger_timer_.started()) {
        return;
    }
    const std::shared_ptr<Button> self = std::dynamic_pointer_cast<Button>(shared_from_this());
    if (!self) {
        return;
    }
    danger_since_.reset();
    danger_level_ = 1.0;
    danger_timer_.start(*this, danger_glow_interval, DangerTick{self});
}

AnimationTickResult Button::advance_danger_glow(FrameTime now) {
    const bool reduced = surface_presentation().reduced_motion;
    if (reduced || !danger.read() || !effectively_enabled()) {
        // Steady from here; a later change of state starts the pulse again.
        danger_timer_.stop();
        danger_since_.reset();
        danger_level_ = 1.0;
        invalidate(Dirty::paint);
        return AnimationTickResult::damaged;
    }
    if (danger_since_.absent()) {
        danger_since_.set(now);
    }
    const FrameTime started = danger_since_.value_or(now);
    const FrameInterval since = std::chrono::duration_cast<FrameInterval>(now - started);
    const double level = danger_glow_level(since);
    if (level == danger_level_) {
        return AnimationTickResult::unchanged;
    }
    danger_level_ = level;
    invalidate(Dirty::paint);
    return AnimationTickResult::damaged;
}

AnimationTickResult Button::DangerTick::operator()(FrameTime now) const {
    const std::shared_ptr<Button> live = button.lock();
    if (!live) {
        return AnimationTickResult::unchanged;
    }
    const AnimationTickResult result = (*live).advance_danger_glow(now);
    return result;
}

void Button::on_attached_to_window() {
    ButtonBase::on_attached_to_window();
    update_danger_glow();
}

void Button::on_detached_from_window() noexcept {
    ButtonBase::on_detached_from_window();
    danger_timer_.stop();
    danger_since_.reset();
    danger_level_ = 1.0;
}

void Button::on_enabled_changed() {
    ButtonBase::on_enabled_changed();
    update_danger_glow();
}

void Button::prepare_write(const decltype(danger)&, bool&) {
    require_mutable();
}

void Button::written(const decltype(danger)&) {
    update_danger_glow();
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

Button::Parts Button::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), button_part_fields, published.parts(), record);
    return record;
}

Button::States Button::states() const {
    States record;
    read_states(button_state_fields, anatomy_states(), record);
    return record;
}

void Button::on_paint(Painter& painter, Rect) {
    danger_timer_.note_painted();
    if (visual_style.read() == ButtonVisualStyle::flat) {
        paint_flat_button(painter, local_bounds(), flat_border_width.read());
        return;
    }
    const ControlVisualRole role = button_visual_role(visual_style.read());
    // An overridden accent button keeps its accent face and paper text while
    // enabled; disabled, it takes the override's face and disabled text, as
    // the theme's disabled accent plate does (sweep defect D11: a disabled
    // accent kept its fill). The other styles take the override's face and
    // text.
    stxlib::Optional<AuthoredButtonColours> authored{};
    if (has_style_override()) {
        const BasicControlStyle& colours = style();
        const bool accent = visual_style.read() == ButtonVisualStyle::accent && effectively_enabled();
        const bool flat = visual_style.read() == ButtonVisualStyle::flat;
        const Color face = accent ? colours.accent : flat ? colours.face_light : colours.face;
        const Color text = accent ? colours.paper : colours.text;
        authored.set(AuthoredButtonColours{face, text});
    }
    paint_themed_button(painter, role, default_button.read(),
                        visual_style.read() == ButtonVisualStyle::command,
                        selected.read(), authored);
}

SemanticDescriptor Button::semantic_descriptor() const {
    SemanticDescriptor descriptor = ButtonBase::semantic_descriptor();
    if (selected.read()) {
        descriptor.states |= SemanticState::selected;
    }
    // Its part in its dialog (M9): Enter presses a default button, Escape
    // one whose result is cancel.
    if (default_button.read()) {
        descriptor.dialog_button = SemanticDialogButton::accept;
    } else if (dialog_result.read() == DialogResult::cancel) {
        descriptor.dialog_button = SemanticDialogButton::cancel;
    }
    return descriptor;
}

Insets Button::visual_outsets() const noexcept {
    const ControlVisualRole role = button_visual_role(visual_style.read());
    const ControlVisualContext context = visual_context({.hovered = hovered_visual(), .pressed = pressed_visual(), .selected = selected.read(), .focused = focus_cue_visible(), .defaulted = default_button.read()});
    return resolved_visual_outsets(role, context);
}

namespace {

// The events Button adds to those of ButtonBase, in declaration order.
constexpr stx::Array<InteractionDeclaration, 2> button_interactions{{
    {.name = "dialog_result_changed", .payload = "DialogResult", .mutable_payload = false},
    {.name = "selected_changed", .payload = "bool", .mutable_payload = false},
}};

} // namespace

void Button::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    ButtonBase::append_interactions(interactions);
    interactions.insert(interactions.end(), button_interactions.begin(), button_interactions.end());
}

// property_codemod begin Button (tools/property_families/button.json; generated, do not edit)

namespace {

constexpr PropertySpec button_visual_style_spec{
    .name = "visual_style",
    .kind = BindingValueKind::enumeration,
    .category = "Appearance",
    .description = "Standard, flat, accent or command button.",
    .default_value = PropertyDefault::enumerator("button_visual_style", "standard", 0),
    .effects = Dirty::paint | Dirty::semantics,
    .enumeration = visual_style_enum,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec button_flat_border_width_spec{
    .name = "flat_border_width",
    .kind = BindingValueKind::number,
    .category = "Appearance",
    .description = "Border width in logical pixels of a flat button.",
    .default_value = PropertyDefault::number(1.0),
    .effects = Dirty::paint,
    .range = PropertyRange::at_least(0.0),
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec button_danger_spec{
    .name = "danger",
    .kind = BindingValueKind::boolean,
    .category = "Appearance",
    .description = "Whether the button marks a dangerous or irreversible action.",
    .default_value = PropertyDefault::boolean(false),
    .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
    .assignable_member = true,
};

} // namespace

PropertyType PropertyValueTraits<ButtonVisualStyle>::type() {
    return PropertyType{BindingValueKind::enumeration, false, visual_style_enum()};
}

BindingValue PropertyValueTraits<ButtonVisualStyle>::to_binding(ButtonVisualStyle value) {
    BindingValue general = enumeration_value_to_binding(value, visual_style_enum());
    return general;
}

ButtonVisualStyle PropertyValueTraits<ButtonVisualStyle>::from_binding(const BindingValue& value) {
    const ButtonVisualStyle typed = enumeration_value_from_binding<ButtonVisualStyle>(value);
    return typed;
}

const std::array<PropertyEntry, Button::button_property_count>& Button::button_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 3U> own{{
        {"visual_style", &describe_property<button_visual_style_spec>,
         &read_cell_entry<Button, decltype(&Button::visual_style), &Button::visual_style>,
         &write_cell_entry<Button, decltype(&Button::visual_style), &Button::visual_style>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"flat_border_width", &describe_property<button_flat_border_width_spec>,
         &read_cell_entry<Button, decltype(&Button::flat_border_width), &Button::flat_border_width>,
         &write_cell_entry<Button, decltype(&Button::flat_border_width), &Button::flat_border_width>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"danger", &describe_property<button_danger_spec>,
         &read_cell_entry<Button, decltype(&Button::danger), &Button::danger>,
         &write_cell_entry<Button, decltype(&Button::danger), &Button::danger>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "Button's property table names a property twice");
    static const std::array<PropertyEntry, button_property_count> entries =
        join_property_tables(ButtonBase::button_base_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> Button::property_table() const noexcept {
    const std::array<PropertyEntry, button_property_count>& entries = button_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void Button::prepare_write(const decltype(visual_style)&, ButtonVisualStyle&) {
    require_mutable();
}

void Button::written(const decltype(visual_style)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

void Button::prepare_write(const decltype(flat_border_width)&, double& incoming) {
    require_mutable();
    if (!ic::admits_flat_border_width(incoming)) {
        throw std::invalid_argument("button flat border width must be finite and nonnegative");
    }
}

void Button::written(const decltype(flat_border_width)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

void Button::prepare_write(const decltype(default_button)&, bool&) {
    require_mutable();
}

void Button::written(const decltype(default_button)&) {
    // A state-only change (stage C, 2.6): the routines read it in step with
    // the published states.
    invalidate(Dirty::semantics);
    invalidate_states();
}

void Button::prepare_write(const decltype(dialog_result)&, DialogResult& incoming) {
    require_mutable();
    switch (incoming) {
    case DialogResult::none:
    case DialogResult::ok:
    case DialogResult::cancel:
    case DialogResult::abort:
    case DialogResult::retry:
    case DialogResult::ignore:
    case DialogResult::yes:
    case DialogResult::no:
    case DialogResult::try_again:
    case DialogResult::continue_: break;
    default:
        throw std::invalid_argument("Button DialogResult is not a defined value");
    }
}

void Button::written(const decltype(dialog_result)&) {
    invalidate(Dirty::semantics);
    publish_change(dialog_result_changed_, dialog_result.read());
}

void Button::prepare_write(const decltype(selected)&, bool&) {
    require_mutable();
}

void Button::written(const decltype(selected)&) {
    // A state-only change (stage C, 2.6): the routines read it in step with
    // the published states.
    invalidate(Dirty::semantics);
    invalidate_states();
    publish_change(selected_changed_, selected.read());
}

// property_codemod end Button

} // namespace gui_forms
