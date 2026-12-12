#include "../../collections/chunked.hpp"
#include "json_reader.hpp"

#include "../../algorithm/tree_teardown.hpp"
#include "../../failure/fail_fast.hpp"

#include <stx_json/json.hpp>

#include <cstddef>
#include <cstdint>
#include <new>
#include <optional>
#include <utility>
#include <vector>

// read_json is a thin adapter over stx_json, the one JSON reader of
// GUI.Forms and the stx packages (stx's stx_json/DESIGN.md): stx_json reads
// the text into its flat document under the same limits and rules (repeated
// names, an escaped U+0000 and a byte order mark refused; each defect named
// at its first byte), and the adapter builds this header's value tree from
// the document level by level in a work list.

namespace gui_forms::detail {

namespace {

[[nodiscard]] bool limits_valid(const JsonLimits& limits) noexcept {
    const bool valid = limits.maximum_depth != 0U && limits.maximum_depth <= json_depth_ceiling &&
                       limits.maximum_values != 0U && limits.maximum_members != 0U &&
                       limits.maximum_number_bytes != 0U;
    return valid;
}

[[nodiscard]] stx_json::Limits reader_limits(const JsonLimits& limits) noexcept {
    stx_json::Limits converted{};
    converted.input_bytes = limits.maximum_input_bytes;
    converted.depth = limits.maximum_depth;
    converted.values = limits.maximum_values;
    converted.members = limits.maximum_members;
    converted.string_bytes = limits.maximum_string_bytes;
    converted.number_bytes = limits.maximum_number_bytes;
    return converted;
}

// stx_json's refusals are this header's, one for one. out_of_memory is
// this reader's std::bad_alloc (its contract); the Reader-only errors and
// internal cannot come from stx_json::read with valid limits, so reaching
// one is a defect.
[[nodiscard]] JsonError converted_error(const stx_json::Error error) {
    switch (error) {
    case stx_json::Error::none: return JsonError::none;
    case stx_json::Error::invalid_limits: return JsonError::invalid_limits;
    case stx_json::Error::input_too_large: return JsonError::input_too_large;
    case stx_json::Error::byte_order_mark: return JsonError::byte_order_mark;
    case stx_json::Error::invalid_utf8: return JsonError::invalid_utf8;
    case stx_json::Error::unexpected_end: return JsonError::unexpected_end;
    case stx_json::Error::syntax_error: return JsonError::syntax_error;
    case stx_json::Error::invalid_literal: return JsonError::invalid_literal;
    case stx_json::Error::invalid_number: return JsonError::invalid_number;
    case stx_json::Error::number_too_long: return JsonError::number_too_long;
    case stx_json::Error::invalid_escape: return JsonError::invalid_escape;
    case stx_json::Error::invalid_unicode_escape: return JsonError::invalid_unicode_escape;
    case stx_json::Error::control_character: return JsonError::control_character;
    case stx_json::Error::nul_character: return JsonError::nul_character;
    case stx_json::Error::string_too_long: return JsonError::string_too_long;
    case stx_json::Error::depth_exceeded: return JsonError::depth_exceeded;
    case stx_json::Error::value_limit_exceeded: return JsonError::value_limit_exceeded;
    case stx_json::Error::member_limit_exceeded: return JsonError::member_limit_exceeded;
    case stx_json::Error::duplicate_name: return JsonError::duplicate_name;
    case stx_json::Error::content_after_value: return JsonError::content_after_value;
    case stx_json::Error::out_of_memory: throw std::bad_alloc();
    case stx_json::Error::block_too_small:
    case stx_json::Error::misuse:
    case stx_json::Error::internal:
    default: break;
    }
    fail_fast("json.read", "stx_json::read answered a refusal its allocating form never gives");
}

// One document value and the tree value being filled from it.
struct JsonBuildStep final {
    stx_json::ValueRef source{};
    JsonValue* destination{nullptr};
};

void copy_scalar(const stx_json::Document& document, stx_json::ValueRef source, JsonValue& value,
                 stx_json::Kind kind) {
    switch (kind) {
    case stx_json::Kind::null_value:
        value.kind = JsonKind::null;
        return;
    case stx_json::Kind::boolean:
        value.kind = JsonKind::boolean;
        value.boolean = document.boolean(source).value_or(false);
        return;
    case stx_json::Kind::number:
        value.kind = JsonKind::number;
        value.text.assign(document.number_text(source).value_or(std::string_view{}));
        return;
    case stx_json::Kind::string:
        value.kind = JsonKind::string;
        value.text.assign(document.string(source).value_or(std::string_view{}));
        return;
    default:
        fail_fast("json.read", "stx_json::Document answered a kind outside its set");
    }
}

// The tree of `document`, level by level: each step fills one value's own
// fields and, for a container, all its items' slots (reserved first, so the
// queued pointers into them stay valid), then queues each item.
[[nodiscard]] JsonValue build_tree(const stx_json::Document& document) {
    JsonValue root{};
    stx::Chunked<JsonBuildStep> pending{};
    pending.append_or_throw(JsonBuildStep{document.root(), &root});
    while (!pending.empty()) {
        const JsonBuildStep step = pending.take_last();
        JsonValue& value = *step.destination;
        const stx_json::Kind kind = document.kind(step.source);
        if (kind == stx_json::Kind::array || kind == stx_json::Kind::object) {
            const bool object = kind == stx_json::Kind::object;
            value.kind = object ? JsonKind::object : JsonKind::array;
            const std::size_t count = document.size(step.source);
            if (object) {
                value.names.reserve(count);
            }
            value.items.resize(count);
            std::size_t position = 0U;
            for (std::optional<stx_json::ValueRef> child = document.first(step.source); child.has_value();
                 child = document.next(*child)) {
                if (object) {
                    value.names.emplace_back(document.key(*child).value_or(std::string_view{}));
                }
                const stx_json::Kind child_kind = document.kind(*child);
                if (child_kind == stx_json::Kind::array || child_kind == stx_json::Kind::object) {
                    pending.append_or_throw(JsonBuildStep{*child, &value.items[position]});
                } else {
                    copy_scalar(document, *child, value.items[position], child_kind);
                }
                ++position;
            }
        } else {
            copy_scalar(document, step.source, value, kind);
        }
    }
    return root;
}

} // namespace

std::string_view json_error_name(JsonError error) noexcept {
    switch (error) {
    case JsonError::none: return "none";
    case JsonError::invalid_limits: return "invalid_limits";
    case JsonError::input_too_large: return "input_too_large";
    case JsonError::byte_order_mark: return "byte_order_mark";
    case JsonError::invalid_utf8: return "invalid_utf8";
    case JsonError::unexpected_end: return "unexpected_end";
    case JsonError::syntax_error: return "syntax_error";
    case JsonError::invalid_literal: return "invalid_literal";
    case JsonError::invalid_number: return "invalid_number";
    case JsonError::number_too_long: return "number_too_long";
    case JsonError::invalid_escape: return "invalid_escape";
    case JsonError::invalid_unicode_escape: return "invalid_unicode_escape";
    case JsonError::control_character: return "control_character";
    case JsonError::nul_character: return "nul_character";
    case JsonError::string_too_long: return "string_too_long";
    case JsonError::depth_exceeded: return "depth_exceeded";
    case JsonError::value_limit_exceeded: return "value_limit_exceeded";
    case JsonError::member_limit_exceeded: return "member_limit_exceeded";
    case JsonError::duplicate_name: return "duplicate_name";
    case JsonError::content_after_value: return "content_after_value";
    default: return "unknown";
    }
}

const JsonValue* JsonValue::find(std::string_view name) const& noexcept {
    if (kind != JsonKind::object) {
        return nullptr;
    }
    const char last = name.empty() ? '\0' : name.back();
    for (std::size_t index = 0U; index < names.size() && index < items.size(); ++index) {
        const std::string& key = names[index];
        if (key.size() == name.size() && (key.empty() || key.back() == last) && key == name) {
            return &items[index];
        }
    }
    return nullptr;
}

namespace {

// A source value and the copy being filled from it.
struct JsonCopyStep final {
    const JsonValue* source{nullptr};
    JsonValue* destination{nullptr};
};

// Two values whose items are still to be compared.
struct JsonComparePair final {
    const JsonValue* left{nullptr};
    const JsonValue* right{nullptr};
};

// One value's own fields, without its items' contents.
[[nodiscard]] bool same_fields(const JsonValue& left, const JsonValue& right) {
    return left.kind == right.kind && left.boolean == right.boolean && left.text == right.text &&
           left.names == right.names && left.items.size() == right.items.size();
}

} // namespace

JsonValue::JsonValue(const JsonValue& other)
    : kind(other.kind), boolean(other.boolean), text(other.text), names(other.names) {
    // Each step fills one destination's items with copies of the source's
    // own fields, then queues each item pair. A destination's item list is
    // reserved before it is filled, so the queued pointers stay valid.
    stx::Chunked<JsonCopyStep> pending{};
    pending.append_or_throw(JsonCopyStep{&other, this});
    while (!pending.empty()) {
        const JsonCopyStep step = pending.take_last();
        const std::vector<JsonValue>& source_items = (*step.source).items;
        std::vector<JsonValue>& destination_items = (*step.destination).items;
        destination_items.reserve(source_items.size());
        for (const JsonValue& source_item : source_items) {
            JsonValue shallow{};
            shallow.kind = source_item.kind;
            shallow.boolean = source_item.boolean;
            shallow.text = source_item.text;
            shallow.names = source_item.names;
            destination_items.push_back(std::move(shallow));
        }
        for (std::size_t index = 0U; index < source_items.size(); ++index) {
            if (source_items[index].items.empty()) {
                continue;
            }
            pending.append_or_throw(JsonCopyStep{&source_items[index], &destination_items[index]});
        }
    }
}

JsonValue& JsonValue::operator=(const JsonValue& other) {
    JsonValue copy(other);
    *this = std::move(copy);
    return *this;
}

JsonValue::~JsonValue() {
    if (!items.empty()) {
        release_children_iteratively<JsonValue, &JsonValue::items>(items);
    }
}

bool operator==(const JsonValue& left, const JsonValue& right) {
    if (!same_fields(left, right)) {
        return false;
    }
    stx::Chunked<JsonComparePair> pending{};
    pending.append_or_throw(JsonComparePair{&left, &right});
    while (!pending.empty()) {
        const JsonComparePair pair = pending.take_last();
        const std::vector<JsonValue>& left_items = (*pair.left).items;
        const std::vector<JsonValue>& right_items = (*pair.right).items;
        for (std::size_t index = 0U; index < left_items.size(); ++index) {
            if (!same_fields(left_items[index], right_items[index])) {
                return false;
            }
            if (left_items[index].items.empty()) {
                continue;
            }
            pending.append_or_throw(JsonComparePair{&left_items[index], &right_items[index]});
        }
    }
    return true;
}

JsonReadResult read_json(std::string_view utf8, const JsonLimits& limits) {
    JsonReadResult result{};
    // GUI.Forms' own ceiling (256) is below stx_json's; the rest of the
    // checks are the same, and stx_json makes them again.
    if (!limits_valid(limits)) {
        result.error = JsonError::invalid_limits;
        return result;
    }
    stx_json::Options options{};
    options.duplicates = stx_json::Duplicates::refuse;
    options.refuse_nul = true;
    const stx_json::ReadResult read = stx_json::read(utf8, reader_limits(limits), options);
    const stx_json::ReadFailure* const failure = read.failure();
    if (failure != nullptr) {
        result.error = converted_error((*failure).error);
        result.position.byte_offset = (*failure).position.byte_offset;
        result.position.line = (*failure).position.line;
        result.position.column = (*failure).position.column;
        return result;
    }
    result.root = build_tree(*read.document());
    return result;
}

} // namespace gui_forms::detail
