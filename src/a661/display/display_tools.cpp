// The A661 displays' model tools (display_registry.hpp): an ARINC 661
// address resolved, a parameter set and the crew's events read, from MCP.
// Each tool reads every live display whose root is in the call's window;
// an address names the same widget in every display that holds it, and
// the first display holding it answers.
//
// Arguments name an address either by its parts ("application", "layer"
// and, for a widget, "widget") or by its stable ID ("address":
// "a661.ua1.layer2.w10", or "a661.ua1.layer2" for a layer). Replies are
// one JSON object, sent as structured content and as text.

#include "display_registry.hpp"

#include "gui_forms/a661/display/display.hpp"
#include "gui_forms/a661/translation/translation.hpp"
#include "gui_forms/automation/tools/model_tools.hpp"
#include "gui_forms/binding/value/binding_value.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/window/window.hpp"

#include "../../core/json/json_reader/json_reader.hpp"

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

namespace gui_forms::a661::detail {

namespace {

namespace automation = gui_forms::automation;

// The live displays (UI thread), and whether the tools are registered:
// built once and never destroyed, so nothing runs for them at exit.
using HeldDisplays = gui_forms::detail::ProcessStatic<std::vector<Display*>>;
using HeldFlag = gui_forms::detail::ProcessStatic<bool>;
static_assert(std::is_trivially_destructible_v<HeldDisplays>);
static_assert(std::is_trivially_destructible_v<HeldFlag>);

std::vector<Display*>& display_list() {
    static const HeldDisplays displays{};
    return displays.get();
}

bool& tools_registered() {
    static const HeldFlag registered{};
    return registered.get();
}

// ---- writing JSON -------------------------------------------------------------

void append_json_string(std::string& out, const std::string_view text) {
    constexpr std::string_view hex = "0123456789abcdef";
    out.push_back('"');
    for (const char character : text) {
        const unsigned char byte = static_cast<unsigned char>(character);
        if (character == '"' || character == '\\') {
            out.push_back('\\');
            out.push_back(character);
        } else if (byte < 0x20U) {
            out.append("\\u00");
            out.push_back(hex[byte >> 4U]);
            out.push_back(hex[byte & 0x0FU]);
        } else {
            out.push_back(character);
        }
    }
    out.push_back('"');
}

void append_double(std::string& out, const double value) {
    std::array<char, 32> digits{};
    // index: the buffer's own end, the bound to_chars writes to.
    const std::to_chars_result result = std::to_chars(digits.data(), digits.data() + digits.size(), value);
    if (result.ec != std::errc{}) {
        out.append("null");
        return;
    }
    out.append(digits.data(), static_cast<std::size_t>(result.ptr - digits.data()));
}

void append_address(std::string& out, const Address& address) {
    out.append("{\"application\":");
    out.append(std::to_string(address.application));
    out.append(",\"layer\":");
    out.append(std::to_string(address.layer));
    out.append(",\"widget\":");
    out.append(std::to_string(address.widget));
    out.push_back('}');
}

// A property's value as JSON: a flag, a number or a text; null for any
// other kind.
void append_binding_value(std::string& out, const std::optional<BindingValue>& value) {
    if (!value.has_value()) {
        out.append("null");
        return;
    }
    const BindingValue& held = *value;
    const bool* const flag = std::get_if<bool>(&held);
    if (flag != nullptr) {
        out.append(*flag ? "true" : "false");
        return;
    }
    const std::int64_t* const signed_number = std::get_if<std::int64_t>(&held);
    if (signed_number != nullptr) {
        out.append(std::to_string(*signed_number));
        return;
    }
    const std::uint64_t* const unsigned_number = std::get_if<std::uint64_t>(&held);
    if (unsigned_number != nullptr) {
        out.append(std::to_string(*unsigned_number));
        return;
    }
    const double* const number = std::get_if<double>(&held);
    if (number != nullptr) {
        append_double(out, *number);
        return;
    }
    const std::string* const text = std::get_if<std::string>(&held);
    if (text != nullptr) {
        append_json_string(out, *text);
        return;
    }
    out.append("null");
}

[[nodiscard]] std::string_view payload_kind_name(const PayloadKind kind) noexcept {
    switch (kind) {
    case PayloadKind::none:
        return "none";
    case PayloadKind::state:
        return "state";
    case PayloadKind::entry:
        return "entry";
    case PayloadKind::value:
        return "value";
    case PayloadKind::text:
        return "text";
    }
    return "none";
}

void append_payload(std::string& out, const EventPayload& payload) {
    out.append("{\"kind\":");
    append_json_string(out, payload_kind_name(payload.kind()));
    if (payload.selected() != nullptr) {
        out.append(",\"value\":");
        out.append(*payload.selected() ? "\"A661_SELECTED\"" : "\"A661_UNSELECTED\"");
    } else if (payload.entry() != nullptr) {
        out.append(",\"value\":");
        out.append(std::to_string(static_cast<std::uint32_t>(*payload.entry())));
    } else if (payload.number() != nullptr) {
        out.append(",\"value\":");
        append_double(out, *payload.number());
    } else if (payload.string() != nullptr) {
        out.append(",\"value\":");
        append_json_string(out, *payload.string());
    }
    out.push_back('}');
}

// Sends `json` as the reply's structured content and its text.
void reply_json(automation::ModelToolReply& reply, const std::string& json) {
    static_cast<void>(reply.structured(json.data(), json.size()));
    static_cast<void>(reply.text(json.data(), json.size()));
}

// ---- reading arguments ----------------------------------------------------------

// An ARINC 661 identifier: 0 to 65535.
[[nodiscard]] std::optional<std::uint16_t> parse_ident(const std::string_view text) noexcept {
    std::uint32_t value = 0U;
    // index: the text's own end, the bound the digit loop reads to.
    const char* const end = text.data() + text.size();
    const std::from_chars_result result = std::from_chars(text.data(), end, value);
    if (text.empty() || result.ec != std::errc{} || result.ptr != end || value > 0xFFFFU) {
        return std::nullopt;
    }
    return static_cast<std::uint16_t>(value);
}

// The member `name` of `arguments` as an identifier; none when absent.
// `valid` turns false for a member that is not one.
[[nodiscard]] std::optional<std::uint16_t> ident_member(const gui_forms::detail::JsonValue& arguments,
                                                        const std::string_view name, bool& valid) {
    const gui_forms::detail::JsonValue* const member = arguments.find(name);
    if (member == nullptr) {
        return std::nullopt;
    }
    if ((*member).kind != gui_forms::detail::JsonKind::number) {
        valid = false;
        return std::nullopt;
    }
    const std::optional<std::uint16_t> ident = parse_ident((*member).text);
    if (!ident.has_value()) {
        valid = false;
    }
    return ident;
}

// "a661.ua<A>.layer<L>" or "a661.ua<A>.layer<L>.w<I>" (stable_id_for).
[[nodiscard]] std::optional<Address> parse_stable_id(const std::string_view id) {
    constexpr std::string_view application_prefix = "a661.ua";
    constexpr std::string_view layer_prefix = ".layer";
    constexpr std::string_view widget_prefix = ".w";
    if (!id.starts_with(application_prefix)) {
        return std::nullopt;
    }
    const std::string_view rest = id.substr(application_prefix.size());
    const std::size_t layer_at = rest.find(layer_prefix);
    if (layer_at == std::string_view::npos) {
        return std::nullopt;
    }
    const std::optional<std::uint16_t> application = parse_ident(rest.substr(0U, layer_at));
    const std::string_view after_layer = rest.substr(layer_at + layer_prefix.size());
    const std::size_t widget_at = after_layer.find(widget_prefix);
    const std::string_view layer_text =
        widget_at == std::string_view::npos ? after_layer : after_layer.substr(0U, widget_at);
    const std::optional<std::uint16_t> layer = parse_ident(layer_text);
    std::optional<std::uint16_t> widget = std::uint16_t{0};
    if (widget_at != std::string_view::npos) {
        widget = parse_ident(after_layer.substr(widget_at + widget_prefix.size()));
    }
    if (!application.has_value() || !layer.has_value() || !widget.has_value()) {
        return std::nullopt;
    }
    Address address{};
    address.application = *application;
    address.layer = *layer;
    address.widget = *widget;
    return address;
}

// The call's arguments, read; null kind on a read failure.
[[nodiscard]] gui_forms::detail::JsonValue read_arguments(const automation::ModelToolCall& call) {
    const std::string_view text(call.arguments_json, call.arguments_bytes);
    gui_forms::detail::JsonReadResult read = gui_forms::detail::read_json(text.empty() ? std::string_view("{}") : text);
    if (!read || read.root.kind != gui_forms::detail::JsonKind::object) {
        return gui_forms::detail::JsonValue{};
    }
    return std::move(read.root);
}

// The address the arguments name; fails the reply and gives none when
// they name none, or name it badly.
[[nodiscard]] std::optional<Address> address_argument(const gui_forms::detail::JsonValue& arguments,
                                                      automation::ModelToolReply& reply) {
    const gui_forms::detail::JsonValue* const id = arguments.find("address");
    if (id != nullptr) {
        std::optional<Address> parsed{};
        if ((*id).kind == gui_forms::detail::JsonKind::string) {
            parsed = parse_stable_id((*id).text);
        }
        if (!parsed.has_value()) {
            reply.fail(automation::ModelToolError::invalid_arguments, "address is not an ARINC 661 stable ID",
                       "write a661.ua<application>.layer<layer> or a661.ua<application>.layer<layer>.w<widget>");
        }
        return parsed;
    }
    bool valid = true;
    const std::optional<std::uint16_t> application = ident_member(arguments, "application", valid);
    const std::optional<std::uint16_t> layer = ident_member(arguments, "layer", valid);
    const std::optional<std::uint16_t> widget = ident_member(arguments, "widget", valid);
    if (!valid || !application.has_value() || !layer.has_value()) {
        reply.fail(automation::ModelToolError::invalid_arguments, "no ARINC 661 address",
                   "give application and layer (and widget for a widget), each 0 to 65535, or address");
        return std::nullopt;
    }
    Address address{};
    address.application = *application;
    address.layer = *layer;
    address.widget = widget.value_or(std::uint16_t{0});
    return address;
}

// ---- finding ---------------------------------------------------------------------

// Whether `display`'s root is in `window`.
[[nodiscard]] bool in_window(const Display& display, const Window* const window) {
    const std::shared_ptr<Control> root = display.root();
    if (!root || window == nullptr) {
        return false;
    }
    Window* const attached = (*root).attached_window();
    const bool same = attached == window;
    return same;
}

// The first display in `window` whose table has `address`, or null.
[[nodiscard]] Display* display_with(const Address& address, const Window* const window) {
    for (Display* const display : display_list()) {
        if (in_window(*display, window) && (*display).table().find(address) != nullptr) {
            return display;
        }
    }
    return nullptr;
}

void fail_not_found(automation::ModelToolReply& reply, const Address& address) {
    const std::string message = "no ARINC 661 display in this window has " + stable_id_for(address);
    reply.fail(automation::ModelToolError::not_found, message.c_str(),
               "call a661_events or inspect with what a661 to list the window's displays and their layers");
}

// ---- a661_address ------------------------------------------------------------------

void append_entry(std::string& out, const Display& display, const AddressEntry& entry) {
    const std::shared_ptr<Control> control = display.control_at(entry.address);
    out.append("{\"address\":");
    append_address(out, entry.address);
    out.append(",\"stable_id\":");
    append_json_string(out, entry.stable_id);
    out.append(",\"widget_type\":");
    append_json_string(out, entry.widget_type);
    out.append(",\"control_type\":");
    append_json_string(out, entry.control_type);
    out.append(",\"attached\":");
    out.append(control ? "true" : "false");
    out.append(",\"parameters\":[");
    for (std::size_t index = 0U; index < entry.parameters.size(); ++index) {
        const ParameterRoute& route = entry.parameters[index];
        if (index > 0U) {
            out.push_back(',');
        }
        out.append("{\"name\":");
        append_json_string(out, route.parameter);
        out.append(",\"property\":");
        append_json_string(out, route.property);
        out.append(",\"value\":");
        std::optional<BindingValue> value{};
        if (control) {
            value = (*control).property_value(route.property);
        }
        append_binding_value(out, value);
        out.push_back('}');
    }
    out.append("],\"events\":[");
    for (std::size_t index = 0U; index < entry.events.size(); ++index) {
        const EventRoute& route = entry.events[index];
        if (index > 0U) {
            out.push_back(',');
        }
        out.append("{\"event\":");
        append_json_string(out, event_id_name(route.event));
        out.append(",\"code\":");
        out.append(std::to_string(static_cast<std::uint32_t>(route.event)));
        out.append(",\"payload\":");
        append_json_string(out, payload_kind_name(route.payload));
        out.push_back('}');
    }
    out.push_back(']');
}

void address_tool(void*, const automation::ModelToolCall& call, automation::ModelToolReply& reply) {
    const gui_forms::detail::JsonValue arguments = read_arguments(call);
    const std::optional<Address> address = address_argument(arguments, reply);
    if (!address.has_value()) {
        return;
    }
    const Display* const display = display_with(*address, call.window);
    if (display == nullptr) {
        fail_not_found(reply, *address);
        return;
    }
    const AddressEntry& entry = *(*display).table().find(*address);
    std::string out{};
    append_entry(out, *display, entry);
    // A layer lists its widgets, by address.
    if ((*address).widget == 0U) {
        out.append(",\"widgets\":[");
        bool first = true;
        for (const AddressEntry& other : (*display).table().entries()) {
            const bool in_layer = other.address.application == (*address).application &&
                                  other.address.layer == (*address).layer && other.address.widget != 0U;
            if (!in_layer) {
                continue;
            }
            if (!first) {
                out.push_back(',');
            }
            first = false;
            out.append("{\"widget\":");
            out.append(std::to_string(other.address.widget));
            out.append(",\"stable_id\":");
            append_json_string(out, other.stable_id);
            out.append(",\"widget_type\":");
            append_json_string(out, other.widget_type);
            out.push_back('}');
        }
        out.push_back(']');
    }
    out.push_back('}');
    reply_json(reply, out);
}

// ---- a661_set_parameter ------------------------------------------------------------

void set_parameter_tool(void*, const automation::ModelToolCall& call, automation::ModelToolReply& reply) {
    const gui_forms::detail::JsonValue arguments = read_arguments(call);
    const std::optional<Address> address = address_argument(arguments, reply);
    if (!address.has_value()) {
        return;
    }
    const gui_forms::detail::JsonValue* const parameter = arguments.find("parameter");
    const gui_forms::detail::JsonValue* const value = arguments.find("value");
    if (parameter == nullptr || (*parameter).kind != gui_forms::detail::JsonKind::string || value == nullptr) {
        reply.fail(automation::ModelToolError::invalid_arguments, "parameter and value are required",
                   "name the ARINC 661 parameter (LabelString, Visible ...) a661_address lists");
        return;
    }
    std::optional<ParameterValue> written{};
    if ((*value).kind == gui_forms::detail::JsonKind::boolean) {
        written = ParameterValue::flag((*value).boolean);
    } else if ((*value).kind == gui_forms::detail::JsonKind::string) {
        written = ParameterValue::text((*value).text);
    } else if ((*value).kind == gui_forms::detail::JsonKind::number) {
        const std::string& text = (*value).text;
        const bool fractional = text.find_first_of(".eE") != std::string::npos;
        // index: the number text's own end, the bound from_chars reads to.
        const char* const end = text.data() + text.size();
        if (fractional) {
            double number = 0.0;
            const std::from_chars_result result = std::from_chars(text.data(), end, number);
            if (result.ec == std::errc{} && result.ptr == end) {
                written = ParameterValue::number(number);
            }
        } else {
            std::int64_t number = 0;
            const std::from_chars_result result = std::from_chars(text.data(), end, number);
            if (result.ec == std::errc{} && result.ptr == end) {
                written = ParameterValue::integer(number);
            }
        }
    }
    if (!written.has_value()) {
        reply.fail(automation::ModelToolError::invalid_arguments, "value is not a flag, a number or a text",
                   "write true or false, a number, or a string");
        return;
    }
    Display* const display = display_with(*address, call.window);
    if (display == nullptr) {
        fail_not_found(reply, *address);
        return;
    }
    const ParameterOutcome outcome = (*display).set_parameter(*address, (*parameter).text, *written);
    switch (outcome) {
    case ParameterOutcome::applied: {
        std::string out = "{\"outcome\":\"applied\",\"stable_id\":";
        append_json_string(out, stable_id_for(*address));
        out.push_back('}');
        reply_json(reply, out);
        return;
    }
    case ParameterOutcome::unknown_address:
        fail_not_found(reply, *address);
        return;
    case ParameterOutcome::stale_widget:
        reply.fail(automation::ModelToolError::stale_identity, "the widget's control has left the tree",
                   "the page was rebuilt: take a new snapshot");
        return;
    case ParameterOutcome::unknown_parameter:
        reply.fail(automation::ModelToolError::invalid_arguments, "the widget has no such parameter",
                   "a661_address lists the widget's parameters");
        return;
    case ParameterOutcome::value_refused:
        reply.fail(automation::ModelToolError::invalid_arguments, "the parameter refused the value",
                   "a661_address shows the parameter's current value and so its kind");
        return;
    }
    reply.fail(automation::ModelToolError::internal, "unknown outcome", nullptr);
}

// ---- a661_events -----------------------------------------------------------------

void events_tool(void*, const automation::ModelToolCall& call, automation::ModelToolReply& reply) {
    std::string out = "{\"events\":[";
    bool first = true;
    for (const Display* const display : display_list()) {
        if (!in_window(*display, call.window)) {
            continue;
        }
        for (const WidgetEvent& event : (*display).recent_events()) {
            if (!first) {
                out.push_back(',');
            }
            first = false;
            out.append("{\"stable_id\":");
            append_json_string(out, stable_id_for(event.address));
            out.append(",\"address\":");
            append_address(out, event.address);
            out.append(",\"event\":");
            append_json_string(out, event_id_name(event.event));
            out.append(",\"payload\":");
            append_payload(out, event.payload);
            out.push_back('}');
        }
    }
    out.append("]}");
    reply_json(reply, out);
}

// ---- inspect: a661 ----------------------------------------------------------------

void inspect_section(void*, const automation::ModelInspectRequest& request, automation::ModelInspectText& text) {
    std::string out{};
    for (const Display* const display : display_list()) {
        if (!in_window(*display, request.window)) {
            continue;
        }
        out.append("display: ");
        out.append(std::to_string((*display).attached_count()));
        out.append(" attached, ");
        out.append(std::to_string((*display).missing_count()));
        out.append(" missing, ");
        out.append(std::to_string(static_cast<std::size_t>((*display).recent_events().size())));
        out.append(" recent events\n");
        for (const AddressEntry& entry : (*display).table().entries()) {
            out.append(entry.address.widget == 0U ? "  " : "    ");
            out.append(entry.stable_id);
            out.push_back(' ');
            out.append(entry.widget_type);
            out.append(" -> ");
            out.append(entry.control_type);
            out.push_back('\n');
        }
    }
    if (out.empty()) {
        out = "no ARINC 661 display in this window\n";
    }
    static_cast<void>(text.append(out.data(), out.size()));
}

constexpr const char* address_schema =
    "{\"type\":\"object\",\"properties\":{"
    "\"address\":{\"type\":\"string\",\"description\":\"a661.ua<A>.layer<L>[.w<I>]\"},"
    "\"application\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":65535},"
    "\"layer\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":65535},"
    "\"widget\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":65535}}}";

constexpr const char* set_parameter_schema =
    "{\"type\":\"object\",\"properties\":{"
    "\"address\":{\"type\":\"string\",\"description\":\"a661.ua<A>.layer<L>.w<I>\"},"
    "\"application\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":65535},"
    "\"layer\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":65535},"
    "\"widget\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":65535},"
    "\"parameter\":{\"type\":\"string\"},"
    "\"value\":{\"type\":[\"boolean\",\"number\",\"string\"]}},"
    "\"required\":[\"parameter\",\"value\"]}";

void register_tools() {
    automation::ModelToolSpec address{};
    address.name = "a661_address";
    address.title = "ARINC 661 address";
    address.description =
        "Resolves an ARINC 661 address in the window's A661 displays: by application, layer and widget ID, "
        "or by its stable ID (a661.ua<A>.layer<L>.w<I>). Answers the widget's stable ID (the target snapshot, "
        "act and text take), its ARINC 661 and GUI.Forms types, whether its control is attached, its "
        "parameters with their current values and the events it raises. A layer (no widget, or widget 0) "
        "also lists its widgets.";
    address.input_schema = address_schema;
    address.access = automation::ModelToolAccess::read_only;
    address.thread = automation::ModelToolThread::ui;
    const automation::ModelToolRegistration address_added =
        automation::register_model_tool(address, &address_tool, nullptr);

    automation::ModelToolSpec set{};
    set.name = "a661_set_parameter";
    set.title = "ARINC 661 set parameter";
    set.description =
        "Sets a parameter of the widget at an ARINC 661 address, as the user application's set-parameter "
        "does (LabelString, Visible, Enable, Value, SelectedEntry ...): the widget raises no event for it.";
    set.input_schema = set_parameter_schema;
    set.access = automation::ModelToolAccess::acting;
    set.thread = automation::ModelToolThread::ui;
    set.settles = true;
    const automation::ModelToolRegistration set_added = automation::register_model_tool(set, &set_parameter_tool, nullptr);

    automation::ModelToolSpec events{};
    events.name = "a661_events";
    events.title = "ARINC 661 events";
    events.description =
        "The ARINC 661 widget events the crew raised most recently in the window's A661 displays (at most 64 "
        "per display), oldest first: the widget's address and stable ID, the event (A661_EVT_SELECTION ...) "
        "and its payload.";
    events.input_schema = "{\"type\":\"object\",\"properties\":{}}";
    events.access = automation::ModelToolAccess::read_only;
    events.thread = automation::ModelToolThread::ui;
    const automation::ModelToolRegistration events_added = automation::register_model_tool(events, &events_tool, nullptr);

    automation::ModelInspectSectionRegistration section = automation::register_model_inspect_section(
        "a661", "The window's ARINC 661 displays: each addressed layer and widget, its type and its control.",
        &inspect_section, nullptr);
    // Served for the process's life, as the tools are.
    section.section.keep();
    const automation::ModelToolRegistration section_added = section.registration;
    // A refusal is kept by the registry and shown to a connected model
    // (model_tool_refusal); a duplicate is another copy of this library's
    // registration and serves the same tools.
    const bool all_added = address_added == automation::ModelToolRegistration::added &&
                           set_added == automation::ModelToolRegistration::added &&
                           events_added == automation::ModelToolRegistration::added &&
                           section_added == automation::ModelToolRegistration::added;
    static_cast<void>(all_added);
}

} // namespace

void enter_display(Display& display) {
    if (!tools_registered()) {
        tools_registered() = true;
        register_tools();
    }
    display_list().push_back(&display);
}

void leave_display(const Display& display) noexcept {
    std::vector<Display*>& displays = display_list();
    for (std::size_t index = 0U; index < displays.size(); ++index) {
        if (displays[index] == &display) {
            // index: index < size(), the loop's test; the search found it there.
            displays.erase(displays.begin() + static_cast<std::ptrdiff_t>(index));
            return;
        }
    }
}

std::span<Display* const> live_displays() noexcept {
    std::vector<Display*>& displays = display_list();
    const std::span<Display* const> listed(displays.data(), displays.size());
    return listed;
}

} // namespace gui_forms::a661::detail
