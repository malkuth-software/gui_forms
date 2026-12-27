#include "guest_wire.hpp"

#include "../core/automation_internal.hpp"
#include "gui_forms/automation/guests/guest_automation.hpp"

#include <array>
#include <optional>
#include <span>

namespace gui_forms::automation::detail {
namespace {

constexpr std::string_view base64_alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

// The value of one base64 character, or 64 for one outside the alphabet.
std::uint32_t base64_value(char character) noexcept {
    if (character >= 'A' && character <= 'Z') {
        return static_cast<std::uint32_t>(character - 'A');
    }
    if (character >= 'a' && character <= 'z') {
        return static_cast<std::uint32_t>(character - 'a') + 26U;
    }
    if (character >= '0' && character <= '9') {
        return static_cast<std::uint32_t>(character - '0') + 52U;
    }
    if (character == '+') {
        return 62U;
    }
    if (character == '/') {
        return 63U;
    }
    return 64U;
}

// The limits a guest's reply and catalog are read with: as large as their
// bounds, every string included (a reply's text or an image).
gui_forms::detail::JsonLimits wire_limits(std::size_t bytes) noexcept {
    gui_forms::detail::JsonLimits limits{};
    limits.maximum_input_bytes = bytes;
    limits.maximum_string_bytes = bytes;
    return limits;
}

// Appends `raw` (JSON text a registry or the core already checked) or
// null for none.
void append_raw_or_null(std::string_view raw, std::string& json) {
    json += raw.empty() ? std::string_view("null") : raw;
}

void append_member(std::string_view name, std::string& json) {
    json += ',';
    append_json_string(name, json);
    json += ':';
}

// The error named `name`, as tool_error_name names them; internal for a
// name this copy does not know (a newer guest's).
ToolError error_named(std::string_view name) noexcept {
    for (std::uint32_t value = 0U; value <= static_cast<std::uint32_t>(ToolError::expectation_failed); ++value) {
        const ToolError error = static_cast<ToolError>(value);
        if (name == tool_error_name(error)) {
            return error;
        }
    }
    return ToolError::internal;
}

// A member's JSON written back as text, or empty for none or null.
std::string raw_member(const JsonValue& object, std::string_view name) {
    std::string raw{};
    const JsonValue* const value = object.find(name);
    if (value != nullptr && (*value).kind != JsonKind::null) {
        append_json(*value, raw);
    }
    return raw;
}

std::string text_or_empty(const JsonValue& object, std::string_view name) {
    const std::optional<std::string> text = text_member(object, name);
    return text.has_value() ? *text : std::string{};
}

} // namespace

void append_base64(const std::vector<std::byte>& bytes, std::string& text) {
    std::span<const std::byte> rest(bytes);
    while (rest.size() >= 3U) {
        const std::uint32_t triple = (std::to_integer<std::uint32_t>(rest[0U]) << 16U) |
                                     (std::to_integer<std::uint32_t>(rest[1U]) << 8U) |
                                     std::to_integer<std::uint32_t>(rest[2U]);
        text += base64_alphabet[(triple >> 18U) & 63U];
        text += base64_alphabet[(triple >> 12U) & 63U];
        text += base64_alphabet[(triple >> 6U) & 63U];
        text += base64_alphabet[triple & 63U];
        rest = rest.subspan(3U);
    }
    const std::size_t left = rest.size();
    if (left == 0U) {
        return;
    }
    std::uint32_t triple = std::to_integer<std::uint32_t>(rest[0U]) << 16U;
    if (left == 2U) {
        triple |= std::to_integer<std::uint32_t>(rest[1U]) << 8U;
    }
    text += base64_alphabet[(triple >> 18U) & 63U];
    text += base64_alphabet[(triple >> 12U) & 63U];
    text += left == 2U ? base64_alphabet[(triple >> 6U) & 63U] : '=';
    text += '=';
}

bool read_base64(std::string_view text, std::vector<std::byte>& bytes) {
    bytes.clear();
    if (text.size() % 4U != 0U) {
        return false;
    }
    bytes.reserve(text.size() / 4U * 3U);
    std::string_view rest = text;
    while (!rest.empty()) {
        const std::string_view group = rest.substr(0U, 4U);
        rest.remove_prefix(4U);
        const bool last = rest.empty();
        std::array<std::uint32_t, 4U> values{};
        std::size_t padding = 0U;
        for (std::size_t offset = 0U; offset < 4U; ++offset) {
            const char character = group[offset];
            // Padding only ends the text: one or two '=' after two or
            // three characters.
            if (character == '=' && last && offset >= 2U) {
                ++padding;
                continue;
            }
            const std::uint32_t value = base64_value(character);
            if (value > 63U || padding != 0U) {
                bytes.clear();
                return false;
            }
            values[offset] = value;
        }
        const std::uint32_t triple = (values[0] << 18U) | (values[1] << 12U) | (values[2] << 6U) | values[3];
        bytes.push_back(static_cast<std::byte>((triple >> 16U) & 0xFFU));
        if (padding < 2U) {
            bytes.push_back(static_cast<std::byte>((triple >> 8U) & 0xFFU));
        }
        if (padding < 1U) {
            bytes.push_back(static_cast<std::byte>(triple & 0xFFU));
        }
    }
    return true;
}

void write_guest_reply(const ToolReply& reply, std::uint64_t instance, std::uint64_t generation,
                       std::uint64_t request, bool images, std::string& json) {
    json = "{\"instance\":" + std::to_string(instance) + ",\"generation\":" + std::to_string(generation) +
           ",\"request\":" + std::to_string(request);
    const std::size_t head = json.size();
    if (const ToolSuccess* const success = reply.success_value()) {
        json += ",\"ok\":true";
        std::string text = (*success).text;
        if (!images && !(*success).images.empty()) {
            const std::size_t left_out = (*success).images.size();
            text += "\n(" + std::to_string(left_out) +
                    " image(s) left out: the embedder did not allow images)";
        }
        append_member("text", json);
        append_json_string(text, json);
        append_member("structured", json);
        append_raw_or_null((*success).structured_json, json);
        append_member("images", json);
        json += '[';
        if (images) {
            for (std::size_t index = 0U; index < (*success).images.size(); ++index) {
                const ToolImage& image = (*success).images[index];
                json += index == 0U ? "{" : ",{";
                json += "\"mime_type\":";
                append_json_string(image.mime_type, json);
                json += ",\"base64\":\"";
                append_base64(image.bytes, json);
                json += "\"}";
            }
        }
        json += "]}";
    } else if (const ToolFailure* const failure = reply.failure_value()) {
        json += ",\"ok\":false";
        append_member("error", json);
        append_json_string(tool_error_name((*failure).error), json);
        append_member("message", json);
        append_json_string((*failure).message, json);
        append_member("hint", json);
        append_json_string((*failure).hint, json);
        append_member("detail", json);
        append_raw_or_null((*failure).detail_json, json);
        append_member("text", json);
        append_json_string((*failure).text, json);
        json += '}';
    }
    if (json.size() <= maximum_guest_reply_bytes) {
        return;
    }
    json.resize(head);
    json += ",\"ok\":false,\"error\":\"internal\",\"message\":\"the reply was larger than " +
            std::to_string(maximum_guest_reply_bytes) +
            " bytes\",\"hint\":\"ask for less (a smaller node limit, or no images)\",\"detail\":null,\"text\":\"\"}";
}

bool read_guest_reply(std::string_view json, ToolReply& reply, std::string& error) {
    gui_forms::detail::JsonReadResult read = gui_forms::detail::read_json(json, wire_limits(maximum_guest_reply_bytes));
    if (!read || read.root.kind != JsonKind::object) {
        error = "the guest's reply is not one JSON object";
        return false;
    }
    const JsonValue& root = read.root;
    const std::optional<bool> ok = boolean_member(root, "ok");
    if (!ok.has_value()) {
        error = "the guest's reply says neither ok nor not";
        return false;
    }
    if (!*ok) {
        ToolReply failed = ToolReply::failure(error_named(text_or_empty(root, "error")), text_or_empty(root, "message"),
                                              text_or_empty(root, "hint"));
        ToolFailure& failure = *failed.failure_value();
        failure.detail_json = raw_member(root, "detail");
        failure.text = text_or_empty(root, "text");
        reply = std::move(failed);
        return true;
    }
    ToolSuccess success{};
    success.text = text_or_empty(root, "text");
    success.structured_json = raw_member(root, "structured");
    if (const JsonValue* const list = kind_member(root, "images", JsonKind::array)) {
        for (const JsonValue& item : (*list).items) {
            if (item.kind != JsonKind::object) {
                continue;
            }
            ToolImage image{};
            image.mime_type = text_or_empty(item, "mime_type");
            const bool image_type = image.mime_type.compare(0U, 6U, "image/") == 0;
            if (!image_type || !read_base64(text_or_empty(item, "base64"), image.bytes)) {
                continue;
            }
            success.images.push_back(std::move(image));
        }
    }
    reply = ToolReply::success(std::move(success));
    return true;
}

void write_guest_catalog(const std::vector<ToolSpec>& specs, std::uint64_t instance, std::uint64_t revision,
                         bool attached, std::string_view root, std::string& json) {
    json = "{\"instance\":" + std::to_string(instance) + ",\"revision\":" + std::to_string(revision) +
           ",\"attached\":" + (attached ? std::string("true") : std::string("false"));
    append_member("root", json);
    append_json_string(root, json);
    json += ",\"tools\":[";
    for (std::size_t index = 0U; index < specs.size(); ++index) {
        const ToolSpec& spec = specs[index];
        json += index == 0U ? "{\"name\":" : ",{\"name\":";
        append_json_string(spec.name, json);
        append_member("title", json);
        append_json_string(spec.title, json);
        append_member("description", json);
        append_json_string(spec.description, json);
        append_member("input_schema", json);
        json += spec.input_schema.empty() ? std::string_view("{\"type\":\"object\"}") : spec.input_schema;
        append_member("access", json);
        json += spec.access == ToolAccess::acting ? "\"acting\"" : "\"read_only\"";
        append_member("destructive", json);
        json += spec.destructive ? "true" : "false";
        append_member("settles", json);
        json += spec.settles ? "true}" : "false}";
    }
    json += "]}";
}

bool read_guest_catalog(std::string_view json, std::vector<ToolSpec>& specs, std::string& error) {
    specs.clear();
    gui_forms::detail::JsonReadResult read =
        gui_forms::detail::read_json(json, wire_limits(maximum_guest_catalog_bytes));
    if (!read || read.root.kind != JsonKind::object) {
        error = "the guest's catalog is not one JSON object";
        return false;
    }
    const JsonValue* const tools = kind_member(read.root, "tools", JsonKind::array);
    if (tools == nullptr) {
        error = "the guest's catalog has no tools";
        return false;
    }
    for (const JsonValue& item : (*tools).items) {
        if (specs.size() >= maximum_guest_catalog_tools) {
            break;
        }
        if (item.kind != JsonKind::object) {
            continue;
        }
        const std::optional<std::string> name = text_member(item, "name");
        if (!name.has_value() || (*name).empty() || (*name).size() > maximum_tool_name_bytes) {
            continue;
        }
        ToolSpec spec{};
        spec.name = *name;
        spec.title = text_or_empty(item, "title");
        spec.description = text_or_empty(item, "description");
        const JsonValue* const schema = kind_member(item, "input_schema", JsonKind::object);
        if (schema != nullptr) {
            append_json(*schema, spec.input_schema);
        }
        spec.access = text_or_empty(item, "access") == "acting" ? ToolAccess::acting : ToolAccess::read_only;
        const std::optional<bool> destructive = boolean_member(item, "destructive");
        spec.destructive = destructive.has_value() && *destructive;
        const std::optional<bool> settles = boolean_member(item, "settles");
        spec.settles = settles.has_value() && *settles;
        specs.push_back(std::move(spec));
    }
    return true;
}

} // namespace gui_forms::automation::detail
