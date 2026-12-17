#include "gui_forms/semantics.hpp"

#include "../../failure/proven_calls.hpp"
#include "../../json/json_text/json_text.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace gui_forms {
namespace {

using detail::append_json_string;

// The snapshot's JSON text, built in a string (no stream: numbers never
// follow a locale). Integers are written as std::to_string writes them,
// doubles as detail::JsonNumber.
struct JsonOut final {
    std::string text{};
};

JsonOut& operator<<(JsonOut& out, const char* const piece) {
    if (piece != nullptr) {
        out.text.append(piece);
    }
    return out;
}
JsonOut& operator<<(JsonOut& out, const char piece) {
    out.text.push_back(piece);
    return out;
}
JsonOut& operator<<(JsonOut& out, const detail::JsonNumber number) {
    detail::append_json_number(out.text, number);
    return out;
}
template <typename Integer>
    requires(std::is_integral_v<Integer> && !std::is_same_v<Integer, bool> && !std::is_same_v<Integer, char>)
JsonOut& operator<<(JsonOut& out, const Integer value) {
    out.text.append(std::to_string(value));
    return out;
}

// Whether an offset lies past `end` (fill_semantic_text_boundaries).
struct OffsetPast final {
    Utf8Offset end;
    bool operator()(Utf8Offset offset) const noexcept { return end < offset; }
};

// Appends `,"name":value`, or `,"name":null` when the field is absent.
void append_count(JsonOut& stream, const char* name, const stxlib::Optional<std::size_t>& value) {
    stream << ",\"" << name << "\":";
    const std::size_t* const count = value.value();
    if (count != nullptr) {
        stream << *count;
    } else {
        stream << "null";
    }
}
void append_number(JsonOut& stream, const char* name, const stxlib::Optional<double>& value) {
    stream << ",\"" << name << "\":";
    const double* const number = value.value();
    if (number != nullptr) {
        stream << detail::JsonNumber{*number};
    } else {
        stream << "null";
    }
}

// Appends `,"name":["first","second"]`.
void append_string_list(JsonOut& stream, const char* name, const std::vector<std::string>& values) {
    stream << ",\"" << name << "\":[";
    for (std::size_t index = 0U; index < values.size(); ++index) {
        if (index != 0U) {
            stream << ',';
        }
        append_json_string(stream.text, values[index]);
    }
    stream << ']';
}

void append_scroll_axis(JsonOut& stream, const SemanticScrollAxis& axis) {
    stream << "{\"scrolls\":" << (axis.scrolls ? "true" : "false") << ",\"position\":"
           << detail::JsonNumber{axis.position} << ",\"view_size\":" << detail::JsonNumber{axis.view_size} << '}';
}

// The node facts of the gui-study handoff (semantic_types.hpp), after the
// fields before them.
void append_node_facts(JsonOut& stream, const SemanticNode& node) {
    append_string_list(stream, "shortcuts", node.shortcuts);
    stream << ",\"language\":";
    append_json_string(stream.text, node.language);
    append_count(stream, "current_length", node.current_length);
    append_count(stream, "maximum_length", node.maximum_length);
    append_string_list(stream, "described_by", node.described_by);
    stream << ",\"error_by\":";
    append_json_string(stream.text, node.error_by);
    append_string_list(stream, "controlled_nodes", node.controlled_nodes);
    append_string_list(stream, "controlled_by", node.controlled_by);
    stream << ",\"item_status\":";
    append_json_string(stream.text, node.item_status);
    stream << ",\"item_type\":";
    append_json_string(stream.text, node.item_type);
    stream << ",\"landmark\":";
    append_json_string(stream.text, semantic_landmark_name(node.landmark));
    stream << ",\"peripheral\":" << (node.peripheral ? "true" : "false");
    stream << ",\"custom_actions\":[";
    for (std::size_t index = 0U; index < node.custom_actions.size(); ++index) {
        if (index != 0U) {
            stream << ',';
        }
        stream << "{\"id\":";
        append_json_string(stream.text, node.custom_actions[index].id);
        stream << ",\"label\":";
        append_json_string(stream.text, node.custom_actions[index].label);
        stream << '}';
    }
    stream << "],\"scroll\":";
    const SemanticScroll* const scroll = node.scroll.value();
    if (scroll != nullptr) {
        stream << "{\"horizontal\":";
        append_scroll_axis(stream, (*scroll).horizontal);
        stream << ",\"vertical\":";
        append_scroll_axis(stream, (*scroll).vertical);
        stream << '}';
    } else {
        stream << "null";
    }
    // Written only where a debug build recorded it, so a release snapshot
    // carries no source paths.
    if (!node.source_file.empty()) {
        stream << ",\"source_file\":";
        append_json_string(stream.text, node.source_file);
        stream << ",\"source_line\":" << node.source_line;
    }
}

// Recurses once per semantic level: at most the control nesting limit
// (64) plus maximum_virtual_semantic_depth (16) levels, both enforced
// before a snapshot is published (semantic_types.hpp).
// recursion-bound: maximum_control_tree_depth + maximum_virtual_semantic_depth; stack 96 bytes per level
void append_node(JsonOut& stream, const SemanticNode& node) {
    stream << "{\"runtime_id\":" << node.runtime_id << ",\"stable_id\":";
    append_json_string(stream.text, node.stable_id);
    stream << ",\"role\":";
    append_json_string(stream.text, semantic_role_name(node.role));
    stream << ",\"name\":";
    append_json_string(stream.text, node.name);
    stream << ",\"value\":";
    append_json_string(stream.text, node.value);
    stream << ",\"description\":";
    append_json_string(stream.text, node.description);
    stream << ",\"numeric_value\":";
    if (node.numeric_value.present()) {
        stream << detail::JsonNumber{*node.numeric_value.value()};
    } else {
        stream << "null";
    }
    stream << ",\"minimum_value\":";
    if (node.minimum_value.present()) {
        stream << detail::JsonNumber{*node.minimum_value.value()};
    } else {
        stream << "null";
    }
    stream << ",\"maximum_value\":";
    if (node.maximum_value.present()) {
        stream << detail::JsonNumber{*node.maximum_value.value()};
    } else {
        stream << "null";
    }
    stream << ",\"position_in_set\":";
    if (node.position_in_set.present()) {
        stream << *node.position_in_set.value();
    } else {
        stream << "null";
    }
    stream << ",\"set_size\":";
    if (node.set_size.present()) {
        stream << *node.set_size.value();
    } else {
        stream << "null";
    }
    stream << ",\"has_popup\":" << (node.has_popup ? "true" : "false");
    stream << ",\"controlled_panel\":";
    append_json_string(stream.text, node.controlled_panel);
    stream << ",\"orientation\":";
    if (node.orientation.present()) {
        append_json_string(stream.text, semantic_orientation_name(*node.orientation.value()));
    } else {
        stream << "null";
    }
    append_count(stream, "level", node.level);
    stream << ",\"modal\":" << (node.modal ? "true" : "false");
    append_count(stream, "row_index", node.row_index);
    append_count(stream, "column_index", node.column_index);
    append_count(stream, "row_count", node.row_count);
    append_count(stream, "column_count", node.column_count);
    stream << ",\"access_key\":";
    append_json_string(stream.text, node.access_key);
    append_number(stream, "small_step", node.small_step);
    append_number(stream, "large_step", node.large_step);
    stream << ",\"text_selection\":";
    if (node.text_selection.present()) {
        stream << "{\"anchor\":" << (*node.text_selection.value()).anchor.value() << ",\"caret\":"
               << (*node.text_selection.value()).caret.value() << '}';
    } else {
        stream << "null";
    }
    stream << ",\"multiline\":" << (node.multiline ? "true" : "false");
    stream << ",\"tool_tip\":";
    append_json_string(stream.text, node.tool_tip);
    stream << ",\"announces_on_appearance\":" << (node.announces_on_appearance ? "true" : "false");
    stream << ",\"unit\":";
    append_json_string(stream.text, node.unit);
    stream << ",\"labelled_by\":";
    append_json_string(stream.text, node.labelled_by);
    stream << ",\"validation_message\":";
    append_json_string(stream.text, node.validation_message);
    stream << ",\"dialog_button\":";
    append_json_string(stream.text, semantic_dialog_button_name(node.dialog_button));
    stream << ",\"label_for\":";
    append_json_string(stream.text, node.label_for);
    stream << ",\"placeholder\":";
    append_json_string(stream.text, node.placeholder);
    stream << ",\"assertive\":" << (node.assertive ? "true" : "false");
    append_node_facts(stream, node);
    stream << ",\"clipped\":" << (node.clipped ? "true" : "false");
    stream << ",\"bounds\":[" << detail::JsonNumber{node.bounds.x} << ',' << detail::JsonNumber{node.bounds.y}
           << ',' << detail::JsonNumber{node.bounds.width} << ',' << detail::JsonNumber{node.bounds.height} << ']';
    // Written only under a contain or cover (stage VA), so a snapshot of a
    // window that scales nothing reads as before.
    if (node.effective_scale != 1.0) {
        stream << ",\"effective_scale\":" << detail::JsonNumber{node.effective_scale};
    }
    stream << ",\"states\":" << static_cast<std::uint32_t>(node.states) << ",\"actions\":[";
    for (std::size_t index = 0; index < node.actions.size(); ++index) {
        if (index != 0U) {
            stream << ',';
        }
        append_json_string(stream.text, semantic_action_name(node.actions[index]));
    }
    stream << "],\"children\":[";
    for (std::size_t index = 0; index < node.children.size(); ++index) {
        if (index != 0U) {
            stream << ',';
        }
        append_node(stream, node.children[index]);
    }
    stream << "]}";
}

} // namespace

const char* semantic_role_name(SemanticRole role) noexcept {
    switch (role) {
    case SemanticRole::generic: return "generic";
    case SemanticRole::group: return "group";
    case SemanticRole::static_text: return "static_text";
    case SemanticRole::button: return "button";
    case SemanticRole::check_box: return "check_box";
    case SemanticRole::radio_button: return "radio_button";
    case SemanticRole::toolbar: return "toolbar";
    case SemanticRole::radio_group: return "radio_group";
    case SemanticRole::link: return "link";
    case SemanticRole::text_box: return "text_box";
    case SemanticRole::list: return "list";
    case SemanticRole::list_item: return "list_item";
    case SemanticRole::check_list_item: return "check_list_item";
    case SemanticRole::combo_box: return "combo_box";
    case SemanticRole::slider: return "slider";
    case SemanticRole::scroll_bar: return "scroll_bar";
    case SemanticRole::progress_bar: return "progress_bar";
    case SemanticRole::image: return "image";
    case SemanticRole::tab_group: return "tab_group";
    case SemanticRole::tab: return "tab";
    case SemanticRole::split_pane: return "split_pane";
    case SemanticRole::numeric_field: return "numeric_field";
    case SemanticRole::tool_tip: return "tool_tip";
    case SemanticRole::date_picker: return "date_picker";
    case SemanticRole::calendar: return "calendar";
    case SemanticRole::date_cell: return "date_cell";
    case SemanticRole::property_grid: return "property_grid";
    case SemanticRole::property_group: return "property_group";
    case SemanticRole::property_row: return "property_row";
    case SemanticRole::menu_bar: return "menu_bar";
    case SemanticRole::menu_bar_item: return "menu_bar_item";
    case SemanticRole::menu: return "menu";
    case SemanticRole::menu_item: return "menu_item";
    case SemanticRole::separator: return "separator";
    case SemanticRole::split_button: return "split_button";
    case SemanticRole::menu_button: return "menu_button";
    case SemanticRole::pane: return "pane";
    case SemanticRole::tab_panel: return "tab_panel";
    case SemanticRole::tree: return "tree";
    case SemanticRole::tree_item: return "tree_item";
    case SemanticRole::table: return "table";
    case SemanticRole::row: return "row";
    case SemanticRole::cell: return "cell";
    case SemanticRole::column_header: return "column_header";
    case SemanticRole::row_header: return "row_header";
    case SemanticRole::tree_grid: return "tree_grid";
    case SemanticRole::dialog: return "dialog";
    case SemanticRole::status_bar: return "status_bar";
    case SemanticRole::live_region: return "live_region";
    case SemanticRole::meter: return "meter";
    case SemanticRole::toggle_switch: return "toggle_switch";
    case SemanticRole::search_box: return "search_box";
    case SemanticRole::figure: return "figure";
    case SemanticRole::document: return "document";
    case SemanticRole::heading: return "heading";
    case SemanticRole::count: return "generic";
    }
    return "generic";
}

const char* semantic_action_name(SemanticAction action) noexcept {
    switch (action) {
    case SemanticAction::focus: return "focus";
    case SemanticAction::press: return "press";
    case SemanticAction::select: return "select";
    case SemanticAction::increment: return "increment";
    case SemanticAction::decrement: return "decrement";
    case SemanticAction::expand: return "expand";
    case SemanticAction::collapse: return "collapse";
    case SemanticAction::show_menu: return "show_menu";
    case SemanticAction::set_value: return "set_value";
    case SemanticAction::close: return "close";
    case SemanticAction::scroll: return "scroll";
    case SemanticAction::custom: return "custom";
    case SemanticAction::count: return "unknown";
    }
    return "unknown";
}

const char* semantic_orientation_name(SemanticOrientation orientation) noexcept {
    switch (orientation) {
    case SemanticOrientation::horizontal: return "horizontal";
    case SemanticOrientation::vertical: return "vertical";
    }
    return "horizontal";
}

const char* semantic_dialog_button_name(SemanticDialogButton button) noexcept {
    switch (button) {
    case SemanticDialogButton::none: return "none";
    case SemanticDialogButton::accept: return "accept";
    case SemanticDialogButton::cancel: return "cancel";
    }
    return "none";
}

const char* semantic_landmark_name(SemanticLandmark landmark) noexcept {
    switch (landmark) {
    case SemanticLandmark::none: return "none";
    case SemanticLandmark::main: return "main";
    case SemanticLandmark::navigation: return "navigation";
    case SemanticLandmark::search: return "search";
    case SemanticLandmark::form: return "form";
    case SemanticLandmark::region: return "region";
    }
    return "none";
}

const char* semantic_scroll_amount_name(SemanticScrollAmount amount) noexcept {
    switch (amount) {
    case SemanticScrollAmount::large_decrement: return "large_decrement";
    case SemanticScrollAmount::small_decrement: return "small_decrement";
    case SemanticScrollAmount::none: return "none";
    case SemanticScrollAmount::small_increment: return "small_increment";
    case SemanticScrollAmount::large_increment: return "large_increment";
    }
    return "none";
}

namespace {

// The amounts in declaration order, for the parser.
constexpr std::array<SemanticScrollAmount, 5> scroll_amounts{
    SemanticScrollAmount::large_decrement, SemanticScrollAmount::small_decrement, SemanticScrollAmount::none,
    SemanticScrollAmount::small_increment, SemanticScrollAmount::large_increment,
};

void append_scroll_axis_request(std::string& text, SemanticScrollAmount amount, const stxlib::Optional<double>& percent) {
    const double* const at = percent.value();
    if (at == nullptr) {
        text += semantic_scroll_amount_name(amount);
        return;
    }
    std::array<char, 32> buffer{};
    // index: the buffer's own end, the bound to_chars writes to.
    const std::to_chars_result written = std::to_chars(buffer.data(), buffer.data() + buffer.size(), *at);
    text.append(buffer.data(), static_cast<std::size_t>(written.ptr - buffer.data()));
    text += '%';
}

// One axis of a scroll request: an amount's name or a percentage.
bool parse_scroll_axis(std::string_view text, SemanticScrollAmount& amount, stxlib::Optional<double>& percent) noexcept {
    if (!text.empty() && text.back() == '%') {
        const std::string_view digits = text_slice(text, 0U, text.size() - 1U);
        double value = 0.0;
        // index: the view's own end, the bound from_chars reads to.
        const std::from_chars_result parsed = std::from_chars(digits.data(), digits.data() + digits.size(), value);
        // index: the digits view's own end, which a whole read stops at.
        const bool whole = parsed.ec == std::errc{} && parsed.ptr == digits.data() + digits.size();
        if (!whole || !std::isfinite(value) || value < 0.0 || value > 100.0) {
            return false;
        }
        amount = SemanticScrollAmount::none;
        percent.set(value);
        return true;
    }
    for (const SemanticScrollAmount candidate : scroll_amounts) {
        if (text == semantic_scroll_amount_name(candidate)) {
            amount = candidate;
            percent.reset();
            return true;
        }
    }
    return false;
}

} // namespace

std::string semantic_scroll_request_text(const SemanticScrollRequest& request) {
    std::string text = "h=";
    append_scroll_axis_request(text, request.horizontal, request.horizontal_percent);
    text += ";v=";
    append_scroll_axis_request(text, request.vertical, request.vertical_percent);
    return text;
}

bool parse_semantic_scroll_request(std::string_view text, SemanticScrollRequest& request) noexcept {
    const std::size_t separator = text.find(';');
    if (separator == std::string_view::npos || !text.starts_with("h=") ||
        text_slice(text, separator, 3U) != ";v=") {
        return false;
    }
    SemanticScrollRequest parsed{};
    // separator >= 2: the text starts "h=" and its first ';' follows it.
    const std::string_view horizontal = text_slice(text, 2U, separator - 2U);
    const std::string_view vertical = text_slice(text, separator + 3U);
    if (!parse_scroll_axis(horizontal, parsed.horizontal, parsed.horizontal_percent) ||
        !parse_scroll_axis(vertical, parsed.vertical, parsed.vertical_percent)) {
        return false;
    }
    request = parsed;
    return true;
}

bool semantic_node_scrolls(const SemanticNode& node) noexcept {
    const SemanticScroll* const scroll = node.scroll.value();
    const bool scrolls = scroll != nullptr && ((*scroll).horizontal.scrolls || (*scroll).vertical.scrolls);
    return scrolls;
}

const SemanticCustomAction* find_semantic_custom_action(const SemanticNode& node, std::string_view id) noexcept {
    for (const SemanticCustomAction& action : node.custom_actions) {
        if (action.id == id) {
            return &action;
        }
    }
    return nullptr;
}

namespace {

void append_description_part(std::string& text, std::string_view part) {
    if (part.empty()) {
        return;
    }
    if (!text.empty()) {
        text += ", ";
    }
    text += part;
}

} // namespace

std::string semantic_extended_description(const SemanticNode& node) {
    std::string text = node.description;
    append_description_part(text, node.item_status);
    append_description_part(text, node.item_type);
    const std::size_t* const length = node.current_length.value();
    const std::size_t* const limit = node.maximum_length.value();
    if (length != nullptr && limit != nullptr) {
        const std::string counted = std::to_string(*length) + " of " + std::to_string(*limit) + " characters";
        append_description_part(text, counted);
    }
    return text;
}

namespace {

// A key's name in a chord's text, or empty for a key without one. Letters
// and digits are their upper-case character; the rest are named as the
// platform's menus write them.
std::string_view shortcut_key_name(std::uint32_t key) noexcept {
    constexpr std::string_view letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    constexpr std::string_view digits = "1234567890";
    if (key >= PhysicalKey::a && key <= PhysicalKey::z) {
        return text_slice(letters, key - PhysicalKey::a, 1U);
    }
    // HID usages 0x1E to 0x27 are 1 to 9, then 0.
    if (key >= 0x1EU && key <= 0x27U) {
        return text_slice(digits, key - 0x1EU, 1U);
    }
    if (key >= PhysicalKey::f1 && key <= PhysicalKey::f12) {
        constexpr std::array<std::string_view, 12> functions{"F1", "F2", "F3", "F4", "F5", "F6",
                                                             "F7", "F8", "F9", "F10", "F11", "F12"};
        // index: f1 <= key <= f12, checked above: twelve names.
        return functions[key - PhysicalKey::f1];
    }
#if defined(__APPLE__)
    switch (key) {
    case PhysicalKey::enter: return "\u21A9";
    case PhysicalKey::escape: return "\u238B";
    case PhysicalKey::backspace: return "\u232B";
    case PhysicalKey::tab: return "\u21E5";
    case PhysicalKey::space: return "Space";
    case PhysicalKey::delete_forward: return "\u2326";
    case PhysicalKey::home: return "\u2196";
    case PhysicalKey::end: return "\u2198";
    case PhysicalKey::page_up: return "\u21DE";
    case PhysicalKey::page_down: return "\u21DF";
    case PhysicalKey::left: return "\u2190";
    case PhysicalKey::right: return "\u2192";
    case PhysicalKey::up: return "\u2191";
    case PhysicalKey::down: return "\u2193";
    default: break;
    }
#else
    switch (key) {
    case PhysicalKey::enter: return "Enter";
    case PhysicalKey::escape: return "Esc";
    case PhysicalKey::backspace: return "Backspace";
    case PhysicalKey::tab: return "Tab";
    case PhysicalKey::space: return "Space";
    case PhysicalKey::delete_forward: return "Del";
    case PhysicalKey::insert: return "Ins";
    case PhysicalKey::home: return "Home";
    case PhysicalKey::end: return "End";
    case PhysicalKey::page_up: return "PgUp";
    case PhysicalKey::page_down: return "PgDn";
    case PhysicalKey::left: return "Left";
    case PhysicalKey::right: return "Right";
    case PhysicalKey::up: return "Up";
    case PhysicalKey::down: return "Down";
    default: break;
    }
#endif
    switch (key) {
    case PhysicalKey::minus: return "-";
    case PhysicalKey::equal: return "=";
    case PhysicalKey::slash: return "/";
    case PhysicalKey::keypad_minus: return "Num -";
    case PhysicalKey::keypad_plus: return "Num +";
    default: return {};
    }
}

bool holds_modifier(Modifier held, Modifier wanted) noexcept {
    const bool holds = (held & wanted) != Modifier::none;
    return holds;
}

} // namespace

std::string semantic_shortcut_text(std::uint32_t physical_key, Modifier modifiers) {
    const std::string_view key = shortcut_key_name(physical_key);
    std::string text{};
    if (key.empty()) {
        return text;
    }
#if defined(__APPLE__)
    // AppKit's menu order: Control, Option, Shift, Command, then the key.
    if (holds_modifier(modifiers, Modifier::control)) {
        text += "\u2303";
    }
    if (holds_modifier(modifiers, Modifier::alt)) {
        text += "\u2325";
    }
    if (holds_modifier(modifiers, Modifier::shift)) {
        text += "\u21E7";
    }
    if (holds_modifier(modifiers, Modifier::meta)) {
        text += "\u2318";
    }
#else
    // The Windows menu order: Ctrl, Alt, Shift, then the key; the logo key
    // first, as Windows writes Win+E.
    if (holds_modifier(modifiers, Modifier::meta)) {
#if defined(_WIN32)
        text += "Win+";
#else
        text += "Super+";
#endif
    }
    if (holds_modifier(modifiers, Modifier::control)) {
        text += "Ctrl+";
    }
    if (holds_modifier(modifiers, Modifier::alt)) {
        text += "Alt+";
    }
    if (holds_modifier(modifiers, Modifier::shift)) {
        text += "Shift+";
    }
#endif
    text += key;
    return text;
}

const std::string& semantic_help_text(const SemanticNode& node) noexcept {
    const bool invalid = has_semantic_state(node.states, SemanticState::invalid);
    if (invalid && !node.validation_message.empty()) {
        return node.validation_message;
    }
    return node.description;
}

const char* semantic_text_result_name(SemanticTextResult result) noexcept {
    switch (result) {
    case SemanticTextResult::done: return "done";
    case SemanticTextResult::stale_identity: return "stale_identity";
    case SemanticTextResult::during_paint: return "during_paint";
    case SemanticTextResult::outside_focus_scope: return "outside_focus_scope";
    case SemanticTextResult::no_text: return "no_text";
    case SemanticTextResult::off_boundary: return "off_boundary";
    }
    return "unknown";
}

const char* semantic_text_unit_name(SemanticTextUnit unit) noexcept {
    switch (unit) {
    case SemanticTextUnit::character: return "character";
    case SemanticTextUnit::word: return "word";
    case SemanticTextUnit::line: return "line";
    case SemanticTextUnit::paragraph: return "paragraph";
    case SemanticTextUnit::document: return "document";
    }
    return "unknown";
}

namespace {

// Appends the boundaries inside `value` that `unit` moves by, unsorted and
// possibly repeated; the caller adds the two ends and orders them.
void append_inner_boundaries(const SemanticTextLayout& layout, std::string_view value, SemanticTextUnit unit,
                             std::vector<Utf8Offset>& boundaries) {
    switch (unit) {
    case SemanticTextUnit::character:
        for (const SemanticTextGrapheme& grapheme : layout.graphemes) {
            boundaries.push_back(grapheme.range.start);
            boundaries.push_back(grapheme.range.end);
        }
        return;
    case SemanticTextUnit::word:
        boundaries.insert(boundaries.end(), layout.word_starts.begin(), layout.word_starts.end());
        return;
    case SemanticTextUnit::line:
        for (const SemanticTextLine& line : layout.lines) {
            boundaries.push_back(line.range.start);
        }
        return;
    case SemanticTextUnit::paragraph:
        for (std::size_t index = 0U; index < value.size(); ++index) {
            if (value[index] == '\n') {
                boundaries.push_back(Utf8Offset{index + 1U});
            }
        }
        return;
    case SemanticTextUnit::document:
        // The whole text is one unit: only its two ends.
        return;
    }
    // A unit outside the enumeration moves by the whole text, as document does.
    return;
}

} // namespace

void fill_semantic_text_boundaries(const SemanticTextLayout& layout, std::string_view value,
                                   SemanticTextUnit unit, std::vector<Utf8Offset>& boundaries) {
    boundaries.clear();
    const Utf8Offset start{0U};
    const Utf8Offset end{value.size()};
    boundaries.push_back(start);
    append_inner_boundaries(layout, value, unit, boundaries);
    boundaries.push_back(end);
    // A layout read for other text could hold offsets past this value's
    // end; they are no boundaries of it.
    const std::vector<Utf8Offset>::iterator past =
        std::remove_if(boundaries.begin(), boundaries.end(), OffsetPast{end});
    boundaries.erase(past, boundaries.end());
    std::sort(boundaries.begin(), boundaries.end());
    const std::vector<Utf8Offset>::iterator repeated = std::unique(boundaries.begin(), boundaries.end());
    boundaries.erase(repeated, boundaries.end());
}

const char* semantic_state_name(SemanticState state) noexcept {
    switch (state) {
    case SemanticState::none: return "none";
    case SemanticState::enabled: return "enabled";
    case SemanticState::visible: return "visible";
    case SemanticState::focusable: return "focusable";
    case SemanticState::focused: return "focused";
    case SemanticState::selected: return "selected";
    case SemanticState::checked: return "checked";
    case SemanticState::mixed: return "mixed";
    case SemanticState::read_only: return "read_only";
    case SemanticState::expanded: return "expanded";
    case SemanticState::busy: return "busy";
    case SemanticState::protected_content: return "protected_content";
    case SemanticState::invalid: return "invalid";
    case SemanticState::checkable: return "checkable";
    case SemanticState::multiselectable: return "multiselectable";
    case SemanticState::required: return "required";
    }
    return "none";
}

namespace {
// The admitted node fields beyond the basic ones every node has: RB-22,
// DK-40, the stage A vocabulary (12.13), the plain tooltip (owner,
// 2026-10-28), the announcement on appearance (owner, 2026-11-08) and the
// form fields (the MCP dialogs design, M9, accepted 2026-12-11) and the
// relation and announcement fields of the 1.0.9 accessibility fit and the
// node facts of the gui-study handoff, in that order.
constexpr const char* semantic_field_table[] = {
    "position_in_set", "set_size", "has_popup", "controlled_panel", "orientation",
    "level", "modal", "row_index", "column_index", "row_count", "column_count", "access_key",
    "small_step", "large_step", "text_selection", "multiline", "tool_tip",
    "announces_on_appearance", "unit", "labelled_by", "validation_message", "dialog_button",
    "label_for", "placeholder", "assertive", "clipped",
    "shortcuts", "language", "current_length", "maximum_length", "described_by", "error_by",
    "controlled_nodes", "controlled_by", "item_status", "item_type", "landmark", "peripheral",
    "custom_actions", "scroll", "source_file", "source_line",
};
} // namespace

std::span<const char* const> semantic_field_names() noexcept {
    const std::span<const char* const> names(semantic_field_table);
    return names;
}

std::string SemanticSnapshot::to_json() const {
    // Numbers in no locale whatever the program's global one; each double is
    // written as a JsonNumber, round-trip or null (A-gf-core-11-F1).
    JsonOut stream{};
    stream << "{\"generation\":" << generation << ",\"node_count\":"
           << node_count << ",\"roots\":[";
    for (std::size_t index = 0; index < roots.size(); ++index) {
        if (index != 0U) {
            stream << ',';
        }
        append_node(stream, roots[index]);
    }
    stream << "]}";
    std::string text = std::move(stream.text);
    return text;
}

} // namespace gui_forms
