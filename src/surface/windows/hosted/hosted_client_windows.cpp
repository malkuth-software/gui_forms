// The hosted program's end on Windows (hosted_client.hpp; docs/user/
// content-surfaces.md, "Hosted content on Windows"). The channel and the
// frame region arrive as inherited handles whose values the environment
// names in decimal: an inherited handle keeps its value in the child
// ("Handle Inheritance", learn.microsoft.com, read 2026-11-15). The client
// checks them before use: the channel must be a pipe (GetFileType), and
// mapping the region fails when the section is smaller than the slots the
// environment names (MapViewOfFile: a view may not extend past the end of
// the section).
//
// The channel is the child end of a byte-mode named pipe opened with
// FILE_FLAG_OVERLAPPED. The client's own io loop adopts it
// (hosted_channel.hpp; STXlib's Windows backend serves it through a
// completion port) and owns the handle from then; pumping, sending and
// closing are hosted_client_common.cpp's. A send waits only while the
// parent is slow to read: the program waits for its parent, never the
// other way round.

#if !defined(WIN32_LEAN_AND_MEAN)
#define WIN32_LEAN_AND_MEAN
#endif
#if !defined(NOMINMAX)
#define NOMINMAX
#endif
#if !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0A00
#endif

#include "gui_forms/content/hosted/hosted_client.hpp"

#include "../../../core/content/hosted/hosted_channel.hpp"

#include <windows.h>

#include <stxlib/unique.hpp>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace gui_forms {

namespace {

// Handle values are 32-bit quantities even in 64-bit processes.
constexpr std::uint64_t largest_handle_value = 0xFFFFFFFFULL;

// A decimal environment value, or none when unset or not a whole number.
[[nodiscard]] std::optional<std::uint64_t> environment_number(std::string_view name) {
    const std::string variable(name);
    const char* const value = std::getenv(variable.c_str());
    if (value == nullptr) {
        return std::nullopt;
    }
    const std::string_view text(value);
    std::uint64_t number = 0U;
    const char* const last = text.data() + text.size();
    const std::from_chars_result parsed = std::from_chars(text.data(), last, number);
    if (parsed.ec != std::errc{} || parsed.ptr != last) {
        return std::nullopt;
    }
    return number;
}

HANDLE handle_from_value(std::uint64_t value) noexcept {
    const std::uintptr_t bits = static_cast<std::uintptr_t>(value);
    const HANDLE handle = reinterpret_cast<HANDLE>(bits);
    return handle;
}

} // namespace

std::unique_ptr<HostedClient> HostedClient::connect() {
    const std::optional<std::uint64_t> channel = environment_number(hosted_environment_channel);
    const std::optional<std::uint64_t> frames = environment_number(hosted_environment_frames);
    const std::optional<std::uint64_t> slot_bytes = environment_number(hosted_environment_slot_bytes);
    const std::optional<std::uint64_t> slot_count = environment_number(hosted_environment_slot_count);
    if (!channel || !frames || !slot_bytes || !slot_count) {
        return nullptr;
    }
    if (*channel == 0U || *frames == 0U || *channel > largest_handle_value || *frames > largest_handle_value) {
        return nullptr;
    }
    if (*slot_count != hosted_slot_count || *slot_bytes == 0U || *slot_bytes > maximum_hosted_slot_bytes) {
        return nullptr;
    }
    const HANDLE channel_handle = handle_from_value(*channel);
    const HANDLE frames_handle = handle_from_value(*frames);
    if (GetFileType(channel_handle) != FILE_TYPE_PIPE) {
        return nullptr;
    }
    stxlib::OperationResult<stxlib::Unique<detail::HostedClientChannelState>> made =
        stxlib::Unique<detail::HostedClientChannelState>::make();
    if (made.failed()) {
        return nullptr;
    }
    stxlib::Unique<detail::HostedClientChannelState> state = std::move(made).take_value();
    const std::uint64_t region_bytes = *slot_bytes * *slot_count;
    void* const mapped =
        MapViewOfFile(frames_handle, FILE_MAP_READ | FILE_MAP_WRITE, 0U, 0U, static_cast<SIZE_T>(region_bytes));
    if (mapped == nullptr) {
        return nullptr;
    }
    // The view keeps the section; the handle is not needed.
    static_cast<void>(CloseHandle(frames_handle));
    // The program's own children do not inherit the channel, so it breaks
    // when this program ends.
    static_cast<void>(SetHandleInformation(channel_handle, HANDLE_FLAG_INHERIT, 0U));
    std::unique_ptr<HostedClient> client(
        new HostedClient(-1, static_cast<std::byte*>(mapped), *slot_bytes, static_cast<std::uint32_t>(*slot_count)));
    // From here the loop owns the handle (or closed it, on failure).
    const std::int64_t handle_value = static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(channel_handle));
    if (!detail::open_hosted_client_channel(*state, handle_value, stxlib::io::HandleKind::pipe)) {
        if (!(*state).loop) {
            static_cast<void>(CloseHandle(channel_handle));
        }
        return nullptr;
    }
    (*client).channel_handle_ = reinterpret_cast<std::uintptr_t>(channel_handle);
    (*client).channel_state_ = std::move(state);
    (*client).adopt_environment_role();
    encode_hosted_hello((*client).payload_);
    if (!(*client).send(HostedMessageKind::hello, (*client).payload_)) {
        return nullptr;
    }
    return client;
}

HostedClient::~HostedClient() {
    close_channel(true);
    // The loop is stopped and joined after its stream closed.
    channel_state_.reset();
    if (region_ != nullptr) {
        static_cast<void>(UnmapViewOfFile(region_));
    }
}

} // namespace gui_forms
