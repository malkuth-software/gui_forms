#pragma once

// The program role's larger records (hosted_protocol.hpp, HostedRole::
// program): what a hosted program asks of its frame and publishes to it,
// its semantic tree and menus, and a model's calls routed to it. Every
// record is checked whole by its decoder before anything reads it; a
// record a decoder refuses is a breach that fails that document only.
//
// Each encoder fills `payload`, replacing its contents, and throws
// std::length_error for text or counts over the record's limits (so a
// sender finds its own mistake); each decoder returns false, leaving `out`
// unspecified, for a payload of the wrong size or contents.

#include "gui_forms/content/hosted/hosted_protocol.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/semantics/types/semantic_types.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace gui_forms {

// ---- requests and answers ---------------------------------------------------------

// What only the frame can do for a program. The dialogs are answered (an
// answer naming the request); the clipboard and the alert are not.
enum class HostedRequestKind : std::uint32_t {
    clipboard_write = 0U,
    alert = 1U,
    open_file = 2U,
    save_file = 3U,
    folder = 4U,
    color = 5U,
};
inline constexpr std::uint32_t hosted_request_kind_count = 6U;

// Whether the frame answers requests of `kind`.
[[nodiscard]] GUI_FORMS_API bool hosted_request_answered(HostedRequestKind kind) noexcept;

inline constexpr std::size_t maximum_hosted_request_text_bytes = 1024U * 1024U;
inline constexpr std::size_t maximum_hosted_request_line_bytes = 4096U;
inline constexpr std::uint32_t maximum_hosted_request_filters = 64U;
inline constexpr std::uint32_t maximum_hosted_answer_paths = 1024U;

// One request. `request` is nonzero and unique in the session; `layer` the
// layer it belongs to (nonzero). `value` is the colour's RGBA for a colour
// dialog, the allow-multiple flag (0 or 1) for an open dialog, 0 otherwise.
// `text` is the clipboard's text, the alert's message, or a dialog's
// initial folder; `name` a save dialog's suggested name; each filter is
// its label, a tab, and its extensions separated by ';'. On the wire:
// request (u64), layer, kind, value (u32 each), then title, text, name
// (texts), then the filters (u32 count, texts).
struct GUI_FORMS_API HostedRequestRecord final {
    std::uint64_t request{};
    std::uint32_t layer{};
    HostedRequestKind kind{HostedRequestKind::alert};
    std::uint32_t value{};
    std::string title{};
    std::string text{};
    std::string name{};
    std::vector<std::string> filters{};
};

enum class HostedAnswerOutcome : std::uint32_t {
    cancelled = 0U,
    accepted = 1U,
    failed = 2U,
    // The frame withdrew the request without an answer: the program
    // stopped, crashed, or its document lost the focus.
    revoked = 3U,
};
inline constexpr std::uint32_t hosted_answer_outcome_count = 4U;

// The frame's answer to a request: the chosen paths (accepted file and
// folder dialogs), the chosen colour's RGBA in `value`. On the wire:
// request (u64), outcome, value (u32 each), the paths (u32 count, texts).
struct GUI_FORMS_API HostedAnswerRecord final {
    std::uint64_t request{};
    HostedAnswerOutcome outcome{HostedAnswerOutcome::cancelled};
    std::uint32_t value{};
    std::vector<std::string> paths{};
};

GUI_FORMS_API void encode_hosted_request(std::vector<std::byte>& payload, const HostedRequestRecord& record);
GUI_FORMS_API void encode_hosted_answer(std::vector<std::byte>& payload, const HostedAnswerRecord& record);
// A nonzero request and layer, a kind in range, UTF-8 texts within their
// limits (the text up to maximum_hosted_request_text_bytes, the others up
// to maximum_hosted_request_line_bytes), at most
// maximum_hosted_request_filters filters.
[[nodiscard]] GUI_FORMS_API bool decode_hosted_request(std::span<const std::byte> payload, HostedRequestRecord& out);
[[nodiscard]] GUI_FORMS_API bool decode_hosted_answer(std::span<const std::byte> payload, HostedAnswerRecord& out);

// ---- published state ---------------------------------------------------------------

// What the frame shows for the program, at the end of the program's turn:
// the cursor over its layers (CursorKind's value), the input method's caret
// in the document layer's logical units and whether a text control has the
// keyboard there, and whether the document has unsaved changes (the
// frame's tab mark and `documents`). On the wire: cursor (u32), caret x,
// y, width, height (f64 each), editing, unsaved (u32 each, 0 or 1).
struct GUI_FORMS_API HostedPublishedRecord final {
    std::uint32_t cursor{};
    double caret_x{};
    double caret_y{};
    double caret_width{};
    double caret_height{};
    bool editing{};
    bool unsaved{};
};

GUI_FORMS_API void encode_hosted_published(std::vector<std::byte>& payload, const HostedPublishedRecord& record);
[[nodiscard]] GUI_FORMS_API bool decode_hosted_published(std::span<const std::byte> payload,
                                                         HostedPublishedRecord& out);

// ---- the semantic tree -------------------------------------------------------------

// The most nodes and levels of one layer's tree: a control tree's levels
// (maximum_control_tree_depth, 64) and its virtual children's
// (maximum_virtual_semantic_depth, 16).
inline constexpr std::uint32_t maximum_hosted_semantic_nodes = 65536U;
inline constexpr std::size_t maximum_hosted_semantic_depth = 80U;
inline constexpr std::size_t maximum_hosted_semantic_text_bytes = 1024U * 1024U;
inline constexpr std::uint32_t maximum_hosted_semantic_actions = 64U;

// The layer's snapshot (SurfaceRoot::semantic_snapshot), every node field
// carried, in document order: layer (u32), generation (u64), node count
// (u32), then each node with its child count first, depth first. Throws
// std::length_error for a tree over the limits or the bulk payload.
GUI_FORMS_API void encode_hosted_semantic_tree(std::vector<std::byte>& payload, std::uint32_t layer,
                                               const SemanticSnapshot& snapshot);
// A nonzero layer; at most maximum_hosted_semantic_nodes nodes and
// maximum_hosted_semantic_depth levels; every enumeration in range; finite
// bounds and scales; UTF-8 texts; child counts that account for every node
// exactly. Built without recursion.
[[nodiscard]] GUI_FORMS_API bool decode_hosted_semantic_tree(std::span<const std::byte> payload, std::uint32_t& layer,
                                                             SemanticSnapshot& out);

// A semantic action on a node the frame stitched (accessibility, or a
// model's act on a stitched node): `control` the runtime ID of the node's
// control in the program, `virtual_child` the virtual child's stable ID
// (empty for the control's own node). Layer 0 names a menu command of the
// program's main menu instead (HostedMenuRecord), by `virtual_child`, its
// item's ID. On the wire: layer (u32), control (u64), action (u32), then
// virtual_child and value (texts).
struct GUI_FORMS_API HostedSemanticActionRecord final {
    std::uint32_t layer{};
    std::uint64_t control{};
    std::string virtual_child{};
    SemanticAction action{SemanticAction::press};
    std::string value{};
};

GUI_FORMS_API void encode_hosted_semantic_action(std::vector<std::byte>& payload,
                                                 const HostedSemanticActionRecord& record);
[[nodiscard]] GUI_FORMS_API bool decode_hosted_semantic_action(std::span<const std::byte> payload,
                                                               HostedSemanticActionRecord& out);

// ---- the menus ---------------------------------------------------------------------

// One item of the program's main menu, flattened: `parent` is the item it
// lies in (an earlier item's id; empty for a top-level menu). The kinds are
// MenuItemKind's values. On the wire: kind, enabled, checked (u32 each),
// then id, parent, text, shortcut (texts).
struct GUI_FORMS_API HostedMenuItemRecord final {
    std::string id{};
    std::string parent{};
    std::uint32_t kind{};
    std::string text{};
    std::string shortcut{};
    bool enabled{true};
    bool checked{};
};

inline constexpr std::uint32_t maximum_hosted_menu_items = 1024U;
inline constexpr std::size_t maximum_hosted_menu_text_bytes = 1024U;
// The deepest submenu chain a hosted menu may declare: ContextMenu's maximum_menu_depth
// (hosted_document.cpp checks the two agree; the wire names no control).
inline constexpr std::size_t maximum_hosted_menu_depth = 8U;

// The whole main menu, replacing the last one: item count (u32), the items.
struct GUI_FORMS_API HostedMenuRecord final {
    std::vector<HostedMenuItemRecord> items{};
};

// Throws std::length_error for too many items or a text over its limit and
// std::invalid_argument for a menu the decoder would refuse.
GUI_FORMS_API void encode_hosted_menu(std::vector<std::byte>& payload, const HostedMenuRecord& record);
// At most maximum_hosted_menu_items items with distinct nonempty ids, each
// parent an earlier item's id (so no cycle), at most maximum_hosted_menu_depth
// levels, kinds in range.
[[nodiscard]] GUI_FORMS_API bool decode_hosted_menu(std::span<const std::byte> payload, HostedMenuRecord& out);

// ---- a model's calls ---------------------------------------------------------------

inline constexpr std::size_t maximum_hosted_tool_name_bytes = 64U;
inline constexpr std::size_t maximum_hosted_call_path_bytes = 4096U;
inline constexpr std::uint32_t maximum_hosted_reply_images = 16U;

// A model's tool call routed by the frame: `call` the frame's number for it
// (nonzero, unique in the session; its reply names it), `tool` the tool,
// `path` the dotted path below the document (`main.canvas`; empty for the
// program's default window), the arguments as a JSON object with the path's
// members taken out, and `model_cause` whether the call is a model's
// (always, today: the frame forwards only model calls; the program runs it
// under the model's cause, so the dialogs it opens are the model's). On the
// wire: call (u64), model_cause (u32), tool, path, arguments (texts).
struct GUI_FORMS_API HostedAutomationCallRecord final {
    std::uint64_t call{};
    bool model_cause{true};
    std::string tool{};
    std::string path{};
    std::string arguments_json{};
};

// An image of a reply.
struct GUI_FORMS_API HostedReplyImage final {
    std::string mime_type{};
    std::vector<std::byte> bytes{};
};

// The program's reply: success with its text, structured JSON and images,
// or a failure with its error's value (ModelToolError), message, hint,
// detail and text. On the wire: call (u64), succeeded, error (u32 each),
// text, structured, message, hint, detail (texts), image count (u32), each
// image's mime type (text) and bytes (u32 length, bytes).
struct GUI_FORMS_API HostedAutomationReplyRecord final {
    std::uint64_t call{};
    bool succeeded{};
    std::uint32_t error{};
    std::string text{};
    std::string structured_json{};
    std::string message{};
    std::string hint{};
    std::string detail_json{};
    std::vector<HostedReplyImage> images{};
};

GUI_FORMS_API void encode_hosted_automation_call(std::vector<std::byte>& payload,
                                                 const HostedAutomationCallRecord& record);
GUI_FORMS_API void encode_hosted_automation_reply(std::vector<std::byte>& payload,
                                                  const HostedAutomationReplyRecord& record);
[[nodiscard]] GUI_FORMS_API bool decode_hosted_automation_call(std::span<const std::byte> payload,
                                                               HostedAutomationCallRecord& out);
// Texts UTF-8 (the images' bytes are not), at most
// maximum_hosted_reply_images images, the error within ModelToolError.
[[nodiscard]] GUI_FORMS_API bool decode_hosted_automation_reply(std::span<const std::byte> payload,
                                                                HostedAutomationReplyRecord& out);

} // namespace gui_forms
