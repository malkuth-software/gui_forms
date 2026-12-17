#pragma once

// The worker's half of a hosted program's link (hosted_program.hpp): the
// state both ends share, and the handling of the program's own message
// kinds, called from each platform's hosted program (PosixHostedProgram,
// WindowsHostedProgram) on the content worker's thread. The platform code
// keeps the process, the channel, the hello and the primary window's
// frames; everything a program sends beyond hosted content is decided here,
// once for every platform.

#include "gui_forms/content/hosted/hosted_program.hpp"
#include "../../collections/vector.hpp"
#include "hosted_channel.hpp"

#include <stxlib/threads.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <variant>

namespace gui_forms::detail {

struct HostedProgramState final {
    explicit HostedProgramState(std::shared_ptr<HostedInputState> channel_input) noexcept
        : input(std::move(channel_input)) {}

    // The channel the sends go through, shared with the HostedInput.
    std::shared_ptr<HostedInputState> input;
    // Guards everything below it.
    stxlib::Mutex mutex{};
    stx::Vector<HostedProgramEvent> events{};
    stx::Vector<HostedLayerView> layers{};
    std::function<void()> wake{};
    // Whether the next event rings the doorbell (take_events rearms it).
    bool armed{true};
    std::atomic<std::uint64_t> key_sequence{0U};
    // The answered kinds' requests raised and not yet answered or revoked,
    // and the newest request seen (each must be newer).
    stx::Vector<std::uint64_t> requests{};
    std::uint64_t newest_request{};
    // The router's calls sent and not yet replied to (or forgotten), and
    // the replies that arrived, until taken.
    stx::Vector<std::uint64_t> calls{};
    std::uint64_t next_call{1U};
    stx::Vector<HostedAutomationReplyRecord> replies{};
    std::atomic<std::uint64_t> close_query{0U};
    // A lossless send found the program no longer reading; the worker ends
    // it as failed at its next turn.
    std::atomic<bool> stalled{false};
};

// What handling one message asks of the platform code.
struct HostedProgramHandled final {};
// Release the frame slot (the layer's pixels were copied out).
struct HostedProgramRelease final {
    std::uint32_t slot{};
};
// The program broke the protocol: end it as failed.
struct HostedProgramBreach final {
    std::string reason{};
};
using HostedProgramOutcome = std::variant<HostedProgramHandled, HostedProgramRelease, HostedProgramBreach>;

[[nodiscard]] std::shared_ptr<HostedProgramState> make_hosted_program_state(std::shared_ptr<HostedInputState> input);

// Whether `kind` is one hosted_program_handle takes (the program kinds a
// child sends).
[[nodiscard]] bool hosted_program_kind(HostedMessageKind kind) noexcept;

// Handles one program message, after the hello. `region` is the mapped
// frame region of hosted_slot_count slots of `slot_bytes`. Worker thread.
[[nodiscard]] HostedProgramOutcome hosted_program_handle(HostedProgramState& state, const HostedMessage& message,
                                                         std::span<const std::byte> region, std::uint64_t slot_bytes);

// Whether a lossless send stalled (the program stopped reading).
[[nodiscard]] bool hosted_program_stalled(const HostedProgramState& state) noexcept;

// The program ended (any way): every open layer is closed, so the frame
// takes down its popups and sheets with the process. Worker thread.
void hosted_program_ended(HostedProgramState& state);

} // namespace gui_forms::detail
