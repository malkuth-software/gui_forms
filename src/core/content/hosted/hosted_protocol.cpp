#include "gui_forms/content/hosted/hosted_protocol.hpp"

#include "gui_forms/text/types/text_types.hpp"

#include <stxlib/casts.hpp>

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace gui_forms {

namespace {

void put_u32(std::vector<std::byte>& out, std::uint32_t value) {
    for (std::uint32_t shift = 0U; shift < 32U; shift += 8U) {
        out.push_back(static_cast<std::byte>((value >> shift) & 0xFFU));
    }
}

void put_u64(std::vector<std::byte>& out, std::uint64_t value) {
    for (std::uint32_t shift = 0U; shift < 64U; shift += 8U) {
        out.push_back(static_cast<std::byte>((value >> shift) & 0xFFU));
    }
}

void put_f64(std::vector<std::byte>& out, double value) {
    const std::uint64_t bits = std::bit_cast<std::uint64_t>(value);
    put_u64(out, bits);
}

void put_text(std::vector<std::byte>& out, std::string_view text) {
    const std::uint32_t length = static_cast<std::uint32_t>(text.size());
    put_u32(out, length);
    const std::span<const std::byte> bytes = std::as_bytes(std::span<const char>(text.data(), text.size()));
    out.insert(out.end(), bytes.begin(), bytes.end());
}

// Reads little-endian fields from a payload in order; any read past the end
// sets `failed` and yields zero, so a decoder checks once at the end.
class PayloadCursor final {
public:
    explicit PayloadCursor(std::span<const std::byte> payload) noexcept : payload_(payload) {}

    [[nodiscard]] std::uint32_t u32() noexcept {
        if (offset_ > payload_.size() || payload_.size() - offset_ < 4U) {
            failed_ = true;
            return 0U;
        }
        std::uint32_t value = 0U;
        for (std::uint32_t index = 0U; index < 4U; ++index) {
            const std::uint32_t part = std::to_integer<std::uint32_t>(payload_[offset_ + index]);
            value |= part << (index * 8U);
        }
        offset_ += 4U;
        return value;
    }

    [[nodiscard]] std::uint64_t u64() noexcept {
        const std::uint64_t low = u32();
        const std::uint64_t high = u32();
        const std::uint64_t value = low | (high << 32U);
        return value;
    }

    [[nodiscard]] double f64() noexcept {
        const std::uint64_t bits = u64();
        const double value = std::bit_cast<double>(bits);
        return value;
    }

    // A u32 length and that many bytes; false past the end.
    [[nodiscard]] bool text(std::string& out) {
        const std::uint32_t length = u32();
        if (failed_ || payload_.size() - offset_ < length) {
            failed_ = true;
            return false;
        }
        const char* const first = stxlib::byte_view<const char>(payload_.data() + offset_);
        out.assign(first, length);
        offset_ += length;
        return true;
    }

    [[nodiscard]] std::span<const std::byte> rest() const& noexcept {
        const std::span<const std::byte> remaining = payload_.subspan(offset_);
        return remaining;
    }
    std::span<const std::byte> rest() const&& = delete;

    // Whether every read stayed inside and the payload was used exactly.
    [[nodiscard]] bool complete() const noexcept {
        const bool result = !failed_ && offset_ == payload_.size();
        return result;
    }

    [[nodiscard]] bool failed() const noexcept { return failed_; }

private:
    std::span<const std::byte> payload_;
    std::size_t offset_{};
    bool failed_{};
};

[[nodiscard]] bool flag_of(std::uint32_t value, bool& out) noexcept {
    if (value > 1U) {
        return false;
    }
    out = value == 1U;
    return true;
}

[[nodiscard]] bool finite_scale(double scale) noexcept {
    const bool result = std::isfinite(scale) && scale > 0.0;
    return result;
}

// A text field of at most `limit` bytes that is UTF-8.
[[nodiscard]] bool bounded_text(PayloadCursor& cursor, std::string& out, std::size_t limit) {
    if (!cursor.text(out)) {
        return false;
    }
    const bool result = out.size() <= limit && validate_utf8(out).valid();
    return result;
}

// An extent the frame can show: finite, not negative, at most the content
// frame limit.
[[nodiscard]] bool layer_extent(double value) noexcept {
    const bool result =
        std::isfinite(value) && value >= 0.0 && value <= static_cast<double>(maximum_content_frame_extent);
    return result;
}

void require_text(std::string_view text, std::size_t limit, const char* what) {
    if (text.size() > limit) {
        throw std::length_error(what);
    }
}

// The program kinds, by direction.
[[nodiscard]] bool document_kind(std::uint32_t value, bool from_child) noexcept {
    const bool child_kind = value >= static_cast<std::uint32_t>(HostedMessageKind::layer) &&
                            value <= static_cast<std::uint32_t>(HostedMessageKind::automation_reply);
    const bool parent_kind = value >= static_cast<std::uint32_t>(HostedMessageKind::environment) &&
                             value <= static_cast<std::uint32_t>(HostedMessageKind::automation_call);
    const bool result = from_child ? child_kind : parent_kind;
    return result;
}

} // namespace

std::string_view hosted_message_kind_name(HostedMessageKind kind) noexcept {
    switch (kind) {
    case HostedMessageKind::hello: return "hello";
    case HostedMessageKind::frame: return "frame";
    case HostedMessageKind::heartbeat: return "heartbeat";
    case HostedMessageKind::semantics: return "semantics";
    case HostedMessageKind::goodbye: return "goodbye";
    case HostedMessageKind::configure: return "configure";
    case HostedMessageKind::release: return "release";
    case HostedMessageKind::key: return "key";
    case HostedMessageKind::text: return "text";
    case HostedMessageKind::pointer: return "pointer";
    case HostedMessageKind::stop: return "stop";
    case HostedMessageKind::focus: return "focus";
    case HostedMessageKind::layer: return "layer";
    case HostedMessageKind::layer_closed: return "layer_closed";
    case HostedMessageKind::layer_frame: return "layer_frame";
    case HostedMessageKind::key_unhandled: return "key_unhandled";
    case HostedMessageKind::request: return "request";
    case HostedMessageKind::published: return "published";
    case HostedMessageKind::semantic_tree: return "semantic_tree";
    case HostedMessageKind::commands: return "commands";
    case HostedMessageKind::close_answer: return "close_answer";
    case HostedMessageKind::automation_reply: return "automation_reply";
    case HostedMessageKind::environment: return "environment";
    case HostedMessageKind::layer_key: return "layer_key";
    case HostedMessageKind::layer_text: return "layer_text";
    case HostedMessageKind::layer_pointer: return "layer_pointer";
    case HostedMessageKind::layer_focus: return "layer_focus";
    case HostedMessageKind::layer_dismiss: return "layer_dismiss";
    case HostedMessageKind::answer: return "answer";
    case HostedMessageKind::semantic_action: return "semantic_action";
    case HostedMessageKind::close_query: return "close_query";
    case HostedMessageKind::automation_call: return "automation_call";
    }
    return "unknown";
}

bool hosted_message_kind_valid(std::uint32_t value, bool from_child) noexcept {
    const bool child_kind = value >= static_cast<std::uint32_t>(HostedMessageKind::hello) &&
                            value <= static_cast<std::uint32_t>(HostedMessageKind::goodbye);
    const bool parent_kind = value >= static_cast<std::uint32_t>(HostedMessageKind::configure) &&
                             value <= static_cast<std::uint32_t>(HostedMessageKind::focus);
    const bool result = from_child ? child_kind : parent_kind;
    return result;
}

bool hosted_message_kind_valid(std::uint32_t value, bool from_child, HostedRole role) noexcept {
    const bool content = hosted_message_kind_valid(value, from_child);
    const bool result = content || (role == HostedRole::program && document_kind(value, from_child));
    return result;
}

std::size_t hosted_payload_limit(HostedMessageKind kind) noexcept {
    switch (kind) {
    case HostedMessageKind::environment:
    case HostedMessageKind::semantic_tree:
    case HostedMessageKind::commands:
    case HostedMessageKind::automation_call:
    case HostedMessageKind::automation_reply:
        return hosted_bulk_maximum_payload_bytes;
    default:
        break;
    }
    return hosted_maximum_payload_bytes;
}

void append_hosted_message(std::vector<std::byte>& out, HostedMessageKind kind, std::span<const std::byte> payload) {
    if (payload.size() > hosted_payload_limit(kind)) {
        throw std::length_error("hosted message payload over the limit");
    }
    out.reserve(out.size() + hosted_message_header_bytes + payload.size());
    put_u32(out, hosted_protocol_magic);
    put_u32(out, static_cast<std::uint32_t>(kind));
    put_u32(out, static_cast<std::uint32_t>(payload.size()));
    put_u32(out, 0U);
    out.insert(out.end(), payload.begin(), payload.end());
}

void encode_hosted_hello(std::vector<std::byte>& payload) {
    payload.clear();
    put_u32(payload, hosted_protocol_version);
}

void encode_hosted_frame(std::vector<std::byte>& payload, const HostedFrameRecord& record) {
    payload.clear();
    put_u32(payload, record.slot);
    put_u32(payload, record.width);
    put_u32(payload, record.height);
    put_u32(payload, record.opaque ? 1U : 0U);
    put_u64(payload, record.row_bytes);
    put_u32(payload, record.damage.x);
    put_u32(payload, record.damage.y);
    put_u32(payload, record.damage.width);
    put_u32(payload, record.damage.height);
}

void encode_hosted_slot(std::vector<std::byte>& payload, std::uint32_t slot) {
    payload.clear();
    put_u32(payload, slot);
}

void encode_hosted_key(std::vector<std::byte>& payload, const HostedKeyRecord& record) {
    payload.clear();
    put_u32(payload, record.action);
    put_u32(payload, record.physical_key);
    put_u32(payload, record.modifiers);
    put_u32(payload, record.repeat ? 1U : 0U);
}

void encode_hosted_text(std::vector<std::byte>& payload, std::string_view text, bool composing) {
    if (text.size() > hosted_maximum_payload_bytes - 4U) {
        throw std::length_error("hosted text over the limit");
    }
    payload.clear();
    put_u32(payload, composing ? 1U : 0U);
    const std::span<const std::byte> bytes = std::as_bytes(std::span<const char>(text.data(), text.size()));
    payload.insert(payload.end(), bytes.begin(), bytes.end());
}

void encode_hosted_focus(std::vector<std::byte>& payload, bool focused) {
    payload.clear();
    put_u32(payload, focused ? 1U : 0U);
}

void encode_hosted_pointer(std::vector<std::byte>& payload, const HostedPointerRecord& record) {
    payload.clear();
    put_u32(payload, record.action);
    put_u32(payload, record.button);
    put_u32(payload, record.modifiers);
    put_u32(payload, record.click_count);
    put_f64(payload, record.x);
    put_f64(payload, record.y);
    put_f64(payload, record.wheel_x);
    put_f64(payload, record.wheel_y);
}

void encode_hosted_configure(std::vector<std::byte>& payload, const HostedConfigureRecord& record) {
    payload.clear();
    put_u32(payload, record.width);
    put_u32(payload, record.height);
    put_f64(payload, record.scale);
    put_u64(payload, record.generation);
}

void encode_hosted_semantics(std::vector<std::byte>& payload, const ContentSemantics& semantics) {
    const std::size_t total = semantics.name.size() + semantics.text.size() + semantics.description.size();
    if (total > hosted_maximum_payload_bytes - 12U) {
        throw std::length_error("hosted semantic text over the limit");
    }
    payload.clear();
    put_text(payload, semantics.name);
    put_text(payload, semantics.text);
    put_text(payload, semantics.description);
}

void encode_hosted_layer(std::vector<std::byte>& payload, const HostedLayerRecord& record) {
    require_text(record.title, maximum_hosted_layer_title_bytes, "hosted layer title over the limit");
    payload.clear();
    put_u32(payload, record.layer);
    put_u32(payload, record.owner);
    put_u32(payload, static_cast<std::uint32_t>(record.kind));
    put_u32(payload, static_cast<std::uint32_t>(record.modality));
    put_f64(payload, record.x);
    put_f64(payload, record.y);
    put_f64(payload, record.width);
    put_f64(payload, record.height);
    put_f64(payload, record.scale);
    put_text(payload, record.title);
    HostedLayerRecord check{};
    if (!decode_hosted_layer(payload, check)) {
        throw std::invalid_argument("hosted layer record out of range");
    }
}

void encode_hosted_layer_id(std::vector<std::byte>& payload, std::uint32_t layer) {
    payload.clear();
    put_u32(payload, layer);
}

void encode_hosted_layer_frame(std::vector<std::byte>& payload, std::uint32_t layer, const HostedFrameRecord& record) {
    std::vector<std::byte> frame{};
    encode_hosted_frame(frame, record);
    payload.clear();
    put_u32(payload, layer);
    payload.insert(payload.end(), frame.begin(), frame.end());
}

void encode_hosted_sequenced_key(std::vector<std::byte>& payload, std::uint64_t sequence,
                                 const HostedKeyRecord& record) {
    std::vector<std::byte> key{};
    encode_hosted_key(key, record);
    payload.clear();
    put_u64(payload, sequence);
    payload.insert(payload.end(), key.begin(), key.end());
}

void encode_hosted_layer_pointer(std::vector<std::byte>& payload, std::uint32_t layer,
                                 const HostedPointerRecord& record) {
    std::vector<std::byte> pointer{};
    encode_hosted_pointer(pointer, record);
    payload.clear();
    put_u32(payload, layer);
    payload.insert(payload.end(), pointer.begin(), pointer.end());
}

void encode_hosted_layer_focus(std::vector<std::byte>& payload, std::uint32_t layer, bool focused) {
    payload.clear();
    put_u32(payload, layer);
    put_u32(payload, focused ? 1U : 0U);
}

void encode_hosted_query(std::vector<std::byte>& payload, std::uint64_t query) {
    payload.clear();
    put_u64(payload, query);
}

void encode_hosted_close_answer(std::vector<std::byte>& payload, std::uint64_t query, bool allowed) {
    payload.clear();
    put_u64(payload, query);
    put_u32(payload, allowed ? 1U : 0U);
}

void encode_hosted_environment(std::vector<std::byte>& payload, const HostedEnvironmentRecord& record) {
    if (record.file_roots.size() > maximum_hosted_file_roots) {
        throw std::length_error("hosted environment: too many file roots");
    }
    require_text(record.theme, maximum_hosted_environment_text_bytes, "hosted environment text over the limit");
    require_text(record.document, maximum_hosted_environment_text_bytes, "hosted environment text over the limit");
    require_text(record.recovery_path, maximum_hosted_environment_text_bytes,
                 "hosted environment text over the limit");
    payload.clear();
    put_u64(payload, record.generation);
    put_text(payload, record.theme);
    put_text(payload, record.document);
    put_u32(payload, static_cast<std::uint32_t>(record.file_roots.size()));
    for (const std::string& root : record.file_roots) {
        require_text(root, maximum_hosted_environment_text_bytes, "hosted environment text over the limit");
        put_text(payload, root);
    }
    put_text(payload, record.recovery_path);
}

bool decode_hosted_hello(std::span<const std::byte> payload, std::uint32_t& version) {
    PayloadCursor cursor(payload);
    version = cursor.u32();
    const bool result = cursor.complete() && version == hosted_protocol_version;
    return result;
}

bool decode_hosted_frame(std::span<const std::byte> payload, HostedFrameRecord& out) {
    PayloadCursor cursor(payload);
    out.slot = cursor.u32();
    out.width = cursor.u32();
    out.height = cursor.u32();
    const std::uint32_t opaque = cursor.u32();
    out.row_bytes = cursor.u64();
    out.damage.x = cursor.u32();
    out.damage.y = cursor.u32();
    out.damage.width = cursor.u32();
    out.damage.height = cursor.u32();
    if (!cursor.complete()) {
        return false;
    }
    const bool result = flag_of(opaque, out.opaque);
    return result;
}

bool decode_hosted_slot(std::span<const std::byte> payload, std::uint32_t& slot) {
    PayloadCursor cursor(payload);
    slot = cursor.u32();
    const bool result = cursor.complete() && slot < hosted_slot_count;
    return result;
}

bool decode_hosted_focus(std::span<const std::byte> payload, bool& focused) {
    PayloadCursor cursor(payload);
    const std::uint32_t flag = cursor.u32();
    if (!cursor.complete()) {
        return false;
    }
    const bool result = flag_of(flag, focused);
    return result;
}

bool decode_hosted_key(std::span<const std::byte> payload, HostedKeyRecord& out) {
    PayloadCursor cursor(payload);
    out.action = cursor.u32();
    out.physical_key = cursor.u32();
    out.modifiers = cursor.u32();
    const std::uint32_t repeat = cursor.u32();
    if (!cursor.complete()) {
        return false;
    }
    const bool result = flag_of(repeat, out.repeat);
    return result;
}

bool decode_hosted_text(std::span<const std::byte> payload, std::string& text, bool& composing) {
    PayloadCursor cursor(payload);
    const std::uint32_t flag = cursor.u32();
    if (cursor.failed() || !flag_of(flag, composing)) {
        return false;
    }
    const std::span<const std::byte> rest = cursor.rest();
    const char* const first = stxlib::byte_view<const char>(rest.data());
    text.assign(first, rest.size());
    const Utf8ValidationResult validation = validate_utf8(text);
    return validation.valid();
}

bool decode_hosted_pointer(std::span<const std::byte> payload, HostedPointerRecord& out) {
    PayloadCursor cursor(payload);
    out.action = cursor.u32();
    out.button = cursor.u32();
    out.modifiers = cursor.u32();
    out.click_count = cursor.u32();
    out.x = cursor.f64();
    out.y = cursor.f64();
    out.wheel_x = cursor.f64();
    out.wheel_y = cursor.f64();
    if (!cursor.complete()) {
        return false;
    }
    const bool result = std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.wheel_x) &&
                        std::isfinite(out.wheel_y);
    return result;
}

bool decode_hosted_configure(std::span<const std::byte> payload, HostedConfigureRecord& out) {
    PayloadCursor cursor(payload);
    out.width = cursor.u32();
    out.height = cursor.u32();
    out.scale = cursor.f64();
    out.generation = cursor.u64();
    const bool result = cursor.complete() && finite_scale(out.scale) && out.width <= maximum_content_frame_extent &&
                        out.height <= maximum_content_frame_extent;
    return result;
}

bool decode_hosted_semantics(std::span<const std::byte> payload, ContentSemantics& out) {
    PayloadCursor cursor(payload);
    if (!cursor.text(out.name) || !cursor.text(out.text) || !cursor.text(out.description)) {
        return false;
    }
    if (!cursor.complete()) {
        return false;
    }
    const ContentSemanticsResult validity = validate_content_semantics(out);
    return validity == ContentSemanticsResult::published;
}

bool decode_hosted_layer(std::span<const std::byte> payload, HostedLayerRecord& out) {
    PayloadCursor cursor(payload);
    out.layer = cursor.u32();
    out.owner = cursor.u32();
    const std::uint32_t kind = cursor.u32();
    const std::uint32_t modality = cursor.u32();
    out.x = cursor.f64();
    out.y = cursor.f64();
    out.width = cursor.f64();
    out.height = cursor.f64();
    out.scale = cursor.f64();
    if (cursor.failed() || !bounded_text(cursor, out.title, maximum_hosted_layer_title_bytes) || !cursor.complete()) {
        return false;
    }
    if (out.layer == 0U || out.owner == out.layer || kind >= hosted_layer_kind_count ||
        modality >= hosted_layer_modality_count) {
        return false;
    }
    out.kind = static_cast<HostedLayerKind>(kind);
    out.modality = static_cast<HostedLayerModality>(modality);
    const bool placed = std::isfinite(out.x) && std::isfinite(out.y) &&
                        std::fabs(out.x) <= static_cast<double>(maximum_content_frame_extent) &&
                        std::fabs(out.y) <= static_cast<double>(maximum_content_frame_extent);
    const bool result = placed && layer_extent(out.width) && layer_extent(out.height) && finite_scale(out.scale);
    return result;
}

bool decode_hosted_layer_id(std::span<const std::byte> payload, std::uint32_t& layer) {
    PayloadCursor cursor(payload);
    layer = cursor.u32();
    const bool result = cursor.complete() && layer != 0U;
    return result;
}

bool decode_hosted_layer_frame(std::span<const std::byte> payload, std::uint32_t& layer, HostedFrameRecord& out) {
    if (payload.size() < 4U) {
        return false;
    }
    if (!decode_hosted_layer_id(payload.first(4U), layer)) {
        return false;
    }
    const bool result = decode_hosted_frame(payload.subspan(4U), out);
    return result;
}

bool decode_hosted_sequenced_key(std::span<const std::byte> payload, std::uint64_t& sequence, HostedKeyRecord& out) {
    if (payload.size() < 8U) {
        return false;
    }
    PayloadCursor cursor(payload.first(8U));
    sequence = cursor.u64();
    const bool result = cursor.complete() && decode_hosted_key(payload.subspan(8U), out);
    return result;
}

bool decode_hosted_layer_pointer(std::span<const std::byte> payload, std::uint32_t& layer, HostedPointerRecord& out) {
    if (payload.size() < 4U) {
        return false;
    }
    if (!decode_hosted_layer_id(payload.first(4U), layer)) {
        return false;
    }
    const bool result = decode_hosted_pointer(payload.subspan(4U), out);
    return result;
}

bool decode_hosted_layer_focus(std::span<const std::byte> payload, std::uint32_t& layer, bool& focused) {
    PayloadCursor cursor(payload);
    layer = cursor.u32();
    const std::uint32_t flag = cursor.u32();
    if (!cursor.complete() || layer == 0U) {
        return false;
    }
    const bool result = flag_of(flag, focused);
    return result;
}

bool decode_hosted_query(std::span<const std::byte> payload, std::uint64_t& query) {
    PayloadCursor cursor(payload);
    query = cursor.u64();
    const bool result = cursor.complete() && query != 0U;
    return result;
}

bool decode_hosted_close_answer(std::span<const std::byte> payload, std::uint64_t& query, bool& allowed) {
    PayloadCursor cursor(payload);
    query = cursor.u64();
    const std::uint32_t flag = cursor.u32();
    if (!cursor.complete() || query == 0U) {
        return false;
    }
    const bool result = flag_of(flag, allowed);
    return result;
}

bool decode_hosted_environment(std::span<const std::byte> payload, HostedEnvironmentRecord& out) {
    PayloadCursor cursor(payload);
    out.generation = cursor.u64();
    if (cursor.failed() || !bounded_text(cursor, out.theme, maximum_hosted_environment_text_bytes) ||
        !bounded_text(cursor, out.document, maximum_hosted_environment_text_bytes)) {
        return false;
    }
    const std::uint32_t roots = cursor.u32();
    if (cursor.failed() || roots > maximum_hosted_file_roots) {
        return false;
    }
    out.file_roots.clear();
    for (std::uint32_t index = 0U; index < roots; ++index) {
        std::string root{};
        if (!bounded_text(cursor, root, maximum_hosted_environment_text_bytes)) {
            return false;
        }
        out.file_roots.push_back(std::move(root));
    }
    if (!bounded_text(cursor, out.recovery_path, maximum_hosted_environment_text_bytes)) {
        return false;
    }
    const bool result = cursor.complete();
    return result;
}

HostedFrameView view_hosted_frame(const HostedFrameRecord& record, std::span<const std::byte> region,
                                  std::uint32_t slot_count, std::uint64_t slot_bytes) noexcept {
    HostedFrameView view{};
    // The region must hold every slot; a caller passing less is refused
    // rather than trusted.
    if (record.slot >= slot_count || slot_bytes == 0U || slot_bytes > maximum_hosted_slot_bytes) {
        view.check = HostedFrameCheck::refused_slot;
        return view;
    }
    const std::uint64_t slot_start = static_cast<std::uint64_t>(record.slot) * slot_bytes;
    if (slot_start > region.size() || region.size() - slot_start < slot_bytes) {
        view.check = HostedFrameCheck::refused_slot;
        return view;
    }
    ContentFrame frame{};
    frame.width = record.width;
    frame.height = record.height;
    frame.row_bytes = record.row_bytes;
    frame.opaque = record.opaque;
    frame.damage = record.damage;
    frame.pixels = region.subspan(static_cast<std::size_t>(slot_start), static_cast<std::size_t>(slot_bytes));
    const ContentPublishResult validity = validate_content_frame(frame);
    view.frame_result = validity;
    if (validity != ContentPublishResult::published) {
        // The refused frame still views the slot, so a sink that publishes
        // it refuses it again and counts the reason.
        view.check = HostedFrameCheck::refused_frame;
        view.frame = frame;
        return view;
    }
    // Only the bytes the frame occupies are handed on.
    const std::uint64_t extent = content_frame_extent_bytes(record.width, record.height, record.row_bytes);
    frame.pixels = frame.pixels.first(static_cast<std::size_t>(extent));
    view.check = HostedFrameCheck::accepted;
    view.frame = frame;
    return view;
}

std::string_view hosted_read_result_name(HostedReadResult result) noexcept {
    switch (result) {
    case HostedReadResult::message: return "message";
    case HostedReadResult::need_more: return "need_more";
    case HostedReadResult::refused_magic: return "refused_magic";
    case HostedReadResult::refused_kind: return "refused_kind";
    case HostedReadResult::refused_size: return "refused_size";
    }
    return "unknown";
}

void HostedMessageReader::feed(std::span<const std::byte> bytes) {
    // Taken bytes are dropped before the buffer grows, so it holds at most
    // what is pending.
    if (consumed_ != 0U && consumed_ == buffer_.size()) {
        buffer_.clear();
        consumed_ = 0U;
    } else if (consumed_ > buffer_.size() / 2U) {
        buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<std::ptrdiff_t>(consumed_));
        consumed_ = 0U;
    }
    buffer_.insert(buffer_.end(), bytes.begin(), bytes.end());
}

HostedReadResult HostedMessageReader::next(HostedMessage& out) {
    if (broken_ != HostedReadResult::need_more) {
        return broken_;
    }
    const std::size_t pending = buffer_.size() - consumed_;
    if (pending < hosted_message_header_bytes) {
        return HostedReadResult::need_more;
    }
    const std::span<const std::byte> header(buffer_.data() + consumed_, hosted_message_header_bytes);
    PayloadCursor cursor(header);
    const std::uint32_t magic = cursor.u32();
    const std::uint32_t kind = cursor.u32();
    const std::uint32_t payload_bytes = cursor.u32();
    const std::uint32_t reserved = cursor.u32();
    // The header is checked before its payload is waited for or buffered.
    if (magic != hosted_protocol_magic || reserved != 0U) {
        broken_ = HostedReadResult::refused_magic;
        return broken_;
    }
    if (!hosted_message_kind_valid(kind, from_child_, role_)) {
        broken_ = HostedReadResult::refused_kind;
        return broken_;
    }
    if (payload_bytes > hosted_payload_limit(static_cast<HostedMessageKind>(kind))) {
        broken_ = HostedReadResult::refused_size;
        return broken_;
    }
    if (pending - hosted_message_header_bytes < payload_bytes) {
        return HostedReadResult::need_more;
    }
    const std::byte* const first = buffer_.data() + consumed_ + hosted_message_header_bytes;
    out.kind = static_cast<HostedMessageKind>(kind);
    out.payload.assign(first, first + payload_bytes);
    consumed_ += hosted_message_header_bytes + payload_bytes;
    return HostedReadResult::message;
}

} // namespace gui_forms
