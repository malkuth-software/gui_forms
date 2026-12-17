#pragma once

// The hosted program's end (hosted_content.hpp, hosted_protocol.hpp): a
// program GUI.Forms started with make_hosted_content connects with
// HostedClient::connect, draws into the frame slots the parent releases and
// publishes them, and reads its input. One thread uses a client. Its
// channel is a stream of an io loop the client runs (stxlib::io): a send
// waits only while the parent is slow to read, a wait the parent ends by
// reading, closing the channel or killing the program, and the destructor
// flushes what was sent before it closes. The client
// library (gui_forms_hosted_client: macOS, Linux and Windows) links the
// protocol and nothing of the interface.
//
//     std::unique_ptr<HostedClient> client = HostedClient::connect();
//     if (!client) return 1;                         // not started by GUI.Forms
//     while ((*client).pump(std::chrono::milliseconds(0))) {
//         stxlib::Optional<std::uint32_t> slot = (*client).acquire_slot(std::chrono::milliseconds(100));
//         if (!slot) continue;
//         std::span<std::byte> pixels = (*client).slot_pixels(*slot);
//         ... draw width by height BGRA rows into pixels ...
//         (*client).publish(HostedFrameRecord{*slot, width, height, true, row_bytes, {}});
//     }
//     // pump returned false: the parent asked to stop or went away; exit.

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/content/hosted/hosted_program_wire.hpp"
#include "gui_forms/content/hosted/hosted_protocol.hpp"

#include <stxlib/optional.hpp>
#include <stxlib/unique.hpp>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace gui_forms {

namespace detail {
// The channel's io loop and stream (the program's own loop; the I/O
// migration, 2026-11-29): the client never reads or writes the channel
// itself.
struct HostedClientChannelState;
} // namespace detail

// One input event the parent forwarded. `kind` is key, text, pointer or
// focus and says which fields are set. They arrive in the order the
// surface received them (ContentSurface::start_hosted_content).
//
// A ping (no fields) is the frame asking whether the child is alive after
// half its stale interval of silence. By default HostedClient answers it
// itself, from pump, and never queues it; a child with an interface thread
// whose health the answer should stand for turns that off
// (set_answers_pings) and answers with pong from that thread (a hosted
// host does so from its host work).
//
// A hosted program (role() is HostedRole::program) receives the program
// kinds as well: layer_key (`sequence`, `key`), layer_text (`text`,
// `composing`), layer_pointer (`layer`, `pointer`), layer_focus (`layer`,
// `focused`), layer_dismiss (`layer`), environment (`environment`) and
// close_query (`query`); answer, semantic_action and automation_call
// arrive as their payload (`payload`), for the hosted host to decode.
struct GUI_FORMS_API HostedClientInput final {
    HostedMessageKind kind{HostedMessageKind::key};
    HostedKeyRecord key{};
    HostedPointerRecord pointer{};
    std::string text{};
    bool composing{};
    bool focused{};
    std::uint32_t layer{};
    std::uint64_t sequence{};
    std::uint64_t query{};
    HostedEnvironmentRecord environment{};
    std::vector<std::byte> payload{};
};

class GUI_FORMS_API HostedClient final {
public:
    // Connects to the parent the environment names, maps the frame region
    // and sends hello. None when the process was not started as hosted
    // content (the variables are missing or name no usable descriptors).
    [[nodiscard]] static std::unique_ptr<HostedClient> connect();
    ~HostedClient();
    HostedClient(const HostedClient&) = delete;
    HostedClient& operator=(const HostedClient&) = delete;

    [[nodiscard]] std::uint32_t slot_count() const noexcept { return slot_count_; }
    // Content, or a program that runs as a document of a frame program
    // (the parent's GUI_FORMS_HOSTED_ROLE).
    [[nodiscard]] HostedRole role() const noexcept { return role_; }
    [[nodiscard]] std::uint64_t slot_bytes() const noexcept { return slot_bytes_; }

    // Waits up to `timeout` for parent messages and handles every one that
    // arrived: configure updates request(), release frees a slot, input
    // (key, text, pointer, focus) is queued for take_input, stop sets
    // stop_requested(). Returns false once
    // a stop was asked for or the channel closed or broke.
    bool pump(std::chrono::milliseconds timeout);
    // Ends a pump's current or next wait early (it then returns true with
    // nothing handled). The one call another thread may make, while the
    // client lives.
    void wake() noexcept;
    // The region's device size and scale as last configured (zero before
    // the first configure).
    [[nodiscard]] HostedConfigureRecord request() const noexcept { return request_; }
    [[nodiscard]] bool stop_requested() const noexcept { return stop_requested_; }
    [[nodiscard]] bool connected() const noexcept { return channel_ >= 0 || channel_handle_ != 0U; }

    // A slot the parent has released, pumping up to `timeout` for one; none
    // on timeout, stop or a closed channel.
    [[nodiscard]] stxlib::Optional<std::uint32_t> acquire_slot(std::chrono::milliseconds timeout);
    // The slot's writable bytes, slot_bytes() long, valid while the client
    // lives. An empty span for a slot that does not exist.
    [[nodiscard]] std::span<std::byte> slot_pixels(std::uint32_t slot) noexcept;
    // Sends the frame in `record.slot`; the slot is in use until the parent
    // releases it. False when the slot is not one acquire_slot gave, or the
    // channel is closed.
    bool publish(const HostedFrameRecord& record);
    bool heartbeat();
    // The answer to a ping (HostedClientInput); counted by the frame as a
    // heartbeat.
    bool pong();
    // Whether pump answers a ping at once (the default) or queues it as
    // input for the child to answer with pong.
    void set_answers_pings(bool answers) noexcept { answers_pings_ = answers; }
    [[nodiscard]] bool answers_pings() const noexcept { return answers_pings_; }
    bool publish_semantics(const ContentSemantics& semantics);
    // Says the program is about to exit on its own.
    bool goodbye();
    // Moves the input received so far to the end of `out`.
    void take_input(std::vector<HostedClientInput>& out);

    // A program's sends (role() is HostedRole::program; false otherwise, or
    // when the channel is closed). Throw what the encoders throw
    // (hosted_protocol.hpp) for a record out of range.
    // A window opened, or its place, kind or title changed.
    bool publish_layer(const HostedLayerRecord& record);
    bool close_layer(std::uint32_t layer);
    // A frame of a layer other than the document's, in a slot acquire_slot
    // gave; the slot is in use until the parent releases it.
    bool publish_layer_frame(std::uint32_t layer, const HostedFrameRecord& record);
    // A layer_key the program left unhandled, back to the frame.
    bool return_key(std::uint64_t sequence, const HostedKeyRecord& record);
    bool answer_close(std::uint64_t query, bool allowed);
    // What only the frame can do (hosted_program_wire.hpp): a dialog's
    // request is answered by an `answer` input; the published state, a
    // layer's semantic tree and the main menu replace the last ones sent.
    bool publish_request(const HostedRequestRecord& record);
    bool publish_state(const HostedPublishedRecord& record);
    bool publish_semantic_tree(std::uint32_t layer, const SemanticSnapshot& snapshot);
    bool publish_menu(const HostedMenuRecord& record);
    bool publish_automation_reply(const HostedAutomationReplyRecord& record);
    // The channel's descriptor, for tests that write bytes outside the
    // protocol; -1 once closed, and always on Windows, which has
    // channel_handle() instead. The client's io loop reads and writes it, so
    // a program neither reads it nor waits on it; write() on it goes
    // between the client's own sends.
    [[nodiscard]] std::int32_t channel_descriptor() const noexcept { return channel_; }
    // Windows: the channel's HANDLE value, for the same use; 0 once closed,
    // and always elsewhere. It is the child end of a named pipe opened with
    // FILE_FLAG_OVERLAPPED and served by the client's io loop through its
    // completion port, so a WriteFile of one's own passes an OVERLAPPED
    // whose hEvent has its low bit set (no completion packet reaches the
    // loop).
    [[nodiscard]] std::uintptr_t channel_handle() const noexcept { return channel_handle_; }

private:
    HostedClient(std::int32_t channel, std::byte* region, std::uint64_t slot_bytes, std::uint32_t slot_count) noexcept;
    bool send(HostedMessageKind kind, std::span<const std::byte> payload);
    // Reads the role from the environment and sets the reader to it; each
    // platform's connect calls it before the hello.
    void adopt_environment_role();
    void handle(const HostedMessage& message);
    // Closes the stream: flushing (the destructor) or discarding (a broken
    // protocol).
    void close_channel(bool flush) noexcept;

    std::int32_t channel_{-1};
    std::uintptr_t channel_handle_{};
    stxlib::Unique<detail::HostedClientChannelState> channel_state_{};
    std::byte* region_{};
    std::uint64_t slot_bytes_{};
    std::uint32_t slot_count_{};
    // Whether each slot is free to draw (released or never published).
    std::array<bool, hosted_slot_count> slot_free_{true, true};
    HostedConfigureRecord request_{0U, 0U, 1.0, 0U};
    bool stop_requested_{};
    bool answers_pings_{true};
    HostedRole role_{HostedRole::content};
    HostedMessageReader reader_{false};
    HostedMessage message_{};
    std::vector<std::byte> outgoing_{};
    std::vector<std::byte> payload_{};
    std::vector<std::byte> chunk_{};
    std::vector<HostedClientInput> input_{};
};

} // namespace gui_forms
