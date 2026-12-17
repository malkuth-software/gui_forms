#include "../../../core/binding/property_table/local_entries.hpp"
#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/combo_box.hpp"
#include "gui_forms/detail/fail_fast_gate.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "drop_down_layer.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "../input_control_utilities.hpp"
#include "gui_forms/controls/anchored_overlay_layer.hpp"
#include "gui_forms/detail/bound_member_function.hpp"
#include "gui_forms/detail/property_binding_adapters.hpp"
#include "gui_forms/detail/weak_member_callback.hpp"
#include "gui_forms/text.hpp"
#include "../panel_anatomy.hpp"
#include "../../basic/basic_control_rendering.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/binding/property_index/property_index.hpp"
#include "gui_forms/binding/property_type/property_type.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <stxlib/optional.hpp>
#include <array>
#include <algorithm>
#include <optional>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <stdexcept>
#include <utility>

namespace gui_forms {
using namespace input_control_detail;

namespace {

// The ComboBoxStyle and ComboBoxFilter enumerations, numbered as declared.
// Static storage; any thread may read them.
constexpr stx::Array<PropertyEnumChoiceSpec, 2U> combo_box_style_enum_choices{{{"drop_down_list", 0}, {"drop_down", 1}}};
constexpr PropertyEnumerationSpec combo_box_style_enum_spec{"combo_box_style", combo_box_style_enum_choices, false};
constexpr PropertyEnumerationSource combo_box_style_enum = &property_enumeration<combo_box_style_enum_spec>;

constexpr stx::Array<PropertyEnumChoiceSpec, 3U> combo_box_filter_enum_choices{{{"none", 0}, {"prefix", 1}, {"substring", 2}}};
constexpr PropertyEnumerationSpec combo_box_filter_enum_spec{"combo_box_filter", combo_box_filter_enum_choices, false};
constexpr PropertyEnumerationSource combo_box_filter_enum = &property_enumeration<combo_box_filter_enum_spec>;

} // namespace

ComboBox::ComboBox(StableId stable_id) : ListControl(std::move(stable_id)) {
    list_items_source_ = gui_forms::detail::make_library_shared<AutoCompleteStringCollection>();
    set_paint_plane(PaintPlane::control);
    border_style = BorderStyle::sunken;
    focusable = true;
    cursor = stxlib::Optional<CursorKind>::of(CursorKind::hand);
    paint_declared_parts(typeid(ComboBox));
    // Its routine reads its published states (open, closed), its text and
    // the built-in scroll bars, whose hover changes with paint marks.
    follow_framework_states(typeid(ComboBox));
}

BindingValue ComboBox::items_property_value() const {
    std::vector<BindingValue> values;
    values.reserve(items.read().size());
    for (const std::string& item : items.read()) {
        values.emplace_back(item);
    }
    return BindingValue{make_property_collection(
        "String", BindingValueKind::text, std::move(values))};
}

void ComboBox::set_items_property(const BindingValue& value) {
    const PropertyCollectionValue* collection =
        std::get_if<PropertyCollectionValue>(&value);
    if (collection == nullptr || !*collection ||
        (*collection).item_kind() != BindingValueKind::text) {
        throw std::invalid_argument(
            "ComboBox.Items requires a homogeneous text collection");
    }
    std::vector<std::string> items;
    const std::span<const BindingValue> values =
        property_collection_items(*collection);
    items.reserve(values.size());
    for (const BindingValue& item : values) {
        items.push_back(std::get<std::string>(item));
    }
    (*this).items = std::move(items);
}

void ComboBox::reset_items_property() {
    items.clear();
}

bool ComboBox::should_serialize_items_property() const noexcept {
    return !items.read().empty();
}

// The binding form is a SelectionIndex (-1 for none); nothing below -1 has
// one, so the door cannot store it.
BindingValue ComboBox::selected_index_property_value() const {
    const SelectionIndex current = SelectionIndex::from_optional(selected_index_);
    BindingValue value = PropertyValueTraits<SelectionIndex>::to_binding(current);
    return value;
}

void ComboBox::set_selected_index_property(const BindingValue& value) {
    const std::optional<std::int64_t> read = as_type(value, types::int64);
    if (!read) {
        throw std::invalid_argument(
            "ComboBox.SelectedIndex binding requires an integer");
    }
    const stxlib::Optional<SelectionIndex> index = SelectionIndex::from_number(*read);
    const SelectionIndex* const present = index.value();
    if (present == nullptr) {
        throw std::out_of_range(
            "ComboBox.SelectedIndex binding must be -1 or non-negative");
    }
    selected_index = (*present).index();
}

void ComboBox::reset_text_property() {
    if (editor_) {
        text = std::string{};
        return;
    }
    selected_index = stxlib::Optional<std::size_t>::none();
}

namespace {

// Whether the editor holds text, read behind the fail-fast gate: the read
// copies the text, and running out of memory there is a defect.
struct EditorTextPresent final {
    const TextBox* editor;

    bool operator()() const {
        return !(*editor).text.read().empty();
    }
};

} // namespace

bool ComboBox::should_serialize_text_property() const noexcept {
    if (editor_) {
        const EditorTextPresent read{editor_.get()};
        return detail::call_library_failing_fast("combo_box.serialize_text", read);
    }
    return selected_index_.present();
}

ComboBox::~ComboBox() {
    editor_text_.disconnect();
    editor_focus_.disconnect();
}

// A copy: the editor's text view reads the editing engine by value.
std::string ComboBox::read_view(const decltype(text)&) const {
    if (editor_) {
        std::string typed = (*editor_).text.read();
        return typed;
    }
    std::string selected(selected_text());
    return selected;
}

void ComboBox::write_view(const decltype(text)&, std::string incoming) {
    require_mutable();
    if (!validate_utf8(incoming).valid()) {
        throw std::invalid_argument("ComboBox text must be valid UTF-8");
    }
    if (editor_) {
        // The editor raises text_changed, through which the selection
        // follows the text; the list is not filtered by it.
        programmatic_text_ = true;
        (*editor_).text = std::move(incoming);
        programmatic_text_ = false;
        return;
    }
    const std::span<const std::string> listed = unchecked_view(items.read());
    const std::span<const std::string>::iterator found = std::find(listed.begin(), listed.end(), incoming);
    selected_index = found == listed.end()
        ? stxlib::Optional<std::size_t>::none()
        : stxlib::Optional<std::size_t>::of(static_cast<std::size_t>(
              std::distance(listed.begin(), found)));
}

void ComboBox::prepare_write(const decltype(drop_down_style)&, ComboBoxStyle&) {
    require_mutable();
}

// The open list closes first; then the editor follows the new style.
void ComboBox::written(const decltype(drop_down_style)&) {
    close_drop_down();
    if (drop_down_style.read() == ComboBoxStyle::drop_down) {
        create_editor();
    } else {
        remove_editor();
    }
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::hit_test |
               Dirty::semantics);
    on_drop_down_style_changed();
}

void ComboBox::create_editor() {
    const bool had_focus = focused_;
    const std::string prefix(stable_id().value());
    editor_ = make_control<TextBox>(StableId(prefix + ".editor"));
    (*editor_).border_style = BorderStyle::none;
    (*editor_).font = font.read();
    (*editor_).text = std::string(selected_text());
    (*editor_).placeholder_text = placeholder_text.read();
    editor_text_ = (*editor_).text_changed().subscribe(*this,
        Delegate<const std::string&>::bind<ComboBox, &ComboBox::editor_text_changed>(*this));
    editor_focus_ = (*editor_).focus_observed().subscribe(*this,
        Delegate<bool>::bind<ComboBox, &ComboBox::editor_focus_changed>(*this));
    add_child(editor_);
    configure_editor_auto_complete();
    // With an edit field the combo box is a typed-text field: its tooltip
    // shows as the field's hint on focus.
    set_tool_tip_presentation(ToolTipPresentation::field_hint);
    // The editor takes the focus for the field.
    focusable = false;
    Window* const host = window();
    if (had_focus && host != nullptr) {
        static_cast<void>((*host).request_focus(editor_));
    }
}

void ComboBox::remove_editor() {
    if (!editor_) {
        return;
    }
    const bool had_focus = focused_;
    editor_text_.disconnect();
    editor_focus_.disconnect();
    (*editor_).close_auto_complete();
    static_cast<void>(remove_child((*editor_).runtime_id()));
    editor_.reset();
    focused_ = false;
    focusable = true;
    set_tool_tip_presentation(ToolTipPresentation::bubble);
    Window* const host = window();
    if (had_focus && host != nullptr) {
        static_cast<void>((*host).request_focus(shared_from_this()));
    }
}

void ComboBox::configure_editor_auto_complete() {
    if (!editor_) {
        return;
    }
    TextBox& editor = *editor_;
    // The items reach the editor as a collection of their own, rebuilt with
    // them, so the editor's source is always custom_source or a host's.
    const bool list_items = auto_complete_source.read() == AutoCompleteSource::list_items;
    editor.auto_complete_custom_source = list_items ? list_items_source_ : auto_complete_custom_source.read();
    editor.auto_complete_source = list_items ? AutoCompleteSource::custom_source : auto_complete_source.read();
    // A filtered list shows the matches itself; two lists would compete
    // for the same keys.
    const bool filtering = drop_down_filter.read() != ComboBoxFilter::none;
    editor.auto_complete_mode = filtering ? AutoCompleteMode::none : auto_complete_mode.read();
    editor.set_auto_complete_anchor(shared_from_this());
}

void ComboBox::prepare_write(const decltype(drop_down_filter)&, ComboBoxFilter&) {
    require_mutable();
}

void ComboBox::written(const decltype(drop_down_filter)&) {
    close_drop_down();
    configure_editor_auto_complete();
}

void ComboBox::compute_rows(std::string_view pattern) {
    rows_.clear();
    row_matches_.clear();
    filter_pattern_ = std::string(pattern);
    const bool filtering = editor_ && drop_down_filter.read() != ComboBoxFilter::none && !pattern.empty();
    rows_.reserve(items.read().size());
    if (!filtering) {
        for (std::size_t index = 0U; index < items.read().size(); ++index) {
            rows_.push_back(index);
        }
        return;
    }
    const TextMatchMode mode = drop_down_filter.read() == ComboBoxFilter::prefix
        ? TextMatchMode::prefix : TextMatchMode::substring;
    row_matches_.reserve(items.read().size());
    for (std::size_t index = 0U; index < items.read().size(); ++index) {
        const stxlib::Optional<std::size_t> match = find_text_match(items[index], pattern, mode, false);
        const std::size_t* const found = match.value();
        if (found == nullptr) {
            continue;
        }
        rows_.push_back(index);
        row_matches_.push_back(TextMatchRange{.offset = *found, .length = pattern.size()});
    }
}

stxlib::Optional<std::size_t> ComboBox::row_of_item(stxlib::Optional<std::size_t> item) const noexcept {
    if (item.absent()) {
        return stxlib::Optional<std::size_t>::none();
    }
    for (std::size_t row = 0U; row < rows_.size(); ++row) {
        if (rows_[row] == *item.value()) {
            return stxlib::Optional<std::size_t>::of(row);
        }
    }
    return stxlib::Optional<std::size_t>::none();
}

double ComboBox::drop_down_height(std::size_t rows) const {
    const Size client = (*window()).client_size();
    const std::size_t shown = std::min(maximum_drop_down_items.read(), rows);
    const double height = std::min(std::max(0.0, client.height - 8.0),
        static_cast<double>(shown) * 26.0 * effective_text_scale() + 4.0);
    return height;
}

void ComboBox::show_rows() {
    DropDownOpening* const shown = drop_down();
    if (shown == nullptr || !(*shown).list) {
        return;
    }
    const std::shared_ptr<Panel> shown_layer = (*shown).layer;
    DropDownList& list = static_cast<DropDownList&>(*(*shown).list);
    std::vector<std::string> texts;
    texts.reserve(rows_.size());
    for (const std::size_t item : rows_) {
        texts.push_back(items[item]);
    }
    synchronizing_list_ = true;
    list.items = std::move(texts);
    if (!row_matches_.empty()) {
        // Filtered rows keep their items' identities.
        const std::string prefix = std::string(list.stable_id().value()) + ".item.";
        std::vector<std::string> identities;
        identities.reserve(rows_.size());
        for (const std::size_t item : rows_) {
            identities.push_back(prefix + std::to_string(item));
        }
        list.set_item_stable_ids(std::move(identities));
    }
    list.set_matches(row_matches_);
    const stxlib::Optional<std::size_t> row = row_of_item(selected_index_);
    if (row.present()) {
        list.select_index(*row.value());
    } else {
        list.clear_selection();
    }
    synchronizing_list_ = false;
    list.synchronize_scroll();
    if (editor_ && shown_layer && window() != nullptr) {
        AnchoredOverlayLayer& layer = static_cast<AnchoredOverlayLayer&>(*shown_layer);
        AnchoredOverlayPlacement placement = layer.placement.read();
        placement.preferred_size.height = drop_down_height(rows_.size());
        layer.placement = placement;
        if (lift_.lifted()) {
            const Rect combo = absolute_bounds();
            const stxlib::Optional<Rect> face =
                drop_down_popup_face(*window(), combo, placement.preferred_size, combo.x);
            if (face.present()) {
                static_cast<void>(lift_.move((*face.value())));
            }
        }
    }
}

void ComboBox::refresh_open_rows(std::string_view pattern) {
    if (drop_down() == nullptr) {
        return;
    }
    compute_rows(pattern);
    if (rows_.empty()) {
        close_drop_down();
        return;
    }
    show_rows();
}

bool ComboBox::step_row(std::uint32_t key) {
    if (rows_.empty()) {
        return false;
    }
    const stxlib::Optional<std::size_t> row = row_of_item(selected_index_);
    if (key != PhysicalKey::down && key != PhysicalKey::up) {
        return false;
    }
    // From no selected row either key goes to the first row; otherwise one
    // row on, stopping at the ends.
    std::size_t next = 0U;
    if (row.present() && key == PhysicalKey::down) {
        next = std::min(*row.value() + 1U, rows_.size() - 1U);
    }
    if (row.present() && key == PhysicalKey::up && *row.value() > 0U) {
        next = *row.value() - 1U;
    }
    selected_index = stxlib::Optional<std::size_t>::of(rows_[next]);
    return true;
}

void ComboBox::rebuild_list_items_source() {
    AutoCompleteStringCollection& source = *list_items_source_;
    source.clear();
    std::vector<std::string> copy(items.read().begin(), items.read().end());
    source.add_range(std::move(copy));
}

void ComboBox::prepare_write(const decltype(auto_complete_mode)&, AutoCompleteMode&) {
    require_mutable();
}

void ComboBox::written(const decltype(auto_complete_mode)&) {
    configure_editor_auto_complete();
}

void ComboBox::prepare_write(const decltype(auto_complete_source)&, AutoCompleteSource&) {
    require_mutable();
}

void ComboBox::written(const decltype(auto_complete_source)&) {
    configure_editor_auto_complete();
}

void ComboBox::prepare_write(const decltype(auto_complete_custom_source)&,
                             std::shared_ptr<AutoCompleteStringCollection>& incoming) {
    require_mutable();
    if (!incoming) {
        throw std::invalid_argument("ComboBox auto-complete custom source may not be null");
    }
}

void ComboBox::written(const decltype(auto_complete_custom_source)&) {
    configure_editor_auto_complete();
}

void ComboBox::editor_text_changed(const std::string& typed_text) {
    on_text_changed();
    if (!is_alive() || synchronizing_text_) {
        return;
    }
    match_editor_text();
    if (!is_alive() || programmatic_text_ || drop_down_filter.read() == ComboBoxFilter::none) {
        return;
    }
    // Typing searches: the list opens on the matching items, narrows and
    // widens with the text, and closes when nothing matches.
    if (presentation_.is_open()) {
        refresh_open_rows(typed_text);
    } else {
        open_drop_down(typed_text);
    }
}

void ComboBox::editor_focus_changed(bool focused) {
    focused_ = focused;
    // The drop_down style's list holds no focus: it closes with the field's.
    if (!focused && presentation_.is_open()) {
        close_drop_down();
    }
    invalidate(Dirty::paint | Dirty::semantics);
}

void ComboBox::match_editor_text() {
    if (!editor_) {
        return;
    }
    const std::string typed = (*editor_).text.read();
    stxlib::Optional<std::size_t> found{};
    for (std::size_t index = 0U; index < items.read().size(); ++index) {
        // Equal ignoring ASCII case: as long as the text, and a prefix match.
        const bool same_length = items[index].size() == typed.size();
        if (same_length && find_text_match(items[index], typed, TextMatchMode::prefix, false).present()) {
            found.set(index);
            break;
        }
    }
    if (selected_index_ == found) {
        return;
    }
    selected_index_ = found;
    static_cast<void>(record_selected_index(selected_index_));
    DropDownOpening* const shown = drop_down();
    if (shown != nullptr && (*shown).list) {
        // Moving the list's row must not show the item's text over the
        // text the user is typing.
        const std::shared_ptr<ListBox> list = (*shown).list;
        synchronizing_list_ = true;
        const stxlib::Optional<std::size_t> row = row_of_item(found);
        if (row.present()) {
            (*list).select_index(*row.value());
        } else {
            (*list).clear_selection();
        }
        synchronizing_list_ = false;
    }
    invalidate(Dirty::paint | Dirty::semantics);
    on_selected_index_changed();
}

void ComboBox::overlay_selection_changed(const ListSelectionChange& change) {
    if (synchronizing_list_ || change.active_index.absent() || *change.active_index.value() >= rows_.size()) {
        return;
    }
    selected_index = stxlib::Optional<std::size_t>::of(rows_[*change.active_index.value()]);
}

void ComboBox::on_anchored_dismissal(OverlayDismissReason) {
    close_drop_down();
}

bool ComboBox::step_selection(std::uint32_t key) {
    if (items.read().empty()) {
        return false;
    }
    std::size_t next = selected_index_.value_or(0U);
    if (key == PhysicalKey::up) {
        next = next == 0U ? 0U : next - 1U;
    } else if (key == PhysicalKey::down) {
        next = std::min(next + 1U, items.read().size() - 1U);
    } else if (key == PhysicalKey::home) {
        next = 0U;
    } else if (key == PhysicalKey::end) {
        next = items.read().size() - 1U;
    } else {
        return false;
    }
    selected_index = stxlib::Optional<std::size_t>::of(next);
    return true;
}

void ComboBox::prepare_edit(const decltype(items)&, const CollectionEdit& edit, std::span<std::string> incoming) {
    require_mutable();
    for (const std::string& item : incoming) {
        if (!validate_utf8(item).valid()) {
            throw std::invalid_argument("ComboBox items must be valid UTF-8");
        }
    }
    edit_selection_.reset();
    if (selected_index_.present()) {
        edit_selection_ = edit.remap(*selected_index_.value());
    }
    edit_former_text_.assign(selected_text());
}

// The items are stored. Rebuilding the auto-complete source copies them:
// should that allocation fail, the items stay stored and the source is left
// empty. The change events run last, each after a liveness check.
void ComboBox::written(const decltype(items)&, const CollectionEdit&) {
    rebuild_list_items_source();
    if (editor_) {
        // The selection follows the editor's text; an open list keeps its
        // filter. The pattern is a copy: compute_rows replaces
        // filter_pattern_.
        const std::string pattern = filter_pattern_;
        refresh_open_rows(pattern);
        if (!is_alive()) {
            return;
        }
        match_editor_text();
        if (!is_alive()) {
            return;
        }
        invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
        publish_change(items_changed_);
        return;
    }
    const bool selection_moved = edit_selection_ != selected_index_;
    selected_index_ = edit_selection_;
    static_cast<void>(record_selected_index(selected_index_));
    const bool text_changed = selected_text() != edit_former_text_;
    refresh_open_rows({});
    if (!is_alive()) {
        return;
    }
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    if (selection_moved) {
        on_selected_index_changed();
        if (!is_alive()) {
            return;
        }
    }
    if (text_changed) {
        on_text_changed();
        if (!is_alive()) {
            return;
        }
    }
    publish_change(items_changed_);
}

stxlib::Optional<std::size_t> ComboBox::read_view(const decltype(selected_index)&) const {
    return selected_index_;
}

// The editor shows a chosen item even when it is already selected (the
// text may have been edited since); the selection is set here rather than
// matched from the text.
void ComboBox::write_view(const decltype(selected_index)&, stxlib::Optional<std::size_t> incoming) {
    require_mutable();
    if (incoming.present() && *incoming.value() >= items.read().size()) {
        throw std::out_of_range("ComboBox selection index is outside the collection");
    }
    if (editor_ && incoming.present()) {
        synchronizing_text_ = true;
        (*editor_).text = items[*incoming.value()];
        synchronizing_text_ = false;
        if (!is_alive()) {
            return;
        }
    }
    if (selected_index_ == incoming) {
        return;
    }
    selected_index_ = incoming;
    static_cast<void>(record_selected_index(selected_index_));
    DropDownOpening* const shown = drop_down();
    if (shown != nullptr && (*shown).list) {
        const std::shared_ptr<ListBox> list = (*shown).list;
        synchronizing_list_ = true;
        const stxlib::Optional<std::size_t> row = row_of_item(incoming);
        if (row.present()) {
            (*list).select_index(*row.value());
        } else {
            (*list).clear_selection();
        }
        synchronizing_list_ = false;
    }
    invalidate(Dirty::paint | Dirty::semantics);
    on_selected_index_changed();
    if (editor_ || !is_alive()) {
        return;
    }
    on_text_changed();
}

std::string_view ComboBox::selected_text() const noexcept {
    if (!selected_index_.present()) {
        return std::string_view{};
    }
    // The selection is always an item's index (the selection follows every
    // edit of the list), so the borrowed read's checked index holds; the
    // collection's own operator[] would throw std::out_of_range instead.
    const std::string_view text(items.read()[*selected_index_.value()]);
    return text;
}

void ComboBox::prepare_write(const decltype(placeholder_text)&, std::string& incoming) {
    require_mutable();
    if (!validate_utf8(incoming).valid()) {
        throw std::invalid_argument("ComboBox placeholder must be valid UTF-8");
    }
}

// The edit field shows the placeholder itself, so it wins over the combo
// box's field hint there too.
void ComboBox::written(const decltype(placeholder_text)&) {
    if (editor_) {
        (*editor_).placeholder_text = placeholder_text.read();
    }
    // The natural width counts the placeholder.
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

void ComboBox::prepare_write(const decltype(maximum_drop_down_items)&, std::size_t& incoming) {
    require_mutable();
    if (incoming == 0U || incoming > 64U) {
        throw std::invalid_argument("ComboBox drop-down row count must be between 1 and 64");
    }
}

// An open list reopens at the new height on the same filter.
void ComboBox::written(const decltype(maximum_drop_down_items)&) {
    if (presentation_.is_open()) {
        const std::string pattern = filter_pattern_;
        close_drop_down();
        open_drop_down(pattern);
    }
    invalidate(Dirty::semantics);
}

void ComboBox::prepare_write(const decltype(font)&, FontSpec& incoming) {
    require_mutable();
    if (!valid_font_spec(incoming)) {
        throw std::invalid_argument("ComboBox font specification is invalid");
    }
    set_font_from_code(true);
}

void ComboBox::written(const decltype(font)&) {
    if (editor_) {
        (*editor_).font = font.read();
    }
    DropDownOpening* const shown = drop_down();
    if (shown != nullptr && (*shown).list) {
        (*(*shown).list).font = font.read();
    }
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    on_font_changed();
}

bool ComboBox::read_view(const decltype(dropped_down)&) const {
    // Opening counts: a handler the open's focus move runs sees it shown,
    // and its close is served.
    return presentation_.is_shown();
}

// Opened by the button, a key or the program, the list shows every item.
void ComboBox::write_view(const decltype(dropped_down)&, bool incoming) {
    require_mutable();
    if (incoming == presentation_.is_shown()) {
        return;
    }
    if (incoming) {
        open_drop_down({});
    } else {
        close_drop_down();
    }
}

void ComboBox::open_drop_down(std::string_view pattern) {
    // Opening, open or closing: the one presentation there is serves.
    if (!presentation_.is_closed() || !attached() || window() == nullptr || items.read().empty()) {
        return;
    }
    compute_rows(pattern);
    if (rows_.empty()) {
        return;
    }
    const Control::Ptr owner = (*window()).root();
    if (!owner) {
        return;
    }
    const Rect combo = absolute_bounds();
    const Size client = (*window()).client_size();
    const double overlay_height = drop_down_height(rows_.size());
    const double requested_width = drop_down_width.read() > 0.0
        ? drop_down_width.read() : combo.width;
    const double overlay_width = std::min(requested_width, client.width);
    const double overlay_x = std::clamp(combo.x, 0.0,
        std::max(0.0, client.width - overlay_width));
    const double overlay_y = combo.y + combo.height + overlay_height <= client.height
        ? combo.y + combo.height : std::max(0.0, combo.y - overlay_height);

    if (editor_) {
        open_field_list(requested_width, overlay_height);
        return;
    }
    const std::string prefix(stable_id().value());
    const std::weak_ptr<ComboBox> weak =
        std::static_pointer_cast<ComboBox>(shared_from_this());
    std::shared_ptr<gui_forms::DropDownLayer> layer = make_control<DropDownLayer>(StableId(prefix + ".overlay.layer"));
    (*layer).set_requested_bounds({0.0, 0.0, client.width, client.height});
    std::shared_ptr<gui_forms::ListBox> list = make_control<DropDownList>(StableId(prefix + ".overlay.list"));
    (*list).set_paint_plane(PaintPlane::overlay);
    (*list).items = std::vector<std::string>(items.read().begin(), items.read().end());
    (*list).font = font.read();
    (*list).set_requested_bounds(
        {overlay_x, overlay_y, overlay_width, overlay_height});
    if (selected_index_.present()) {
        (*list).select_index(*selected_index_.value());
    }
    DropDownOpening opening{};
    opening.lease.overlay = (*window()).open_overlay(shared_from_this(), layer, OverlayOptions{.transient = true});
    // In a Popup the list may reach past the owner onto the desktop; the
    // layer stays in the owner, takes outside clicks and holds the focus
    // scope while the Popup has the keys.
    const stxlib::Optional<Rect> face =
        drop_down_popup_face(*window(), combo, Size{requested_width, overlay_height}, combo.x);
    const bool lifted =
        face.present() && lift_list(list, (*face.value()), PopupLiftInput::forwarded, opening.popup_closed);
    if (lifted) {
        (*layer).focusable = true;
    } else {
        (*layer).add_child(list);
    }

    opening.layer = layer;
    opening.list = list;
    opening.selection = (*list).selection_changed().subscribe(
        *this, detail::WeakMemberCallback<
            void (ComboBox::*)(const ListSelectionChange&)>(
                weak, &ComboBox::overlay_selection_changed));
    opening.activation = (*list).item_activated().subscribe(
        *this, detail::WeakMemberCallback<
            void (ComboBox::*)(std::size_t)>(
                weak, &ComboBox::commit_overlay_selection));
    opening.dismissal = (*layer).dismissed().subscribe(
        *this, detail::WeakMemberCallback<void (ComboBox::*)()>(
            weak, &ComboBox::close_drop_down));
    if (Event<>* closed = opening.lease.overlay.closed_event()) {
        opening.lease.overlay_closed = (*closed).subscribe(
            *this, detail::WeakMemberCallback<void (ComboBox::*)()>(
                weak, &ComboBox::on_overlay_revoked));
    }
    presentation_ = OverlayPresentation<DropDownOpening>::opening(std::move(opening));
    const Control::Ptr preferred_focus = lifted ? Control::Ptr(layer) : Control::Ptr(list);
    // Beginning the scope moves the focus and runs the field's lost-focus
    // and validation handlers; one may close the list, and then the scope
    // begun here is ended here and nothing is published. `lifetime` keeps
    // the control across them.
    const Control::Ptr lifetime = shared_from_this();
    // A refused scope (state hunt, scanner list A: a containing scope, the
    // nesting limit) closes the list again before the refusal leaves; a
    // list closed while opening publishes nothing.
    FocusScopeId started{};
    try {
        started = (*window()).begin_focus_scope(layer, preferred_focus);
    } catch (...) {
        close_drop_down();
        throw;
    }
    if (!is_alive() || !presentation_.settle_open()) {
        if (started && window() != nullptr) {
            static_cast<void>((*window()).end_focus_scope(started));
        }
        return;
    }
    (*presentation_.open_state()).lease.scope = started;
    invalidate(Dirty::semantics);
    invalidate_states();
    publish_change(drop_down_changed_, true);
}

// The drop_down style: the list opens under the field without a focus
// scope, so typing goes on in the editor, which drives the list through
// on_key_preview. The anchored layer passes presses on the field through to
// it. The rows are already computed.
void ComboBox::open_field_list(double width, double height) {
    const std::string prefix(stable_id().value());
    const std::weak_ptr<ComboBox> weak =
        std::static_pointer_cast<ComboBox>(shared_from_this());
    (*editor_).close_auto_complete();
    AnchoredOverlayPlacement placement{};
    placement.preferred_size = Size{width, height};
    std::shared_ptr<AnchoredOverlayLayer> anchored =
        make_control<AnchoredOverlayLayer>(StableId(prefix + ".overlay.layer"), shared_from_this(), placement);
    std::shared_ptr<gui_forms::ListBox> field_list = make_control<DropDownList>(StableId(prefix + ".overlay.list"));
    (*field_list).focusable = false;
    (*field_list).set_paint_plane(PaintPlane::overlay);
    (*field_list).font = font.read();
    DropDownOpening opening{};
    opening.lease.overlay = (*window()).open_overlay(shared_from_this(), anchored, OverlayOptions{.transient = true});
    // The editor keeps the keys and drives the list wherever it shows.
    const Rect combo = absolute_bounds();
    const stxlib::Optional<Rect> face = drop_down_popup_face(*window(), combo, Size{width, height}, combo.x);
    const bool lifted =
        face.present() && lift_list(field_list, (*face.value()), PopupLiftInput::kept_by_owner, opening.popup_closed);
    if (!lifted) {
        (*anchored).set_content(field_list);
    }
    opening.layer = anchored;
    opening.list = field_list;
    // No focus scope: the list is open as soon as it is shown.
    presentation_ = OverlayPresentation<DropDownOpening>::open(std::move(opening));
    show_rows();
    DropDownOpening* const shown = presentation_.open_state();
    if (shown == nullptr) {
        return;
    }
    (*shown).selection = (*field_list).selection_changed().subscribe(
        *this, detail::WeakMemberCallback<
            void (ComboBox::*)(const ListSelectionChange&)>(
                weak, &ComboBox::overlay_selection_changed));
    (*shown).activation = (*field_list).item_activated().subscribe(
        *this, detail::WeakMemberCallback<
            void (ComboBox::*)(std::size_t)>(
                weak, &ComboBox::commit_overlay_selection));
    (*shown).dismissal = (*anchored).dismiss_requested().subscribe(
        *this, detail::WeakMemberCallback<void (ComboBox::*)(OverlayDismissReason)>(
            weak, &ComboBox::on_anchored_dismissal));
    if (Event<>* closed = (*shown).lease.overlay.closed_event()) {
        (*shown).lease.overlay_closed = (*closed).subscribe(
            *this, detail::WeakMemberCallback<void (ComboBox::*)()>(
                weak, &ComboBox::on_overlay_revoked));
    }
    invalidate(Dirty::paint | Dirty::semantics);
    publish_change(drop_down_changed_, true);
}

bool ComboBox::lift_list(const std::shared_ptr<ListBox>& list, const Rect face, const PopupLiftInput input,
                         SubscriptionToken& popup_closed) {
    if (window() == nullptr) {
        return false;
    }
    if (!lift_.lift(*window(), list, face, input)) {
        return false;
    }
    const std::weak_ptr<ComboBox> weak = std::static_pointer_cast<ComboBox>(shared_from_this());
    popup_closed = (*window()).popup_window_closed().subscribe(
        *this, detail::WeakMemberCallback<void (ComboBox::*)(std::size_t)>(
            weak, &ComboBox::on_popup_window_closed));
    return true;
}

// The Popup's closing subscription is the presentation's, ended with it.
void ComboBox::release_lift() noexcept {
    lift_.release();
}

void ComboBox::on_popup_window_closed(const std::size_t slot) {
    if (slot != Window::picker_popup_window_slot || !lift_.lifted()) {
        return;
    }
    close_drop_down();
}

void ComboBox::clear_rows() noexcept {
    rows_.clear();
    row_matches_.clear();
    filter_pattern_.clear();
}

void ComboBox::close_drop_down() {
    // Opening or open becomes closing: a handler the steps run can neither
    // close nor open the list again until it is closed.
    const bool changed = presentation_.is_open();
    if (!presentation_.begin_closing()) {
        return;
    }
    DropDownOpening& closing = *presentation_.closing_state();
    closing.selection.disconnect();
    closing.activation.disconnect();
    closing.dismissal.disconnect();
    closing.popup_closed.disconnect();
    release_lift();
    // A refused end must not leave the list closing for good: the window
    // ends the scope with the overlay.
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
    clear_rows();
    invalidate(Dirty::semantics);
    invalidate_states();
    if (changed) {
        publish_change(drop_down_changed_, false);
    }
}

void ComboBox::on_overlay_revoked() {
    const bool changed = presentation_.is_open();
    if (!presentation_.begin_closing()) {
        return;
    }
    DropDownOpening& closing = *presentation_.closing_state();
    closing.selection.disconnect();
    closing.activation.disconnect();
    closing.dismissal.disconnect();
    closing.lease.overlay_closed.disconnect();
    closing.popup_closed.disconnect();
    release_lift();
    if (window() != nullptr && closing.lease.scope) {
        try {
            static_cast<void>((*window()).end_focus_scope(closing.lease.scope,
                                                         FocusScopeCloseReason::owner_unavailable));
        } catch (...) {
        }
    }
    closing.lease.scope = {};
    presentation_.finish_closing();
    clear_rows();
    invalidate(Dirty::semantics);
    invalidate_states();
    if (changed) {
        publish_change(drop_down_changed_, false);
    }
}

void ComboBox::commit_overlay_selection(std::size_t row) {
    if (row >= rows_.size()) {
        return;
    }
    selected_index = stxlib::Optional<std::size_t>::of(rows_[row]);
    close_drop_down();
}

// The well, the drop-down button, its divider and arrow, and the focus ring
// are parts the theme's engine draws, in the control's anatomy states (hot
// under the pointer, open while the list is down). A background or style
// override supplies the well's ground, and a style override the text and
// the arrow's ink, as authored colours (T4-1); otherwise the selected text
// is left to the control colours, so the combo box's fore colour, else its
// parent's, inks it as a TextBox's (WinForms' ForeColor), and with neither
// the theme's editor text stands. The placeholder keeps the theme's muted
// text, and a disabled combo box the theme's disabled text. The ring shows while the field has focus or
// its list is open.
void ComboBox::on_paint(Painter& painter, Rect) {
    const ComboBox::Parts declared = parts();
    const AnatomyStateSet states = anatomy_states();
    stxlib::Optional<Color> ground{};
    stxlib::Optional<Color> ink{};
    if (has_background_override() || has_style_override()) {
        ground.set(background());
    }
    if (has_style_override()) {
        ink.set(style().text);
    }
    PartPaint well;
    well.family = ControlVisualRole::editor;
    well.role = PartRole::well;
    well.bounds = declared.well.bounds;
    well.states = declared.well.drawn_state_set();
    well.authored_background = ground;
    well.key.set(PartKey{"well", {}, {}});
    paint_part(painter, *this, well);
    // Laid out left to right; a combo box that resolves right to left
    // mirrors every part, putting the button at the left (Windows Forms):
    // the declaration places them.
    PartPaint drop_down;
    drop_down.family = ControlVisualRole::choice;
    drop_down.role = PartRole::actuator;
    drop_down.bounds = declared.drop_down.bounds;
    drop_down.states = declared.drop_down.drawn_state_set();
    drop_down.key.set(PartKey{"drop_down", {}, {}});
    paint_part(painter, *this, drop_down);
    PartPaint divider;
    divider.family = ControlVisualRole::choice;
    divider.role = PartRole::divider;
    divider.bounds = declared.divider.bounds;
    divider.states = declared.divider.drawn_state_set();
    divider.key.set(PartKey{"divider", {}, {}});
    paint_part(painter, *this, divider);
    // The 7 x 4 arrow, which flips and moves when the list is open, drawn
    // in its 8-unit square.
    PartPaint disclosure;
    disclosure.family = ControlVisualRole::choice;
    disclosure.role = PartRole::disclosure;
    disclosure.mark = presentation_.is_open() ? PartMark::arrow_up : PartMark::arrow_down;
    disclosure.bounds = declared.disclosure.drawn_bounds();
    disclosure.states = declared.disclosure.drawn_state_set();
    disclosure.authored_foreground = ink;
    disclosure.key.set(PartKey{"disclosure", {}, {}});
    paint_part(painter, *this, disclosure);
    // The drop_down style's editor shows its own text; otherwise the field
    // shows the selected item, or the placeholder without one.
    std::string_view field_text{};
    if (!editor_) {
        field_text = selected_index_.present() ? selected_text() : std::string_view(placeholder_text.read());
    }
    const ControlVisualContext context = part_visual_context(*this, states);
    const ControlVisualRecipe& editor_recipe = product::floor_recipe(*this, ControlVisualRole::editor, context);
    stxlib::Optional<Color> text_ink{};
    if (selected_index_.absent()) {
        text_ink.set(editor_recipe.muted_text);
    } else if (ink.present() && effectively_enabled()) {
        text_ink = ink;
    }
    // The content part centres its line box on its bounds, so the drawn
    // bounds are that box on the field's baseline, ending left of the
    // button.
    const FontSpec field_font = text_font(font.read());
    PartPaint content;
    content.family = ControlVisualRole::editor;
    content.role = PartRole::content;
    content.states = declared.content.drawn_state_set();
    content.text = lend_paint_text(field_text);
    content.font = field_font;
    content.bounds = declared.content.drawn_bounds();
    content.authored_foreground = text_ink;
    content.key.set(PartKey{"content", {}, {}});
    paint_part(painter, *this, content);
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

namespace {

// The natural field's parts: the drop-down button, the text's insets (it
// starts 7 in and stops 3 short of the button), the line's vertical insets,
// and the characters an empty box is wide.
constexpr double natural_button_width = 24.0;
constexpr double natural_text_insets = 10.0;
constexpr double natural_vertical_insets = 8.0;
constexpr double empty_field_columns = 20.0;

} // namespace

Size ComboBox::measure_intrinsic(const LayoutConstraint& constraint) {
    const FontSpec field_font = text_font(font.read());
    const FieldTextMetrics metrics = field_text_metrics(*this, field_font);
    const std::span<const std::string> shown = unchecked_view(items.read());
    double text_width = widest_text_width(*this, shown, field_font);
    text_width = std::max(text_width, measure_text_extent_utf8(placeholder_text.read(), field_font).logical_size.width);
    if (text_width <= 0.0) {
        text_width = empty_field_columns * metrics.character_advance;
    }
    const Size natural{text_width + natural_text_insets + natural_button_width,
                       metrics.line_height + natural_vertical_insets};
    const Size measured = leaf_intrinsic_size(*this, constraint, natural, natural);
    return measured;
}

stxlib::Optional<double> ComboBox::first_baseline(const double width) {
    const double height = measure_for_layout(width_given_query(width)).height;
    return stxlib::Optional<double>::of(field_text_baseline(height, text_font(font.read())));
}

stxlib::Optional<double> ComboBox::last_baseline(const double width) {
    const stxlib::Optional<double> single = first_baseline(width);
    return single;
}

void ComboBox::arrange(Rect final_bounds) {
    if (!editor_) {
        Panel::arrange(final_bounds);
        return;
    }
    arrange_self(final_bounds);
    // The editor fills the field left of the drop-down button, inside the
    // focus ring.
    const double button_width = std::min(24.0, final_bounds.width);
    const Rect field{2.0, 2.0, std::max(0.0, final_bounds.width - button_width - 2.0),
                     std::max(0.0, final_bounds.height - 4.0)};
    // Right of the button when the combo box resolves right to left.
    const Rect frame{0.0, 0.0, final_bounds.width, final_bounds.height};
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    set_child_layout(editor_, mirrored ? horizontally_mirrored(field, frame) : field);
}

void ComboBox::on_mouse_down(MouseEventArgs& arguments) {
    if (eligible_for_input() && arguments.button == PointerButton::primary) {
        Window* const host = window();
        if (editor_ && host != nullptr) {
            static_cast<void>((*host).request_focus(editor_));
        }
        dropped_down = !presentation_.is_open();
        arguments.handled = true;
    }
    Control::on_mouse_down(arguments);
}

void ComboBox::on_mouse_up(MouseEventArgs& arguments) {
    if (eligible_for_input() && arguments.button == PointerButton::primary) {
        arguments.handled = true;
    }
    Control::on_mouse_up(arguments);
}

void ComboBox::on_key_down(KeyEventArgs& arguments) {
    ListControl::on_key_down(arguments);
    if (arguments.handled || !focused_ || !enabled.read()) {
        return;
    }
    if (arguments.physical_key == PhysicalKey::escape && presentation_.is_open()) {
        close_drop_down();
        arguments.handled = true;
        return;
    }
    if (arguments.physical_key == PhysicalKey::f4 ||
        (arguments.physical_key == PhysicalKey::down && includes(arguments.modifiers, Modifier::alt)) ||
        arguments.physical_key == PhysicalKey::space) {
        dropped_down = !presentation_.is_open();
        arguments.handled = true;
        return;
    }
    if (!presentation_.is_open() && step_selection(arguments.physical_key)) {
        arguments.handled = true;
    }
}

void ComboBox::on_key_preview(KeyEvent& event) {
    // The drop_down style: the editor has the focus, and this sees its keys
    // first. Keys the editor's own suggestion list needs are left to it.
    if (!editor_ || !enabled.read() || event.action != KeyAction::down) {
        return;
    }
    const std::uint32_t key = event.physical_key;
    const bool alt = includes(event.modifiers, Modifier::alt);
    if (key == PhysicalKey::f4 || (key == PhysicalKey::down && alt)) {
        // Opening the list closes the editor's suggestions.
        dropped_down = !presentation_.is_open();
        event.handled = true;
        return;
    }
    if ((*editor_).auto_complete_open()) {
        return;
    }
    if (event.modifiers != Modifier::none) {
        return;
    }
    if (key == PhysicalKey::up || key == PhysicalKey::down) {
        // Up and Down choose the previous or next item: of the open list's
        // rows, or of all the items while it is closed.
        if (presentation_.is_open()) {
            static_cast<void>(step_row(key));
        } else {
            static_cast<void>(step_selection(key));
        }
        event.handled = true;
        return;
    }
    if (presentation_.is_open() && (key == PhysicalKey::enter || key == PhysicalKey::escape)) {
        close_drop_down();
        event.handled = true;
    }
}

void ComboBox::on_focus_changed(bool focused) {
    // In the drop_down style the editor's focus is the field's
    // (editor_focus_changed); this control is not focusable then.
    if (editor_) {
        return;
    }
    focused_ = focused;
    invalidate(Dirty::paint | Dirty::semantics);
}

SemanticDescriptor ComboBox::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::combo_box;
    descriptor.name = accessible_name.read();
    descriptor.value = text.read();
    descriptor.description = accessible_description.read().empty()
        ? placeholder_text.read() : accessible_description.read();
    descriptor.placeholder = placeholder_text.read();
    if (presentation_.is_open()) {
        descriptor.states |= SemanticState::expanded;
    }
    descriptor.actions = {SemanticAction::focus,
        presentation_.is_open() ? SemanticAction::collapse : SemanticAction::expand};
    if (editor_) {
        // The editor is part of the field, published through it, as
        // DomainUpDown's is.
        descriptor.actions.push_back(SemanticAction::set_value);
        descriptor.include_descendants = false;
        // The editor's selection and caret, so hosts publish the field's
        // text ranges as a text box's (semantic_node_edits_text); its
        // layout and selection are the editor's (on_semantic_text_layout).
        if (!(*editor_).password_protected()) {
            const TextSelection selection = (*editor_).selection();
            descriptor.text_selection.set(SemanticTextSelection{.anchor = selection.anchor, .caret = selection.caret});
        }
    }
    descriptor.exposed = true;
    return descriptor;
}

SemanticTextResult ComboBox::on_semantic_text_layout(SemanticTextLayout& layout) {
    if (!editor_) {
        return SemanticTextResult::no_text;
    }
    return detail::call_out_last_to(&Control::on_semantic_text_layout, *editor_, layout);
}

SemanticTextResult ComboBox::on_set_semantic_text_selection(SemanticTextSelection selection) {
    if (!editor_) {
        return SemanticTextResult::no_text;
    }
    return detail::call_out_last_to(&Control::on_set_semantic_text_selection, *editor_, selection);
}

bool ComboBox::on_semantic_action(SemanticAction action, std::string_view value) {
    if (action == SemanticAction::expand) {
        dropped_down = true;
        return true;
    }
    if (action == SemanticAction::collapse) {
        dropped_down = false;
        return true;
    }
    if (editor_ && action == SemanticAction::set_value) {
        if (!validate_utf8(value).valid()) {
            return false;
        }
        text = std::string(value);
        return true;
    }
    Window* const host = window();
    if (editor_ && action == SemanticAction::focus && host != nullptr) {
        const bool focused = (*host).request_focus(editor_);
        return focused;
    }
    return Panel::on_semantic_action(action, value);
}

void ComboBox::on_detached_from_window() noexcept {
    // The window is going: the list closes without a scope to end or a
    // change to publish.
    if (presentation_.begin_closing()) {
        DropDownOpening& closing = *presentation_.closing_state();
        closing.selection.disconnect();
        closing.activation.disconnect();
        closing.dismissal.disconnect();
        closing.lease.overlay_closed.disconnect();
        closing.popup_closed.disconnect();
        release_lift();
        closing.lease.scope = {};
        closing.lease.overlay.disconnect();
    }
    presentation_.finish_closing();
    focused_ = false;
    clear_rows();
}

namespace {

constexpr stx::Array<PartField<ComboBox::Parts>, 7> combo_box_extra_part_fields{{
    {.declaration = {.name = "face", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &ComboBox::Parts::face},
    {.declaration = {.name = "edge", .role = PartRole::edge, .composed_from = {}, .states = {}},
     .member = &ComboBox::Parts::edge},
    {.declaration = {.name = "well", .role = PartRole::well, .composed_from = {}, .states = {}},
     .member = &ComboBox::Parts::well},
    {.declaration = {.name = "content", .role = PartRole::content, .composed_from = {}, .states = {}},
     .member = &ComboBox::Parts::content},
    {.declaration = {.name = "divider", .role = PartRole::divider, .composed_from = {}, .states = {}},
     .member = &ComboBox::Parts::divider},
    {.declaration = {.name = "drop_down", .role = PartRole::actuator, .composed_from = "button", .states = {}},
     .member = &ComboBox::Parts::drop_down},
    {.declaration = {.name = "disclosure", .role = PartRole::disclosure, .composed_from = {}, .states = {}},
     .member = &ComboBox::Parts::disclosure},
}};

constexpr stx::Array<StateField<ComboBox::States>, 10> combo_box_state_fields{{
    {.state = AnatomyState::normal, .member = &ComboBox::States::normal},
    {.state = AnatomyState::hot, .member = &ComboBox::States::hot},
    {.state = AnatomyState::pressed, .member = &ComboBox::States::pressed},
    {.state = AnatomyState::captured, .member = &ComboBox::States::captured},
    {.state = AnatomyState::enabled, .member = &ComboBox::States::enabled},
    {.state = AnatomyState::disabled, .member = &ComboBox::States::disabled},
    {.state = AnatomyState::focused, .member = &ComboBox::States::focused},
    {.state = AnatomyState::focus_visible, .member = &ComboBox::States::focus_visible},
    {.state = AnatomyState::open, .member = &ComboBox::States::open},
    {.state = AnatomyState::closed, .member = &ComboBox::States::closed},
}};

constexpr stx::Array<PartDeclaration, scrollable_detail::part_count + 7>
    combo_box_parts = joined_declarations(scrollable_detail::parts,
                                         part_declarations(combo_box_extra_part_fields));
constexpr stx::Array<AnatomyState, 10> combo_box_states =
    state_declarations(combo_box_state_fields);

constexpr ControlAnatomy combo_box_anatomy{
    .control_id = "combo_box",
    .parts = combo_box_parts,
    .states = combo_box_states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

const ControlAnatomy& ComboBox::anatomy() const noexcept {
    return combo_box_anatomy;
}

ComboBox::Parts ComboBox::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), scrollable_detail::part_fields, published.parts(),
               record.scrollable);
    read_parts(anatomy(), combo_box_extra_part_fields, published.parts(), record);
    return record;
}

ComboBox::States ComboBox::states() const {
    States record;
    read_states(combo_box_state_fields, anatomy_states(), record);
    return record;
}

void ComboBox::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Rect bounds = local_bounds();
    const bool themed = !has_background_override() && !has_style_override();
    const Panel::Parts panel = panel_parts();
    Parts record;
    record.scrollable = panel.scrollable;
    if (!themed) {
        record.face = panel.face;
        record.edge = panel.edge;
    }
    record.well = PartGeometry::from_bounds(bounds);
    const double button_width = std::min(24.0, bounds.width);
    const Rect button{std::max(0.0, bounds.width - button_width), 1.0,
                      std::max(0.0, button_width - 1.0),
                      std::max(0.0, bounds.height - 2.0)};
    const Rect content{5.0, 2.0, std::max(0.0, bounds.width - button_width - 8.0),
                       std::max(0.0, bounds.height - 4.0)};
    // The one-unit divider stroked on the button's left edge.
    const Rect divider{bounds.width - button_width - 0.5, 1.0, 1.0,
                       std::max(0.0, bounds.height - 2.0)};
    // The 7 x 4 arrow, which flips and moves when the list is open.
    const double center_x = bounds.width - button_width * 0.5;
    const double center_y = bounds.height * 0.5 + (presentation_.is_open() ? 2.0 : -1.0);
    const double arrow_top = presentation_.is_open() ? std::floor(center_y) - 2.0
                                           : std::floor(center_y) - 1.0;
    const Rect arrow{std::floor(center_x) - 3.0, arrow_top, 7.0, 4.0};
    // Mirrored as on_paint mirrors them.
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    record.content = PartGeometry::from_bounds(mirrored ? horizontally_mirrored(content, bounds) : content);
    record.divider = PartGeometry::from_bounds(mirrored ? horizontally_mirrored(divider, bounds) : divider);
    record.drop_down = PartGeometry::from_bounds(mirrored ? horizontally_mirrored(button, bounds) : button);
    record.disclosure = PartGeometry::from_bounds(mirrored ? horizontally_mirrored(arrow, bounds) : arrow);
    // Where and in which states on_paint draws them: every part in the
    // control's states, the focus ring focus visible; the arrow in its
    // 8-unit square (the mark draws half its side in rows, so the square is
    // placed to put the rows on the published arrow); the field's text in
    // its line box on the field's baseline, ending left of the button.
    const double square_top = presentation_.is_open() ? std::floor(center_y) - 3.0 : std::floor(center_y) - 4.0;
    const Rect square{std::floor(center_x) - 4.0, square_top, 8.0, 8.0};
    record.disclosure.drawn.set(mirrored ? horizontally_mirrored(square, bounds) : square);
    std::string_view field_text{};
    if (!editor_) {
        field_text = selected_index_.present() ? selected_text() : std::string_view(placeholder_text.read());
    }
    const FontSpec field_font = text_font(font.read());
    const Size measured = resolve_text_layout_utf8(field_text, field_font).logical_size;
    const double box_height = std::max(measured.height, field_font.size * 1.2);
    const double box_ascent = std::max(field_font.size, box_height * 0.82);
    const double baseline = std::max(field_font.size, (bounds.height + field_font.size) * 0.5 - 1.0);
    const Rect field{7.0, baseline - box_ascent, std::max(0.0, bounds.width - button_width - 10.0), box_height};
    record.content.drawn.set(mirrored ? horizontally_mirrored(field, bounds) : field);
    const AnatomyStateSet drawn_states = anatomy_states();
    record.well.drawn_states.set(drawn_states);
    record.drop_down.drawn_states.set(drawn_states);
    record.divider.drawn_states.set(drawn_states);
    record.disclosure.drawn_states.set(drawn_states);
    record.content.drawn_states.set(drawn_states);
    AnatomyStateSet ring_states = drawn_states;
    ring_states.insert(AnatomyState::focus_visible);
    record.scrollable.focus.drawn_states.set(ring_states);
    write_parts(anatomy(), scrollable_detail::part_fields, record.scrollable, geometry);
    write_parts(anatomy(), combo_box_extra_part_fields, record, geometry);
}

AnatomyStateSet ComboBox::anatomy_states() const {
    AnatomyStateSet states = ScrollableControl::anatomy_states();
    if (presentation_.is_open()) {
        states.insert(AnatomyState::open);
    } else {
        states.insert(AnatomyState::closed);
    }
    return states;
}

namespace {

// The events ComboBox adds to those of ListControl, in declaration order.
constexpr stx::Array<InteractionDeclaration, 3> combo_box_interactions{{
    {.name = "drop_down_changed", .payload = "bool", .mutable_payload = false},
    {.name = "items_changed", .payload = "", .mutable_payload = false},
    {.name = "text_changed", .payload = "std::string", .mutable_payload = false},
}};

} // namespace

void ComboBox::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    ListControl::append_interactions(interactions);
    interactions.insert(interactions.end(), combo_box_interactions.begin(), combo_box_interactions.end());
}

namespace {

// The items collection and the selected index in their BindingValue forms:
// hand table entries (combo_box.json extra_entries) over the CollectionCell
// and the selection.
// combo_box_items's default, which has no literal form.
BindingValue combo_box_items_default() {
    BindingValue value = BindingValue{make_property_collection("String", BindingValueKind::text, {})};
    return value;
}

constexpr PropertySpec combo_box_items_spec{
    .name = "items",
    .kind = BindingValueKind::collection,
    .category = "Data",
    .description = "Ordered text items presented by the drop-down.",
    .default_value = PropertyDefault::made(&combo_box_items_default),
    .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
    .operations = {true, true, true, true},
    .bindable = false,
    .serialization_visibility = PropertySerializationVisibility::content,
};

constexpr PropertySpec combo_box_selected_index_spec{
    .name = "selected_index",
    .kind = BindingValueKind::signed_integer,
    .category = "Behavior",
    .description = "Zero-based selected item index, or -1 when no item is selected.",
    .default_value = PropertyDefault::signed_integer(-1),
    .effects = Dirty::paint | Dirty::semantics,
    .range = PropertyRange::index_below("items", -1.0),
    .operations = {true, true, false, true},
    // The user chooses it, so a form binding writes it back by default.
    .binding_direction = PropertyBindingDirection::two_way,
};

} // namespace

// property_codemod begin ComboBox (tools/property_families/combo_box.json; generated, do not edit)

namespace {

constexpr PropertySpec combo_box_text_spec{
    .name = "text",
    .kind = BindingValueKind::text,
    .category = "Appearance",
    .description = "Text of the field: the editor's in the drop_down style, otherwise the selected item's.",
    .default_value = PropertyDefault::text(""),
    .effects = Dirty::paint | Dirty::semantics,
    .operations = {true, true, true, true},
    .assignable_member = true,
    .binding_direction = PropertyBindingDirection::two_way,
};

constexpr PropertySpec combo_box_placeholder_text_spec{
    .name = "placeholder_text",
    .kind = BindingValueKind::text,
    .category = "Appearance",
    .description = "The hint the field shows while no item is selected and no text is typed.",
    .default_value = PropertyDefault::text(""),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec combo_box_drop_down_style_spec{
    .name = "drop_down_style",
    .kind = BindingValueKind::enumeration,
    .category = "Appearance",
    .description = "Whether the field takes text (drop_down) or shows the selected item (drop_down_list).",
    .default_value = PropertyDefault::enumerator("combo_box_style", "drop_down_list", 0),
    .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
    .enumeration = combo_box_style_enum,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec combo_box_drop_down_filter_spec{
    .name = "drop_down_filter",
    .kind = BindingValueKind::enumeration,
    .category = "Behavior",
    .description = "Which items a drop_down field's list shows as the user types.",
    .default_value = PropertyDefault::enumerator("combo_box_filter", "none", 0),
    .effects = Dirty::paint | Dirty::semantics,
    .enumeration = combo_box_filter_enum,
    .bindable = false,
    .assignable_member = true,
};

} // namespace

PropertyType PropertyValueTraits<ComboBoxStyle>::type() {
    return PropertyType{BindingValueKind::enumeration, false, combo_box_style_enum()};
}

BindingValue PropertyValueTraits<ComboBoxStyle>::to_binding(ComboBoxStyle value) {
    BindingValue general = enumeration_value_to_binding(value, combo_box_style_enum());
    return general;
}

ComboBoxStyle PropertyValueTraits<ComboBoxStyle>::from_binding(const BindingValue& value) {
    const ComboBoxStyle typed = enumeration_value_from_binding<ComboBoxStyle>(value);
    return typed;
}

PropertyType PropertyValueTraits<ComboBoxFilter>::type() {
    return PropertyType{BindingValueKind::enumeration, false, combo_box_filter_enum()};
}

BindingValue PropertyValueTraits<ComboBoxFilter>::to_binding(ComboBoxFilter value) {
    BindingValue general = enumeration_value_to_binding(value, combo_box_filter_enum());
    return general;
}

ComboBoxFilter PropertyValueTraits<ComboBoxFilter>::from_binding(const BindingValue& value) {
    const ComboBoxFilter typed = enumeration_value_from_binding<ComboBoxFilter>(value);
    return typed;
}

const std::array<PropertyEntry, ComboBox::combo_box_property_count>& ComboBox::combo_box_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 6U> own{{
        {"text", &describe_property<combo_box_text_spec>,
         &read_cell_entry<ComboBox, decltype(&ComboBox::text), &ComboBox::text>,
         &write_cell_entry<ComboBox, decltype(&ComboBox::text), &ComboBox::text>,
         &reset_member_entry<ComboBox, decltype(&ComboBox::reset_text_property), &ComboBox::reset_text_property>, &should_serialize_member_entry<ComboBox, decltype(&ComboBox::should_serialize_text_property), &ComboBox::should_serialize_text_property>, nullptr,
         &connect_event_entry<ComboBox, decltype(&ComboBox::text_changed_), &ComboBox::text_changed_>},
        {"placeholder_text", &describe_property<combo_box_placeholder_text_spec>,
         &read_cell_entry<ComboBox, decltype(&ComboBox::placeholder_text), &ComboBox::placeholder_text>,
         &write_cell_entry<ComboBox, decltype(&ComboBox::placeholder_text), &ComboBox::placeholder_text>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"drop_down_style", &describe_property<combo_box_drop_down_style_spec>,
         &read_cell_entry<ComboBox, decltype(&ComboBox::drop_down_style), &ComboBox::drop_down_style>,
         &write_cell_entry<ComboBox, decltype(&ComboBox::drop_down_style), &ComboBox::drop_down_style>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"drop_down_filter", &describe_property<combo_box_drop_down_filter_spec>,
         &read_cell_entry<ComboBox, decltype(&ComboBox::drop_down_filter), &ComboBox::drop_down_filter>,
         &write_cell_entry<ComboBox, decltype(&ComboBox::drop_down_filter), &ComboBox::drop_down_filter>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"items", &describe_property<combo_box_items_spec>,
         &read_member_entry<ComboBox, decltype(&ComboBox::items_property_value), &ComboBox::items_property_value>,
         &write_member_entry<ComboBox, decltype(&ComboBox::set_items_property), &ComboBox::set_items_property>,
         &reset_member_entry<ComboBox, decltype(&ComboBox::reset_items_property), &ComboBox::reset_items_property>, &should_serialize_member_entry<ComboBox, decltype(&ComboBox::should_serialize_items_property), &ComboBox::should_serialize_items_property>, nullptr,
         &connect_event_entry<ComboBox, decltype(&ComboBox::items_changed_), &ComboBox::items_changed_>},
        {"selected_index", &describe_property<combo_box_selected_index_spec>,
         &read_member_entry<ComboBox, decltype(&ComboBox::selected_index_property_value), &ComboBox::selected_index_property_value>,
         &write_member_entry<ComboBox, decltype(&ComboBox::set_selected_index_property), &ComboBox::set_selected_index_property>,
         nullptr, nullptr, nullptr,
         &connect_event_entry<ComboBox, decltype(&ComboBox::selected_index_changed_), &ComboBox::selected_index_changed_>},
    }};
    static_assert(property_names_distinct(own), "ComboBox's property table names a property twice");
    static const std::array<PropertyEntry, combo_box_property_count> entries =
        join_property_tables(Panel::panel_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> ComboBox::property_table() const noexcept {
    const std::array<PropertyEntry, combo_box_property_count>& entries = combo_box_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void ComboBox::on_selected_index_changed() {
    publish_change(selected_index_changed_, selected_index.read());
}

void ComboBox::on_text_changed() {
    publish_change(text_changed_, text.read());
}

void ComboBox::prepare_write(const decltype(drop_down_width)&, double& incoming) {
    require_mutable();
    if (!std::isfinite(incoming) || incoming < 0.0 || incoming > 4096.0) {
        throw std::out_of_range("ComboBox drop-down width must be finite and between 0 and 4096");
    }
}

void ComboBox::written(const decltype(drop_down_width)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

void ComboBox::on_font_changed() {}

void ComboBox::on_drop_down_style_changed() {}

// property_codemod end ComboBox

bool ComboBox::agrees_with_itself() const noexcept {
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
