#pragma once

// The hosted-content wire protocol (owner decisions 2026-11-13, "The two
// topologies" and "What this asks of GUI.Forms", item 3): a sub-surface
// program runs in its own process; its pixels arrive through shared memory
// and its input goes back through a channel. This header is shared by the
// two ends: GUI.Forms (make_hosted_content, the parent) and the program
// (HostedClient, the child). Everything the child sends is validated by the
// parent before use; nothing the child does reaches the parent's memory
// except through these checks. It is an integrity boundary, not a security
// boundary: it keeps a crashing, hanging or confused program from harming
// the application, and does not confine what the program may do on the
// system.
//
// The channel is a stream of messages, each a 16-byte header followed by its
// payload. Every integer is little-endian and written byte by byte, so the
// two ends need not share a compiler or structure layout:
//
//     header: magic (u32) kind (u32) payload_bytes (u32) reserved (u32, 0)
//
// The frames live in one shared region of `slot_count` slots of
// `slot_bytes` each, which the parent creates, maps read-only and hands to
// the child. The child writes a frame into a slot the parent has released,
// then sends `frame` naming it; the parent validates the record against the
// slot, copies the pixels out and sends `release` for the slot. A child that
// writes a slot it has not been given back only tears its own picture.
//
// Two roles speak it. Hosted content is one region, three strings of
// semantics and physical input (ContentSurface::start_hosted_content). A
// hosted program is a GUI.Forms program that runs as a document of a frame
// program (docs/user/frame-programs.md; HostedDocument): every window of the
// program is a layer the frame places, keys are sent with a sequence number
// and the ones the program leaves unhandled come back, and the frame sends
// the theme, the answers to requests and a model's calls. The parent names
// the role in the environment (GUI_FORMS_HOSTED_ROLE). There is no version
// to negotiate: a frame and the programs it hosts are built from one
// GUI.Forms release, so both ends always match. Every content kind keeps its
// meaning for a program; the program kinds are refused in a content session
// by the reader, as any unknown kind is.

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/content/types/content_types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

// "GFHC" read as a little-endian u32.
inline constexpr std::uint32_t hosted_protocol_magic = 0x43484647U;
inline constexpr std::uint32_t hosted_protocol_version = 2U;

// Who the child is to its parent (the file comment).
enum class HostedRole : std::uint8_t {
    content = 0,
    program = 1,
};
inline constexpr std::size_t hosted_message_header_bytes = 16U;
// The largest payload either end accepts: semantic text up to its limit,
// three strings' length fields and slack.
inline constexpr std::size_t hosted_maximum_payload_bytes = maximum_content_semantic_text_bytes + 64U;
// The largest payload of a program bulk kind (environment, request,
// semantic_tree, commands, automation_reply, answer, automation_call): a
// semantic tree of a large window, a clipboard's text, or a tool reply with
// an image. Every other kind keeps
// hosted_maximum_payload_bytes.
inline constexpr std::size_t hosted_bulk_maximum_payload_bytes = 8U * 1024U * 1024U;
// The frame slots: two, so the child draws one while the parent copies the
// other.
inline constexpr std::uint32_t hosted_slot_count = 2U;
// The default and largest slot: a frame of up to 32 MiB (a 4096 by 2048
// frame) by default; at most the content frame limit.
inline constexpr std::uint64_t default_hosted_slot_bytes = 32ULL * 1024ULL * 1024ULL;
inline constexpr std::uint64_t maximum_hosted_slot_bytes = maximum_content_frame_bytes;

// The descriptors and environment the parent gives the child. The channel
// and the frame region are inherited at these descriptor numbers on POSIX;
// the environment names them as well, with the slot shape. On Windows the
// two are inherited handles, and the channel and frames variables hold
// their values in decimal.
inline constexpr std::int32_t hosted_channel_descriptor = 3;
inline constexpr std::int32_t hosted_frames_descriptor = 4;
inline constexpr std::string_view hosted_environment_channel = "GUI_FORMS_HOSTED_CHANNEL";
inline constexpr std::string_view hosted_environment_frames = "GUI_FORMS_HOSTED_FRAMES";
inline constexpr std::string_view hosted_environment_slot_bytes = "GUI_FORMS_HOSTED_SLOT_BYTES";
inline constexpr std::string_view hosted_environment_slot_count = "GUI_FORMS_HOSTED_SLOT_COUNT";
// The child's role: "program" for a hosted program; absent for hosted
// content.
inline constexpr std::string_view hosted_environment_role = "GUI_FORMS_HOSTED_ROLE";
inline constexpr std::string_view hosted_role_program_value = "program";

enum class HostedMessageKind : std::uint32_t {
    // Child to parent.
    // payload: version (u32). The first message; the parent waits for it
    // within the start timeout.
    hello = 1U,
    // payload: a HostedFrameRecord (hosted_frame_record_bytes).
    frame = 2U,
    // payload: none. The program is alive but has nothing new to show.
    heartbeat = 3U,
    // payload: three strings (u32 length, then UTF-8): name, text,
    // description (ContentSemantics).
    semantics = 4U,
    // payload: none. The program is about to exit on its own.
    goodbye = 5U,
    // A program's, child to parent.
    // payload: a HostedLayerRecord. A window of the program opened, or its
    // place, size, kind or title changed.
    layer = 6U,
    // payload: layer (u32). The window closed.
    layer_closed = 7U,
    // payload: layer (u32), then a HostedFrameRecord: the layer's frame in a
    // slot, released as `frame` is.
    layer_frame = 8U,
    // payload: sequence (u64), then a HostedKeyRecord: a key the parent sent
    // (layer_key) that the program left unhandled.
    key_unhandled = 9U,
    // payload (bulk): a HostedRequestRecord (hosted_program_wire.hpp):
    // something only the frame can do (a host dialog, an alert, the
    // clipboard); a dialog is answered by `answer`.
    request = 10U,
    // payload: a HostedPublishedRecord (hosted_program_wire.hpp): the state
    // the frame shows for the program, published at the end of the
    // program's turn (cursor, input method caret, unsaved mark).
    published = 11U,
    // payload (bulk): an encoded SemanticSnapshot of one layer
    // (hosted_program_wire.hpp).
    semantic_tree = 12U,
    // payload (bulk): the program's main menu as data (HostedMenuRecord,
    // hosted_program_wire.hpp).
    commands = 13U,
    // payload: query (u64), allowed (u32, 0 or 1): the answer to a
    // close_query.
    close_answer = 14U,
    // payload (bulk): the reply to an automation_call
    // (HostedAutomationReplyRecord, hosted_program_wire.hpp).
    automation_reply = 15U,
    // Parent to child.
    // payload: width (u32) height (u32) scale (f64 bits, u64) generation
    // (u64): the region's device size (ContentRequest).
    configure = 16U,
    // payload: slot (u32). The parent has copied the slot out.
    release = 17U,
    // payload: a HostedKeyRecord.
    key = 18U,
    // payload: composing (u32, 0 or 1), then the UTF-8 text.
    text = 19U,
    // payload: a HostedPointerRecord.
    pointer = 20U,
    // payload: none. Stop, release everything and exit; the parent ends the
    // process after its grace.
    stop = 21U,
    // payload: focused (u32, 0 or 1). The surface gained or lost the
    // keyboard focus.
    focus = 22U,
    // A program's, parent to child.
    // payload (bulk): a HostedEnvironmentRecord: the frame's theme, the
    // document's name, the model's file roots and the recovery path. Sent
    // after hello and again whenever any of it changes.
    environment = 23U,
    // payload: sequence (u64), then a HostedKeyRecord: a key for the
    // program's active window. Never dropped.
    layer_key = 24U,
    // payload: composing (u32, 0 or 1), then the UTF-8 text, for the
    // program's active window. Never dropped.
    layer_text = 25U,
    // payload: layer (u32), then a HostedPointerRecord in the layer's device
    // pixels from its top left.
    layer_pointer = 26U,
    // payload: layer (u32), focused (u32, 0 or 1): the layer's view gained
    // or lost the frame's keyboard focus.
    layer_focus = 27U,
    // payload: layer (u32): the frame closed the layer (a click outside a
    // popup, a sheet's close box).
    layer_dismiss = 28U,
    // payload (bulk): a HostedAnswerRecord (hosted_program_wire.hpp): the
    // answer to a request.
    answer = 29U,
    // payload: a HostedSemanticActionRecord (hosted_program_wire.hpp): a
    // semantic action on a node of a layer (accessibility, or a merged
    // menu's item).
    semantic_action = 30U,
    // payload: query (u64): may the document close? Answered by
    // close_answer, after the program's own save question.
    close_query = 31U,
    // payload (bulk): a model's call routed to the program
    // (HostedAutomationCallRecord, hosted_program_wire.hpp).
    automation_call = 32U,
    // Liveness, both roles. The frame asks; the child answers.
    // Parent to child. payload: none. Nothing came from the child for half
    // the frame's stale interval (ContentSurface::set_stale_interval): is
    // it alive? Sent once per silence, never on a timer of the child's.
    ping = 33U,
    // Child to parent. payload: none. The answer to a ping, sent once the
    // child's interface thread has run, so a hung child never answers. The
    // frame counts it as a heartbeat.
    pong = 34U,
};

[[nodiscard]] GUI_FORMS_API std::string_view hosted_message_kind_name(HostedMessageKind kind) noexcept;
// Whether `value` names a message kind the child may send (`from_child`) or
// the parent may send.
[[nodiscard]] GUI_FORMS_API bool hosted_message_kind_valid(std::uint32_t value, bool from_child) noexcept;
// The same for a session of `role`: a program's session admits the program
// kinds as well.
[[nodiscard]] GUI_FORMS_API bool hosted_message_kind_valid(std::uint32_t value, bool from_child,
                                                         HostedRole role) noexcept;
// The largest payload a message of `kind` may carry.
[[nodiscard]] GUI_FORMS_API std::size_t hosted_payload_limit(HostedMessageKind kind) noexcept;

// One message read from the channel. `payload` is owned.
struct GUI_FORMS_API HostedMessage final {
    HostedMessageKind kind{HostedMessageKind::heartbeat};
    std::vector<std::byte> payload{};
};

// A frame in a slot: its shape (as ContentFrame) and damage, in the slot's
// pixels from the slot's first byte. 40 bytes on the wire: slot, width,
// height, opaque (u32 each), row_bytes (u64), damage x, y, width, height
// (u32 each).
struct GUI_FORMS_API HostedFrameRecord final {
    std::uint32_t slot{};
    std::uint32_t width{};
    std::uint32_t height{};
    bool opaque{};
    std::uint64_t row_bytes{};
    ContentPixelRect damage{};
};
inline constexpr std::size_t hosted_frame_record_bytes = 40U;

// A key, as KeyEvent's numeric fields: action (u32), physical key (u32),
// modifiers (u32), repeat (u32, 0 or 1). 16 bytes.
struct GUI_FORMS_API HostedKeyRecord final {
    std::uint32_t action{};
    std::uint32_t physical_key{};
    std::uint32_t modifiers{};
    bool repeat{};
};
inline constexpr std::size_t hosted_key_record_bytes = 16U;

// A pointer event in the region's device pixels from its top left:
// action, button, modifiers, click count (u32 each), then x, y, wheel x,
// wheel y (f64 bits, u64 each). 48 bytes.
struct GUI_FORMS_API HostedPointerRecord final {
    std::uint32_t action{};
    std::uint32_t button{};
    std::uint32_t modifiers{};
    std::uint32_t click_count{};
    double x{};
    double y{};
    double wheel_x{};
    double wheel_y{};
};
inline constexpr std::size_t hosted_pointer_record_bytes = 48U;

// The parent's request, as the child receives it.
struct GUI_FORMS_API HostedConfigureRecord final {
    std::uint32_t width{};
    std::uint32_t height{};
    double scale{1.0};
    std::uint64_t generation{};
};
inline constexpr std::size_t hosted_configure_record_bytes = 24U;

// ---- a hosted program's records ------------------------------------------------------

// What a layer is to the frame: where the frame shows it and how it takes
// input.
enum class HostedLayerKind : std::uint32_t {
    // The program's primary window: the document's panel.
    document = 0U,
    // An owned, tool or floating window: shown floating over the frame.
    window = 1U,
    // A popup: a drop-down, a combo list, a context menu's root.
    popup = 2U,
    // A menu opened from a menu strip, or a submenu.
    menu = 3U,
    // A tooltip or Splash: takes no input.
    tooltip = 4U,
    // A modal window (a dialog, a message box the program draws): shown
    // as a sheet over the document, or over the frame (modality).
    dialog = 5U,
};
inline constexpr std::uint32_t hosted_layer_kind_count = 6U;

enum class HostedLayerModality : std::uint32_t {
    none = 0U,
    // Blocks the document only: the frame and the other documents go on.
    document = 1U,
    // Blocks the whole frame (rare: the program asked for it).
    application = 2U,
};
inline constexpr std::uint32_t hosted_layer_modality_count = 3U;

// The longest layer title the frame takes.
inline constexpr std::size_t maximum_hosted_layer_title_bytes = 1024U;

// One window of the program as a layer. The bounds are logical units, the
// layer's top left relative to the document layer's top left (a popup may
// lie outside it; the frame shows it there). `owner` is the layer it
// belongs to, 0 for none; a layer never owns itself. On the wire: layer,
// owner, kind, modality (u32 each), x, y, width, height, scale (f64 each),
// then the title (u32 length, UTF-8).
struct GUI_FORMS_API HostedLayerRecord final {
    std::uint32_t layer{};
    std::uint32_t owner{};
    HostedLayerKind kind{HostedLayerKind::document};
    HostedLayerModality modality{HostedLayerModality::none};
    double x{};
    double y{};
    double width{};
    double height{};
    double scale{1.0};
    std::string title{};
};

// The longest strings and counts of an environment.
inline constexpr std::size_t maximum_hosted_environment_text_bytes = 4096U;
inline constexpr std::uint32_t maximum_hosted_file_roots = 64U;

// What the frame tells each document. The theme is named, never sent
// compiled: the child builds the same theme with its own GUI.Forms
// (`default`, or a familiar theme's id; an id the child does not know
// leaves its theme as it is). On the wire: generation (u64), theme,
// document (texts), the file roots (u32 count, then texts), recovery_path
// (text).
struct GUI_FORMS_API HostedEnvironmentRecord final {
    std::uint64_t generation{};
    std::string theme{};
    // The document's name in the frame's paths (`doc2`).
    std::string document{};
    // The folders a model's paths may lie in (--mcp-files and the frame's
    // own document roots), applied by the child to its file dialogs.
    std::vector<std::string> file_roots{};
    // Where the child writes its recovery copy; empty for none.
    std::string recovery_path{};
};

// Appends one whole message (header and payload) to `out`. Throws
// std::length_error for a payload over hosted_maximum_payload_bytes.
GUI_FORMS_API void append_hosted_message(std::vector<std::byte>& out, HostedMessageKind kind,
                                         std::span<const std::byte> payload);

// Payload encoders: each fills `payload`, replacing its contents.
GUI_FORMS_API void encode_hosted_hello(std::vector<std::byte>& payload);
GUI_FORMS_API void encode_hosted_frame(std::vector<std::byte>& payload, const HostedFrameRecord& record);
GUI_FORMS_API void encode_hosted_slot(std::vector<std::byte>& payload, std::uint32_t slot);
GUI_FORMS_API void encode_hosted_key(std::vector<std::byte>& payload, const HostedKeyRecord& record);
GUI_FORMS_API void encode_hosted_text(std::vector<std::byte>& payload, std::string_view text, bool composing);
GUI_FORMS_API void encode_hosted_pointer(std::vector<std::byte>& payload, const HostedPointerRecord& record);
GUI_FORMS_API void encode_hosted_configure(std::vector<std::byte>& payload, const HostedConfigureRecord& record);
GUI_FORMS_API void encode_hosted_focus(std::vector<std::byte>& payload, bool focused);
// Throws std::length_error when the three strings exceed the payload limit.
GUI_FORMS_API void encode_hosted_semantics(std::vector<std::byte>& payload, const ContentSemantics& semantics);
// A program's records. Throws std::length_error for text over its limit,
// and std::invalid_argument for a record the decoder would refuse (so a
// sender finds its own mistake).
GUI_FORMS_API void encode_hosted_layer(std::vector<std::byte>& payload, const HostedLayerRecord& record);
GUI_FORMS_API void encode_hosted_layer_id(std::vector<std::byte>& payload, std::uint32_t layer);
GUI_FORMS_API void encode_hosted_layer_frame(std::vector<std::byte>& payload, std::uint32_t layer,
                                             const HostedFrameRecord& record);
GUI_FORMS_API void encode_hosted_sequenced_key(std::vector<std::byte>& payload, std::uint64_t sequence,
                                               const HostedKeyRecord& record);
GUI_FORMS_API void encode_hosted_layer_pointer(std::vector<std::byte>& payload, std::uint32_t layer,
                                               const HostedPointerRecord& record);
GUI_FORMS_API void encode_hosted_layer_focus(std::vector<std::byte>& payload, std::uint32_t layer, bool focused);
GUI_FORMS_API void encode_hosted_query(std::vector<std::byte>& payload, std::uint64_t query);
GUI_FORMS_API void encode_hosted_close_answer(std::vector<std::byte>& payload, std::uint64_t query, bool allowed);
GUI_FORMS_API void encode_hosted_environment(std::vector<std::byte>& payload, const HostedEnvironmentRecord& record);

// Payload decoders: each returns false, leaving `out` unspecified, for a
// payload of the wrong size or contents (an unknown version, a slot index
// or flag out of range, a string running past the payload, text that is
// not UTF-8).
[[nodiscard]] GUI_FORMS_API bool decode_hosted_hello(std::span<const std::byte> payload, std::uint32_t& version);
[[nodiscard]] GUI_FORMS_API bool decode_hosted_frame(std::span<const std::byte> payload, HostedFrameRecord& out);
[[nodiscard]] GUI_FORMS_API bool decode_hosted_slot(std::span<const std::byte> payload, std::uint32_t& slot);
[[nodiscard]] GUI_FORMS_API bool decode_hosted_key(std::span<const std::byte> payload, HostedKeyRecord& out);
[[nodiscard]] GUI_FORMS_API bool decode_hosted_text(std::span<const std::byte> payload, std::string& text,
                                                    bool& composing);
[[nodiscard]] GUI_FORMS_API bool decode_hosted_pointer(std::span<const std::byte> payload, HostedPointerRecord& out);
[[nodiscard]] GUI_FORMS_API bool decode_hosted_configure(std::span<const std::byte> payload,
                                                         HostedConfigureRecord& out);
[[nodiscard]] GUI_FORMS_API bool decode_hosted_semantics(std::span<const std::byte> payload, ContentSemantics& out);
[[nodiscard]] GUI_FORMS_API bool decode_hosted_focus(std::span<const std::byte> payload, bool& focused);
// A program's records.
// A layer record: a nonzero layer, an owner other than itself, a kind and
// modality in range, finite bounds whose size is not negative and at most
// maximum_content_frame_extent, a finite positive scale, and a UTF-8 title
// of at most maximum_hosted_layer_title_bytes.
[[nodiscard]] GUI_FORMS_API bool decode_hosted_layer(std::span<const std::byte> payload, HostedLayerRecord& out);
// A nonzero layer.
[[nodiscard]] GUI_FORMS_API bool decode_hosted_layer_id(std::span<const std::byte> payload, std::uint32_t& layer);
[[nodiscard]] GUI_FORMS_API bool decode_hosted_layer_frame(std::span<const std::byte> payload, std::uint32_t& layer,
                                                           HostedFrameRecord& out);
[[nodiscard]] GUI_FORMS_API bool decode_hosted_sequenced_key(std::span<const std::byte> payload,
                                                             std::uint64_t& sequence, HostedKeyRecord& out);
[[nodiscard]] GUI_FORMS_API bool decode_hosted_layer_pointer(std::span<const std::byte> payload,
                                                             std::uint32_t& layer, HostedPointerRecord& out);
[[nodiscard]] GUI_FORMS_API bool decode_hosted_layer_focus(std::span<const std::byte> payload, std::uint32_t& layer,
                                                           bool& focused);
[[nodiscard]] GUI_FORMS_API bool decode_hosted_query(std::span<const std::byte> payload, std::uint64_t& query);
[[nodiscard]] GUI_FORMS_API bool decode_hosted_close_answer(std::span<const std::byte> payload,
                                                            std::uint64_t& query, bool& allowed);
// An environment: UTF-8 texts of at most
// maximum_hosted_environment_text_bytes, at most maximum_hosted_file_roots
// roots.
[[nodiscard]] GUI_FORMS_API bool decode_hosted_environment(std::span<const std::byte> payload,
                                                           HostedEnvironmentRecord& out);

// What checking a frame record against the frame region found.
enum class HostedFrameCheck : std::uint8_t {
    accepted,
    // The slot index is not below the slot count.
    refused_slot,
    // The frame does not fit its slot, or validate_content_frame refused it
    // (`frame_result` says why).
    refused_frame,
};

// The frame a record describes, over `region` (the whole mapped region of
// slot_count slots of slot_bytes each), validated before any pixel is read:
// the slot index, then validate_content_frame over exactly the slot's bytes.
// The view borrows `region`, which must outlive it. On `accepted`, `frame`
// views the frame's bytes in the slot; on
// `refused_frame`, the whole slot (publishing it refuses it again, counted).
struct GUI_FORMS_API HostedFrameView final {
    HostedFrameCheck check{HostedFrameCheck::refused_slot};
    ContentPublishResult frame_result{ContentPublishResult::refused_empty};
    ContentFrame frame{};
};
[[nodiscard]] GUI_FORMS_API HostedFrameView view_hosted_frame(const HostedFrameRecord& record,
                                                              std::span<const std::byte> region,
                                                              std::uint32_t slot_count, std::uint64_t slot_bytes) noexcept;

// What the reader found in the bytes fed so far.
enum class HostedReadResult : std::uint8_t {
    // `next` filled one message.
    message,
    // No whole message yet.
    need_more,
    // The stream is broken and nothing more can be read from it: a wrong
    // magic, a nonzero reserved field, a kind this end does not accept, or a
    // payload over the limit.
    refused_magic,
    refused_kind,
    refused_size,
};

[[nodiscard]] GUI_FORMS_API std::string_view hosted_read_result_name(HostedReadResult result) noexcept;

// Splits a byte stream into messages, checking each header before its
// payload is buffered. One reader per direction and thread. Its buffer
// grows to at most one header and one largest payload of an admitted kind
// beyond what was fed and not yet read.
class GUI_FORMS_API HostedMessageReader final {
public:
    // `from_child`: the reader accepts the kinds a child sends (the parent's
    // reader) or the kinds a parent sends (the child's), of `role`
    // (hosted_message_kind_valid), each up to its payload limit
    // (hosted_payload_limit).
    explicit HostedMessageReader(bool from_child, HostedRole role = HostedRole::content) noexcept
        : from_child_(from_child), role_(role) {}

    // Appends received bytes.
    void feed(std::span<const std::byte> bytes);
    // Takes the next whole message into `out`. After a refusal every later
    // call repeats it.
    [[nodiscard]] HostedReadResult next(HostedMessage& out);
    // Bytes fed and not yet taken.
    [[nodiscard]] std::size_t pending_bytes() const noexcept { return buffer_.size() - consumed_; }

private:
    std::vector<std::byte> buffer_{};
    std::size_t consumed_{};
    HostedReadResult broken_{HostedReadResult::need_more};
    bool from_child_{};
    HostedRole role_{HostedRole::content};
};

} // namespace gui_forms
