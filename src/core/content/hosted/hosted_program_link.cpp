#include "hosted_program_link.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/detail/fail_fast_gate.hpp"
#include "gui_forms/content/types/content_types.hpp"

#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace gui_forms {

namespace detail {

// The doorbell to ring after the lock, if any.
struct PendingWake final {
    std::function<void()> wake{};
};

namespace {

// Queues `event` under the state's lock; the doorbell to ring, when this
// event is the first since the last take.
PendingWake queue_event(HostedProgramState& state, HostedProgramEvent event) {
    PendingWake pending{};
    const stxlib::ScopedLock lock(state.mutex);
    state.events.append_or_throw(std::move(event));
    if (state.armed && state.wake) {
        state.armed = false;
        pending.wake = state.wake;
    }
    return pending;
}

// The doorbell may only post (set_wake); a throw from it is a defect,
// stopped at the gate.
void ring(const PendingWake& pending) noexcept {
    if (pending.wake) {
        // not a call-out: the doorbell only posts (set_wake); the handlers it wakes run later, from the queue.
        gui_forms::detail::call_object_failing_fast("hosted.wake", pending.wake);
    }
}

void post_event(HostedProgramState& state, HostedProgramEvent event) {
    const PendingWake pending = queue_event(state, std::move(event));
    ring(pending);
}

HostedLayerView* find_layer(HostedProgramState& state, std::uint32_t layer) noexcept {
    for (HostedLayerView& view : state.layers.mutable_view()) {
        if (view.layer == layer) {
            return &view;
        }
    }
    return nullptr;
}

// Removes `layer` from the table; false when it was not open. Under the
// lock. The table is a handful of layers: rebuilding it is the removal.
bool remove_layer(HostedProgramState& state, std::uint32_t layer) {
    stx::Vector<HostedLayerView> kept{};
    bool found = false;
    for (HostedLayerView& view : state.layers.mutable_view()) {
        if (view.layer == layer) {
            found = true;
        } else {
            kept.append_or_throw(std::move(view));
        }
    }
    state.layers = std::move(kept);
    return found;
}

// The program's layers are few by construction (a window and its popups,
// menus and dialogs); a program that opens more is broken.
inline constexpr std::size_t maximum_hosted_layers = 256U;
// Dialogs open at once, likewise.
inline constexpr std::size_t maximum_hosted_requests = 64U;

HostedProgramOutcome breach(std::string reason) {
    HostedProgramBreach failure{};
    failure.reason = std::move(reason);
    return HostedProgramOutcome{std::move(failure)};
}

HostedProgramOutcome handled() {
    return HostedProgramOutcome{HostedProgramHandled{}};
}

HostedProgramOutcome release(std::uint32_t slot) {
    HostedProgramRelease released{};
    released.slot = slot;
    return HostedProgramOutcome{released};
}

HostedProgramOutcome handle_layer(HostedProgramState& state, std::span<const std::byte> payload) {
    HostedLayerRecord record{};
    if (!decode_hosted_layer(payload, record)) {
        return breach("a malformed layer record");
    }
    HostedLayerPlaced placed{};
    {
        const stxlib::ScopedLock lock(state.mutex);
        HostedLayerView* const existing = find_layer(state, record.layer);
        const bool owner_open = record.owner == 0U || find_layer(state, record.owner) != nullptr;
        if (!owner_open) {
            return breach("a layer owned by a layer that is not open");
        }
        if (existing == nullptr) {
            if (state.layers.size() >= maximum_hosted_layers) {
                return breach("more layers than a program may open");
            }
            // One document layer per program: its primary window.
            if (record.kind == HostedLayerKind::document) {
                for (const HostedLayerView& view : state.layers.view()) {
                    if (view.kind == HostedLayerKind::document) {
                        return breach("a second document layer");
                    }
                }
            }
            HostedLayerView view{};
            view.layer = record.layer;
            // A 1 x 1 placeholder until the first frame reshapes it, as a
            // content channel's (a description of zero size makes none).
            LiveSurfaceDescription placeholder{};
            placeholder.width = 1U;
            placeholder.height = 1U;
            view.surface = LiveSurface::create(placeholder);
            if (!view.surface) {
                return breach("no surface for a new layer");
            }
            state.layers.append_or_throw(std::move(view));
            placed.opened = true;
        } else if ((*existing).kind != record.kind &&
                   ((*existing).kind == HostedLayerKind::document || record.kind == HostedLayerKind::document)) {
            return breach("a layer that changed to or from the document");
        }
        HostedLayerView& view = *find_layer(state, record.layer);
        view.owner = record.owner;
        view.kind = record.kind;
        view.modality = record.modality;
        view.bounds = Rect{record.x, record.y, record.width, record.height};
        view.scale = record.scale;
        view.title = std::move(record.title);
        placed.view = view;
    }
    post_event(state, HostedProgramEvent{std::move(placed)});
    return handled();
}

HostedProgramOutcome handle_layer_closed(HostedProgramState& state, std::span<const std::byte> payload) {
    std::uint32_t layer = 0U;
    if (!decode_hosted_layer_id(payload, layer)) {
        return breach("a malformed layer_closed");
    }
    bool found = false;
    {
        const stxlib::ScopedLock lock(state.mutex);
        found = remove_layer(state, layer);
    }
    if (!found) {
        return breach("a closed layer that was not open");
    }
    HostedLayerClosed closed{};
    closed.layer = layer;
    post_event(state, HostedProgramEvent{closed});
    return handled();
}

// Copies the frame into the layer's surface. A busy surface drops the
// frame (the next one replaces it), as a content surface's does.
void copy_into(LiveSurface& surface, const ContentFrame& frame) {
    const LiveSurfaceSnapshot before = surface.snapshot();
    const bool reshape = before.description.width != frame.width || before.description.height != frame.height ||
                         before.description.opaque != frame.opaque;
    if (reshape) {
        LiveSurfaceDescription description = before.description;
        description.width = frame.width;
        description.height = frame.height;
        description.opaque = frame.opaque;
        if (!surface.reconfigure(description)) {
            return;
        }
    }
    LiveSurfaceWriteLease lease = surface.try_acquire_write(false);
    if (!lease) {
        return;
    }
    const std::uint64_t target_row_bytes = lease.row_bytes();
    const std::uint64_t row_copy = static_cast<std::uint64_t>(frame.width) * content_frame_pixel_bytes;
    BorrowedMutableSpan<std::byte> target = lease.pixels();
    const std::uint64_t target_extent = content_frame_extent_bytes(frame.width, frame.height, target_row_bytes);
    if (lease.width() != frame.width || lease.height() != frame.height || target_row_bytes < row_copy ||
        target_extent == 0U || static_cast<std::uint64_t>(target.size()) < target_extent) {
        lease.abandon();
        return;
    }
    std::byte* const destination = target.data();
    const std::byte* const source = frame.pixels.data();
    const std::size_t row_length = static_cast<std::size_t>(row_copy);
    // The surface's buffer is its own allocation; the slot is the region's.
    for (std::uint32_t row = 0U; row < frame.height; ++row) {
        const std::uint64_t source_offset = static_cast<std::uint64_t>(row) * frame.row_bytes;
        const std::uint64_t target_offset = static_cast<std::uint64_t>(row) * target_row_bytes;
        std::memcpy(destination + target_offset, source + source_offset, row_length);
    }
    Rect damage{};
    if (!frame.damage.empty() && !reshape) {
        damage = Rect{static_cast<double>(frame.damage.x), static_cast<double>(frame.damage.y),
                      static_cast<double>(frame.damage.width), static_cast<double>(frame.damage.height)};
    }
    static_cast<void>(lease.publish(damage, 0U));
}

HostedProgramOutcome handle_layer_frame(HostedProgramState& state, std::span<const std::byte> payload,
                                        std::span<const std::byte> region, std::uint64_t slot_bytes) {
    std::uint32_t layer = 0U;
    HostedFrameRecord record{};
    if (!decode_hosted_layer_frame(payload, layer, record)) {
        return breach("a malformed layer frame record");
    }
    const HostedFrameView view = view_hosted_frame(record, region, hosted_slot_count, slot_bytes);
    if (view.check == HostedFrameCheck::refused_slot) {
        return breach("a layer frame in a slot that does not exist");
    }
    std::shared_ptr<LiveSurface> surface{};
    {
        const stxlib::ScopedLock lock(state.mutex);
        HostedLayerView* const found = find_layer(state, layer);
        if (found == nullptr) {
            return breach("a frame for a layer that is not open");
        }
        // The document layer's frames are the surface's (`frame`).
        if ((*found).kind == HostedLayerKind::document) {
            return breach("a layer frame for the document layer");
        }
        surface = (*found).surface;
    }
    // A refused frame (it does not fit its slot) is dropped and the layer
    // keeps its last one, as the document's does; the slot goes back.
    if (view.check == HostedFrameCheck::accepted) {
        copy_into(*surface, view.frame);
        HostedLayerPainted painted{};
        painted.layer = layer;
        post_event(state, HostedProgramEvent{painted});
    }
    return release(record.slot);
}

HostedProgramOutcome handle_key_unhandled(HostedProgramState& state, std::span<const std::byte> payload) {
    std::uint64_t sequence = 0U;
    HostedKeyRecord record{};
    if (!decode_hosted_sequenced_key(payload, sequence, record)) {
        return breach("a malformed returned key");
    }
    // Only a key the frame sent can come back.
    const std::uint64_t sent = state.key_sequence.load(std::memory_order_acquire);
    if (sequence == 0U || sequence > sent) {
        return breach("a returned key the frame never sent");
    }
    if (record.action > static_cast<std::uint32_t>(KeyAction::up) ||
        record.modifiers > static_cast<std::uint32_t>(0xFFU)) {
        return breach("a returned key out of range");
    }
    HostedKeyReturned returned{};
    returned.sequence = sequence;
    returned.key.action = static_cast<KeyAction>(record.action);
    returned.key.physical_key = record.physical_key;
    returned.key.modifiers = static_cast<Modifier>(record.modifiers);
    returned.key.repeat = record.repeat;
    post_event(state, HostedProgramEvent{returned});
    return handled();
}

HostedProgramOutcome handle_close_answer(HostedProgramState& state, std::span<const std::byte> payload) {
    std::uint64_t query = 0U;
    bool allowed = false;
    if (!decode_hosted_close_answer(payload, query, allowed)) {
        return breach("a malformed close answer");
    }
    if (query > state.close_query.load(std::memory_order_acquire)) {
        return breach("an answer to a close query never asked");
    }
    HostedCloseAnswered answered{};
    answered.query = query;
    answered.allowed = allowed;
    post_event(state, HostedProgramEvent{answered});
    return handled();
}

HostedProgramOutcome handle_request(HostedProgramState& state, std::span<const std::byte> payload) {
    HostedRequestRecord record{};
    if (!decode_hosted_request(payload, record)) {
        return breach("a malformed request");
    }
    {
        const stxlib::ScopedLock lock(state.mutex);
        if (record.request <= state.newest_request) {
            return breach("a request that is not newer than the last");
        }
        if (find_layer(state, record.layer) == nullptr) {
            return breach("a request for a layer that is not open");
        }
        if (hosted_request_answered(record.kind) && state.requests.size() >= maximum_hosted_requests) {
            return breach("more outstanding requests than a program may have");
        }
        state.newest_request = record.request;
        if (hosted_request_answered(record.kind)) {
            state.requests.append_or_throw(std::uint64_t(record.request));
        }
    }
    HostedRequestRaised raised{};
    raised.request = std::move(record);
    post_event(state, HostedProgramEvent{std::move(raised)});
    return handled();
}

HostedProgramOutcome handle_published(HostedProgramState& state, std::span<const std::byte> payload) {
    HostedStatePublished published{};
    if (!decode_hosted_published(payload, published.state)) {
        return breach("a malformed published state");
    }
    post_event(state, HostedProgramEvent{published});
    return handled();
}

HostedProgramOutcome handle_semantic_tree(HostedProgramState& state, std::span<const std::byte> payload) {
    std::uint32_t layer = 0U;
    std::shared_ptr<SemanticSnapshot> snapshot = make_library_shared<SemanticSnapshot>();
    if (!decode_hosted_semantic_tree(payload, layer, *snapshot)) {
        return breach("a malformed semantic tree");
    }
    HostedSemanticsArrived arrived{};
    arrived.layer = layer;
    arrived.semantics = snapshot;
    {
        const stxlib::ScopedLock lock(state.mutex);
        HostedLayerView* const found = find_layer(state, layer);
        if (found == nullptr) {
            return breach("a semantic tree for a layer that is not open");
        }
        (*found).semantics = snapshot;
    }
    post_event(state, HostedProgramEvent{std::move(arrived)});
    return handled();
}

HostedProgramOutcome handle_commands(HostedProgramState& state, std::span<const std::byte> payload) {
    HostedMenuArrived arrived{};
    if (!decode_hosted_menu(payload, arrived.menu)) {
        return breach("a malformed menu");
    }
    post_event(state, HostedProgramEvent{std::move(arrived)});
    return handled();
}

// A reply to a call the router sent and still waits for; one to a call it
// forgot is dropped, one to a call never sent (or replied to already) is a
// breach. At most one reply waits per call.
HostedProgramOutcome handle_automation_reply(HostedProgramState& state, std::span<const std::byte> payload) {
    HostedAutomationReplyRecord record{};
    if (!decode_hosted_automation_reply(payload, record)) {
        return breach("a malformed automation reply");
    }
    HostedAutomationReplied replied{};
    replied.call = record.call;
    {
        const stxlib::ScopedLock lock(state.mutex);
        if (record.call == 0U || record.call >= state.next_call) {
            return breach("an automation reply to no call");
        }
        bool waiting = false;
        stx::Vector<std::uint64_t> kept{};
        for (const std::uint64_t call : state.calls.view()) {
            if (call == record.call) {
                waiting = true;
            } else {
                kept.append_or_throw(std::uint64_t(call));
            }
        }
        if (!waiting) {
            // Forgotten (cancelled), or a second reply: dropped.
            return handled();
        }
        state.calls = std::move(kept);
        state.replies.append_or_throw(std::move(record));
    }
    // After the lock: posting takes it.
    post_event(state, HostedProgramEvent{replied});
    return handled();
}

} // namespace

std::shared_ptr<HostedProgramState> make_hosted_program_state(std::shared_ptr<HostedInputState> input) {
    std::shared_ptr<HostedProgramState> state = make_library_shared<HostedProgramState>(std::move(input));
    return state;
}

bool hosted_program_kind(HostedMessageKind kind) noexcept {
    const std::uint32_t value = static_cast<std::uint32_t>(kind);
    const bool result = value >= static_cast<std::uint32_t>(HostedMessageKind::layer) &&
                        value <= static_cast<std::uint32_t>(HostedMessageKind::automation_reply);
    return result;
}

HostedProgramOutcome hosted_program_handle(HostedProgramState& state, const HostedMessage& message,
                                           std::span<const std::byte> region, std::uint64_t slot_bytes) {
    switch (message.kind) {
    case HostedMessageKind::layer:
        return handle_layer(state, message.payload);
    case HostedMessageKind::layer_closed:
        return handle_layer_closed(state, message.payload);
    case HostedMessageKind::layer_frame:
        return handle_layer_frame(state, message.payload, region, slot_bytes);
    case HostedMessageKind::key_unhandled:
        return handle_key_unhandled(state, message.payload);
    case HostedMessageKind::close_answer:
        return handle_close_answer(state, message.payload);
    case HostedMessageKind::request:
        return handle_request(state, message.payload);
    case HostedMessageKind::published:
        return handle_published(state, message.payload);
    case HostedMessageKind::semantic_tree:
        return handle_semantic_tree(state, message.payload);
    case HostedMessageKind::commands:
        return handle_commands(state, message.payload);
    case HostedMessageKind::automation_reply:
        return handle_automation_reply(state, message.payload);
    default:
        // Every other kind is the document's or the frame's, never a
        // program's to send: a breach, after the switch.
        break;
    }
    return breach("a kind that is not a program's");
}

bool hosted_program_stalled(const HostedProgramState& state) noexcept {
    const bool result = state.stalled.load(std::memory_order_acquire);
    return result;
}

void hosted_program_ended(HostedProgramState& state) {
    stx::Vector<HostedLayerView> closing{};
    HostedRequestsRevoked revoked{};
    {
        const stxlib::ScopedLock lock(state.mutex);
        closing = std::move(state.layers);
        state.layers = stx::Vector<HostedLayerView>{};
        for (const std::uint64_t request : state.requests.view()) {
            revoked.requests.push_back(request);
        }
        state.requests = stx::Vector<std::uint64_t>{};
    }
    // Its requests first, so nothing shown for one outlives its layer.
    if (!revoked.requests.empty()) {
        post_event(state, HostedProgramEvent{std::move(revoked)});
    }
    for (const HostedLayerView& view : closing.view()) {
        HostedLayerClosed closed{};
        closed.layer = view.layer;
        post_event(state, HostedProgramEvent{closed});
    }
}

} // namespace detail

// ---- the link ---------------------------------------------------------------

namespace {

// Queues a message that may not be dropped. A stall (the program stopped
// reading) is recorded and the worker woken to end the program.
HostedSendResult send_lossless(detail::HostedProgramState& state, HostedMessageKind kind,
                               std::span<const std::byte> payload) {
    detail::HostedInputState& input = *state.input;
    if (!input.connected.load(std::memory_order_acquire)) {
        return HostedSendResult::not_connected;
    }
    std::vector<std::byte> message{};
    append_hosted_message(message, kind, payload);
    const detail::HostedQueued queued = detail::hosted_queue_message(input, message, false);
    if (queued == detail::HostedQueued::queued) {
        return HostedSendResult::sent;
    }
    if (queued == detail::HostedQueued::stalled) {
        state.stalled.store(true, std::memory_order_release);
        const stxlib::ScopedLock lock(input.mutex);
        if (input.channel) {
            (*input.channel).wake();
        }
    }
    // A stall ends the program; no channel means it already ended.
    return HostedSendResult::not_connected;
}

} // namespace

HostedProgramLink::HostedProgramLink(std::shared_ptr<detail::HostedProgramState> state) noexcept
    : state_(std::move(state)) {}

void HostedProgramLink::clear_wake() noexcept {
    if (!state_) {
        return;
    }
    const stxlib::ScopedLock lock((*state_).mutex);
    (*state_).wake = nullptr;
    (*state_).armed = true;
}

void HostedProgramLink::set_wake(std::function<void()> wake) {
    if (!state_) {
        return;
    }
    detail::PendingWake pending{};
    {
        const stxlib::ScopedLock lock((*state_).mutex);
        (*state_).wake = std::move(wake);
        (*state_).armed = true;
        // Events that arrived before the doorbell was set ring it now.
        if (!(*state_).events.empty() && (*state_).wake) {
            (*state_).armed = false;
            pending.wake = (*state_).wake;
        }
    }
    detail::ring(pending);
}

void HostedProgramLink::take_events(std::vector<HostedProgramEvent>& out) {
    if (!state_) {
        return;
    }
    stx::Vector<HostedProgramEvent> taken{};
    {
        const stxlib::ScopedLock lock((*state_).mutex);
        taken = std::move((*state_).events);
        (*state_).events = stx::Vector<HostedProgramEvent>{};
        (*state_).armed = true;
    }
    for (HostedProgramEvent& event : taken.mutable_view()) {
        out.push_back(std::move(event));
    }
}

std::vector<HostedLayerView> HostedProgramLink::layers() const {
    std::vector<HostedLayerView> result{};
    if (!state_) {
        return result;
    }
    const stxlib::ScopedLock lock((*state_).mutex);
    for (const HostedLayerView& view : (*state_).layers.view()) {
        result.push_back(view);
    }
    return result;
}

std::uint64_t HostedProgramLink::next_key_sequence() noexcept {
    if (!state_) {
        return 0U;
    }
    const std::uint64_t sequence = (*state_).key_sequence.fetch_add(1U, std::memory_order_acq_rel) + 1U;
    return sequence;
}

HostedSendResult HostedProgramLink::send_key(std::uint64_t sequence, const KeyEvent& event) {
    if (!state_) {
        return HostedSendResult::not_connected;
    }
    HostedKeyRecord record{};
    record.action = static_cast<std::uint32_t>(event.action);
    record.physical_key = event.physical_key;
    record.modifiers = static_cast<std::uint32_t>(event.modifiers);
    record.repeat = event.repeat;
    std::vector<std::byte> payload{};
    encode_hosted_sequenced_key(payload, sequence, record);
    const HostedSendResult result = send_lossless(*state_, HostedMessageKind::layer_key, payload);
    return result;
}

HostedSendResult HostedProgramLink::send_text(std::string_view text, bool composing) {
    if (!state_) {
        return HostedSendResult::not_connected;
    }
    if (text.size() > hosted_maximum_payload_bytes - 4U) {
        return HostedSendResult::refused;
    }
    std::vector<std::byte> payload{};
    encode_hosted_text(payload, text, composing);
    const HostedSendResult result = send_lossless(*state_, HostedMessageKind::layer_text, payload);
    return result;
}

HostedSendResult HostedProgramLink::send_pointer(std::uint32_t layer, const PointerEvent& event,
                                                 Point device_position) {
    if (!state_) {
        return HostedSendResult::not_connected;
    }
    if (layer == 0U) {
        return HostedSendResult::refused;
    }
    HostedPointerRecord record{};
    record.action = static_cast<std::uint32_t>(event.action);
    record.button = static_cast<std::uint32_t>(event.button);
    record.modifiers = static_cast<std::uint32_t>(event.modifiers);
    record.click_count = event.click_count;
    record.x = device_position.x;
    record.y = device_position.y;
    record.wheel_x = event.wheel_delta.x;
    record.wheel_y = event.wheel_delta.y;
    std::vector<std::byte> payload{};
    encode_hosted_layer_pointer(payload, layer, record);
    // Moves may be dropped under a full backlog, as hosted content's are;
    // presses and releases may not.
    if (event.action == PointerAction::move) {
        detail::HostedInputState& input = *(*state_).input;
        if (!input.connected.load(std::memory_order_acquire)) {
            return HostedSendResult::not_connected;
        }
        std::vector<std::byte> message{};
        append_hosted_message(message, HostedMessageKind::layer_pointer, payload);
        const bool queued = detail::hosted_queue_message(input, message, true) == detail::HostedQueued::queued;
        if (!queued) {
            input.dropped.fetch_add(1U, std::memory_order_relaxed);
        }
        return HostedSendResult::sent;
    }
    const HostedSendResult result = send_lossless(*state_, HostedMessageKind::layer_pointer, payload);
    return result;
}

HostedSendResult HostedProgramLink::send_focus(std::uint32_t layer, bool focused) {
    if (!state_) {
        return HostedSendResult::not_connected;
    }
    if (layer == 0U) {
        return HostedSendResult::refused;
    }
    std::vector<std::byte> payload{};
    encode_hosted_layer_focus(payload, layer, focused);
    const HostedSendResult result = send_lossless(*state_, HostedMessageKind::layer_focus, payload);
    return result;
}

HostedSendResult HostedProgramLink::send_dismiss(std::uint32_t layer) {
    if (!state_) {
        return HostedSendResult::not_connected;
    }
    if (layer == 0U) {
        return HostedSendResult::refused;
    }
    std::vector<std::byte> payload{};
    encode_hosted_layer_id(payload, layer);
    const HostedSendResult result = send_lossless(*state_, HostedMessageKind::layer_dismiss, payload);
    return result;
}

HostedSendResult HostedProgramLink::send_environment(const HostedEnvironmentRecord& record) {
    if (!state_) {
        return HostedSendResult::not_connected;
    }
    std::vector<std::byte> payload{};
    try {
        encode_hosted_environment(payload, record);
    } catch (const std::length_error&) {
        // The declared edge: a record over its limits is refused, not sent.
        return HostedSendResult::refused;
    }
    const HostedSendResult result = send_lossless(*state_, HostedMessageKind::environment, payload);
    return result;
}

std::uint64_t HostedProgramLink::send_close_query() {
    if (!state_) {
        return 0U;
    }
    const std::uint64_t query = (*state_).close_query.fetch_add(1U, std::memory_order_acq_rel) + 1U;
    std::vector<std::byte> payload{};
    encode_hosted_query(payload, query);
    const HostedSendResult result = send_lossless(*state_, HostedMessageKind::close_query, payload);
    const std::uint64_t sent = result == HostedSendResult::sent ? query : 0U;
    return sent;
}

HostedSendResult HostedProgramLink::send_answer(const HostedAnswerRecord& answer) {
    if (!state_) {
        return HostedSendResult::not_connected;
    }
    if (answer.outcome == HostedAnswerOutcome::revoked) {
        return HostedSendResult::refused;
    }
    std::vector<std::byte> payload{};
    // The declared edge: a record over its limits is refused, not sent.
    try {
        encode_hosted_answer(payload, answer);
    } catch (const std::length_error&) {
        return HostedSendResult::refused;
    } catch (const std::invalid_argument&) {
        return HostedSendResult::refused;
    }
    {
        const stxlib::ScopedLock lock((*state_).mutex);
        stx::Vector<std::uint64_t> kept{};
        bool outstanding = false;
        for (const std::uint64_t request : (*state_).requests.view()) {
            if (request == answer.request) {
                outstanding = true;
            } else {
                kept.append_or_throw(std::uint64_t(request));
            }
        }
        if (!outstanding) {
            return HostedSendResult::refused;
        }
        (*state_).requests = std::move(kept);
    }
    const HostedSendResult result = send_lossless(*state_, HostedMessageKind::answer, payload);
    return result;
}

std::vector<std::uint64_t> HostedProgramLink::revoke_requests() {
    std::vector<std::uint64_t> revoked{};
    if (!state_) {
        return revoked;
    }
    {
        const stxlib::ScopedLock lock((*state_).mutex);
        for (const std::uint64_t request : (*state_).requests.view()) {
            revoked.push_back(request);
        }
        (*state_).requests = stx::Vector<std::uint64_t>{};
    }
    for (const std::uint64_t request : revoked) {
        HostedAnswerRecord answer{};
        answer.request = request;
        answer.outcome = HostedAnswerOutcome::revoked;
        std::vector<std::byte> payload{};
        encode_hosted_answer(payload, answer);
        static_cast<void>(send_lossless(*state_, HostedMessageKind::answer, payload));
    }
    return revoked;
}

std::vector<std::uint64_t> HostedProgramLink::outstanding_requests() const {
    std::vector<std::uint64_t> result{};
    if (!state_) {
        return result;
    }
    const stxlib::ScopedLock lock((*state_).mutex);
    for (const std::uint64_t request : (*state_).requests.view()) {
        result.push_back(request);
    }
    return result;
}

HostedSendResult HostedProgramLink::send_semantic_action(const HostedSemanticActionRecord& action) {
    if (!state_) {
        return HostedSendResult::not_connected;
    }
    std::vector<std::byte> payload{};
    try {
        encode_hosted_semantic_action(payload, action);
    } catch (const std::length_error&) {
        return HostedSendResult::refused;
    } catch (const std::invalid_argument&) {
        return HostedSendResult::refused;
    }
    const HostedSendResult result = send_lossless(*state_, HostedMessageKind::semantic_action, payload);
    return result;
}

std::uint64_t HostedProgramLink::send_automation_call(HostedAutomationCallRecord call) {
    if (!state_ || !connected()) {
        return 0U;
    }
    detail::HostedProgramState& state = *state_;
    {
        const stxlib::ScopedLock lock(state.mutex);
        call.call = state.next_call;
    }
    std::vector<std::byte> payload{};
    try {
        encode_hosted_automation_call(payload, call);
    } catch (const std::length_error&) {
        return 0U;
    } catch (const std::invalid_argument&) {
        return 0U;
    }
    {
        const stxlib::ScopedLock lock(state.mutex);
        // Calls are sent from the UI thread only, so the number is still
        // the next one.
        ++state.next_call;
        state.calls.append_or_throw(std::uint64_t(call.call));
    }
    if (send_lossless(state, HostedMessageKind::automation_call, payload) != HostedSendResult::sent) {
        forget_automation_call(call.call);
        return 0U;
    }
    return call.call;
}

bool HostedProgramLink::take_automation_reply(std::uint64_t call, HostedAutomationReplyRecord& reply) {
    if (!state_) {
        return false;
    }
    detail::HostedProgramState& state = *state_;
    const stxlib::ScopedLock lock(state.mutex);
    stx::Vector<HostedAutomationReplyRecord> kept{};
    bool found = false;
    for (HostedAutomationReplyRecord& waiting : state.replies.mutable_view()) {
        if (!found && waiting.call == call) {
            reply = std::move(waiting);
            found = true;
        } else {
            kept.append_or_throw(std::move(waiting));
        }
    }
    state.replies = std::move(kept);
    return found;
}

void HostedProgramLink::forget_automation_call(std::uint64_t call) noexcept {
    if (!state_) {
        return;
    }
    detail::HostedProgramState& state = *state_;
    const stxlib::ScopedLock lock(state.mutex);
    stx::Vector<std::uint64_t> kept{};
    for (const std::uint64_t waiting : state.calls.view()) {
        if (waiting != call && kept.push(std::uint64_t(waiting)).failed()) {
            // Out of memory: the rest of the waiting list is lost, so a
            // reply that arrives later for one of them is dropped as if
            // forgotten.
            break;
        }
    }
    state.calls = std::move(kept);
}

bool HostedProgramLink::connected() const noexcept {
    if (!state_) {
        return false;
    }
    const bool result = (*(*state_).input).connected.load(std::memory_order_acquire);
    return result;
}

} // namespace gui_forms
