#include "atspi_mapping.hpp"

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
    const int whole = static_cast<int>(std::lround(bounded));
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
// direction an axis scrolls in, custom as one per custom action, every other
// action as itself.
void expand_action(const SemanticNode& node, SemanticAction action, std::vector<Action>& actions) {
    if (action == SemanticAction::scroll) {
        const SemanticScroll* const scroll = node.scroll.value();
        if (scroll == nullptr) {
            return;
        }
        if ((*scroll).vertical.scrolls) {
            push_action(actions, action, "h=none;v=large_decrement", "scroll up", {});
            push_action(actions, action, "h=none;v=large_increment", "scroll down", {});
        }
        if ((*scroll).horizontal.scrolls) {
            push_action(actions, action, "h=large_decrement;v=none", "scroll left", {});
            push_action(actions, action, "h=large_increment;v=none", "scroll right", {});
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

int atspi_coordinate(double device) noexcept {
    if (!std::isfinite(device)) {
        return 0;
    }
    constexpr double lowest = -32768.0;
    constexpr double highest = 32767.0;
    const double bounded = device < lowest ? lowest : (device > highest ? highest : device);
    const int result = static_cast<int>(std::lround(bounded));
    return result;
}

} // namespace gui_forms::host::linux_detail::atspi
