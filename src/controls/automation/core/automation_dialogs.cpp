// A dialog as a form a model reads and answers (the MCP dialogs design,
// Part B of the IPC and MCP dialogs study, M2 and M9; the owner's rule that
// dialog tools belong in GUI.Forms for every program): the form of a dialog
// that is a GUI.Forms tree (a modal window, a modal layer, a task dialog)
// derived from its semantic nodes, the form of a virtual host dialog from
// its request, and the plan of dialog_answer's field writes. Pure functions
// over their inputs; the core runs them (automation_core.cpp).

#include "automation_calls.hpp"

#include "../marks/automation_marks_internal.hpp"

#include <array>
#include <optional>
#include <span>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <system_error>
#include <variant>
#include <vector>

namespace gui_forms::automation::detail {
namespace {

// What a node is to a form.
enum class FieldKind : std::uint8_t {
    none,
    text,
    password,
    number,
    boolean,
    choice,
};

FieldKind field_kind(const FlatNode& node) noexcept {
    switch (node.role) {
    case SemanticRole::text_box:
    case SemanticRole::search_box:
    case SemanticRole::date_picker:
        return node.protected_content() ? FieldKind::password : FieldKind::text;
    case SemanticRole::numeric_field:
    case SemanticRole::slider: return FieldKind::number;
    case SemanticRole::check_box:
    case SemanticRole::toggle_switch: return FieldKind::boolean;
    case SemanticRole::combo_box:
    case SemanticRole::list:
    case SemanticRole::radio_group: return FieldKind::choice;
    case SemanticRole::generic:
    case SemanticRole::group:
    case SemanticRole::static_text:
    case SemanticRole::button:
    case SemanticRole::radio_button:
    case SemanticRole::link:
    case SemanticRole::list_item:
    case SemanticRole::check_list_item:
    case SemanticRole::scroll_bar:
    case SemanticRole::progress_bar:
    case SemanticRole::image:
    case SemanticRole::tab_group:
    case SemanticRole::tab:
    case SemanticRole::split_pane:
    case SemanticRole::tool_tip:
    case SemanticRole::calendar:
    case SemanticRole::date_cell:
    case SemanticRole::property_grid:
    case SemanticRole::property_group:
    case SemanticRole::property_row:
    case SemanticRole::menu_bar:
    case SemanticRole::menu_bar_item:
    case SemanticRole::menu:
    case SemanticRole::menu_item:
    case SemanticRole::separator:
    case SemanticRole::toolbar:
    case SemanticRole::split_button:
    case SemanticRole::menu_button:
    case SemanticRole::pane:
    case SemanticRole::tab_panel:
    case SemanticRole::tree:
    case SemanticRole::tree_item:
    case SemanticRole::table:
    case SemanticRole::row:
    case SemanticRole::cell:
    case SemanticRole::column_header:
    case SemanticRole::row_header:
    case SemanticRole::tree_grid:
    case SemanticRole::dialog:
    case SemanticRole::status_bar:
    case SemanticRole::live_region:
    case SemanticRole::meter:
    case SemanticRole::figure:
    case SemanticRole::document:
    case SemanticRole::heading:
    case SemanticRole::count:
        return FieldKind::none;
    default:
        // A role outside the enumeration is no field either.
        return FieldKind::none;
    }
}

const char* field_kind_name(FieldKind kind) noexcept {
    switch (kind) {
    case FieldKind::text: return "text";
    case FieldKind::password: return "password";
    case FieldKind::number: return "number";
    case FieldKind::boolean: return "boolean";
    case FieldKind::choice: return "choice";
    case FieldKind::none: return "none";
    }
    return "none";
}

// Whether `role` is one of a choice's items.
bool choice_item_role(SemanticRole role) noexcept {
    const bool item = role == SemanticRole::list_item || role == SemanticRole::radio_button ||
                      role == SemanticRole::menu_item || role == SemanticRole::check_list_item ||
                      role == SemanticRole::tree_item;
    return item;
}

bool has_action(const FlatNode& node, SemanticAction action) noexcept {
    for (const SemanticAction offered : node.actions) {
        if (offered == action) {
            return true;
        }
    }
    return false;
}

bool visible_and_enabled(const FlatNode& node) noexcept {
    const bool usable = has_semantic_state(node.states, SemanticState::visible) &&
                        has_semantic_state(node.states, SemanticState::enabled);
    return usable;
}

void append_number_text(double value, std::string& text) {
    std::array<char, 32> buffer{};
    const std::to_chars_result written = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    if (written.ec != std::errc{}) {
        text += "null";
        return;
    }
    text.append(buffer.data(), static_cast<std::size_t>(written.ptr - buffer.data()));
}

// The names of the choice items directly below `nodes[index]`.
void fill_choices(std::span<const FlatNode> nodes, std::size_t index, std::vector<std::size_t>& items) {
    items.clear();
    const std::size_t end = index + nodes[index].subtree_size;
    for (std::size_t child = index + 1U; child < end; child += nodes[child].subtree_size) {
        if (choice_item_role(nodes[child].role)) {
            items.push_back(child);
        }
    }
}

// The label a field is read by: the node labelling it, else its own name.
std::string field_label(std::span<const FlatNode> nodes, const FlatNode& node) {
    if (!node.labelled_by.empty()) {
        for (const FlatNode& candidate : nodes) {
            if (candidate.stable_id == node.labelled_by) {
                return candidate.name;
            }
        }
    }
    return node.name;
}

// The fields and buttons of nodes[first, end): a field's own subtree is
// its items, never further fields; hidden nodes are no part of the form.
struct FormParts final {
    std::vector<std::size_t> fields{};
    std::vector<std::size_t> buttons{};
};

void fill_form_parts(std::span<const FlatNode> nodes, std::size_t first, std::size_t end, FormParts& parts) {
    parts.fields.clear();
    parts.buttons.clear();
    std::size_t index = first;
    while (index < end) {
        const FlatNode& node = nodes[index];
        if (!has_semantic_state(node.states, SemanticState::visible)) {
            index += node.subtree_size;
            continue;
        }
        if (field_kind(node) != FieldKind::none) {
            parts.fields.push_back(index);
            index += node.subtree_size;
            continue;
        }
        if (node.role == SemanticRole::button && has_action(node, SemanticAction::press)) {
            parts.buttons.push_back(index);
            index += node.subtree_size;
            continue;
        }
        ++index;
    }
}

const char* button_role(const FlatNode& node) noexcept {
    if (node.default_button) {
        return "accept";
    }
    if (node.cancel_button) {
        return "cancel";
    }
    return "other";
}

void append_field(std::span<const FlatNode> nodes, std::size_t index, std::string& json, std::string& schema) {
    const FlatNode& node = nodes[index];
    const FieldKind kind = field_kind(node);
    const std::string id = field_id(node);
    json += "{\"id\":";
    append_json_string(id, json);
    json += ",\"label\":";
    append_json_string(field_label(nodes, node), json);
    std::vector<std::size_t> items{};
    if (kind == FieldKind::choice) {
        fill_choices(nodes, index, items);
    }
    // A choice whose items are not in the tree (a closed drop-down) takes
    // its text.
    const FieldKind shown = kind == FieldKind::choice && items.empty() ? FieldKind::text : kind;
    json += ",\"kind\":\"";
    json += field_kind_name(shown);
    json += '"';
    std::string property = "{\"type\":";
    switch (shown) {
    case FieldKind::number: {
        property += "\"number\"";
        if (node.has_numeric) {
            json += ",\"value\":";
            append_number_text(node.numeric_value, json);
        }
        if (node.has_range) {
            json += ",\"minimum\":";
            append_number_text(node.minimum_value, json);
            json += ",\"maximum\":";
            append_number_text(node.maximum_value, json);
            property += ",\"minimum\":";
            append_number_text(node.minimum_value, property);
            property += ",\"maximum\":";
            append_number_text(node.maximum_value, property);
        }
        if (node.has_step) {
            json += ",\"step\":";
            append_number_text(node.small_step, json);
        }
        if (!node.unit.empty()) {
            json += ",\"unit\":";
            append_json_string(node.unit, json);
        }
        break;
    }
    case FieldKind::boolean:
        property += "\"boolean\"";
        json += has_semantic_state(node.states, SemanticState::checked) ? ",\"value\":true" : ",\"value\":false";
        break;
    case FieldKind::choice: {
        property += "\"string\",\"enum\":[";
        json += ",\"choices\":[";
        std::string selected{};
        for (std::size_t item = 0U; item < items.size(); ++item) {
            const FlatNode& choice = nodes[items[item]];
            if (item != 0U) {
                json += ',';
                property += ',';
            }
            append_json_string(choice.name, json);
            append_json_string(choice.name, property);
            if (has_semantic_state(choice.states, SemanticState::selected) ||
                has_semantic_state(choice.states, SemanticState::checked)) {
                selected = choice.name;
            }
        }
        json += ']';
        property += ']';
        if (!selected.empty()) {
            json += ",\"value\":";
            append_json_string(selected, json);
        }
        break;
    }
    case FieldKind::password:
        // Write-only (study 9.1): its value is never read, and it is typed
        // with keyboard.
        property += "\"string\",\"writeOnly\":true";
        json += ",\"protected\":true";
        break;
    case FieldKind::text:
    case FieldKind::none:
    default:
        // A kind outside the enumeration is shown as text.
        property += "\"string\"";
        json += ",\"value\":";
        append_json_string(node.value, json);
        break;
    }
    if (has_semantic_state(node.states, SemanticState::read_only)) {
        json += ",\"read_only\":true";
    }
    if (!has_semantic_state(node.states, SemanticState::enabled)) {
        json += ",\"disabled\":true";
    }
    if (has_semantic_state(node.states, SemanticState::invalid)) {
        json += ",\"invalid\":true";
        if (!node.validation_message.empty()) {
            json += ",\"validation\":";
            append_json_string(node.validation_message, json);
        }
    }
    json += '}';
    property += '}';
    if (schema.size() > 1U) {
        schema += ',';
    }
    append_json_string(id, schema);
    schema += ':';
    schema += property;
}

void append_host_button(const std::string_view id, const std::string_view label, const std::string_view role,
                        std::string& json) {
    if (json.back() != '[') {
        json += ',';
    }
    json += "{\"id\":\"";
    json += id;
    json += "\",\"label\":\"";
    json += label;
    json += "\",\"role\":\"";
    json += role;
    json += "\"}";
}

const char* choice_label(HostDialogChoice choice) noexcept {
    switch (choice) {
    case HostDialogChoice::ok: return "OK";
    case HostDialogChoice::cancel: return "Cancel";
    case HostDialogChoice::yes: return "Yes";
    case HostDialogChoice::no: return "No";
    case HostDialogChoice::retry: return "Retry";
    case HostDialogChoice::abort: return "Abort";
    case HostDialogChoice::ignore: return "Ignore";
    case HostDialogChoice::try_again: return "Try Again";
    case HostDialogChoice::continue_: return "Continue";
    case HostDialogChoice::help: return "Help";
    case HostDialogChoice::none: return "";
    }
    return "";
}

void message_choices(HostMessageButtons buttons, std::vector<HostDialogChoice>& choices) {
    choices.clear();
    switch (buttons) {
    case HostMessageButtons::ok: choices = {HostDialogChoice::ok}; return;
    case HostMessageButtons::ok_cancel: choices = {HostDialogChoice::ok, HostDialogChoice::cancel}; return;
    case HostMessageButtons::yes_no: choices = {HostDialogChoice::yes, HostDialogChoice::no}; return;
    case HostMessageButtons::yes_no_cancel:
        choices = {HostDialogChoice::yes, HostDialogChoice::no, HostDialogChoice::cancel};
        return;
    case HostMessageButtons::retry_cancel: choices = {HostDialogChoice::retry, HostDialogChoice::cancel}; return;
    case HostMessageButtons::abort_retry_ignore:
        choices = {HostDialogChoice::abort, HostDialogChoice::retry, HostDialogChoice::ignore};
        return;
    case HostMessageButtons::cancel_try_continue:
        choices = {HostDialogChoice::cancel, HostDialogChoice::try_again, HostDialogChoice::continue_};
        return;
    }
    choices = {HostDialogChoice::ok};
}

void append_filters(const std::vector<HostFileDialogFilter>& filters, std::string& json) {
    json += ",\"filters\":[";
    for (std::size_t index = 0U; index < filters.size(); ++index) {
        if (index != 0U) {
            json += ',';
        }
        json += "{\"label\":";
        append_json_string(filters[index].label, json);
        json += ",\"extensions\":[";
        for (std::size_t extension = 0U; extension < filters[index].extensions.size(); ++extension) {
            if (extension != 0U) {
                json += ',';
            }
            append_json_string(filters[index].extensions[extension], json);
        }
        json += "]}";
    }
    json += ']';
}

// A path field of a host dialog, and its schema property.
void append_path_field(const std::string_view id, const std::string_view label, const std::string& folder, bool many,
                       bool must_exist, std::string& fields, std::string& schema) {
    if (fields.back() != '[') {
        fields += ',';
    }
    fields += "{\"id\":\"";
    fields += id;
    fields += "\",\"label\":\"";
    fields += label;
    fields += "\",\"kind\":\"";
    fields += many ? "paths\"" : "path\"";
    fields += ",\"folder\":";
    append_json_string(folder, fields);
    fields += must_exist ? ",\"must_exist\":true}" : ",\"must_exist\":false}";
    if (schema.size() > 1U) {
        schema += ',';
    }
    schema += '"';
    schema += id;
    schema += many ? "\":{\"type\":\"array\",\"items\":{\"type\":\"string\"},\"minItems\":1}"
                   : "\":{\"type\":\"string\"}";
}

bool choice_named(std::string_view name, HostDialogChoice& choice) noexcept {
    constexpr std::array<HostDialogChoice, 9> choices{{
        HostDialogChoice::ok, HostDialogChoice::cancel, HostDialogChoice::yes, HostDialogChoice::no,
        HostDialogChoice::retry, HostDialogChoice::abort, HostDialogChoice::ignore, HostDialogChoice::try_again,
        HostDialogChoice::continue_,
    }};
    for (const HostDialogChoice candidate : choices) {
        if (name == host_dialog_choice_name(candidate)) {
            choice = candidate;
            return true;
        }
    }
    return false;
}

// "#RRGGBB" (opaque) or "#RRGGBBAA" as 0xRRGGBBAA.
bool parse_rgba(std::string_view text, std::uint32_t& rgba) noexcept {
    if ((text.size() != 7U && text.size() != 9U) || text.front() != '#') {
        return false;
    }
    std::uint32_t value = 0U;
    for (std::size_t index = 1U; index < text.size(); ++index) {
        const char digit = text[index];
        std::uint32_t number = 0U;
        if (digit >= '0' && digit <= '9') {
            number = static_cast<std::uint32_t>(digit - '0');
        } else if (digit >= 'a' && digit <= 'f') {
            number = static_cast<std::uint32_t>(digit - 'a') + 10U;
        } else if (digit >= 'A' && digit <= 'F') {
            number = static_cast<std::uint32_t>(digit - 'A') + 10U;
        } else {
            return false;
        }
        value = (value << 4U) | number;
    }
    rgba = text.size() == 7U ? (value << 8U) | 0xFFU : value;
    return true;
}

bool fail_plan(FieldPlanFailure& failure, ToolError error, std::string message, std::string hint) {
    failure.error = error;
    failure.message = std::move(message);
    failure.hint = std::move(hint);
    return false;
}

// Whether `name` is `node`'s field ID (field_id's text), read without making
// that text: its stable ID, or "#r" and its runtime ID in decimal without
// leading zeros. Nothing here allocates or throws.
bool field_named(const FlatNode& node, const std::string_view name) noexcept {
    if (!node.stable_id.empty()) {
        return node.stable_id == name;
    }
    constexpr std::string_view runtime_prefix = "#r";
    if (name.size() <= runtime_prefix.size() || !name.starts_with(runtime_prefix)) {
        return false;
    }
    std::string_view digits = name;
    digits.remove_prefix(runtime_prefix.size());
    if (digits.size() > 1U && digits.front() == '0') {
        return false;
    }
    std::uint64_t runtime_id = 0U;
    // index: the end of the digits view itself, the bound from_chars reads to.
    const char* const end = digits.data() + digits.size();
    const std::from_chars_result parsed = std::from_chars(digits.data(), end, runtime_id, 10);
    const bool named = parsed.ec == std::errc{} && parsed.ptr == end && runtime_id == node.runtime_id;
    return named;
}

// The field named `name` (its ID, "#r<n>" or stable) among `parts`; npos.
std::size_t named_field(std::span<const FlatNode> nodes, const FormParts& parts, std::string_view name) noexcept {
    for (const std::size_t index : parts.fields) {
        if (field_named(nodes[index], name)) {
            return index;
        }
    }
    return no_parent;
}

std::string field_list(std::span<const FlatNode> nodes, const FormParts& parts) {
    std::string listed{};
    for (const std::size_t index : parts.fields) {
        if (!listed.empty()) {
            listed += ", ";
        }
        listed += field_id(nodes[index]);
    }
    return listed.empty() ? std::string("the dialog has no fields") : "its fields: " + listed;
}

bool plan_choice(std::span<const FlatNode> nodes, std::size_t index, const std::string& choice, FieldWrite& write,
                 FieldPlanFailure& failure) {
    const FlatNode& node = nodes[index];
    std::vector<std::size_t> items{};
    fill_choices(nodes, index, items);
    std::size_t found = no_parent;
    for (const std::size_t item : items) {
        if (nodes[item].name == choice) {
            found = item;
            break;
        }
    }
    for (std::size_t item = 0U; found == no_parent && item < items.size(); ++item) {
        if (contains_any_case(nodes[items[item]].name, choice) && nodes[items[item]].name.size() == choice.size()) {
            found = items[item];
        }
    }
    if (found != no_parent) {
        const FlatNode& target = nodes[found];
        write.popup_slot = target.popup_slot;
        write.control_runtime_id = target.control_runtime_id;
        write.virtual_child = target.is_virtual ? target.stable_id : std::string{};
        write.action = has_action(target, SemanticAction::select) ? SemanticAction::select : SemanticAction::press;
        if (!has_action(target, write.action)) {
            return fail_plan(failure, ToolError::unsupported_action, "the choice \"" + choice + "\" cannot be chosen",
                             "act on it with snapshot's actions");
        }
        return true;
    }
    if (has_action(node, SemanticAction::set_value)) {
        write.action = SemanticAction::set_value;
        write.value = choice;
        return true;
    }
    std::string names{};
    for (const std::size_t item : items) {
        if (!names.empty()) {
            names += ", ";
        }
        names += nodes[item].name;
    }
    return fail_plan(failure, ToolError::invalid_arguments, "no choice \"" + choice + "\" in " + field_id(node),
                     names.empty() ? std::string("expand it to see its choices") : "its choices: " + names);
}

} // namespace

std::string field_id(const FlatNode& node) {
    if (!node.stable_id.empty()) {
        return node.stable_id;
    }
    std::string id = "#r" + std::to_string(node.runtime_id);
    return id;
}

void append_tree_form(std::span<const FlatNode> nodes, std::size_t first, std::size_t end, std::string& json) {
    FormParts parts{};
    fill_form_parts(nodes, first, end, parts);
    std::string schema = "{";
    json += "\"form\":{\"fields\":[";
    for (std::size_t index = 0U; index < parts.fields.size(); ++index) {
        if (index != 0U) {
            json += ',';
        }
        append_field(nodes, parts.fields[index], json, schema);
    }
    json += "],\"buttons\":[";
    for (std::size_t index = 0U; index < parts.buttons.size(); ++index) {
        const FlatNode& button = nodes[parts.buttons[index]];
        if (index != 0U) {
            json += ',';
        }
        json += "{\"id\":";
        append_json_string(field_id(button), json);
        json += ",\"label\":";
        append_json_string(button.name, json);
        json += ",\"role\":\"";
        json += button_role(button);
        json += '"';
        if (!has_semantic_state(button.states, SemanticState::enabled)) {
            json += ",\"disabled\":true";
        }
        json += '}';
    }
    json += "],\"schema\":{\"type\":\"object\",\"properties\":";
    json += schema;
    json += "},\"additionalProperties\":false}}";
}

const char* host_dialog_kind(const HostDialogRequest& request) noexcept {
    if (std::holds_alternative<HostOpenFileDialogRequest>(request.payload)) {
        return "open_file";
    }
    if (std::holds_alternative<HostSaveFileDialogRequest>(request.payload)) {
        return "save_file";
    }
    if (std::holds_alternative<HostFolderDialogRequest>(request.payload)) {
        return "folder";
    }
    if (std::holds_alternative<HostColorDialogRequest>(request.payload)) {
        return "color";
    }
    return "message";
}

std::string host_dialog_title(const HostDialogRequest& request) {
    if (const HostMessageDialogRequest* const message = std::get_if<HostMessageDialogRequest>(&request.payload)) {
        return (*message).title;
    }
    if (const HostOpenFileDialogRequest* const open = std::get_if<HostOpenFileDialogRequest>(&request.payload)) {
        return (*open).title.empty() ? std::string("Open") : (*open).title;
    }
    if (const HostSaveFileDialogRequest* const save = std::get_if<HostSaveFileDialogRequest>(&request.payload)) {
        return (*save).title.empty() ? std::string("Save As") : (*save).title;
    }
    if (const HostFolderDialogRequest* const folder = std::get_if<HostFolderDialogRequest>(&request.payload)) {
        return (*folder).title.empty() ? std::string("Choose a folder") : (*folder).title;
    }
    if (const HostColorDialogRequest* const color = std::get_if<HostColorDialogRequest>(&request.payload)) {
        return (*color).title.empty() ? std::string("Colour") : (*color).title;
    }
    return std::string{};
}

std::string host_dialog_summary(const HostDialogRequest& request) {
    std::string text = host_dialog_kind(request);
    text += " \"" + host_dialog_title(request) + "\"";
    if (const HostMessageDialogRequest* const message = std::get_if<HostMessageDialogRequest>(&request.payload)) {
        if (!(*message).message.empty()) {
            text += ": " + (*message).message;
        }
        std::vector<HostDialogChoice> choices{};
        message_choices((*message).buttons, choices);
        text += " (";
        for (std::size_t index = 0U; index < choices.size(); ++index) {
            if (index != 0U) {
                text += ", ";
            }
            text += choice_label(choices[index]);
        }
        text += ')';
        return text;
    }
    std::string folder{};
    const std::vector<HostFileDialogFilter>* filters = nullptr;
    if (const HostOpenFileDialogRequest* const open = std::get_if<HostOpenFileDialogRequest>(&request.payload)) {
        folder = (*open).initial_directory;
        filters = &(*open).filters;
    } else if (const HostSaveFileDialogRequest* const save =
                   std::get_if<HostSaveFileDialogRequest>(&request.payload)) {
        folder = (*save).initial_directory;
        filters = &(*save).filters;
    } else if (const HostFolderDialogRequest* const chooser =
                   std::get_if<HostFolderDialogRequest>(&request.payload)) {
        folder = (*chooser).initial_directory;
    }
    if (!folder.empty()) {
        text += " in " + folder;
    }
    if (filters != nullptr && !(*filters).empty()) {
        text += " (filters";
        for (const HostFileDialogFilter& filter : *filters) {
            text += " " + filter.label;
        }
        text += ')';
    }
    return text;
}

void append_host_form(const HostDialogRequest& request, std::string& json) {
    std::string fields = "[";
    std::string schema = "{";
    std::string buttons = "[";
    if (const HostMessageDialogRequest* const message = std::get_if<HostMessageDialogRequest>(&request.payload)) {
        std::vector<HostDialogChoice> choices{};
        message_choices((*message).buttons, choices);
        for (const HostDialogChoice choice : choices) {
            std::string_view role =
                choice == (*message).default_choice ? std::string_view{"accept"} : std::string_view{"other"};
            if (choice == HostDialogChoice::cancel) {
                role = "cancel";
            }
            append_host_button(host_dialog_choice_name(choice), choice_label(choice), role, buttons);
        }
        json += "\"message\":";
        append_json_string((*message).message, json);
        json += ',';
    } else if (const HostOpenFileDialogRequest* const open =
                   std::get_if<HostOpenFileDialogRequest>(&request.payload)) {
        append_path_field("paths", "Files", (*open).initial_directory, (*open).allow_multiple,
                          (*open).check_file_exists, fields, schema);
        json += "\"suggested_name\":";
        append_json_string((*open).suggested_name, json);
        append_filters((*open).filters, json);
        json += ',';
    } else if (const HostSaveFileDialogRequest* const save =
                   std::get_if<HostSaveFileDialogRequest>(&request.payload)) {
        append_path_field("path", "File name", (*save).initial_directory, false, (*save).check_file_exists, fields,
                          schema);
        fields += ",{\"id\":\"overwrite\",\"label\":\"Replace an existing file\",\"kind\":\"boolean\",\"value\":false,"
                  "\"destructive\":true}";
        schema += ",\"overwrite\":{\"type\":\"boolean\"}";
        json += "\"suggested_name\":";
        append_json_string((*save).suggested_name, json);
        json += ",\"default_extension\":";
        append_json_string((*save).default_extension, json);
        append_filters((*save).filters, json);
        json += ',';
    } else if (const HostFolderDialogRequest* const folder = std::get_if<HostFolderDialogRequest>(&request.payload)) {
        append_path_field("folder", "Folder", (*folder).initial_directory, false, true, fields, schema);
    } else if (const HostColorDialogRequest* const color = std::get_if<HostColorDialogRequest>(&request.payload)) {
        fields += "{\"id\":\"color\",\"label\":\"Colour\",\"kind\":\"color\",\"value\":\"";
        constexpr std::string_view digits = "0123456789ABCDEF";
        fields += '#';
        for (std::int32_t shift = 28; shift >= 0; shift -= 4) {
            fields += digits[((*color).initial_rgba >> static_cast<std::uint32_t>(shift)) & 0xFU];
        }
        fields += (*color).allow_alpha ? "\",\"alpha\":true}" : "\",\"alpha\":false}";
        schema += "\"color\":{\"type\":\"string\",\"pattern\":\"^#[0-9A-Fa-f]{6}([0-9A-Fa-f]{2})?$\"}";
    }
    if (buttons.size() == 1U) {
        append_host_button("accept", "OK", "accept", buttons);
        append_host_button("cancel", "Cancel", "cancel", buttons);
    }
    const bool file = std::holds_alternative<HostOpenFileDialogRequest>(request.payload) ||
                      std::holds_alternative<HostSaveFileDialogRequest>(request.payload);
    if (file) {
        fields += ",{\"id\":\"filter\",\"label\":\"File type\",\"kind\":\"choice\",\"description\":\"an index into "
                  "filters\"}";
        schema += ",\"filter\":{\"type\":\"integer\",\"minimum\":0}";
    }
    fields += ']';
    buttons += ']';
    json += "\"form\":{\"fields\":";
    json += fields;
    json += ",\"buttons\":";
    json += buttons;
    json += ",\"schema\":{\"type\":\"object\",\"properties\":";
    json += schema;
    json += "},\"additionalProperties\":false}}";
}

bool plan_field_writes(std::span<const FlatNode> nodes, std::size_t first, std::size_t end, const JsonValue& fields,
                       std::vector<FieldWrite>& writes, FieldPlanFailure& failure) {
    writes.clear();
    FormParts parts{};
    fill_form_parts(nodes, first, end, parts);
    if (fields.kind != JsonKind::object) {
        return fail_plan(failure, ToolError::invalid_arguments, "fields is an object of field id to value",
                         field_list(nodes, parts));
    }
    for (std::size_t member = 0U; member < fields.names.size() && member < fields.items.size(); ++member) {
        const std::string& name = fields.names[member];
        const JsonValue& value = fields.items[member];
        const std::size_t index = named_field(nodes, parts, name);
        if (index == no_parent) {
            return fail_plan(failure, ToolError::not_found, "the dialog has no field " + name,
                             field_list(nodes, parts));
        }
        const FlatNode& node = nodes[index];
        const FieldKind kind = field_kind(node);
        if (kind == FieldKind::password) {
            return fail_plan(failure, ToolError::protected_content,
                             name + " is a password field: its value is never set or read through a form",
                             "focus it with act focus and type with keyboard text");
        }
        if (!visible_and_enabled(node)) {
            return fail_plan(failure, ToolError::disabled, name + " is disabled or hidden", std::string{});
        }
        if (has_semantic_state(node.states, SemanticState::read_only)) {
            return fail_plan(failure, ToolError::disabled, name + " is read only", std::string{});
        }
        FieldWrite write{};
        write.field = name;
        write.popup_slot = node.popup_slot;
        write.control_runtime_id = node.control_runtime_id;
        write.virtual_child = node.is_virtual ? node.stable_id : std::string{};
        switch (kind) {
        case FieldKind::text: {
            if (value.kind != JsonKind::string) {
                return fail_plan(failure, ToolError::invalid_arguments, name + " takes text", std::string{});
            }
            if (!has_action(node, SemanticAction::set_value)) {
                return fail_plan(failure, ToolError::unsupported_action, name + " takes no value",
                                 "type into it with keyboard");
            }
            write.action = SemanticAction::set_value;
            write.value = value.text;
            break;
        }
        case FieldKind::number: {
            double number = 0.0;
            if (!number_value(value, number)) {
                return fail_plan(failure, ToolError::invalid_arguments, name + " takes a number", std::string{});
            }
            if (node.has_range && (number < node.minimum_value || number > node.maximum_value)) {
                std::string range{};
                append_number_text(node.minimum_value, range);
                range += " to ";
                append_number_text(node.maximum_value, range);
                return fail_plan(failure, ToolError::invalid_arguments, name + " is " + range,
                                 node.unit.empty() ? std::string{} : "in " + node.unit);
            }
            if (!has_action(node, SemanticAction::set_value)) {
                return fail_plan(failure, ToolError::unsupported_action, name + " takes no value",
                                 "use act increment or decrement on it");
            }
            write.action = SemanticAction::set_value;
            append_number_text(number, write.value);
            break;
        }
        case FieldKind::boolean: {
            if (value.kind != JsonKind::boolean) {
                return fail_plan(failure, ToolError::invalid_arguments, name + " takes true or false",
                                 std::string{});
            }
            // Pressed only when it changes, as the user clicks it.
            if (has_semantic_state(node.states, SemanticState::checked) == value.boolean) {
                continue;
            }
            if (!has_action(node, SemanticAction::press)) {
                return fail_plan(failure, ToolError::unsupported_action, name + " cannot be toggled",
                                 std::string{});
            }
            write.action = SemanticAction::press;
            break;
        }
        case FieldKind::choice: {
            if (value.kind != JsonKind::string) {
                return fail_plan(failure, ToolError::invalid_arguments, name + " takes one of its choices",
                                 std::string{});
            }
            if (!plan_choice(nodes, index, value.text, write, failure)) {
                return false;
            }
            break;
        }
        case FieldKind::password:
        case FieldKind::none:
        default:
            // A kind outside the enumeration is no field either.
            return fail_plan(failure, ToolError::invalid_arguments, name + " is no field", std::string{});
        }
        writes.push_back(std::move(write));
    }
    return true;
}

std::size_t find_form_button(std::span<const FlatNode> nodes, std::size_t first, std::size_t end,
                             std::string_view button) {
    FormParts parts{};
    fill_form_parts(nodes, first, end, parts);
    for (const std::size_t index : parts.buttons) {
        const FlatNode& node = nodes[index];
        const bool by_role = (button == "accept" && node.default_button) || (button == "cancel" && node.cancel_button);
        if (by_role || field_id(node) == button) {
            return index;
        }
    }
    // A dialog without marked buttons: for accept its only button or one
    // named OK, for cancel one named Cancel.
    if (button == "accept") {
        if (parts.buttons.size() == 1U) {
            return parts.buttons.front();
        }
        for (const std::size_t index : parts.buttons) {
            if (nodes[index].name == "OK" || nodes[index].name == "Ok") {
                return index;
            }
        }
    }
    if (button == "cancel") {
        for (const std::size_t index : parts.buttons) {
            if (nodes[index].name == "Cancel") {
                return index;
            }
        }
    }
    return no_parent;
}

std::string button_list(std::span<const FlatNode> nodes, std::size_t first, std::size_t end) {
    FormParts parts{};
    fill_form_parts(nodes, first, end, parts);
    std::string listed{};
    for (const std::size_t index : parts.buttons) {
        if (!listed.empty()) {
            listed += ", ";
        }
        listed += field_id(nodes[index]) + " (" + nodes[index].name + ")";
    }
    return listed.empty() ? std::string("the dialog has no buttons") : "its buttons: accept, cancel, " + listed;
}

bool read_host_answer(const JsonValue* fields, const JsonValue& arguments, ModelDialogAnswer& answer,
                      std::string& error) {
    answer = ModelDialogAnswer{};
    if (fields != nullptr) {
        for (const std::string& name : (*fields).names) {
            const bool known = name == "paths" || name == "path" || name == "folder" || name == "color" ||
                               name == "filter" || name == "overwrite";
            if (!known) {
                error = "a host dialog has no field " + name + ": its fields are path, paths, folder, color, "
                        "filter and overwrite, as its form names them";
                return false;
            }
        }
        if (const JsonValue* const paths = (*fields).find("paths")) {
            if ((*paths).kind != JsonKind::array) {
                error = "paths is a list of paths";
                return false;
            }
            for (const JsonValue& item : (*paths).items) {
                if (item.kind != JsonKind::string) {
                    error = "paths is a list of paths";
                    return false;
                }
                answer.paths.push_back(item.text);
            }
        }
        for (const std::string_view name : {std::string_view("path"), std::string_view("folder")}) {
            const JsonValue* const path = (*fields).find(name);
            if (path == nullptr) {
                continue;
            }
            if ((*path).kind != JsonKind::string) {
                error = std::string(name) + " is a path";
                return false;
            }
            answer.paths.push_back((*path).text);
        }
        if (const JsonValue* const color = (*fields).find("color")) {
            std::uint32_t rgba = 0U;
            if ((*color).kind != JsonKind::string || !parse_rgba((*color).text, rgba)) {
                error = "color is #RRGGBB or #RRGGBBAA";
                return false;
            }
            answer.rgba = stxlib::Optional<std::uint32_t>::of(rgba);
        }
        if (const JsonValue* const filter = (*fields).find("filter")) {
            double index = 0.0;
            // Whole: no fractional part (modf's is exactly zero for an integer).
            double integral = 0.0;
            const bool whole = number_value(*filter, index) && index >= 0.0 && index < 4096.0 &&
                               std::modf(index, &integral) == 0.0;
            if (!whole) {
                error = "filter is an index into the dialog's filters";
                return false;
            }
            answer.filter = stxlib::Optional<std::size_t>::of(static_cast<std::size_t>(index));
        }
        const std::optional<bool> overwrite = boolean_member(*fields, "overwrite");
        answer.overwrite = overwrite.has_value() && *overwrite;
    }
    const std::optional<std::string> button = text_member(arguments, "button");
    if (button.has_value()) {
        if (*button == "cancel") {
            answer.cancel = true;
        } else if (*button != "accept" && !choice_named(*button, answer.choice)) {
            error = "a host dialog's buttons are accept, cancel, or a message's choice (ok, yes, no, retry, abort, "
                    "ignore, try_again, continue)";
            return false;
        }
    }
    return true;
}

} // namespace gui_forms::automation::detail
