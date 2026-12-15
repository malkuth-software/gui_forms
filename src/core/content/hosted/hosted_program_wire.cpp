#include "gui_forms/content/hosted/hosted_program_wire.hpp"

#include "hosted_wire_codec.hpp"

#include "gui_forms/control/control/control.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace gui_forms {

static_assert(maximum_hosted_semantic_depth == maximum_control_tree_depth + maximum_virtual_semantic_depth,
              "a hosted tree holds a control tree's levels and its virtual children's");

namespace {

using namespace detail::hosted_wire;

void put_flag(std::vector<std::byte>& out, bool value) {
    put_u32(out, value ? 1U : 0U);
}

void put_bytes(std::vector<std::byte>& out, std::span<const std::byte> bytes) {
    put_u32(out, static_cast<std::uint32_t>(bytes.size()));
    out.insert(out.end(), bytes.begin(), bytes.end());
}

void put_lines(std::vector<std::byte>& out, const std::vector<std::string>& lines, std::size_t line_limit,
               std::uint32_t count_limit, const char* what) {
    if (lines.size() > count_limit) {
        throw std::length_error(what);
    }
    put_u32(out, static_cast<std::uint32_t>(lines.size()));
    for (const std::string& line : lines) {
        require_text(line, line_limit, what);
        put_text(out, line);
    }
}

[[nodiscard]] bool read_flag(PayloadCursor& cursor, bool& out) {
    const std::uint32_t value = cursor.u32();
    const bool result = !cursor.failed() && flag_of(value, out);
    return result;
}

[[nodiscard]] bool read_lines(PayloadCursor& cursor, std::vector<std::string>& out, std::size_t line_limit,
                              std::uint32_t count_limit) {
    const std::uint32_t count = cursor.u32();
    if (cursor.failed() || count > count_limit) {
        return false;
    }
    out.clear();
    for (std::uint32_t index = 0U; index < count; ++index) {
        std::string line{};
        if (!bounded_text(cursor, line, line_limit)) {
            return false;
        }
        out.push_back(std::move(line));
    }
    return true;
}

// A u32 length and that many bytes, at most `limit`.
[[nodiscard]] bool read_bytes(PayloadCursor& cursor, std::vector<std::byte>& out, std::size_t limit) {
    std::string carried{};
    if (!cursor.text(carried) || carried.size() > limit) {
        return false;
    }
    const std::span<const std::byte> bytes = std::as_bytes(std::span<const char>(carried.data(), carried.size()));
    out.assign(bytes.begin(), bytes.end());
    return true;
}

// ---- semantic node fields ---------------------------------------------------------

void put_optional_f64(std::vector<std::byte>& out, const stxlib::Optional<double>& value) {
    put_flag(out, value.present());
    put_f64(out, value.present() ? *value.value() : 0.0);
}

void put_optional_size(std::vector<std::byte>& out, const stxlib::Optional<std::size_t>& value) {
    put_flag(out, value.present());
    put_u64(out, value.present() ? static_cast<std::uint64_t>(*value.value()) : 0U);
}

[[nodiscard]] bool read_optional_f64(PayloadCursor& cursor, stxlib::Optional<double>& out) {
    bool present = false;
    if (!read_flag(cursor, present)) {
        return false;
    }
    const double value = cursor.f64();
    if (cursor.failed() || (present && !std::isfinite(value))) {
        return false;
    }
    out = present ? stxlib::Optional<double>::of(value) : stxlib::Optional<double>::none();
    return true;
}

[[nodiscard]] bool read_optional_size(PayloadCursor& cursor, stxlib::Optional<std::size_t>& out) {
    bool present = false;
    if (!read_flag(cursor, present)) {
        return false;
    }
    const std::uint64_t value = cursor.u64();
    if (cursor.failed()) {
        return false;
    }
    out = present ? stxlib::Optional<std::size_t>::of(static_cast<std::size_t>(value))
                  : stxlib::Optional<std::size_t>::none();
    return true;
}

void put_node(std::vector<std::byte>& out, const SemanticNode& node) {
    const std::size_t limit = maximum_hosted_semantic_text_bytes;
    put_u32(out, static_cast<std::uint32_t>(node.children.size()));
    put_u64(out, node.runtime_id);
    require_text(node.stable_id, limit, "a semantic node's text is over the limit");
    put_text(out, node.stable_id);
    put_u32(out, static_cast<std::uint32_t>(node.role));
    const std::string* const texts[] = {&node.name,        &node.value,      &node.description,
                                        &node.controlled_panel, &node.access_key, &node.unit,
                                        &node.labelled_by, &node.validation_message, &node.label_for,
                                        &node.placeholder, &node.tool_tip};
    for (const std::string* const text : texts) {
        require_text(*text, limit, "a semantic node's text is over the limit");
        put_text(out, *text);
    }
    put_optional_f64(out, node.numeric_value);
    put_optional_f64(out, node.minimum_value);
    put_optional_f64(out, node.maximum_value);
    put_optional_f64(out, node.small_step);
    put_optional_f64(out, node.large_step);
    put_optional_size(out, node.position_in_set);
    put_optional_size(out, node.set_size);
    put_optional_size(out, node.level);
    put_optional_size(out, node.row_index);
    put_optional_size(out, node.column_index);
    put_optional_size(out, node.row_count);
    put_optional_size(out, node.column_count);
    put_flag(out, node.orientation.present());
    put_u32(out, node.orientation.present() ? static_cast<std::uint32_t>(*node.orientation.value()) : 0U);
    put_flag(out, node.text_selection.present());
    put_u64(out, node.text_selection.present() ? (*node.text_selection.value()).anchor.value() : 0U);
    put_u64(out, node.text_selection.present() ? (*node.text_selection.value()).caret.value() : 0U);
    put_flag(out, node.has_popup);
    put_flag(out, node.modal);
    put_flag(out, node.multiline);
    put_flag(out, node.announces_on_appearance);
    put_flag(out, node.assertive);
    put_flag(out, node.clipped);
    put_u32(out, static_cast<std::uint32_t>(node.dialog_button));
    put_f64(out, node.bounds.x);
    put_f64(out, node.bounds.y);
    put_f64(out, node.bounds.width);
    put_f64(out, node.bounds.height);
    put_f64(out, node.effective_scale);
    put_u32(out, static_cast<std::uint32_t>(node.states));
    if (node.actions.size() > maximum_hosted_semantic_actions) {
        throw std::length_error("a semantic node has too many actions");
    }
    put_u32(out, static_cast<std::uint32_t>(node.actions.size()));
    for (const SemanticAction action : node.actions) {
        put_u32(out, static_cast<std::uint32_t>(action));
    }
}

// One node's fields (not its children); `children` its child count.
[[nodiscard]] bool read_node(PayloadCursor& cursor, SemanticNode& node, std::uint32_t& children) {
    const std::size_t limit = maximum_hosted_semantic_text_bytes;
    children = cursor.u32();
    node.runtime_id = cursor.u64();
    if (cursor.failed() || !bounded_text(cursor, node.stable_id, limit)) {
        return false;
    }
    const std::uint32_t role = cursor.u32();
    if (cursor.failed() || role >= static_cast<std::uint32_t>(semantic_role_count)) {
        return false;
    }
    node.role = static_cast<SemanticRole>(role);
    std::string* const texts[] = {&node.name,        &node.value,      &node.description,
                                  &node.controlled_panel, &node.access_key, &node.unit,
                                  &node.labelled_by, &node.validation_message, &node.label_for,
                                  &node.placeholder, &node.tool_tip};
    for (std::string* const text : texts) {
        if (!bounded_text(cursor, *text, limit)) {
            return false;
        }
    }
    if (!read_optional_f64(cursor, node.numeric_value) || !read_optional_f64(cursor, node.minimum_value) ||
        !read_optional_f64(cursor, node.maximum_value) || !read_optional_f64(cursor, node.small_step) ||
        !read_optional_f64(cursor, node.large_step) || !read_optional_size(cursor, node.position_in_set) ||
        !read_optional_size(cursor, node.set_size) || !read_optional_size(cursor, node.level) ||
        !read_optional_size(cursor, node.row_index) || !read_optional_size(cursor, node.column_index) ||
        !read_optional_size(cursor, node.row_count) || !read_optional_size(cursor, node.column_count)) {
        return false;
    }
    bool oriented = false;
    if (!read_flag(cursor, oriented)) {
        return false;
    }
    const std::uint32_t orientation = cursor.u32();
    if (cursor.failed() || orientation > static_cast<std::uint32_t>(SemanticOrientation::vertical)) {
        return false;
    }
    node.orientation = oriented ? stxlib::Optional<SemanticOrientation>::of(static_cast<SemanticOrientation>(orientation))
                                : stxlib::Optional<SemanticOrientation>::none();
    bool selected = false;
    if (!read_flag(cursor, selected)) {
        return false;
    }
    const std::uint64_t anchor = cursor.u64();
    const std::uint64_t caret = cursor.u64();
    if (cursor.failed()) {
        return false;
    }
    if (selected) {
        SemanticTextSelection selection{};
        selection.anchor = Utf8Offset(static_cast<std::size_t>(anchor));
        selection.caret = Utf8Offset(static_cast<std::size_t>(caret));
        node.text_selection = stxlib::Optional<SemanticTextSelection>::of(selection);
    } else {
        node.text_selection = stxlib::Optional<SemanticTextSelection>::none();
    }
    if (!read_flag(cursor, node.has_popup) || !read_flag(cursor, node.modal) || !read_flag(cursor, node.multiline) ||
        !read_flag(cursor, node.announces_on_appearance) || !read_flag(cursor, node.assertive) ||
        !read_flag(cursor, node.clipped)) {
        return false;
    }
    const std::uint32_t button = cursor.u32();
    if (cursor.failed() || button > static_cast<std::uint32_t>(SemanticDialogButton::cancel)) {
        return false;
    }
    node.dialog_button = static_cast<SemanticDialogButton>(button);
    node.bounds = Rect{cursor.f64(), cursor.f64(), cursor.f64(), cursor.f64()};
    node.effective_scale = cursor.f64();
    const bool finite = std::isfinite(node.bounds.x) && std::isfinite(node.bounds.y) &&
                        std::isfinite(node.bounds.width) && std::isfinite(node.bounds.height) &&
                        std::isfinite(node.effective_scale) && node.effective_scale > 0.0;
    if (cursor.failed() || !finite) {
        return false;
    }
    node.states = static_cast<SemanticState>(cursor.u32());
    const std::uint32_t actions = cursor.u32();
    if (cursor.failed() || actions > maximum_hosted_semantic_actions) {
        return false;
    }
    node.actions.clear();
    for (std::uint32_t index = 0U; index < actions; ++index) {
        const std::uint32_t action = cursor.u32();
        if (cursor.failed() || action >= static_cast<std::uint32_t>(semantic_action_count)) {
            return false;
        }
        node.actions.push_back(static_cast<SemanticAction>(action));
    }
    return true;
}

// Where an encoder stands in one sibling list.
struct EncodeLevel final {
    const std::vector<SemanticNode>* nodes{};
    std::size_t next{};
};

// Where a decoder stands under one parent: the parent's flat index (npos
// for the roots) and the children still to read.
struct DecodeLevel final {
    std::size_t parent{};
    std::uint32_t remaining{};
};

inline constexpr std::size_t no_node = static_cast<std::size_t>(-1);

} // namespace

bool hosted_request_answered(HostedRequestKind kind) noexcept {
    const bool answered = kind != HostedRequestKind::clipboard_write && kind != HostedRequestKind::alert;
    return answered;
}

void encode_hosted_request(std::vector<std::byte>& payload, const HostedRequestRecord& record) {
    if (record.request == 0U || record.layer == 0U ||
        static_cast<std::uint32_t>(record.kind) >= hosted_request_kind_count) {
        throw std::invalid_argument("a request names a request, a layer and a kind");
    }
    require_text(record.text, maximum_hosted_request_text_bytes, "a request's text is over the limit");
    require_text(record.title, maximum_hosted_request_line_bytes, "a request's title is over the limit");
    require_text(record.name, maximum_hosted_request_line_bytes, "a request's name is over the limit");
    payload.clear();
    put_u64(payload, record.request);
    put_u32(payload, record.layer);
    put_u32(payload, static_cast<std::uint32_t>(record.kind));
    put_u32(payload, record.value);
    put_text(payload, record.title);
    put_text(payload, record.text);
    put_text(payload, record.name);
    put_lines(payload, record.filters, maximum_hosted_request_line_bytes, maximum_hosted_request_filters,
              "a request's filters are over the limit");
}

bool decode_hosted_request(std::span<const std::byte> payload, HostedRequestRecord& out) {
    PayloadCursor cursor(payload);
    out.request = cursor.u64();
    out.layer = cursor.u32();
    const std::uint32_t kind = cursor.u32();
    out.value = cursor.u32();
    if (cursor.failed() || out.request == 0U || out.layer == 0U || kind >= hosted_request_kind_count) {
        return false;
    }
    out.kind = static_cast<HostedRequestKind>(kind);
    if (!bounded_text(cursor, out.title, maximum_hosted_request_line_bytes) ||
        !bounded_text(cursor, out.text, maximum_hosted_request_text_bytes) ||
        !bounded_text(cursor, out.name, maximum_hosted_request_line_bytes) ||
        !read_lines(cursor, out.filters, maximum_hosted_request_line_bytes, maximum_hosted_request_filters)) {
        return false;
    }
    const bool result = cursor.complete();
    return result;
}

void encode_hosted_answer(std::vector<std::byte>& payload, const HostedAnswerRecord& record) {
    if (record.request == 0U || static_cast<std::uint32_t>(record.outcome) >= hosted_answer_outcome_count) {
        throw std::invalid_argument("an answer names a request and an outcome");
    }
    payload.clear();
    put_u64(payload, record.request);
    put_u32(payload, static_cast<std::uint32_t>(record.outcome));
    put_u32(payload, record.value);
    put_lines(payload, record.paths, maximum_hosted_request_line_bytes, maximum_hosted_answer_paths,
              "an answer's paths are over the limit");
}

bool decode_hosted_answer(std::span<const std::byte> payload, HostedAnswerRecord& out) {
    PayloadCursor cursor(payload);
    out.request = cursor.u64();
    const std::uint32_t outcome = cursor.u32();
    out.value = cursor.u32();
    if (cursor.failed() || out.request == 0U || outcome >= hosted_answer_outcome_count) {
        return false;
    }
    out.outcome = static_cast<HostedAnswerOutcome>(outcome);
    if (!read_lines(cursor, out.paths, maximum_hosted_request_line_bytes, maximum_hosted_answer_paths)) {
        return false;
    }
    const bool result = cursor.complete();
    return result;
}

void encode_hosted_published(std::vector<std::byte>& payload, const HostedPublishedRecord& record) {
    payload.clear();
    put_u32(payload, record.cursor);
    put_f64(payload, record.caret_x);
    put_f64(payload, record.caret_y);
    put_f64(payload, record.caret_width);
    put_f64(payload, record.caret_height);
    put_flag(payload, record.editing);
    put_flag(payload, record.unsaved);
}

bool decode_hosted_published(std::span<const std::byte> payload, HostedPublishedRecord& out) {
    PayloadCursor cursor(payload);
    out.cursor = cursor.u32();
    out.caret_x = cursor.f64();
    out.caret_y = cursor.f64();
    out.caret_width = cursor.f64();
    out.caret_height = cursor.f64();
    const bool finite = std::isfinite(out.caret_x) && std::isfinite(out.caret_y) &&
                        layer_extent(out.caret_width) && layer_extent(out.caret_height);
    // The cursor's value is checked by the frame against CursorKind.
    if (cursor.failed() || !finite || out.cursor > 255U || !read_flag(cursor, out.editing) ||
        !read_flag(cursor, out.unsaved)) {
        return false;
    }
    const bool result = cursor.complete();
    return result;
}

void encode_hosted_semantic_tree(std::vector<std::byte>& payload, std::uint32_t layer,
                                 const SemanticSnapshot& snapshot) {
    if (layer == 0U) {
        throw std::invalid_argument("a semantic tree names its layer");
    }
    payload.clear();
    put_u32(payload, layer);
    put_u64(payload, snapshot.generation);
    const std::size_t count_at = payload.size();
    put_u32(payload, 0U);
    put_u32(payload, static_cast<std::uint32_t>(snapshot.roots.size()));
    std::uint32_t count = 0U;
    std::vector<EncodeLevel> stack{};
    stack.push_back(EncodeLevel{&snapshot.roots, 0U});
    while (!stack.empty()) {
        // invalidation: taken again each pass of the walk; not used after the pop or push below changes the stack
        EncodeLevel& level = stack.back();
        if (level.next == (*level.nodes).size()) {
            stack.pop_back();
            continue;
        }
        const SemanticNode& node = (*level.nodes)[level.next];
        ++level.next;
        if (count == maximum_hosted_semantic_nodes || stack.size() > maximum_hosted_semantic_depth) {
            throw std::length_error("a semantic tree is over the hosted limits");
        }
        ++count;
        put_node(payload, node);
        if (!node.children.empty()) {
            // `level` is not used after the push.
            stack.push_back(EncodeLevel{&node.children, 0U});
        }
    }
    if (payload.size() > hosted_bulk_maximum_payload_bytes) {
        throw std::length_error("a semantic tree is over the bulk payload limit");
    }
    for (std::uint32_t index = 0U; index < 4U; ++index) {
        // index: the four count bytes were written at count_at (put_u32), so count_at + index < payload.size().
        payload[count_at + index] = static_cast<std::byte>((count >> (index * 8U)) & 0xFFU);
    }
}

bool decode_hosted_semantic_tree(std::span<const std::byte> payload, std::uint32_t& layer, SemanticSnapshot& out) {
    PayloadCursor cursor(payload);
    layer = cursor.u32();
    out.generation = cursor.u64();
    const std::uint32_t count = cursor.u32();
    const std::uint32_t roots = cursor.u32();
    if (cursor.failed() || layer == 0U || count > maximum_hosted_semantic_nodes || roots > count) {
        return false;
    }
    // Read flat in document order with each node's parent, then built
    // bottom up: a node's children all come after it.
    std::vector<SemanticNode> flat{};
    std::vector<std::size_t> parents{};
    flat.reserve(count);
    parents.reserve(count);
    std::vector<DecodeLevel> stack{};
    stack.push_back(DecodeLevel{no_node, roots});
    while (!stack.empty()) {
        if (stack.back().remaining == 0U) {
            stack.pop_back();
            continue;
        }
        --stack.back().remaining;
        if (flat.size() == count || stack.size() > maximum_hosted_semantic_depth) {
            return false;
        }
        SemanticNode node{};
        std::uint32_t children = 0U;
        if (!read_node(cursor, node, children) || children > count) {
            return false;
        }
        const std::size_t parent = stack.back().parent;
        flat.push_back(std::move(node));
        parents.push_back(parent);
        if (children != 0U) {
            stack.push_back(DecodeLevel{flat.size() - 1U, children});
        }
    }
    if (flat.size() != count || !cursor.complete()) {
        return false;
    }
    out.roots.clear();
    for (std::size_t index = flat.size(); index > 0U; --index) {
        // index: index runs from flat.size() down to 1; parents holds one entry per flat node.
        SemanticNode& node = flat[index - 1U];
        // Its children were added last first.
        std::reverse(node.children.begin(), node.children.end());
        // index: as above: parents.size() == flat.size().
        const std::size_t parent = parents[index - 1U];
        if (parent == no_node) {
            out.roots.push_back(std::move(node));
        } else {
            flat[parent].children.push_back(std::move(node));
        }
    }
    std::reverse(out.roots.begin(), out.roots.end());
    out.node_count = count;
    return true;
}

void encode_hosted_semantic_action(std::vector<std::byte>& payload, const HostedSemanticActionRecord& record) {
    if (static_cast<std::size_t>(record.action) >= semantic_action_count) {
        throw std::invalid_argument("a semantic action is in range");
    }
    require_text(record.virtual_child, maximum_hosted_semantic_text_bytes, "a semantic action's id is over the limit");
    require_text(record.value, maximum_hosted_request_text_bytes, "a semantic action's value is over the limit");
    payload.clear();
    put_u32(payload, record.layer);
    put_u64(payload, record.control);
    put_u32(payload, static_cast<std::uint32_t>(record.action));
    put_text(payload, record.virtual_child);
    put_text(payload, record.value);
}

bool decode_hosted_semantic_action(std::span<const std::byte> payload, HostedSemanticActionRecord& out) {
    PayloadCursor cursor(payload);
    out.layer = cursor.u32();
    out.control = cursor.u64();
    const std::uint32_t action = cursor.u32();
    if (cursor.failed() || action >= static_cast<std::uint32_t>(semantic_action_count)) {
        return false;
    }
    out.action = static_cast<SemanticAction>(action);
    if (!bounded_text(cursor, out.virtual_child, maximum_hosted_semantic_text_bytes) ||
        !bounded_text(cursor, out.value, maximum_hosted_request_text_bytes)) {
        return false;
    }
    // A command names its item; a node names its control.
    const bool named = out.layer == 0U ? !out.virtual_child.empty() : out.control != 0U;
    const bool result = named && cursor.complete();
    return result;
}

namespace {

// The structure decode_hosted_menu admits: distinct nonempty ids, each
// parent an earlier item, at most maximum_hosted_menu_depth levels below a
// top-level menu.
bool menu_structure_valid(const std::vector<HostedMenuItemRecord>& items) {
    std::vector<std::size_t> depths{};
    depths.reserve(items.size());
    for (std::size_t index = 0U; index < items.size(); ++index) {
        const HostedMenuItemRecord& item = items[index];
        if (item.id.empty()) {
            return false;
        }
        std::size_t depth = 0U;
        bool parent_found = item.parent.empty();
        for (std::size_t earlier = 0U; earlier < index; ++earlier) {
            if (items[earlier].id == item.id) {
                return false;
            }
            if (!item.parent.empty() && items[earlier].id == item.parent) {
                parent_found = true;
                depth = depths[earlier] + 1U;
            }
        }
        if (!parent_found || depth > maximum_hosted_menu_depth) {
            return false;
        }
        depths.push_back(depth);
    }
    return true;
}

} // namespace

void encode_hosted_menu(std::vector<std::byte>& payload, const HostedMenuRecord& record) {
    if (record.items.size() > maximum_hosted_menu_items) {
        throw std::length_error("a menu has too many items");
    }
    if (!menu_structure_valid(record.items)) {
        throw std::invalid_argument("a menu's items have distinct ids, each after its parent, within the menu depth");
    }
    payload.clear();
    put_u32(payload, static_cast<std::uint32_t>(record.items.size()));
    for (const HostedMenuItemRecord& item : record.items) {
        if (item.kind > detail::hosted_wire::menu_item_kind_last) {
            throw std::invalid_argument("a menu item's kind is in range");
        }
        put_u32(payload, item.kind);
        put_flag(payload, item.enabled);
        put_flag(payload, item.checked);
        const std::string* const texts[] = {&item.id, &item.parent, &item.text, &item.shortcut};
        for (const std::string* const text : texts) {
            require_text(*text, maximum_hosted_menu_text_bytes, "a menu item's text is over the limit");
            put_text(payload, *text);
        }
    }
}

bool decode_hosted_menu(std::span<const std::byte> payload, HostedMenuRecord& out) {
    PayloadCursor cursor(payload);
    const std::uint32_t count = cursor.u32();
    if (cursor.failed() || count > maximum_hosted_menu_items) {
        return false;
    }
    out.items.clear();
    // Each item's depth, for the depth limit.
    std::vector<std::size_t> depths{};
    for (std::uint32_t index = 0U; index < count; ++index) {
        HostedMenuItemRecord item{};
        item.kind = cursor.u32();
        if (cursor.failed() || item.kind > detail::hosted_wire::menu_item_kind_last ||
            !read_flag(cursor, item.enabled) || !read_flag(cursor, item.checked)) {
            return false;
        }
        std::string* const texts[] = {&item.id, &item.parent, &item.text, &item.shortcut};
        for (std::string* const text : texts) {
            if (!bounded_text(cursor, *text, maximum_hosted_menu_text_bytes)) {
                return false;
            }
        }
        if (item.id.empty()) {
            return false;
        }
        std::size_t depth = 0U;
        bool parent_found = item.parent.empty();
        for (std::size_t earlier = 0U; earlier < out.items.size(); ++earlier) {
            if (out.items[earlier].id == item.id) {
                return false;
            }
            if (!item.parent.empty() && out.items[earlier].id == item.parent) {
                parent_found = true;
                depth = depths[earlier] + 1U;
            }
        }
        if (!parent_found || depth > maximum_hosted_menu_depth) {
            return false;
        }
        out.items.push_back(std::move(item));
        depths.push_back(depth);
    }
    const bool result = cursor.complete();
    return result;
}

void encode_hosted_automation_call(std::vector<std::byte>& payload, const HostedAutomationCallRecord& record) {
    if (record.call == 0U || record.tool.empty()) {
        throw std::invalid_argument("a routed call names its call and its tool");
    }
    require_text(record.tool, maximum_hosted_tool_name_bytes, "a routed call's tool is over the limit");
    require_text(record.path, maximum_hosted_call_path_bytes, "a routed call's path is over the limit");
    payload.clear();
    put_u64(payload, record.call);
    put_flag(payload, record.model_cause);
    put_text(payload, record.tool);
    put_text(payload, record.path);
    put_text(payload, record.arguments_json);
    if (payload.size() > hosted_bulk_maximum_payload_bytes) {
        throw std::length_error("a routed call is over the bulk payload limit");
    }
}

bool decode_hosted_automation_call(std::span<const std::byte> payload, HostedAutomationCallRecord& out) {
    PayloadCursor cursor(payload);
    out.call = cursor.u64();
    if (cursor.failed() || out.call == 0U || !read_flag(cursor, out.model_cause) ||
        !bounded_text(cursor, out.tool, maximum_hosted_tool_name_bytes) ||
        !bounded_text(cursor, out.path, maximum_hosted_call_path_bytes) ||
        !bounded_text(cursor, out.arguments_json, hosted_bulk_maximum_payload_bytes) || out.tool.empty()) {
        return false;
    }
    const bool result = cursor.complete();
    return result;
}

void encode_hosted_automation_reply(std::vector<std::byte>& payload, const HostedAutomationReplyRecord& record) {
    if (record.call == 0U || record.images.size() > maximum_hosted_reply_images) {
        throw std::invalid_argument("a reply names its call and holds few images");
    }
    payload.clear();
    put_u64(payload, record.call);
    put_flag(payload, record.succeeded);
    put_u32(payload, record.error);
    put_text(payload, record.text);
    put_text(payload, record.structured_json);
    put_text(payload, record.message);
    put_text(payload, record.hint);
    put_text(payload, record.detail_json);
    put_u32(payload, static_cast<std::uint32_t>(record.images.size()));
    for (const HostedReplyImage& image : record.images) {
        require_text(image.mime_type, maximum_hosted_tool_name_bytes, "an image's type is over the limit");
        put_text(payload, image.mime_type);
        put_bytes(payload, image.bytes);
    }
    if (payload.size() > hosted_bulk_maximum_payload_bytes) {
        throw std::length_error("a reply is over the bulk payload limit");
    }
}

bool decode_hosted_automation_reply(std::span<const std::byte> payload, HostedAutomationReplyRecord& out) {
    PayloadCursor cursor(payload);
    out.call = cursor.u64();
    if (cursor.failed() || out.call == 0U || !read_flag(cursor, out.succeeded)) {
        return false;
    }
    out.error = cursor.u32();
    if (cursor.failed() || out.error > detail::hosted_wire::model_tool_error_last) {
        return false;
    }
    std::string* const texts[] = {&out.text, &out.structured_json, &out.message, &out.hint, &out.detail_json};
    for (std::string* const text : texts) {
        if (!bounded_text(cursor, *text, hosted_bulk_maximum_payload_bytes)) {
            return false;
        }
    }
    const std::uint32_t images = cursor.u32();
    if (cursor.failed() || images > maximum_hosted_reply_images) {
        return false;
    }
    out.images.clear();
    for (std::uint32_t index = 0U; index < images; ++index) {
        HostedReplyImage image{};
        if (!bounded_text(cursor, image.mime_type, maximum_hosted_tool_name_bytes) ||
            !read_bytes(cursor, image.bytes, hosted_bulk_maximum_payload_bytes)) {
            return false;
        }
        out.images.push_back(std::move(image));
    }
    const bool result = cursor.complete();
    return result;
}

} // namespace gui_forms
