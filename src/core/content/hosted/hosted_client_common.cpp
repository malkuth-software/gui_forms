// The hosted program's end, every platform's part (hosted_client.hpp): the
// channel is a stream of the client's own io loop (hosted_channel.hpp), so
// pumping, sending and closing are the same on macOS, Linux and Windows.
// hosted_client_posix.cpp and hosted_client_windows.cpp check the inherited
// channel and frame region, map the region and adopt the channel.
// Compiled into gui_forms_hosted_client.

#include "gui_forms/content/hosted/hosted_client.hpp"

#include "hosted_channel.hpp"

#include <stxlib/optional.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>

namespace gui_forms {

HostedClient::HostedClient(std::int32_t channel, std::byte* region, std::uint64_t slot_bytes, std::uint32_t slot_count) noexcept
    : channel_(channel), region_(region), slot_bytes_(slot_bytes), slot_count_(slot_count) {}

void HostedClient::adopt_environment_role() {
    const std::string variable(hosted_environment_role);
    const char* const value = std::getenv(variable.c_str());
    const bool program = value != nullptr && std::string_view(value) == hosted_role_program_value;
    role_ = program ? HostedRole::program : HostedRole::content;
    reader_ = HostedMessageReader(false, role_);
}

void HostedClient::close_channel(bool flush) noexcept {
    if (!connected()) {
        return;
    }
    channel_ = -1;
    channel_handle_ = 0U;
    if (!channel_state_.present() || !(*channel_state_).channel) {
        return;
    }
    detail::HostedChannel& channel = *(*channel_state_).channel;
    channel.close(flush ? stxlib::io::CloseMode::flush : stxlib::io::CloseMode::discard);
    // After a flush, the parent takes the last bytes (goodbye, the last
    // frame) or goes away; a discard ends at once.
    channel.wait_ended();
}

bool HostedClient::send(HostedMessageKind kind, std::span<const std::byte> payload) {
    if (!connected()) {
        return false;
    }
    outgoing_.clear();
    append_hosted_message(outgoing_, kind, payload);
    if ((*(*channel_state_).channel).send_all(outgoing_)) {
        return true;
    }
    close_channel(false);
    return false;
}

void HostedClient::handle(const HostedMessage& message) {
    switch (message.kind) {
    case HostedMessageKind::configure: {
        HostedConfigureRecord record{};
        if (decode_hosted_configure(message.payload, record)) {
            request_ = record;
        }
        return;
    }
    case HostedMessageKind::release: {
        std::uint32_t slot = 0U;
        if (decode_hosted_slot(message.payload, slot) && slot < slot_count_) {
            slot_free_[slot] = true;
        }
        return;
    }
    case HostedMessageKind::key: {
        HostedClientInput input{};
        input.kind = HostedMessageKind::key;
        if (decode_hosted_key(message.payload, input.key)) {
            input_.push_back(std::move(input));
        }
        return;
    }
    case HostedMessageKind::text: {
        HostedClientInput input{};
        input.kind = HostedMessageKind::text;
        if (decode_hosted_text(message.payload, input.text, input.composing)) {
            input_.push_back(std::move(input));
        }
        return;
    }
    case HostedMessageKind::pointer: {
        HostedClientInput input{};
        input.kind = HostedMessageKind::pointer;
        if (decode_hosted_pointer(message.payload, input.pointer)) {
            input_.push_back(std::move(input));
        }
        return;
    }
    case HostedMessageKind::focus: {
        HostedClientInput input{};
        input.kind = HostedMessageKind::focus;
        if (decode_hosted_focus(message.payload, input.focused)) {
            input_.push_back(std::move(input));
        }
        return;
    }
    case HostedMessageKind::stop:
        stop_requested_ = true;
        return;
    case HostedMessageKind::ping: {
        // A client that pumps is alive enough to answer: no child goes
        // stale for forgetting to. One with its own interface thread
        // answers from there instead (set_answers_pings).
        if (answers_pings_) {
            static_cast<void>(pong());
            return;
        }
        HostedClientInput input{};
        input.kind = HostedMessageKind::ping;
        input_.push_back(std::move(input));
        return;
    }
    // A program's kinds; the reader admits them only in a program's
    // session. A record that does not decode is a broken parent.
    case HostedMessageKind::layer_key: {
        HostedClientInput input{};
        input.kind = HostedMessageKind::layer_key;
        if (decode_hosted_sequenced_key(message.payload, input.sequence, input.key)) {
            input_.push_back(std::move(input));
            return;
        }
        break;
    }
    case HostedMessageKind::layer_text: {
        HostedClientInput input{};
        input.kind = HostedMessageKind::layer_text;
        if (decode_hosted_text(message.payload, input.text, input.composing)) {
            input_.push_back(std::move(input));
            return;
        }
        break;
    }
    case HostedMessageKind::layer_pointer: {
        HostedClientInput input{};
        input.kind = HostedMessageKind::layer_pointer;
        if (decode_hosted_layer_pointer(message.payload, input.layer, input.pointer)) {
            input_.push_back(std::move(input));
            return;
        }
        break;
    }
    case HostedMessageKind::layer_focus: {
        HostedClientInput input{};
        input.kind = HostedMessageKind::layer_focus;
        if (decode_hosted_layer_focus(message.payload, input.layer, input.focused)) {
            input_.push_back(std::move(input));
            return;
        }
        break;
    }
    case HostedMessageKind::layer_dismiss: {
        HostedClientInput input{};
        input.kind = HostedMessageKind::layer_dismiss;
        if (decode_hosted_layer_id(message.payload, input.layer)) {
            input_.push_back(std::move(input));
            return;
        }
        break;
    }
    case HostedMessageKind::environment: {
        HostedClientInput input{};
        input.kind = HostedMessageKind::environment;
        if (decode_hosted_environment(message.payload, input.environment)) {
            input_.push_back(std::move(input));
            return;
        }
        break;
    }
    case HostedMessageKind::close_query: {
        HostedClientInput input{};
        input.kind = HostedMessageKind::close_query;
        if (decode_hosted_query(message.payload, input.query)) {
            input_.push_back(std::move(input));
            return;
        }
        break;
    }
    case HostedMessageKind::answer:
    case HostedMessageKind::semantic_action:
    case HostedMessageKind::automation_call:
        // Queued as they are; the hosted host decodes them
        // (src/host/hosted).
        {
            HostedClientInput input{};
            input.kind = message.kind;
            input.payload = message.payload;
            input_.push_back(std::move(input));
        }
        return;
    case HostedMessageKind::hello:
    case HostedMessageKind::frame:
    case HostedMessageKind::heartbeat:
    case HostedMessageKind::semantics:
    case HostedMessageKind::goodbye:
    case HostedMessageKind::pong:
        // The child's own kinds: a parent never sends them, so the channel
        // is closed below as for a broken peer.
        break;
    default:
        // A kind outside the protocol: the channel is closed below.
        break;
    }
    // The reader admits only the parent's kinds.
    close_channel(false);
}

void HostedClient::wake() noexcept {
    if (channel_state_.present() && (*channel_state_).channel) {
        (*(*channel_state_).channel).wake();
    }
}

bool HostedClient::pump(std::chrono::milliseconds timeout) {
    // A negative wait is no wait; a long one is the caller's to choose.
    std::chrono::milliseconds wait = std::max(timeout, std::chrono::milliseconds(0));
    while (connected() && !stop_requested_) {
        detail::HostedChannel& channel = *(*channel_state_).channel;
        if (channel.wait(wait) == detail::HostedWait::timed_out) {
            break;
        }
        chunk_.clear();
        static_cast<void>(channel.take(chunk_));
        if (!chunk_.empty()) {
            reader_.feed(chunk_);
            while (connected()) {
                const HostedReadResult result = reader_.next(message_);
                if (result == HostedReadResult::need_more) {
                    break;
                }
                if (result != HostedReadResult::message) {
                    close_channel(false);
                    break;
                }
                handle(message_);
            }
        }
        if (connected() && channel.finished()) {
            // The parent closed its end: nothing more can arrive.
            close_channel(false);
            break;
        }
        // After the first bytes, take only what is already there.
        if (chunk_.empty()) {
            break;
        }
        wait = std::chrono::milliseconds(0);
    }
    const bool running = connected() && !stop_requested_;
    return running;
}

stxlib::Optional<std::uint32_t> HostedClient::acquire_slot(std::chrono::milliseconds timeout) {
    // At most a day, so now() + timeout cannot overflow (A-gf-host-02-F13).
    const std::chrono::milliseconds bounded = std::min(timeout, std::chrono::milliseconds(std::chrono::hours(24)));
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + bounded;
    for (;;) {
        for (std::uint32_t slot = 0U; slot < slot_count_; ++slot) {
            if (slot_free_[slot]) {
                return stxlib::Optional<std::uint32_t>::of(slot);
            }
        }
        const std::chrono::steady_clock::duration left = deadline - std::chrono::steady_clock::now();
        const std::chrono::milliseconds wait = std::chrono::duration_cast<std::chrono::milliseconds>(left);
        if (wait.count() <= 0) {
            return stxlib::Optional<std::uint32_t>::none();
        }
        if (!pump(wait)) {
            return stxlib::Optional<std::uint32_t>::none();
        }
    }
}

std::span<std::byte> HostedClient::slot_pixels(std::uint32_t slot) noexcept {
    if (slot >= slot_count_ || region_ == nullptr) {
        return std::span<std::byte>{};
    }
    const std::uint64_t start = static_cast<std::uint64_t>(slot) * slot_bytes_;
    const std::span<std::byte> pixels(region_ + start, static_cast<std::size_t>(slot_bytes_));
    return pixels;
}

bool HostedClient::publish(const HostedFrameRecord& record) {
    if (record.slot >= slot_count_ || !slot_free_[record.slot]) {
        return false;
    }
    encode_hosted_frame(payload_, record);
    const bool sent = send(HostedMessageKind::frame, payload_);
    if (sent) {
        slot_free_[record.slot] = false;
    }
    return sent;
}

bool HostedClient::heartbeat() {
    const bool sent = send(HostedMessageKind::heartbeat, {});
    return sent;
}

bool HostedClient::pong() {
    const bool sent = send(HostedMessageKind::pong, {});
    return sent;
}

bool HostedClient::publish_semantics(const ContentSemantics& semantics) {
    encode_hosted_semantics(payload_, semantics);
    const bool sent = send(HostedMessageKind::semantics, payload_);
    return sent;
}

bool HostedClient::goodbye() {
    const bool sent = send(HostedMessageKind::goodbye, {});
    return sent;
}

bool HostedClient::publish_layer(const HostedLayerRecord& record) {
    if (role_ != HostedRole::program) {
        return false;
    }
    encode_hosted_layer(payload_, record);
    const bool sent = send(HostedMessageKind::layer, payload_);
    return sent;
}

bool HostedClient::close_layer(std::uint32_t layer) {
    if (role_ != HostedRole::program || layer == 0U) {
        return false;
    }
    encode_hosted_layer_id(payload_, layer);
    const bool sent = send(HostedMessageKind::layer_closed, payload_);
    return sent;
}

bool HostedClient::publish_layer_frame(std::uint32_t layer, const HostedFrameRecord& record) {
    if (role_ != HostedRole::program || layer == 0U || record.slot >= slot_count_ || !slot_free_[record.slot]) {
        return false;
    }
    encode_hosted_layer_frame(payload_, layer, record);
    const bool sent = send(HostedMessageKind::layer_frame, payload_);
    if (sent) {
        slot_free_[record.slot] = false;
    }
    return sent;
}

bool HostedClient::return_key(std::uint64_t sequence, const HostedKeyRecord& record) {
    if (role_ != HostedRole::program) {
        return false;
    }
    encode_hosted_sequenced_key(payload_, sequence, record);
    const bool sent = send(HostedMessageKind::key_unhandled, payload_);
    return sent;
}

bool HostedClient::answer_close(std::uint64_t query, bool allowed) {
    if (role_ != HostedRole::program) {
        return false;
    }
    encode_hosted_close_answer(payload_, query, allowed);
    const bool sent = send(HostedMessageKind::close_answer, payload_);
    return sent;
}

bool HostedClient::publish_request(const HostedRequestRecord& record) {
    if (role_ != HostedRole::program) {
        return false;
    }
    encode_hosted_request(payload_, record);
    const bool sent = send(HostedMessageKind::request, payload_);
    return sent;
}

bool HostedClient::publish_state(const HostedPublishedRecord& record) {
    if (role_ != HostedRole::program) {
        return false;
    }
    encode_hosted_published(payload_, record);
    const bool sent = send(HostedMessageKind::published, payload_);
    return sent;
}

bool HostedClient::publish_semantic_tree(std::uint32_t layer, const SemanticSnapshot& snapshot) {
    if (role_ != HostedRole::program) {
        return false;
    }
    encode_hosted_semantic_tree(payload_, layer, snapshot);
    const bool sent = send(HostedMessageKind::semantic_tree, payload_);
    return sent;
}

bool HostedClient::publish_menu(const HostedMenuRecord& record) {
    if (role_ != HostedRole::program) {
        return false;
    }
    encode_hosted_menu(payload_, record);
    const bool sent = send(HostedMessageKind::commands, payload_);
    return sent;
}

bool HostedClient::publish_automation_reply(const HostedAutomationReplyRecord& record) {
    if (role_ != HostedRole::program) {
        return false;
    }
    encode_hosted_automation_reply(payload_, record);
    const bool sent = send(HostedMessageKind::automation_reply, payload_);
    return sent;
}

void HostedClient::take_input(std::vector<HostedClientInput>& out) {
    for (HostedClientInput& input : input_) {
        out.push_back(std::move(input));
    }
    input_.clear();
}

} // namespace gui_forms
