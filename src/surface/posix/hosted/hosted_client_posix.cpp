// The hosted program's end on macOS and Linux (hosted_client.hpp). The
// channel and the frame region arrive as inherited descriptors whose numbers
// the environment names; the client checks them before use (a socket, a
// region at least as large as the slots it is told of). The channel is then
// adopted by the client's own io loop (hosted_channel.hpp), which owns the
// descriptor; pumping, sending and closing are hosted_client_common.cpp's.
// A send waits only while the parent is slow to read: the program waits for
// its parent, never the other way round.

#include "gui_forms/content/hosted/hosted_client.hpp"

#include "../../../core/content/hosted/hosted_channel.hpp"

#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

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

} // namespace

std::unique_ptr<HostedClient> HostedClient::connect() {
    const std::optional<std::uint64_t> channel = environment_number(hosted_environment_channel);
    const std::optional<std::uint64_t> frames = environment_number(hosted_environment_frames);
    const std::optional<std::uint64_t> slot_bytes = environment_number(hosted_environment_slot_bytes);
    const std::optional<std::uint64_t> slot_count = environment_number(hosted_environment_slot_count);
    if (!channel || !frames || !slot_bytes || !slot_count) {
        return nullptr;
    }
    if (*channel > 1024U || *frames > 1024U) {
        return nullptr;
    }
    if (*slot_count != hosted_slot_count || *slot_bytes == 0U || *slot_bytes > maximum_hosted_slot_bytes) {
        return nullptr;
    }
    const int channel_descriptor = static_cast<int>(*channel);
    const int frames_descriptor = static_cast<int>(*frames);
    int socket_type = 0;
    socklen_t type_size = sizeof(socket_type);
    if (getsockopt(channel_descriptor, SOL_SOCKET, SO_TYPE, &socket_type, &type_size) != 0 || socket_type != SOCK_STREAM) {
        return nullptr;
    }
    struct stat region_status {};
    const std::uint64_t region_bytes = *slot_bytes * *slot_count;
    if (fstat(frames_descriptor, &region_status) != 0 || region_status.st_size < 0 ||
        static_cast<std::uint64_t>(region_status.st_size) < region_bytes) {
        return nullptr;
    }
    stxlib::OperationResult<stxlib::Unique<detail::HostedClientChannelState>> made =
        stxlib::Unique<detail::HostedClientChannelState>::make();
    if (made.failed()) {
        return nullptr;
    }
    stxlib::Unique<detail::HostedClientChannelState> state = std::move(made).take_value();
    void* const mapped = mmap(nullptr, static_cast<std::size_t>(region_bytes), PROT_READ | PROT_WRITE, MAP_SHARED,
                              frames_descriptor, 0);
    if (mapped == MAP_FAILED) {
        return nullptr;
    }
    // The mapping keeps the region; the descriptor is not needed.
    static_cast<void>(close(frames_descriptor));
#if defined(SO_NOSIGPIPE)
    const int one = 1;
    static_cast<void>(setsockopt(channel_descriptor, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one)));
#endif
    std::unique_ptr<HostedClient> client(new HostedClient(channel_descriptor, static_cast<std::byte*>(mapped),
                                                          *slot_bytes, static_cast<std::uint32_t>(*slot_count)));
    // From here the loop owns the descriptor (or closed it, on failure).
    if (!detail::open_hosted_client_channel(*state, channel_descriptor, stxlib::io::HandleKind::socket)) {
        if (!(*state).loop) {
            static_cast<void>(close(channel_descriptor));
        }
        (*client).channel_ = -1;
        return nullptr;
    }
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
        static_cast<void>(munmap(region_, static_cast<std::size_t>(slot_bytes_ * slot_count_)));
    }
}

} // namespace gui_forms
