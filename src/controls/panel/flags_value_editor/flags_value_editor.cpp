#include "../../../core/binding/property_table/local_entries.hpp"
#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/flags_value_editor.hpp"

#include "property_editor_drop_down_layer/property_editor_drop_down_layer.hpp"
#include "gui_forms/detail/bound_member_function.hpp"
#include "gui_forms/detail/weak_member_callback.hpp"
#include "gui_forms/window.hpp"
#include "../panel_anatomy.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "flags_value_editor_ic_checks.hpp"

#include <stxlib/optional.hpp>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <optional>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace gui_forms {
namespace ic = detail::ic::flags_value_editor;

using detail::PropertyEditorDropDownLayer;

namespace {

// The text items of a form property's collection value; throws
// std::invalid_argument naming `property` for any other value.
std::vector<std::string> text_items(const BindingValue& value, const char* property) {
    const PropertyCollectionValue* collection = std::get_if<PropertyCollectionValue>(&value);
    if (collection == nullptr || !*collection || (*collection).item_kind() != BindingValueKind::text) {
        throw std::invalid_argument(std::string("FlagsValueEditor.") + property +
                                    " requires a text collection");
    }
    const std::span<const BindingValue> values = property_collection_items(*collection);
    std::vector<std::string> items;
    items.reserve(values.size());
    for (const BindingValue& item : values) {
        items.push_back(std::get<std::string>(item));
    }
    return items;
}

// `items` as a form property's text collection value.
BindingValue text_collection(const std::vector<std::string>& items) {
    std::vector<BindingValue> values;
    values.reserve(items.size());
    for (const std::string& item : items) {
        values.emplace_back(item);
    }
    return BindingValue{make_property_collection("String", BindingValueKind::text, std::move(values))};
}

// A form property's text; throws std::invalid_argument naming `property`
// for any other value.
const std::string& text_value(const BindingValue& value, const char* property) {
    const std::string* text = std::get_if<std::string>(&value);
    if (text == nullptr) {
        throw std::invalid_argument(std::string("FlagsValueEditor.") + property + " requires text");
    }
    return *text;
}

bool single_bit(const std::int64_t value) noexcept {
    return value > 0 && std::has_single_bit(static_cast<std::uint64_t>(value));
}

} // namespace

FlagsValueEditor::FlagsValueEditor(StableId stable_id) : Panel(std::move(stable_id)) {
    set_paint_plane(PaintPlane::control);
    border_style = BorderStyle::sunken;
    focusable = true;
    cursor = stxlib::Optional<CursorKind>::of(CursorKind::hand);
    paint_declared_parts(typeid(FlagsValueEditor));
    // Its routine reads its published states (open, closed), its value and
    // the built-in scroll bars, whose hover changes with paint marks.
    follow_framework_states(typeid(FlagsValueEditor));
}

FlagsValueEditor::FlagsValueEditor(
    StableId stable_id, PropertyEnumDescriptor initial_descriptor,
    PropertyEnumValue initial_value)
    : FlagsValueEditor(std::move(stable_id)) {
    descriptor = std::move(initial_descriptor);
    value = std::move(initial_value);
}

BindingValue FlagsValueEditor::enumeration_name_property() const {
    return BindingValue{descriptor_.type_name};
}

void FlagsValueEditor::set_enumeration_name_property(const BindingValue& binding) {
    form_enumeration_name_ = text_value(binding, "enumeration_name");
    apply_form_flags();
}

BindingValue FlagsValueEditor::flag_names_property() const {
    std::vector<std::string> names;
    for (const PropertyEnumChoice& choice : descriptor_.choices) {
        if (single_bit(choice.value)) {
            names.push_back(choice.name);
        }
    }
    return text_collection(names);
}

void FlagsValueEditor::set_flag_names_property(const BindingValue& binding) {
    std::vector<std::string> names = text_items(binding, "flag_names");
    if (names.size() > 62U) {
        throw std::invalid_argument("FlagsValueEditor.flag_names holds at most 62 flags");
    }
    form_flag_names_ = std::move(names);
    apply_form_flags();
}

BindingValue FlagsValueEditor::none_name_property() const {
    for (const PropertyEnumChoice& choice : descriptor_.choices) {
        if (choice.value == 0) {
            return BindingValue{choice.name};
        }
    }
    return BindingValue{std::string{}};
}

void FlagsValueEditor::set_none_name_property(const BindingValue& binding) {
    form_none_name_ = text_value(binding, "none_name");
    apply_form_flags();
}

BindingValue FlagsValueEditor::checked_flags_property() const {
    std::vector<std::string> names;
    const std::uint64_t bits = static_cast<std::uint64_t>(value_.value);
    for (const PropertyEnumChoice& choice : descriptor_.choices) {
        if (single_bit(choice.value) && (bits & static_cast<std::uint64_t>(choice.value)) != 0U) {
            names.push_back(choice.name);
        }
    }
    return text_collection(names);
}

void FlagsValueEditor::set_checked_flags_property(const BindingValue& binding) {
    form_checked_flags_ = text_items(binding, "checked_flags");
    apply_form_flags();
}

// Builds the descriptor and value the form properties describe and gives
// them to the editor; nothing until flag names are written. Validates the
// whole before changing anything: a checked name that is no flag's, or a
// descriptor the editor refuses, throws std::invalid_argument and leaves
// the descriptor and value as they were.
void FlagsValueEditor::apply_form_flags() {
    if (form_flag_names_.empty()) {
        return;
    }
    PropertyEnumDescriptor built;
    // An enumeration needs a name; `Flags` until the document writes one.
    built.type_name = form_enumeration_name_.empty() ? std::string("Flags") : form_enumeration_name_;
    built.flags = true;
    built.choices.reserve(form_flag_names_.size() + 1U);
    if (!form_none_name_.empty()) {
        built.choices.push_back({form_none_name_, 0});
    }
    for (std::size_t index = 0U; index < form_flag_names_.size(); ++index) {
        const std::int64_t bit = std::int64_t{1} << index;
        built.choices.push_back({form_flag_names_[index], bit});
    }
    std::uint64_t bits = 0U;
    for (const std::string& checked : form_checked_flags_) {
        const std::vector<std::string>::const_iterator found =
            std::find(form_flag_names_.begin(), form_flag_names_.end(), checked);
        if (found == form_flag_names_.end()) {
            throw std::invalid_argument("FlagsValueEditor.checked_flags names no flag: " + checked);
        }
        const std::size_t index = static_cast<std::size_t>(found - form_flag_names_.begin());
        bits |= std::uint64_t{1} << index;
    }
    if (!valid_property_enum_descriptor(built)) {
        throw std::invalid_argument("FlagsValueEditor's form properties describe no valid flags enumeration");
    }
    // The current value may not belong to the new descriptor: it is
    // replaced, not normalized.
    value_ = PropertyEnumValue{};
    descriptor = std::move(built);
    value = PropertyEnumValue{descriptor_.type_name, std::string{}, static_cast<std::int64_t>(bits)};
}

PropertyEnumDescriptor FlagsValueEditor::read_view(const decltype(descriptor)&) const {
    return descriptor_;
}

void FlagsValueEditor::write_view(const decltype(descriptor)&, PropertyEnumDescriptor incoming) {
    require_mutable();
    if (!incoming.flags || !valid_property_enum_descriptor(incoming)) {
        throw std::invalid_argument(
            "FlagsValueEditor requires a valid finite flags incoming");
    }
    bool has_bit = false;
    for (const PropertyEnumChoice& choice : incoming.choices) {
        if (choice.value > 0 &&
            std::has_single_bit(static_cast<std::uint64_t>(choice.value))) {
            has_bit = true;
            break;
        }
    }
    if (!has_bit) {
        throw std::invalid_argument(
            "FlagsValueEditor requires at least one positive single-bit choice");
    }
    if (descriptor_ == incoming) {
        return;
    }
    std::optional<PropertyEnumValue> normalized_value;
    if (!value_.type_name.empty()) {
        PropertyDescriptor property;
        property.name = "value";
        property.kind = BindingValueKind::enumeration;
        property.enumeration =
            gui_forms::detail::make_library_shared<const PropertyEnumDescriptor>(incoming);
        const std::optional<BindingValue> normalized = convert_property_value(BindingValue{value_},
                                                        property);
        if (!normalized) {
            throw std::invalid_argument(
                "FlagsValueEditor incoming cannot represent its current value");
        }
        normalized_value = std::get<PropertyEnumValue>(*normalized);
    }
    descriptor_ = std::move(incoming);
    if (normalized_value) {
        value_ = std::move(*normalized_value);
    }
    if (presentation_.is_open()) {
        close_drop_down();
        open_drop_down();
    }
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

PropertyEnumValue FlagsValueEditor::read_view(const decltype(value)&) const {
    return value_;
}

void FlagsValueEditor::write_view(const decltype(value)&, PropertyEnumValue incoming) {
    require_mutable();
    PropertyDescriptor property;
    property.name = "value";
    property.kind = BindingValueKind::enumeration;
    property.enumeration =
        gui_forms::detail::make_library_shared<const PropertyEnumDescriptor>(descriptor_);
    const std::optional<BindingValue> normalized = convert_property_value(BindingValue{std::move(incoming)},
                                                    property);
    if (!normalized) {
        throw std::invalid_argument(
            "FlagsValueEditor value does not belong to its descriptor");
    }
    const PropertyEnumValue next = std::get<PropertyEnumValue>(*normalized);
    if (value_ == next) {
        return;
    }
    value_ = next;
    synchronize_overlay();
    invalidate(Dirty::paint | Dirty::semantics);
}

bool FlagsValueEditor::read_view(const decltype(dropped_down)&) const {
    // Opening counts: a handler the open's focus move runs sees it shown,
    // and its close is served.
    return presentation_.is_shown();
}

void FlagsValueEditor::write_view(const decltype(dropped_down)&, bool incoming) {
    require_mutable();
    if (incoming == presentation_.is_shown()) {
        return;
    }
    if (incoming) {
        open_drop_down();
    } else {
        close_drop_down();
    }
}

void FlagsValueEditor::prepare_write(const decltype(overlay_width)&, double& incoming) {
    require_mutable();
    if (!ic::admits_overlay_width(incoming)) {
        throw std::invalid_argument(
            "flags editor overlay width must be within [80, 1024]");
    }
}

// An open list reopens at the new width.
void FlagsValueEditor::written(const decltype(overlay_width)&) {
    if (presentation_.is_open()) {
        close_drop_down();
        open_drop_down();
    }
    invalidate(Dirty::paint | Dirty::semantics);
}

void FlagsValueEditor::open_drop_down() {
    // Opening, open or closing: the one presentation there is serves (a
    // second layer would repeat this one's stable IDs).
    if (!presentation_.is_closed() || !attached() || window() == nullptr) {
        return;
    }
    const Control::Ptr root = (*window()).root();
    if (!root) {
        return;
    }
    const Rect editor = absolute_bounds();
    const Size client = (*window()).client_size();
    DropDownOpening opening{};
    std::vector<std::string> items;
    for (std::size_t index = 0U; index < descriptor_.choices.size(); ++index) {
        const std::int64_t choice = descriptor_.choices[index].value;
        if (choice == 0 || (choice > 0 &&
            std::has_single_bit(static_cast<std::uint64_t>(choice)))) {
            opening.choice_indices.push_back(index);
            items.push_back(display_label(descriptor_.choices[index].name));
        }
    }
    if (items.empty()) {
        return;
    }
    const std::size_t rows = std::min<std::size_t>(8U, items.size());
    const double height = static_cast<double>(rows) *
        26.0 * effective_text_scale() + 4.0;
    const double y = editor.y + editor.height + height <= client.height
        ? editor.y + editor.height : std::max(0.0, editor.y - height);
    const std::string prefix(stable_id().value());
    std::shared_ptr<gui_forms::detail::PropertyEditorDropDownLayer> layer = make_control<PropertyEditorDropDownLayer>(
        StableId(prefix + ".overlay.layer"));
    (*layer).set_requested_bounds({0.0, 0.0, client.width, client.height});
    std::shared_ptr<gui_forms::CheckedListBox> list = make_control<CheckedListBox>(
        StableId(prefix + ".overlay.list"));
    (*list).set_paint_plane(PaintPlane::overlay);
    (*list).items = std::move(items);
    (*list).check_on_click = true;
    const double list_width = std::min(overlay_width.read(), client.width);
    const double overlay_x = std::clamp(
        editor.x, 0.0, std::max(0.0, client.width - list_width));
    (*list).set_requested_bounds({overlay_x, y, list_width, height});
    opening.lease.overlay = (*window()).open_overlay(shared_from_this(), layer, OverlayOptions{.transient = true});
    const stxlib::Optional<Rect> face =
        drop_down_popup_face(*window(), editor, Size{overlay_width.read(), height}, editor.x);
    const bool lifted = face.present() && lift_.lift(*window(), list, (*face.value()));
    if (lifted) {
        (*layer).focusable = true;
    } else {
        (*layer).add_child(list);
    }

    opening.layer = layer;
    opening.list = list;
    const std::weak_ptr<FlagsValueEditor> weak =
        std::static_pointer_cast<FlagsValueEditor>(shared_from_this());
    opening.check = (*list).item_check_state_changed().subscribe(
        *this,
        detail::WeakMemberCallback<
            void (FlagsValueEditor::*)(std::size_t, CheckState)>(
                weak, &FlagsValueEditor::apply_overlay_choice));
    opening.dismissal = (*layer).dismissed().subscribe(
        *this,
        detail::WeakMemberCallback<void (FlagsValueEditor::*)()>(
            weak, &FlagsValueEditor::close_drop_down));
    if (Event<>* closed = opening.lease.overlay.closed_event()) {
        opening.lease.overlay_closed = (*closed).subscribe(
            *this,
            detail::WeakMemberCallback<void (FlagsValueEditor::*)()>(
                weak, &FlagsValueEditor::on_overlay_revoked));
    }
    if (lifted) {
        opening.popup_closed = (*window()).popup_window_closed().subscribe(
            *this, detail::WeakMemberCallback<void (FlagsValueEditor::*)(std::size_t)>(
                weak, &FlagsValueEditor::on_popup_window_closed));
    }
    const Control::Ptr preferred_focus = lifted ? Control::Ptr(layer) : Control::Ptr(list);
    // The open is opening until the scope has begun: a handler reached from
    // the focus move that asks to open again is served by this open.
    // lifetime keeps the control across the handlers.
    const Control::Ptr lifetime = shared_from_this();
    presentation_ = OverlayPresentation<DropDownOpening>::opening(std::move(opening));
    // A refused scope (state hunt, scanner list A: a containing scope, the
    // nesting limit) closes the drop-down again before the refusal leaves;
    // one closed while opening publishes nothing.
    FocusScopeId scope{};
    try {
        scope = (*window()).begin_focus_scope(layer, preferred_focus);
    } catch (...) {
        close_drop_down();
        throw;
    }
    // Beginning the scope moves focus into the drop-down and runs the
    // field's lost-focus and validation handlers before it returns; one may
    // close the drop-down (or close it and open another). The scope is kept
    // only for this call's opening still in progress; otherwise it is ended
    // and this open publishes nothing (A-gf-controls-08-F3).
    if (!is_alive()) {
        return;
    }
    if (!presentation_.settle_open()) {
        if (window() != nullptr && scope) {
            static_cast<void>((*window()).end_focus_scope(scope));
        }
        return;
    }
    (*presentation_.open_state()).lease.scope = scope;
    synchronize_overlay();
    invalidate(Dirty::semantics);
    invalidate_states();
    publish_change(drop_down_changed_, true);
}

void FlagsValueEditor::close_drop_down() {
    // Opening or open becomes closing: a handler the steps run can neither
    // close nor open the list again until it is closed.
    const bool changed = presentation_.is_open();
    if (!presentation_.begin_closing()) {
        return;
    }
    DropDownOpening& closing = *presentation_.closing_state();
    closing.check.disconnect();
    closing.dismissal.disconnect();
    closing.popup_closed.disconnect();
    lift_.release();
    // A refused end must not leave the drop-down closing for good: the
    // window ends the scope with the overlay.
    if (window() != nullptr && closing.lease.scope) {
        try {
            static_cast<void>((*window()).end_focus_scope(closing.lease.scope));
        } catch (...) {
        }
    }
    closing.lease.scope = {};
    closing.lease.overlay.disconnect();
    closing.lease.overlay_closed.disconnect();
    presentation_.finish_closing();
    invalidate(Dirty::semantics);
    invalidate_states();
    if (changed) {
        publish_change(drop_down_changed_, false);
    }
}

void FlagsValueEditor::on_popup_window_closed(const std::size_t slot) {
    if (slot != Window::picker_popup_window_slot || !lift_.lifted()) {
        return;
    }
    close_drop_down();
}

void FlagsValueEditor::on_overlay_revoked() {
    const bool changed = presentation_.is_open();
    if (!presentation_.begin_closing()) {
        return;
    }
    DropDownOpening& closing = *presentation_.closing_state();
    closing.check.disconnect();
    closing.dismissal.disconnect();
    closing.lease.overlay_closed.disconnect();
    closing.popup_closed.disconnect();
    lift_.release();
    if (window() != nullptr && closing.lease.scope) {
        try {
            static_cast<void>((*window()).end_focus_scope(
                closing.lease.scope, FocusScopeCloseReason::owner_unavailable));
        } catch (...) {
        }
    }
    closing.lease.scope = {};
    presentation_.finish_closing();
    invalidate(Dirty::semantics);
    invalidate_states();
    if (changed) {
        publish_change(drop_down_changed_, false);
    }
}

void FlagsValueEditor::synchronize_overlay() {
    DropDownOpening* const shown = presentation_.shown_state();
    if (shown == nullptr || !(*shown).list) {
        return;
    }
    const std::shared_ptr<CheckedListBox> list = (*shown).list;
    const std::vector<std::size_t> choice_indices = (*shown).choice_indices;
    synchronizing_overlay_ = true;
    const std::uint64_t bits = static_cast<std::uint64_t>(value_.value);
    for (std::size_t overlay_index = 0U;
         overlay_index < choice_indices.size(); ++overlay_index) {
        const std::int64_t choice =
            descriptor_.choices[choice_indices[overlay_index]].value;
        const bool checked = choice == 0
            ? value_.value == 0
            : (bits & static_cast<std::uint64_t>(choice)) ==
                  static_cast<std::uint64_t>(choice);
        (*list).set_item_checked(overlay_index, checked);
    }
    synchronizing_overlay_ = false;
}

void FlagsValueEditor::apply_overlay_choice(std::size_t overlay_index,
                                           CheckState state) {
    const DropDownOpening* const shown = presentation_.shown_state();
    if (synchronizing_overlay_ || state == CheckState::indeterminate || shown == nullptr ||
        overlay_index >= (*shown).choice_indices.size()) {
        return;
    }
    const PropertyEnumChoice& choice =
        descriptor_.choices[(*shown).choice_indices[overlay_index]];
    std::uint64_t bits = static_cast<std::uint64_t>(value_.value);
    if (choice.value == 0) {
        if (state == CheckState::checked) {
            bits = 0U;
        }
    } else if (state == CheckState::checked) {
        bits |= static_cast<std::uint64_t>(choice.value);
    } else {
        bits &= ~static_cast<std::uint64_t>(choice.value);
    }
    PropertyDescriptor property;
    property.name = "value";
    property.kind = BindingValueKind::enumeration;
    property.enumeration =
        gui_forms::detail::make_library_shared<const PropertyEnumDescriptor>(descriptor_);
    const std::optional<BindingValue> normalized = convert_property_value(
        BindingValue{static_cast<std::int64_t>(bits)}, property);
    if (!normalized) {
        synchronize_overlay();
        return;
    }
    const PropertyEnumValue next = std::get<PropertyEnumValue>(*normalized);
    if (next == value_) {
        synchronize_overlay();
        return;
    }
    value_ = next;
    synchronize_overlay();
    invalidate(Dirty::paint | Dirty::semantics);
    publish_change(value_changed_, value_);
}

// The panel's well first; then the drop-down button, its divider and arrow
// (as the combo box's), the value's text and the focus ring are parts the
// theme's engine draws in the control's anatomy states. A style override
// inks the text and the arrow as authored colours (T4-1). The ring shows
// while the field has focus or its list is open.
void FlagsValueEditor::on_paint(Painter& painter, Rect damage) {
    Panel::on_paint(painter, damage);
    const FlagsValueEditor::Parts declared = parts();
    stxlib::Optional<Color> ink{};
    if (has_style_override()) {
        ink.set(style().text);
    }
    PartPaint drop_down;
    drop_down.family = ControlVisualRole::choice;
    drop_down.role = PartRole::actuator;
    drop_down.states = declared.drop_down.drawn_state_set();
    drop_down.bounds = declared.drop_down.bounds;
    drop_down.key.set(PartKey{"drop_down", {}, {}});
    paint_part(painter, *this, drop_down);
    PartPaint divider = drop_down;
    divider.role = PartRole::divider;
    divider.bounds = declared.divider.bounds;
    divider.key.set(PartKey{"divider", {}, {}});
    paint_part(painter, *this, divider);
    // The arrow flips and moves when the list is open, as the combo box's,
    // drawn in its 8-unit square.
    PartPaint disclosure = drop_down;
    disclosure.role = PartRole::disclosure;
    disclosure.mark = presentation_.is_open() ? PartMark::arrow_up : PartMark::arrow_down;
    disclosure.bounds = declared.disclosure.drawn_bounds();
    disclosure.authored_foreground = ink;
    disclosure.key.set(PartKey{"disclosure", {}, {}});
    paint_part(painter, *this, disclosure);
    const FontSpec font = effective_font({FontRole::content, 10.0, 400, false});
    const std::string label = display_label(value_.name);
    if (!label.empty()) {
        PartPaint content;
        content.family = ControlVisualRole::editor;
        content.role = PartRole::content;
        content.states = declared.content.drawn_state_set();
        content.font = font;
        content.authored_foreground = ink;
        content.text = lend_paint_text(label);
        content.key.set(PartKey{"content", {}, {}});
        content.bounds = declared.content.drawn_bounds();
        content.alignment = PartTextAlignment::start;
        content.orientation = TextOrientation::horizontal;
        paint_part(painter, *this, content);
    }
    if (focused_ || presentation_.is_open()) {
        PartPaint ring;
        ring.family = ControlVisualRole::editor;
        ring.role = PartRole::focus;
        ring.bounds = declared.scrollable.focus.bounds;
        ring.states = declared.scrollable.focus.drawn_state_set();
        ring.key.set(PartKey{"focus", {}, {}});
        paint_part(painter, *this, ring);
    }
}

void FlagsValueEditor::on_mouse_down(MouseEventArgs& arguments) {
    if (eligible_for_input() && arguments.button == PointerButton::primary) {
        dropped_down = !presentation_.is_open();
        arguments.handled = true;
    }
    Control::on_mouse_down(arguments);
}

void FlagsValueEditor::on_mouse_up(MouseEventArgs& arguments) {
    if (eligible_for_input() && arguments.button == PointerButton::primary) {
        arguments.handled = true;
    }
    Control::on_mouse_up(arguments);
}

void FlagsValueEditor::on_key_down(KeyEventArgs& arguments) {
    Panel::on_key_down(arguments);
    if (arguments.handled || !focused_ || !enabled.read()) {
        return;
    }
    if (arguments.physical_key == PhysicalKey::escape && presentation_.is_open()) {
        close_drop_down();
        arguments.handled = true;
    } else if (arguments.physical_key == PhysicalKey::f4 ||
               arguments.physical_key == PhysicalKey::space ||
               (arguments.physical_key == PhysicalKey::down &&
                has_modifier(arguments.modifiers, Modifier::alt))) {
        dropped_down = !presentation_.is_open();
        arguments.handled = true;
    }
}

void FlagsValueEditor::on_focus_changed(bool focused) {
    focused_ = focused;
    invalidate(Dirty::paint | Dirty::semantics);
}

SemanticDescriptor FlagsValueEditor::semantic_descriptor() const {
    SemanticDescriptor result;
    result.role = SemanticRole::combo_box;
    result.name = accessible_name.read();
    result.value = display_label(value_.name);
    result.description = accessible_description.read();
    if (presentation_.is_open()) {
        result.states |= SemanticState::expanded;
    }
    result.actions = {SemanticAction::focus,
        presentation_.is_open() ? SemanticAction::collapse : SemanticAction::expand};
    result.exposed = true;
    return result;
}

bool FlagsValueEditor::on_semantic_action(SemanticAction action,
                                           std::string_view action_value) {
    if (action == SemanticAction::expand) {
        dropped_down = true;
        return true;
    }
    if (action == SemanticAction::collapse) {
        dropped_down = false;
        return true;
    }
    return Panel::on_semantic_action(action, action_value);
}

void FlagsValueEditor::on_detached_from_window() noexcept {
    // The window is going: the list closes without a scope to end or a
    // change to publish.
    if (presentation_.begin_closing()) {
        DropDownOpening& closing = *presentation_.closing_state();
        closing.check.disconnect();
        closing.popup_closed.disconnect();
        lift_.release();
        closing.dismissal.disconnect();
        closing.lease.overlay_closed.disconnect();
        closing.lease.scope = {};
        closing.lease.overlay.disconnect();
    }
    presentation_.finish_closing();
    focused_ = false;
}

namespace {

constexpr stx::Array<PartField<FlagsValueEditor::Parts>, 6> flags_value_editor_extra_part_fields{{
    {.declaration = {.name = "face", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &FlagsValueEditor::Parts::face},
    {.declaration = {.name = "edge", .role = PartRole::edge, .composed_from = {}, .states = {}},
     .member = &FlagsValueEditor::Parts::edge},
    {.declaration = {.name = "content", .role = PartRole::content, .composed_from = {}, .states = {}},
     .member = &FlagsValueEditor::Parts::content},
    {.declaration = {.name = "divider", .role = PartRole::divider, .composed_from = {}, .states = {}},
     .member = &FlagsValueEditor::Parts::divider},
    {.declaration = {.name = "drop_down", .role = PartRole::actuator, .composed_from = "button", .states = {}},
     .member = &FlagsValueEditor::Parts::drop_down},
    {.declaration = {.name = "disclosure", .role = PartRole::disclosure, .composed_from = {}, .states = {}},
     .member = &FlagsValueEditor::Parts::disclosure},
}};

constexpr stx::Array<StateField<FlagsValueEditor::States>, 11> flags_value_editor_state_fields{{
    {.state = AnatomyState::normal, .member = &FlagsValueEditor::States::normal},
    {.state = AnatomyState::pressed, .member = &FlagsValueEditor::States::pressed},
    {.state = AnatomyState::captured, .member = &FlagsValueEditor::States::captured},
    {.state = AnatomyState::enabled, .member = &FlagsValueEditor::States::enabled},
    {.state = AnatomyState::disabled, .member = &FlagsValueEditor::States::disabled},
    {.state = AnatomyState::focused, .member = &FlagsValueEditor::States::focused},
    {.state = AnatomyState::focus_visible, .member = &FlagsValueEditor::States::focus_visible},
    {.state = AnatomyState::open, .member = &FlagsValueEditor::States::open},
    {.state = AnatomyState::closed, .member = &FlagsValueEditor::States::closed},
    {.state = AnatomyState::invalid, .member = &FlagsValueEditor::States::invalid},
    {.state = AnatomyState::pending, .member = &FlagsValueEditor::States::pending},
}};

constexpr stx::Array<PartDeclaration, scrollable_detail::part_count + 6>
    flags_value_editor_parts = joined_declarations(scrollable_detail::parts,
                                         part_declarations(flags_value_editor_extra_part_fields));
constexpr stx::Array<AnatomyState, 11> flags_value_editor_states =
    state_declarations(flags_value_editor_state_fields);

constexpr ControlAnatomy flags_value_editor_anatomy{
    .control_id = "flags_value_editor",
    .parts = flags_value_editor_parts,
    .states = flags_value_editor_states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

const ControlAnatomy& FlagsValueEditor::anatomy() const noexcept {
    return flags_value_editor_anatomy;
}

void FlagsValueEditor::publish_part_geometry(std::span<PartGeometry> geometry) const {

    const Rect bounds = local_bounds();
    const Panel::Parts panel = panel_parts();
    const double button_width = std::min(24.0, bounds.width);
    const double divider_x = std::max(0.0, bounds.width - button_width);
    const Rect button{divider_x, 1.0, std::max(0.0, button_width - 1.0),
                      std::max(0.0, bounds.height - 2.0)};
    const Rect divider{divider_x - 0.5, 1.0, 1.0, std::max(0.0, bounds.height - 2.0)};
    const Rect content{4.0, 2.0, std::max(0.0, divider_x - 8.0),
                       std::max(0.0, bounds.height - 4.0)};
    // The chevron's two one-unit strokes span 8 x 4 about the button centre.
    const double center_x = bounds.width - button_width * 0.5;
    const double center_y = bounds.height * 0.5;
    const Rect chevron{center_x - 4.5, center_y - 2.5, 9.0, 5.0};
    Parts record;
    record.scrollable = panel.scrollable;
    record.face = panel.face;
    record.edge = panel.edge;
    record.content = PartGeometry::from_bounds(content);
    record.divider = PartGeometry::from_bounds(divider);
    record.drop_down = PartGeometry::from_bounds(button);
    record.disclosure = PartGeometry::from_bounds(chevron);
    // Where and in which states on_paint draws them: the control's states,
    // the focus ring focus visible; the arrow in its 8-unit square, moved
    // when open; the label in its line box on the field's baseline.
    const double drawn_center_y = bounds.height * 0.5 + (presentation_.is_open() ? 2.0 : -1.0);
    const double square_top = presentation_.is_open() ? std::floor(drawn_center_y) - 3.0
                                                      : std::floor(drawn_center_y) - 4.0;
    record.disclosure.drawn.set(Rect{std::floor(center_x) - 4.0, square_top, 8.0, 8.0});
    const FontSpec font = effective_font({FontRole::content, 10.0, 400, false});
    const std::string label = display_label(value_.name);
    const Point origin{7.0, std::max(font.size, (bounds.height + font.size) * 0.5 - 1.0)};
    const double label_width = std::max(0.0, divider_x - 11.0);
    const Size measured = resolve_text_layout_utf8(label, font).logical_size;
    const double line_height = std::max(measured.height, font.size * 1.2);
    const double ascent = std::max(font.size, line_height * 0.82);
    record.content.drawn.set(Rect{origin.x, origin.y - ascent, std::max(label_width, measured.width), line_height});
    const AnatomyStateSet drawn_states = anatomy_states();
    record.drop_down.drawn_states.set(drawn_states);
    record.divider.drawn_states.set(drawn_states);
    record.disclosure.drawn_states.set(drawn_states);
    record.content.drawn_states.set(drawn_states);
    AnatomyStateSet ring_states = drawn_states;
    ring_states.insert(AnatomyState::focus_visible);
    record.scrollable.focus.drawn_states.set(ring_states);
    write_parts(anatomy(), scrollable_detail::part_fields, record.scrollable, geometry);
    write_parts(anatomy(), flags_value_editor_extra_part_fields, record, geometry);
}

FlagsValueEditor::Parts FlagsValueEditor::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), scrollable_detail::part_fields, published.parts(),
               record.scrollable);
    read_parts(anatomy(), flags_value_editor_extra_part_fields, published.parts(), record);
    return record;
}

AnatomyStateSet FlagsValueEditor::anatomy_states() const {
    AnatomyStateSet states = ScrollableControl::anatomy_states();
    if (presentation_.is_open()) {
        states.insert(AnatomyState::open);
    } else {
        states.insert(AnatomyState::closed);
    }
    if (visual_status() == ControlVisualStatus::invalid) {
        states.insert(AnatomyState::invalid);
    } else if (visual_status() == ControlVisualStatus::pending) {
        states.insert(AnatomyState::pending);
    }
    return states;
}

FlagsValueEditor::States FlagsValueEditor::states() const {
    States record;
    read_states(flags_value_editor_state_fields, anatomy_states(), record);
    return record;
}

namespace {

// The events FlagsValueEditor adds to those of Panel, in declaration order.
constexpr stx::Array<InteractionDeclaration, 2> flags_value_editor_interactions{{
    {.name = "value_changed", .payload = "PropertyEnumValue", .mutable_payload = false},
    {.name = "drop_down_changed", .payload = "bool", .mutable_payload = false},
}};

} // namespace

void FlagsValueEditor::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Panel::append_interactions(interactions);
    interactions.insert(interactions.end(), flags_value_editor_interactions.begin(), flags_value_editor_interactions.end());
}

namespace {

// The form properties (stage FD6.3), over descriptor and value: hand table
// entries (flags_value_editor.json extra_entries). None raises a change
// event of its own; value_changed reports user commits only.
constexpr PropertySpec flags_value_editor_enumeration_name_spec{
    .name = "enumeration_name",
    .kind = BindingValueKind::text,
    .category = "Data",
    .description = "The flags enumeration's name, which the value carries.",
    .default_value = PropertyDefault::text(""),
    .effects = Dirty::semantics,
    .bindable = false,
};

// flags_value_editor_flag_names's default, which has no literal form.
BindingValue flags_value_editor_flag_names_default() {
    BindingValue value = text_collection({});
    return value;
}

constexpr PropertySpec flags_value_editor_flag_names_spec{
    .name = "flag_names",
    .kind = BindingValueKind::collection,
    .category = "Data",
    .description = "The flags' names in order, each the next bit: 1, 2, 4 and so on.",
    .default_value = PropertyDefault::made(&flags_value_editor_flag_names_default),
    .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
    .bindable = false,
    .serialization_visibility = PropertySerializationVisibility::content,
};

constexpr PropertySpec flags_value_editor_none_name_spec{
    .name = "none_name",
    .kind = BindingValueKind::text,
    .category = "Data",
    .description = "The name of the value with no flag set; empty when it has none.",
    .default_value = PropertyDefault::text(""),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
};

// flags_value_editor_checked_flags's default, which has no literal form.
BindingValue flags_value_editor_checked_flags_default() {
    BindingValue value = text_collection({});
    return value;
}

constexpr PropertySpec flags_value_editor_checked_flags_spec{
    .name = "checked_flags",
    .kind = BindingValueKind::collection,
    .category = "Data",
    .description = "The names of the flags the value sets, among flag_names.",
    .default_value = PropertyDefault::made(&flags_value_editor_checked_flags_default),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
    .serialization_visibility = PropertySerializationVisibility::content,
};

} // namespace

// property_codemod begin FlagsValueEditor (tools/property_families/flags_value_editor.json; generated, do not edit)

const std::array<PropertyEntry, FlagsValueEditor::flags_value_editor_property_count>& FlagsValueEditor::flags_value_editor_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 4U> own{{
        {"enumeration_name", &describe_property<flags_value_editor_enumeration_name_spec>,
         &read_member_entry<FlagsValueEditor, decltype(&FlagsValueEditor::enumeration_name_property), &FlagsValueEditor::enumeration_name_property>,
         &write_member_entry<FlagsValueEditor, decltype(&FlagsValueEditor::set_enumeration_name_property), &FlagsValueEditor::set_enumeration_name_property>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"flag_names", &describe_property<flags_value_editor_flag_names_spec>,
         &read_member_entry<FlagsValueEditor, decltype(&FlagsValueEditor::flag_names_property), &FlagsValueEditor::flag_names_property>,
         &write_member_entry<FlagsValueEditor, decltype(&FlagsValueEditor::set_flag_names_property), &FlagsValueEditor::set_flag_names_property>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"none_name", &describe_property<flags_value_editor_none_name_spec>,
         &read_member_entry<FlagsValueEditor, decltype(&FlagsValueEditor::none_name_property), &FlagsValueEditor::none_name_property>,
         &write_member_entry<FlagsValueEditor, decltype(&FlagsValueEditor::set_none_name_property), &FlagsValueEditor::set_none_name_property>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"checked_flags", &describe_property<flags_value_editor_checked_flags_spec>,
         &read_member_entry<FlagsValueEditor, decltype(&FlagsValueEditor::checked_flags_property), &FlagsValueEditor::checked_flags_property>,
         &write_member_entry<FlagsValueEditor, decltype(&FlagsValueEditor::set_checked_flags_property), &FlagsValueEditor::set_checked_flags_property>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "FlagsValueEditor's property table names a property twice");
    static const std::array<PropertyEntry, flags_value_editor_property_count> entries =
        join_property_tables(Panel::panel_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> FlagsValueEditor::property_table() const noexcept {
    const std::array<PropertyEntry, flags_value_editor_property_count>& entries = flags_value_editor_property_entries();
    return std::span<const PropertyEntry>(entries);
}

// property_codemod end FlagsValueEditor

bool FlagsValueEditor::agrees_with_itself() const noexcept {
    const DropDownOpening* const open = presentation_.open_state();
    if (open != nullptr) {
        return (*open).lease.overlay.connected() && (*open).layer && (*open).list;
    }
    if (!presentation_.is_closed()) {
        return true;
    }
    return !lift_.lifted();
}

} // namespace gui_forms
