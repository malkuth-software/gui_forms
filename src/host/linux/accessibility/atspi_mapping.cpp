#include "atspi_mapping.hpp"

#include <stxlib/rounding.hpp>

#include <cmath>
#include <cstddef>
#include <string_view>

namespace gui_forms::host::linux_detail::atspi {
namespace {

bool has_action(const std::vector<SemanticAction>& actions, SemanticAction wanted) noexcept {
    for (std::size_t index = 0; index < actions.size(); ++index) {
        if (actions[index] == wanted) {
            return true;
        }
    }
    return false;
}

std::uint32_t mapped_role(SemanticRole value) noexcept {
    switch (value) {
    case SemanticRole::button: return role::push_button;
    case SemanticRole::check_box: return role::check_box;
    case SemanticRole::check_list_item: return role::check_box;
    case SemanticRole::toggle_switch: return role::toggle_button;
    case SemanticRole::radio_button: return role::radio_button;
    case SemanticRole::toolbar: return role::tool_bar;
    case SemanticRole::radio_group: return role::panel;
    case SemanticRole::text_box: return role::entry;
    case SemanticRole::search_box: return role::entry;
    case SemanticRole::numeric_field: return role::spin_button;
    case SemanticRole::list: return role::list;
    case SemanticRole::list_item: return role::list_item;
    case SemanticRole::combo_box: return role::combo_box;
    case SemanticRole::slider: return role::slider;
    case SemanticRole::scroll_bar: return role::scroll_bar;
    case SemanticRole::progress_bar: return role::progress_bar;
    case SemanticRole::static_text: return role::label;
    case SemanticRole::image: return role::image;
    case SemanticRole::figure: return role::chart;
    case SemanticRole::document: return role::document_frame;
    case SemanticRole::heading: return role::heading;
    case SemanticRole::tab: return role::page_tab;
    case SemanticRole::tab_group: return role::page_tab_list;
    case SemanticRole::menu_bar: return role::menu_bar;
    case SemanticRole::menu: return role::menu;
    case SemanticRole::menu_item: return role::menu_item;
    case SemanticRole::menu_bar_item: return role::menu_item;
    case SemanticRole::tool_tip: return role::tool_tip;
    case SemanticRole::separator: return role::separator;
    case SemanticRole::link: return role::link;
    case SemanticRole::split_button: return role::push_button;
    case SemanticRole::menu_button: return role::push_button;
    case SemanticRole::pane: return role::panel;
    case SemanticRole::tab_panel: return role::scroll_pane;
    case SemanticRole::tree: return role::tree;
    case SemanticRole::tree_item: return role::tree_item;
    case SemanticRole::table: return role::table;
    case SemanticRole::row: return role::table_row;
    case SemanticRole::cell: return role::table_cell;
    case SemanticRole::column_header: return role::column_header;
    case SemanticRole::row_header: return role::row_header;
    case SemanticRole::tree_grid: return role::tree_table;
    case SemanticRole::dialog: return role::dialog;
    case SemanticRole::status_bar: return role::status_bar;
    case SemanticRole::live_region: return role::log;
    case SemanticRole::meter: return role::level_bar;
    case SemanticRole::split_pane: return role::split_pane;
    case SemanticRole::date_picker: return role::date_editor;
    case SemanticRole::calendar: return role::calendar;
    case SemanticRole::date_cell: return role::table_cell;
    // A property grid publishes rows, not the Table interface, as ATK does.
    case SemanticRole::property_grid: return role::list;
    case SemanticRole::property_group: return role::grouping;
    case SemanticRole::property_row: return role::list_item;
    case SemanticRole::group: return role::panel;
    case SemanticRole::generic: return role::panel;
    case SemanticRole::count: return role::panel;
    }
    return role::panel;
}

// Whether `action` activates a node (press, select, expand, collapse, show
// menu), as opposed to focusing, adjusting, closing or setting its value.
bool activates(SemanticAction action) noexcept {
    const bool result = action == SemanticAction::press || action == SemanticAction::select ||
                        action == SemanticAction::expand || action == SemanticAction::collapse ||
                        action == SemanticAction::show_menu;
    return result;
}

// The default action as ATK chooses it (linux_accessibility.cpp): the first
// activating action; else focus; else the first other than set_value,
// scroll and custom, which need a value; else the first. `semantic` is not
// empty.
std::size_t default_action(const std::vector<SemanticAction>& semantic) noexcept {
    for (std::size_t index = 0; index < semantic.size(); ++index) {
        if (activates(semantic[index])) {
            return index;
        }
    }
    for (std::size_t index = 0; index < semantic.size(); ++index) {
        if (semantic[index] == SemanticAction::focus) {
            return index;
        }
    }
    for (std::size_t index = 0; index < semantic.size(); ++index) {
        const SemanticAction action = semantic[index];
        if (action != SemanticAction::set_value && action != SemanticAction::scroll &&
            action != SemanticAction::custom) {
            return index;
        }
    }
    return 0U;
}

void add_count(std::vector<std::pair<std::string, std::string>>& attributes, const char* name,
               const stxlib::Optional<std::size_t>& number) {
    const std::size_t* const count = number.value();
    if (count == nullptr) {
        return;
    }
    attributes.emplace_back(name, std::to_string(*count));
}

std::string percent_text(double percent) {
    const double finite = std::isfinite(percent) ? percent : 0.0;
    const double bounded = finite < 0.0 ? 0.0 : (finite > 100.0 ? 100.0 : finite);
    const int whole = static_cast<int>(stxlib::round_to_i32_saturated(bounded));
    std::string text = std::to_string(whole);
    return text;
}

const char* landmark_role_text(SemanticLandmark landmark) noexcept {
    switch (landmark) {
    case SemanticLandmark::main: return "main";
    case SemanticLandmark::navigation: return "navigation";
    case SemanticLandmark::search: return "search";
    case SemanticLandmark::form: return "form";
    case SemanticLandmark::region: return "region";
    case SemanticLandmark::none: return nullptr;
    }
    return nullptr;
}

// A shortcut written as semantic_shortcut_text writes it on Linux
// ("Ctrl+Shift+S", "Super+E") in GTK's accelerator form
// ("<Control><Shift>s"); empty for an empty shortcut. A modifier the text
// names that GTK does not is kept as its own word in angle brackets.
std::string accelerator(std::string_view shortcut) {
    std::string text{};
    std::size_t start = 0;
    while (start < shortcut.size()) {
        const std::size_t plus = shortcut.find('+', start);
        // A trailing "+" (the plus key itself, "Ctrl++") is the key.
        const bool last = plus == std::string_view::npos || plus + 1U >= shortcut.size();
        if (last) {
            std::string_view key = shortcut.substr(start);
            std::string lowered{};
            for (std::size_t index = 0; index < key.size(); ++index) {
                const char c = key[index];
                lowered.push_back(c >= 'A' && c <= 'Z' && key.size() == 1U ? static_cast<char>(c - 'A' + 'a') : c);
            }
            text += lowered;
            break;
        }
        const std::string_view modifier = shortcut.substr(start, plus - start);
        if (modifier == "Ctrl") {
            text += "<Control>";
        } else if (modifier == "Alt") {
            text += "<Alt>";
        } else if (modifier == "Shift") {
            text += "<Shift>";
        } else if (modifier == "Super" || modifier == "Win") {
            text += "<Super>";
        } else {
            text += "<";
            text += modifier;
            text += ">";
        }
        start = plus + 1U;
    }
    return text;
}

std::string lowered_ascii(std::string_view text) {
    std::string lowered{};
    for (std::size_t index = 0; index < text.size(); ++index) {
        const char c = text[index];
        lowered.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c);
    }
    return lowered;
}

void push_action(std::vector<Action>& actions, SemanticAction action, std::string value, const char* name,
                 std::string description) {
    Action published{};
    published.action = action;
    published.value = std::move(value);
    published.name = name;
    published.description = std::move(description);
    actions.push_back(std::move(published));
}

// One semantic action in published entries: scroll as one entry per
// direction an axis scrolls in, forward first (a pane whose default action
// is its scroll moves on from the start, where backward does nothing),
// custom as one per custom action, every other action as itself.
void expand_action(const SemanticNode& node, SemanticAction action, std::vector<Action>& actions) {
    if (action == SemanticAction::scroll) {
        const SemanticScroll* const scroll = node.scroll.value();
        if (scroll == nullptr) {
            return;
        }
        if ((*scroll).vertical.scrolls) {
            push_action(actions, action, "h=none;v=large_increment", "scroll down", {});
            push_action(actions, action, "h=none;v=large_decrement", "scroll up", {});
        }
        if ((*scroll).horizontal.scrolls) {
            push_action(actions, action, "h=large_increment;v=none", "scroll right", {});
            push_action(actions, action, "h=large_decrement;v=none", "scroll left", {});
        }
        return;
    }
    if (action == SemanticAction::custom) {
        for (std::size_t index = 0; index < node.custom_actions.size(); ++index) {
            const SemanticCustomAction& custom = node.custom_actions[index];
            Action published{};
            published.action = action;
            published.value = custom.id;
            published.name = custom.id;
            published.description = custom.label;
            actions.push_back(std::move(published));
        }
        return;
    }
    push_action(actions, action, {}, semantic_action_name(action), {});
}

} // namespace

std::uint32_t atspi_role(const SemanticNode& node) noexcept {
    if (has_semantic_state(node.states, SemanticState::protected_content)) {
        return role::password_text;
    }
    if (node.role == SemanticRole::live_region && node.assertive) {
        return role::notification;
    }
    // A landmark is AT-SPI's LANDMARK (FORM for a form), with its kind in
    // "xml-roles" (atspi_attributes), as browsers publish ARIA landmarks.
    if (node.landmark == SemanticLandmark::form) {
        return role::form;
    }
    if (node.landmark != SemanticLandmark::none) {
        return role::landmark;
    }
    const std::uint32_t result = mapped_role(node.role);
    return result;
}

const char* atspi_role_name(std::uint32_t value) noexcept {
    switch (value) {
    case role::calendar: return "calendar";
    case role::check_box: return "check box";
    case role::column_header: return "column header";
    case role::combo_box: return "combo box";
    case role::date_editor: return "date editor";
    case role::dialog: return "dialog";
    case role::frame: return "frame";
    case role::image: return "image";
    case role::label: return "label";
    case role::list: return "list";
    case role::list_item: return "list item";
    case role::menu: return "menu";
    case role::menu_bar: return "menu bar";
    case role::menu_item: return "menu item";
    case role::page_tab: return "page tab";
    case role::page_tab_list: return "page tab list";
    case role::panel: return "panel";
    case role::password_text: return "password text";
    case role::progress_bar: return "progress bar";
    case role::push_button: return "push button";
    case role::radio_button: return "radio button";
    case role::row_header: return "row header";
    case role::scroll_bar: return "scroll bar";
    case role::scroll_pane: return "scroll pane";
    case role::separator: return "separator";
    case role::slider: return "slider";
    case role::spin_button: return "spin button";
    case role::split_pane: return "split pane";
    case role::status_bar: return "status bar";
    case role::table: return "table";
    case role::table_cell: return "table cell";
    case role::toggle_button: return "toggle button";
    case role::tool_bar: return "tool bar";
    case role::tool_tip: return "tool tip";
    case role::tree: return "tree";
    case role::tree_table: return "tree table";
    case role::application: return "application";
    case role::entry: return "entry";
    case role::chart: return "chart";
    case role::document_frame: return "document frame";
    case role::heading: return "heading";
    case role::form: return "form";
    case role::link: return "link";
    case role::table_row: return "table row";
    case role::tree_item: return "tree item";
    case role::grouping: return "grouping";
    case role::notification: return "notification";
    case role::level_bar: return "level bar";
    case role::landmark: return "landmark";
    case role::log: return "log";
    default: return "unknown";
    }
}

const char* state_name(std::uint32_t state) noexcept {
    switch (static_cast<State>(state)) {
    case State::active: return "active";
    case State::busy: return "busy";
    case State::checked: return "checked";
    case State::defunct: return "defunct";
    case State::editable: return "editable";
    case State::enabled: return "enabled";
    case State::expandable: return "expandable";
    case State::expanded: return "expanded";
    case State::focusable: return "focusable";
    case State::focused: return "focused";
    case State::horizontal: return "horizontal";
    case State::modal: return "modal";
    case State::multi_line: return "multi-line";
    case State::multiselectable: return "multiselectable";
    case State::selectable: return "selectable";
    case State::selected: return "selected";
    case State::sensitive: return "sensitive";
    case State::showing: return "showing";
    case State::single_line: return "single-line";
    case State::vertical: return "vertical";
    case State::visible: return "visible";
    case State::indeterminate: return "indeterminate";
    case State::required: return "required";
    case State::invalid_entry: return "invalid-entry";
    case State::checkable: return "checkable";
    case State::has_popup: return "has-popup";
    case State::read_only: return "read-only";
    }
    return nullptr;
}

StateSet atspi_states(const SemanticNode& node) noexcept {
    StateSet set{};
    const SemanticState states = node.states;
    if (has_semantic_state(states, SemanticState::enabled)) {
        set.add(State::enabled);
        set.add(State::sensitive);
    }
    // A node scrolled wholly out of view (SemanticNode::clipped) is visible
    // and not showing, as GTK publishes a scrolled-away widget.
    if (has_semantic_state(states, SemanticState::visible)) {
        set.add(State::visible);
        if (!node.clipped) {
            set.add(State::showing);
        }
    }
    if (has_semantic_state(states, SemanticState::focusable)) {
        set.add(State::focusable);
    }
    if (has_semantic_state(states, SemanticState::focused)) {
        set.add(State::focused);
    }
    if (has_semantic_state(states, SemanticState::selected)) {
        set.add(State::selected);
    }
    if (has_semantic_state(states, SemanticState::checked)) {
        set.add(State::checked);
    }
    if (has_semantic_state(states, SemanticState::mixed)) {
        set.add(State::indeterminate);
    }
    if (has_semantic_state(states, SemanticState::expanded)) {
        set.add(State::expanded);
    }
    if (has_semantic_state(states, SemanticState::busy)) {
        set.add(State::busy);
    }
    if (has_semantic_state(states, SemanticState::read_only)) {
        set.add(State::read_only);
    }
    if (has_semantic_state(states, SemanticState::invalid)) {
        set.add(State::invalid_entry);
    }
    if (has_semantic_state(states, SemanticState::checkable)) {
        set.add(State::checkable);
    }
    if (has_semantic_state(states, SemanticState::multiselectable)) {
        set.add(State::multiselectable);
    }
    if (has_semantic_state(states, SemanticState::required)) {
        set.add(State::required);
    }
    const SemanticRole acting = semantic_role_fallback(node.role);
    if (acting == SemanticRole::text_box && !has_semantic_state(states, SemanticState::read_only)) {
        set.add(State::editable);
    }
    if (acting == SemanticRole::text_box) {
        set.add(node.multiline ? State::multi_line : State::single_line);
    }
    if (acting == SemanticRole::check_box || acting == SemanticRole::check_list_item ||
        acting == SemanticRole::radio_button) {
        set.add(State::checkable);
    }
    if (has_semantic_state(states, SemanticState::expanded) || has_action(node.actions, SemanticAction::expand) ||
        has_action(node.actions, SemanticAction::collapse)) {
        set.add(State::expandable);
    }
    if (has_action(node.actions, SemanticAction::select)) {
        set.add(State::selectable);
    }
    if (node.has_popup) {
        set.add(State::has_popup);
    }
    if (node.modal) {
        set.add(State::modal);
    }
    const SemanticOrientation* const orientation = node.orientation.value();
    if (orientation != nullptr) {
        set.add(*orientation == SemanticOrientation::horizontal ? State::horizontal : State::vertical);
    }
    return set;
}

unsigned atspi_interfaces(const SemanticNode& node) noexcept {
    unsigned flags = 0U;
    if (!node.actions.empty()) {
        flags |= action_interface;
    }
    const bool text = semantic_node_edits_text(node);
    if (node.numeric_value.present() || (!node.value.empty() && !text)) {
        flags |= value_interface;
    }
    if (text) {
        flags |= text_interface;
    }
    const SemanticRole acting = semantic_role_fallback(node.role);
    if (acting == SemanticRole::list || acting == SemanticRole::tab_group || acting == SemanticRole::tree ||
        acting == SemanticRole::table || acting == SemanticRole::tree_grid) {
        flags |= selection_interface;
    }
    if (acting == SemanticRole::table || acting == SemanticRole::tree_grid) {
        flags |= table_interface;
    }
    if (node.role == SemanticRole::cell || node.role == SemanticRole::column_header ||
        node.role == SemanticRole::row_header) {
        flags |= table_cell_interface;
    }
    return flags;
}

void atspi_attributes(const SemanticNode& node, std::vector<std::pair<std::string, std::string>>& attributes) {
    attributes.clear();
    attributes.emplace_back("toolkit", "GUI.Forms");
    if (node.position_in_set.present() && node.set_size.present()) {
        add_count(attributes, "setsize", node.set_size);
        add_count(attributes, "posinset", node.position_in_set);
    }
    add_count(attributes, "level", node.level);
    add_count(attributes, "rowindex", node.row_index);
    add_count(attributes, "colindex", node.column_index);
    add_count(attributes, "rowcount", node.row_count);
    add_count(attributes, "colcount", node.column_count);
    if (node.role == SemanticRole::live_region) {
        const char* const politeness = node.assertive ? "assertive" : "polite";
        attributes.emplace_back("live", politeness);
        attributes.emplace_back("container-live", politeness);
    }
    if (!node.placeholder.empty()) {
        attributes.emplace_back("placeholder-text", node.placeholder);
    }
    const char* const landmark = landmark_role_text(node.landmark);
    if (landmark != nullptr) {
        attributes.emplace_back("xml-roles", landmark);
    }
    if (!node.shortcuts.empty()) {
        std::string joined{};
        for (std::size_t index = 0; index < node.shortcuts.size(); ++index) {
            if (index != 0U) {
                joined += " ";
            }
            joined += node.shortcuts[index];
        }
        attributes.emplace_back("keyshortcuts", joined);
    }
    add_count(attributes, "maxlength", node.maximum_length);
    const SemanticScroll* const scroll = node.scroll.value();
    if (scroll != nullptr) {
        if ((*scroll).horizontal.scrolls) {
            attributes.emplace_back("scroll-x", percent_text((*scroll).horizontal.position));
        }
        if ((*scroll).vertical.scrolls) {
            attributes.emplace_back("scroll-y", percent_text((*scroll).vertical.position));
        }
    }
    if (!node.source_file.empty()) {
        attributes.emplace_back("source", node.source_file + ":" + std::to_string(node.source_line));
    }
}

std::string atspi_description(const SemanticNode& node) {
    // The validation message while the node is invalid and has one
    // (semantic_help_text); else the description with item status, item
    // type and the length appended (semantic_extended_description).
    if (has_semantic_state(node.states, SemanticState::invalid) && !node.validation_message.empty()) {
        return node.validation_message;
    }
    std::string text = semantic_extended_description(node);
    return text;
}

void atspi_relations(const SemanticNode& node, std::vector<Relation>& relations) {
    relations.clear();
    if (!node.controlled_panel.empty()) {
        relations.push_back(Relation{relation::controller_for, node.controlled_panel});
    }
    for (std::size_t index = 0; index < node.controlled_nodes.size(); ++index) {
        relations.push_back(Relation{relation::controller_for, node.controlled_nodes[index]});
    }
    for (std::size_t index = 0; index < node.controlled_by.size(); ++index) {
        relations.push_back(Relation{relation::controlled_by, node.controlled_by[index]});
    }
    if (!node.labelled_by.empty()) {
        relations.push_back(Relation{relation::labelled_by, node.labelled_by});
    }
    if (!node.label_for.empty()) {
        relations.push_back(Relation{relation::label_for, node.label_for});
    }
    for (std::size_t index = 0; index < node.described_by.size(); ++index) {
        relations.push_back(Relation{relation::described_by, node.described_by[index]});
    }
    if (!node.error_by.empty()) {
        relations.push_back(Relation{relation::error_message, node.error_by});
    }
}

std::string atspi_locale(const SemanticNode& node) {
    std::string locale = node.language;
    for (std::size_t index = 0; index < locale.size(); ++index) {
        if (locale[index] == '-') {
            locale[index] = '_';
        }
    }
    return locale;
}

void atspi_actions(const SemanticNode& node, std::vector<Action>& actions) {
    actions.clear();
    if (node.actions.empty()) {
        return;
    }
    const std::size_t primary = default_action(node.actions);
    expand_action(node, node.actions[primary], actions);
    for (std::size_t index = 0; index < node.actions.size(); ++index) {
        if (index != primary) {
            expand_action(node, node.actions[index], actions);
        }
    }
    if (!actions.empty()) {
        actions[0].keybinding = atspi_keybinding(node);
    }
}

std::string atspi_keybinding(const SemanticNode& node) {
    const std::string shortcut = node.shortcuts.empty() ? std::string{} : accelerator(node.shortcuts[0]);
    if (node.access_key.empty() && shortcut.empty()) {
        return {};
    }
    std::string binding{};
    if (!node.access_key.empty()) {
        binding = "<Alt>" + lowered_ascii(node.access_key);
    }
    binding += ";;";
    binding += shortcut;
    return binding;
}

namespace {

constexpr const char* accessible_name = "org.a11y.atspi.Accessible";
constexpr const char* application_name = "org.a11y.atspi.Application";
constexpr const char* component_name = "org.a11y.atspi.Component";
constexpr const char* action_name = "org.a11y.atspi.Action";
constexpr const char* value_name = "org.a11y.atspi.Value";
constexpr const char* text_name = "org.a11y.atspi.Text";
constexpr const char* editable_name = "org.a11y.atspi.EditableText";
constexpr const char* selection_name = "org.a11y.atspi.Selection";
constexpr const char* table_name = "org.a11y.atspi.Table";
constexpr const char* table_cell_name = "org.a11y.atspi.TableCell";
constexpr const char* cache_name = "org.a11y.atspi.Cache";
constexpr const char* properties_name = "org.freedesktop.DBus.Properties";
constexpr const char* introspectable_name = "org.freedesktop.DBus.Introspectable";
constexpr const char* event_object = "org.a11y.atspi.Event.Object";
constexpr const char* event_window = "org.a11y.atspi.Event.Window";
constexpr const char* event_focus = "org.a11y.atspi.Event.Focus";
constexpr const char* event_signature = "siiva{sv}";
constexpr const char* cache_item = "((so)(so)(so)iiassusau)";

constexpr MethodSignature served[] = {
    {properties_name, "Get", "ss", "v"},
    {properties_name, "GetAll", "s", "a{sv}"},
    {properties_name, "Set", "ssv", ""},
    {introspectable_name, "Introspect", "", "s"},
    {accessible_name, "GetChildAtIndex", "i", "(so)"},
    {accessible_name, "GetChildren", "", "a(so)"},
    {accessible_name, "GetIndexInParent", "", "i"},
    {accessible_name, "GetRelationSet", "", "a(ua(so))"},
    {accessible_name, "GetRole", "", "u"},
    {accessible_name, "GetRoleName", "", "s"},
    {accessible_name, "GetLocalizedRoleName", "", "s"},
    {accessible_name, "GetState", "", "au"},
    {accessible_name, "GetAttributes", "", "a{ss}"},
    {accessible_name, "GetApplication", "", "(so)"},
    {accessible_name, "GetInterfaces", "", "as"},
    {application_name, "GetLocale", "u", "s"},
    {component_name, "Contains", "iiu", "b"},
    {component_name, "GetAccessibleAtPoint", "iiu", "(so)"},
    {component_name, "GetExtents", "u", "(iiii)"},
    {component_name, "GetPosition", "u", "ii"},
    {component_name, "GetSize", "", "ii"},
    {component_name, "GetLayer", "", "u"},
    {component_name, "GetMDIZOrder", "", "n"},
    {component_name, "GrabFocus", "", "b"},
    {component_name, "GetAlpha", "", "d"},
    {component_name, "SetExtents", "iiiiu", "b"},
    {component_name, "SetPosition", "iiu", "b"},
    {component_name, "SetSize", "ii", "b"},
    {component_name, "ScrollTo", "u", "b"},
    {component_name, "ScrollToPoint", "uii", "b"},
    {action_name, "GetDescription", "i", "s"},
    {action_name, "GetName", "i", "s"},
    {action_name, "GetLocalizedName", "i", "s"},
    {action_name, "GetKeyBinding", "i", "s"},
    {action_name, "GetActions", "", "a(sss)"},
    {action_name, "DoAction", "i", "b"},
    {text_name, "GetStringAtOffset", "iu", "sii"},
    {text_name, "GetText", "ii", "s"},
    {text_name, "SetCaretOffset", "i", "b"},
    {text_name, "GetTextBeforeOffset", "iu", "sii"},
    {text_name, "GetTextAtOffset", "iu", "sii"},
    {text_name, "GetTextAfterOffset", "iu", "sii"},
    {text_name, "GetCharacterAtOffset", "i", "i"},
    {text_name, "GetAttributeValue", "is", "s"},
    {text_name, "GetAttributes", "i", "a{ss}ii"},
    {text_name, "GetDefaultAttributes", "", "a{ss}"},
    {text_name, "GetCharacterExtents", "iu", "iiii"},
    {text_name, "GetOffsetAtPoint", "iiu", "i"},
    {text_name, "GetNSelections", "", "i"},
    {text_name, "GetSelection", "i", "ii"},
    {text_name, "AddSelection", "ii", "b"},
    {text_name, "RemoveSelection", "i", "b"},
    {text_name, "SetSelection", "iii", "b"},
    {text_name, "GetRangeExtents", "iiu", "iiii"},
    {text_name, "GetBoundedRanges", "iiiiuuu", "a(iisv)"},
    {text_name, "GetAttributeRun", "ib", "a{ss}ii"},
    {text_name, "GetDefaultAttributeSet", "", "a{ss}"},
    {text_name, "ScrollSubstringTo", "iiu", "b"},
    {text_name, "ScrollSubstringToPoint", "iiuii", "b"},
    {editable_name, "SetTextContents", "s", "b"},
    {editable_name, "InsertText", "isi", "b"},
    {editable_name, "CopyText", "ii", ""},
    {editable_name, "CutText", "ii", "b"},
    {editable_name, "DeleteText", "ii", "b"},
    {editable_name, "PasteText", "i", "b"},
    {selection_name, "GetSelectedChild", "i", "(so)"},
    {selection_name, "SelectChild", "i", "b"},
    {selection_name, "DeselectSelectedChild", "i", "b"},
    {selection_name, "IsChildSelected", "i", "b"},
    {selection_name, "SelectAll", "", "b"},
    {selection_name, "ClearSelection", "", "b"},
    {selection_name, "DeselectChild", "i", "b"},
    {table_name, "GetAccessibleAt", "ii", "(so)"},
    {table_name, "GetIndexAt", "ii", "i"},
    {table_name, "GetRowAtIndex", "i", "i"},
    {table_name, "GetColumnAtIndex", "i", "i"},
    {table_name, "GetRowDescription", "i", "s"},
    {table_name, "GetColumnDescription", "i", "s"},
    {table_name, "GetRowExtentAt", "ii", "i"},
    {table_name, "GetColumnExtentAt", "ii", "i"},
    {table_name, "GetRowHeader", "i", "(so)"},
    {table_name, "GetColumnHeader", "i", "(so)"},
    {table_name, "GetSelectedRows", "", "ai"},
    {table_name, "GetSelectedColumns", "", "ai"},
    {table_name, "IsRowSelected", "i", "b"},
    {table_name, "IsColumnSelected", "i", "b"},
    {table_name, "IsSelected", "ii", "b"},
    {table_name, "AddRowSelection", "i", "b"},
    {table_name, "AddColumnSelection", "i", "b"},
    {table_name, "RemoveRowSelection", "i", "b"},
    {table_name, "RemoveColumnSelection", "i", "b"},
    {table_name, "GetRowColumnExtentsAtIndex", "i", "biiiib"},
    {table_cell_name, "GetRowHeaderCells", "", "a(so)"},
    {table_cell_name, "GetColumnHeaderCells", "", "a(so)"},
    {table_cell_name, "GetRowColumnSpan", "", "iiii"},
    {cache_name, "GetItems", "", "a((so)(so)(so)iiassusau)"},
};

constexpr MethodSignature called[] = {
    {"org.a11y.Bus", "GetAddress", "", "s"},
    {"org.a11y.atspi.Socket", "Embed", "(so)", "(so)"},
    {"org.a11y.atspi.Registry", "GetRegisteredEvents", "", "a(ss)"},
    {"org.a11y.atspi.DeviceEventController", "NotifyListenersSync", "(uiiiisb)", "b"},
};

constexpr SignalSignature signals[] = {
    {event_object, "PropertyChange", event_signature},
    {event_object, "StateChanged", event_signature},
    {event_object, "ChildrenChanged", event_signature},
    {event_object, "TextChanged", event_signature},
    {event_object, "TextCaretMoved", event_signature},
    {event_object, "TextSelectionChanged", event_signature},
    {event_object, "Announcement", event_signature},
    {event_window, "Activate", event_signature},
    {event_window, "Deactivate", event_signature},
    {event_window, "Create", event_signature},
    {event_window, "Destroy", event_signature},
    {event_focus, "Focus", event_signature},
    {cache_name, "AddAccessible", cache_item},
    {cache_name, "RemoveAccessible", "(so)"},
};

constexpr PropertySignature properties[] = {
    {accessible_name, "Name", "s", false},
    {accessible_name, "Description", "s", false},
    {accessible_name, "Parent", "(so)", false},
    {accessible_name, "ChildCount", "i", false},
    {accessible_name, "Locale", "s", false},
    {accessible_name, "AccessibleId", "s", false},
    {accessible_name, "HelpText", "s", false},
    {application_name, "ToolkitName", "s", false},
    {application_name, "Version", "s", false},
    {application_name, "ToolkitVersion", "s", false},
    {application_name, "AtspiVersion", "s", false},
    {application_name, "Id", "i", false},
    {action_name, "NActions", "i", false},
    {value_name, "MinimumValue", "d", false},
    {value_name, "MaximumValue", "d", false},
    {value_name, "MinimumIncrement", "d", false},
    {value_name, "CurrentValue", "d", true},
    {value_name, "Text", "s", false},
    {text_name, "CharacterCount", "i", false},
    {text_name, "CaretOffset", "i", false},
    {selection_name, "NSelectedChildren", "i", false},
    {table_name, "NRows", "i", false},
    {table_name, "NColumns", "i", false},
    {table_name, "Caption", "(so)", false},
    {table_name, "Summary", "(so)", false},
    {table_name, "NSelectedRows", "i", false},
    {table_name, "NSelectedColumns", "i", false},
    {table_cell_name, "ColumnSpan", "i", false},
    {table_cell_name, "RowSpan", "i", false},
    {table_cell_name, "Position", "(ii)", false},
    {table_cell_name, "Table", "(so)", false},
};

// The end of the single complete type starting at `at`, or npos.
std::size_t complete_type_end(std::string_view signature, std::size_t at) noexcept {
    if (at >= signature.size()) {
        return std::string_view::npos;
    }
    const char c = signature[at];
    if (c == 'a') {
        return complete_type_end(signature, at + 1U);
    }
    if (c == '(' || c == '{') {
        const char close = c == '(' ? ')' : '}';
        std::size_t next = at + 1U;
        while (next < signature.size() && signature[next] != close) {
            const std::size_t end = complete_type_end(signature, next);
            if (end == std::string_view::npos) {
                return std::string_view::npos;
            }
            next = end;
        }
        if (next >= signature.size() || next == at + 1U) {
            return std::string_view::npos;
        }
        return next + 1U;
    }
    const std::string_view basic = "ybnqiuxtdsogvh";
    if (basic.find(c) == std::string_view::npos) {
        return std::string_view::npos;
    }
    return at + 1U;
}

void append_arguments(std::string& xml, const char* signature, const char* direction) {
    std::vector<std::string> types;
    split_signature(signature, types);
    for (std::size_t index = 0; index < types.size(); ++index) {
        xml += "      <arg type=\"";
        xml += types[index];
        xml += "\"";
        if (direction != nullptr) {
            xml += " direction=\"";
            xml += direction;
            xml += "\"";
        }
        xml += "/>\n";
    }
}

void append_interface(std::string& xml, std::string_view interface) {
    xml += "  <interface name=\"";
    xml += interface;
    xml += "\">\n";
    for (const MethodSignature& method : served) {
        if (interface != method.interface) {
            continue;
        }
        xml += "    <method name=\"";
        xml += method.member;
        xml += "\">\n";
        append_arguments(xml, method.in, "in");
        append_arguments(xml, method.out, "out");
        xml += "    </method>\n";
    }
    for (const SignalSignature& signal : signals) {
        if (interface != signal.interface) {
            continue;
        }
        xml += "    <signal name=\"";
        xml += signal.member;
        xml += "\">\n";
        append_arguments(xml, signal.signature, nullptr);
        xml += "    </signal>\n";
    }
    for (const PropertySignature& property : properties) {
        if (interface != property.interface) {
            continue;
        }
        xml += "    <property name=\"";
        xml += property.name;
        xml += "\" type=\"";
        xml += property.type;
        xml += property.writable ? "\" access=\"readwrite\"/>\n" : "\" access=\"read\"/>\n";
    }
    xml += "  </interface>\n";
}

} // namespace

std::size_t served_method_count() noexcept { return sizeof(served) / sizeof(served[0]); }
const MethodSignature& served_method(std::size_t index) noexcept { return served[index]; }
std::size_t called_method_count() noexcept { return sizeof(called) / sizeof(called[0]); }
const MethodSignature& called_method(std::size_t index) noexcept { return called[index]; }
std::size_t signal_count() noexcept { return sizeof(signals) / sizeof(signals[0]); }
const SignalSignature& signal_signature(std::size_t index) noexcept { return signals[index]; }
std::size_t property_count() noexcept { return sizeof(properties) / sizeof(properties[0]); }
const PropertySignature& property_signature(std::size_t index) noexcept { return properties[index]; }

const MethodSignature* find_served_method(std::string_view interface, std::string_view member) noexcept {
    for (const MethodSignature& method : served) {
        if (interface == method.interface && member == method.member) {
            return &method;
        }
    }
    return nullptr;
}

const MethodSignature* find_called_method(std::string_view interface, std::string_view member) noexcept {
    for (const MethodSignature& method : called) {
        if (interface == method.interface && member == method.member) {
            return &method;
        }
    }
    return nullptr;
}

void split_signature(std::string_view signature, std::vector<std::string>& types) {
    types.clear();
    std::size_t at = 0U;
    while (at < signature.size()) {
        const std::size_t end = complete_type_end(signature, at);
        if (end == std::string_view::npos) {
            types.clear();
            return;
        }
        types.emplace_back(signature.substr(at, end - at));
        at = end;
    }
}

std::string introspection_xml(const std::vector<std::string>& interfaces) {
    std::string xml = "<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection 1.0//EN\"\n"
                      " \"http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd\">\n<node>\n";
    append_interface(xml, properties_name);
    append_interface(xml, introspectable_name);
    for (std::size_t index = 0; index < interfaces.size(); ++index) {
        append_interface(xml, interfaces[index]);
    }
    xml += "</node>\n";
    return xml;
}

int atspi_coordinate(double device) noexcept {
    if (!std::isfinite(device)) {
        return 0;
    }
    constexpr double lowest = -32768.0;
    constexpr double highest = 32767.0;
    const double bounded = device < lowest ? lowest : (device > highest ? highest : device);
    const int result = static_cast<int>(stxlib::round_to_i32_saturated(bounded));
    return result;
}

} // namespace gui_forms::host::linux_detail::atspi
