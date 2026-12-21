#pragma once
// The conversions between GUIForms::Audio's std vocabulary (audio.hpp) and
// stxlib::audio's, in one place: the membrane's audio crossing. Enumerations
// share their numbers (checked below), so each conversion is a cast proved
// by a static_assert; records copy field by field; durations and times are
// nanoseconds on both sides. Text from STXlib is validated UTF-8; text into
// it is validated here (validated_view), so an ill-formed name is refused as
// invalid_value rather than reaching a backend.
#include "gui_forms/audio/audio.hpp"
#include "../platform/stxlib_bridge.hpp"
#include <stxlib/audio.hpp>
#include <stxlib/capabilities.hpp>
#include <stxlib/clocks.hpp>
#include <stxlib/error.hpp>
#include <stxlib/result.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace gui_forms::audio_bridge {

static_assert(audio_minimum_rate == stxlib::audio::minimum_rate);
static_assert(audio_maximum_rate == stxlib::audio::maximum_rate);
static_assert(audio_maximum_channels == stxlib::audio::maximum_channels);
static_assert(audio_maximum_block_frames == stxlib::audio::maximum_block_frames);
static_assert(audio_default_buffering.count() == stxlib::audio::default_buffering_milliseconds);
static_assert(audio_minimum_buffering.count() == stxlib::audio::minimum_buffering_milliseconds);
static_assert(audio_maximum_buffering.count() == stxlib::audio::maximum_buffering_milliseconds);
static_assert(static_cast<std::int32_t>(AudioBackend::haiku) ==
              static_cast<std::int32_t>(stxlib::audio::Backend::haiku));
static_assert(static_cast<std::int32_t>(AudioBackend::web_audio) ==
              static_cast<std::int32_t>(stxlib::audio::Backend::web_audio));
static_assert(static_cast<std::int32_t>(AudioDirection::capture) ==
              static_cast<std::int32_t>(stxlib::audio::Direction::capture));
static_assert(static_cast<std::int32_t>(AudioSampleFormat::f32) ==
              static_cast<std::int32_t>(stxlib::audio::SampleFormat::f32));
static_assert(static_cast<std::int32_t>(AudioSampleFormat::s24_in_32) ==
              static_cast<std::int32_t>(stxlib::audio::SampleFormat::s24_in_32));
static_assert(static_cast<std::int32_t>(AudioBlockAnswer::abort) ==
              static_cast<std::int32_t>(stxlib::audio::BlockAnswer::abort));
static_assert(static_cast<std::int32_t>(AudioStreamState::failed) ==
              static_cast<std::int32_t>(stxlib::audio::StreamState::failed));
static_assert(static_cast<std::int32_t>(AudioNoticeKind::server_lost) ==
              static_cast<std::int32_t>(stxlib::audio::NoticeKind::server_lost));

[[nodiscard]] inline stxlib::audio::Backend stxlib_backend(const AudioBackend backend) noexcept {
    return static_cast<stxlib::audio::Backend>(backend);
}
[[nodiscard]] inline AudioBackend standard_backend(const stxlib::audio::Backend backend) noexcept {
    return static_cast<AudioBackend>(backend);
}
[[nodiscard]] inline AudioDirection standard_direction(const stxlib::audio::Direction direction) noexcept {
    return static_cast<AudioDirection>(direction);
}
[[nodiscard]] inline AudioSampleFormat standard_format(const stxlib::audio::SampleFormat format) noexcept {
    return static_cast<AudioSampleFormat>(format);
}
[[nodiscard]] inline AudioStreamState standard_state(const stxlib::audio::StreamState state) noexcept {
    return static_cast<AudioStreamState>(state);
}
[[nodiscard]] inline stxlib::audio::BlockAnswer stxlib_answer(const AudioBlockAnswer answer) noexcept {
    // An answer outside the set (a C caller's) stops the stream, the safe end.
    if (answer != AudioBlockAnswer::carry_on && answer != AudioBlockAnswer::drain) {
        return stxlib::audio::BlockAnswer::abort;
    }
    return static_cast<stxlib::audio::BlockAnswer>(answer);
}

[[nodiscard]] inline std::chrono::nanoseconds standard_duration(const stxlib::Duration duration) noexcept {
    const std::chrono::nanoseconds result(duration.count_nanoseconds());
    return result;
}
[[nodiscard]] inline std::chrono::nanoseconds standard_time(const stxlib::IntervalTime time) noexcept {
    const std::chrono::nanoseconds result(time.count_nanoseconds());
    return result;
}
// A negative duration is no wait.
[[nodiscard]] inline stxlib::Duration stxlib_duration(const std::chrono::nanoseconds duration) noexcept {
    const std::int64_t count = duration.count() < 0 ? 0 : static_cast<std::int64_t>(duration.count());
    return stxlib::Duration::nanoseconds(count);
}

[[nodiscard]] inline AudioBlock standard_block(const stxlib::audio::Block& block) noexcept {
    AudioBlock result{};
    result.frames = block.frames;
    result.position = block.position;
    result.now = standard_time(block.now);
    result.output_time = standard_time(block.output_time);
    result.input_time = standard_time(block.input_time);
    result.output_underflow = block.output_underflow;
    result.input_overflow = block.input_overflow;
    result.input_underflow = block.input_underflow;
    return result;
}

[[nodiscard]] inline AudioStreamNotice standard_notice(const stxlib::audio::StreamNotice& notice) noexcept {
    AudioStreamNotice result{};
    result.kind = static_cast<AudioNoticeKind>(notice.kind);
    result.state = standard_state(notice.state);
    result.direction = standard_direction(notice.direction);
    return result;
}

[[nodiscard]] inline AudioStreamFacts standard_facts(const stxlib::audio::StreamFacts& facts) noexcept {
    AudioStreamFacts result{};
    result.backend = standard_backend(facts.backend);
    result.output_rate = facts.output_rate;
    result.input_rate = facts.input_rate;
    result.output_format = standard_format(facts.output_format);
    result.input_format = standard_format(facts.input_format);
    result.output_channels = facts.output_channels;
    result.input_channels = facts.input_channels;
    result.output_latency = standard_duration(facts.output_latency);
    result.input_latency = standard_duration(facts.input_latency);
    return result;
}

[[nodiscard]] inline AudioStreamCounters standard_counters(const stxlib::audio::StreamCounters& counters) noexcept {
    AudioStreamCounters result{};
    result.blocks = counters.blocks;
    result.frames = counters.frames;
    result.output_underflows = counters.output_underflows;
    result.input_overflows = counters.input_overflows;
    result.input_underflows = counters.input_underflows;
    result.device_losses = counters.device_losses;
    result.device_changes = counters.device_changes;
    return result;
}

// The status a failure of stxlib::audio maps to (its documented failures:
// audio.hpp's Stream::open, start, stop, write and read).
[[nodiscard]] inline AudioStatus standard_status(const stxlib::ErrorRecord& record) noexcept {
    const std::uint32_t code = record.code();
    switch (record.kind()) {
    case stxlib::ErrorKind::invalid_argument:
        // start in lost or failed: the device is gone, not the argument.
        if (code == static_cast<std::uint32_t>(stxlib::HostCode::invalid_state)) {
            return AudioStatus::device_unavailable;
        }
        return AudioStatus::invalid_value;
    case stxlib::ErrorKind::unsupported: return AudioStatus::unsupported;
    case stxlib::ErrorKind::not_found: return AudioStatus::not_found;
    case stxlib::ErrorKind::permission_denied: return AudioStatus::permission_denied;
    case stxlib::ErrorKind::limit_exceeded:
        if (code == static_cast<std::uint32_t>(stxlib::HostCode::busy)) {
            return AudioStatus::device_busy;
        }
        return AudioStatus::quota_exceeded;
    case stxlib::ErrorKind::out_of_memory: return AudioStatus::allocation_failed;
    case stxlib::ErrorKind::io_failure: return AudioStatus::device_unavailable;
    case stxlib::ErrorKind::disposed: return AudioStatus::closed;
    default: // stxlib::audio documents no other kind for these calls: any other is the backend's.
        return AudioStatus::backend_error;
    }
}

[[nodiscard]] inline AudioStatus standard_status(const stxlib::OperationStatus& status) noexcept {
    if (status.succeeded()) {
        return AudioStatus::ok;
    }
    const AudioStatus result = standard_status(*status.error());
    return result;
}

// The record's operation and message, for people ("stxlib.audio.stream.open:
// rate"). Throws std::bad_alloc as any std::string does.
// A refusal's text, kept in place: fixed capacity, so keeping it never
// allocates or throws. Text past the capacity is cut at a character
// boundary. failure_message copies it out, at the public edge.
class FailureText final {
public:
    static constexpr std::size_t capacity = 256;

    void clear() noexcept { length_ = 0; }

    void append(const std::string_view text) noexcept {
        const std::span<char> free = std::span<char>(bytes_).subspan(length_);
        std::size_t count = std::min(text.size(), free.size());
        // Cut before a UTF-8 continuation byte, never inside a character.
        if (count < text.size()) {
            while (count > 0 && (static_cast<unsigned char>(text[count]) & 0xC0U) == 0x80U) { --count; }
        }
        std::copy_n(text.data(), count, free.data());
        length_ += count;
    }

    [[nodiscard]] std::string_view view() const& noexcept {
        const std::string_view result(bytes_.data(), length_);
        return result;
    }
    std::string_view view() const&& = delete;

private:
    std::array<char, capacity> bytes_{};
    std::size_t length_{0};
};

// The record's text: its operation, then its message.
inline void keep_failure(const stxlib::ErrorRecord& record, FailureText& text) noexcept {
    text.clear();
    text.append(platform::standard_text(record.operation().name()));
    const std::string_view message = platform::standard_text(record.message());
    if (!message.empty()) {
        text.append(": ");
        text.append(message);
    }
}

// Standard text as STXlib text over the same bytes, or false for text that
// is not UTF-8.
[[nodiscard]] inline bool validated_view(const std::string_view text, stxlib::TextView& result) noexcept {
    const stxlib::OperationResult<stxlib::TextView> checked = platform::validated_text(text);
    if (checked.failed()) {
        return false;
    }
    result = *checked.value();
    return true;
}

// The STXlib configuration of `config`, borrowing its text; false (with the
// field) for a backend outside the set or text that is not UTF-8.
[[nodiscard]] inline bool stxlib_config(const AudioStreamConfig& config, stxlib::audio::StreamConfig& result,
                                        std::string_view& refused) noexcept {
    if (static_cast<std::uint8_t>(config.backend) > static_cast<std::uint8_t>(AudioBackend::haiku)) {
        refused = "backend";
        return false;
    }
    stxlib::audio::StreamConfig made{};
    made.rate = config.rate;
    made.output_channels = config.output_channels;
    made.input_channels = config.input_channels;
    made.block_frames = config.block_frames;
    made.buffering = stxlib_duration(config.buffering);
    made.backend = stxlib_backend(config.backend);
    if (!validated_view(config.output_device, made.output_device)) {
        refused = "output_device";
        return false;
    }
    if (!validated_view(config.input_device, made.input_device)) {
        refused = "input_device";
        return false;
    }
    if (!validated_view(config.application_name, made.application_name)) {
        refused = "application_name";
        return false;
    }
    result = made;
    return true;
}

}
