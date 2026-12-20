// GUIForms::Audio's device layers: the device list, AudioStream (layer a) and
// AudioBlockingStream (layer b), each a thin owner of its stxlib::audio
// counterpart (audio.hpp). The conversions are audio_bridge.hpp's.
//
// An AudioStream's state lives on the library's allocator at a fixed
// address, because stxlib::audio calls back into it (StreamCallbacks'
// context) on the audio thread; it is created before the open and outlives
// the stxlib stream it holds, which its destructor closes first. A failed
// open keeps the state, with no stream, for failure_message.
#include "gui_forms/audio/audio.hpp"
#include "audio_bridge.hpp"
#include <cstddef>
#include <cstdint>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace gui_forms {

// ---- devices ----------------------------------------------------------------

std::string_view audio_backend_name(const AudioBackend backend) noexcept {
    const std::string_view name = platform::standard_text(stxlib::audio::backend_name(audio_bridge::stxlib_backend(backend)));
    return name;
}

bool audio_backend_built(const AudioBackend backend) noexcept {
    const bool built = stxlib::audio::backend_built(audio_bridge::stxlib_backend(backend));
    return built;
}

namespace {

AudioDevice standard_device(const stxlib::audio::DeviceInfo& info) {
    AudioDevice device{};
    device.id = std::string(platform::standard_text(info.id.view()));
    device.name = std::string(platform::standard_text(info.name.view()));
    device.backend = audio_bridge::standard_backend(info.backend);
    device.direction = audio_bridge::standard_direction(info.direction);
    device.is_default = info.is_default;
    device.channels = info.channels;
    device.rate = info.rate;
    return device;
}

// The snapshot's storage: about 33 KiB of fixed device records, on the
// library's allocator rather than the caller's stack.
struct DeviceSnapshot final : public LibraryAllocated {
    stxlib::audio::DeviceList devices{};
};

} // namespace

AudioDeviceList list_audio_devices(const AudioBackend backend) {
    AudioDeviceList result{};
    try {
        const std::unique_ptr<DeviceSnapshot> snapshot = std::make_unique<DeviceSnapshot>();
        const stxlib::OperationStatus listed =
            stxlib::audio::list_devices(audio_bridge::stxlib_backend(backend), (*snapshot).devices);
        if (listed.failed()) {
            result.status = audio_bridge::standard_status(listed);
            return result;
        }
        const stxlib::audio::DeviceList& devices = (*snapshot).devices;
        result.devices.reserve(devices.count());
        for (stxlib::usize index = 0; index < devices.count(); ++index) {
            result.devices.push_back(standard_device(devices[index]));
        }
        result.truncated = devices.truncated();
    } catch (const std::bad_alloc&) {
        result.devices.clear();
        result.truncated = false;
        result.status = AudioStatus::allocation_failed;
    }
    return result;
}

// ---- layer (a) ----------------------------------------------------------------

void AudioStreamHandler::changed(const AudioStreamNotice&) noexcept {}

struct AudioDeviceStreamState final : public LibraryAllocated {
    AudioStreamHandler* handler{nullptr}; // Borrowed from open until close.
    // The failure text of the last refused call, written on the owner's
    // thread only.
    std::string failure{};
    // Declared after the handler and the text, so it is closed first.
    stxlib::audio::Stream stream{};

    static stxlib::audio::BlockAnswer process(void* context, const stxlib::audio::Block& block,
                                              stxlib::View<float> input, stxlib::MutableView<float> output) noexcept {
        AudioDeviceStreamState& state = *static_cast<AudioDeviceStreamState*>(context);
        const AudioBlock standard = audio_bridge::standard_block(block);
        const std::span<const float> in = platform::standard_span(input);
        const std::span<float> out = platform::standard_span(output);
        const AudioBlockAnswer answer = (*state.handler).process(standard, in, out);
        return audio_bridge::stxlib_answer(answer);
    }

    static void changed(void* context, const stxlib::audio::StreamNotice& notice) noexcept {
        AudioDeviceStreamState& state = *static_cast<AudioDeviceStreamState*>(context);
        (*state.handler).changed(audio_bridge::standard_notice(notice));
    }

    // Keeps the record's text for failure_message; a refused copy keeps none.
    AudioStatus refused(const stxlib::OperationStatus& status) noexcept {
        if (status.succeeded()) {
            return AudioStatus::ok;
        }
        const stxlib::ErrorRecord& record = *status.error();
        try {
            failure = audio_bridge::failure_text(record);
        } catch (const std::bad_alloc&) {
            failure.clear();
        }
        const AudioStatus result = audio_bridge::standard_status(record);
        return result;
    }
};

namespace {

// The text of a configuration field refused before STXlib saw it; a refused
// copy keeps none.
void keep_refusal(const std::string_view field, std::string& failure) noexcept {
    try {
        failure = "the stream's ";
        failure += field;
        failure += " is not UTF-8";
    } catch (const std::bad_alloc&) {
        failure.clear();
    }
}

// The text a failed stream's record holds, else the last refusal's.
std::string stream_failure(const stxlib::ErrorRecord* const record, const std::string& refusal) {
    if (record != nullptr) {
        std::string text = audio_bridge::failure_text(*record);
        return text;
    }
    std::string text = refusal;
    return text;
}

} // namespace

AudioStream::AudioStream() noexcept = default;
AudioStream::~AudioStream() { close(); }
AudioStream::AudioStream(AudioStream&& other) noexcept = default;
AudioStream& AudioStream::operator=(AudioStream&& other) noexcept {
    if (this != &other) {
        close();
        state_ = std::move(other.state_);
    }
    return *this;
}

AudioStatus AudioStream::open(const AudioStreamConfig& config, AudioStreamHandler& handler) {
    close();
    try {
        state_ = std::make_unique<AudioDeviceStreamState>();
    } catch (const std::bad_alloc&) {
        return AudioStatus::allocation_failed;
    }
    AudioDeviceStreamState& state = *state_;
    stxlib::audio::StreamConfig made{};
    std::string_view refused_field{};
    if (!audio_bridge::stxlib_config(config, made, refused_field)) {
        keep_refusal(refused_field, state.failure);
        return AudioStatus::invalid_value;
    }
    state.handler = &handler;
    const stxlib::audio::StreamCallbacks callbacks{
        .context = &state,
        .process = &AudioDeviceStreamState::process,
        .changed = &AudioDeviceStreamState::changed,
    };
    stxlib::OperationResult<stxlib::audio::Stream> opened = stxlib::audio::Stream::open(made, callbacks);
    if (opened.failed()) {
        state.handler = nullptr;
        const AudioStatus status = state.refused(stxlib::OperationStatus::failure(*opened.error()));
        return status;
    }
    state.stream = std::move(opened).take_value();
    return AudioStatus::ok;
}

bool AudioStream::is_open() const noexcept {
    const bool open = state_ && (*state_).stream.is_open();
    return open;
}

AudioStatus AudioStream::start() {
    if (!is_open()) { return AudioStatus::closed; }
    AudioDeviceStreamState& state = *state_;
    const AudioStatus status = state.refused(state.stream.start());
    return status;
}

AudioStatus AudioStream::stop() {
    if (!is_open()) { return AudioStatus::closed; }
    AudioDeviceStreamState& state = *state_;
    const AudioStatus status = state.refused(state.stream.stop());
    return status;
}

AudioStatus AudioStream::abort() {
    if (!is_open()) { return AudioStatus::closed; }
    AudioDeviceStreamState& state = *state_;
    const AudioStatus status = state.refused(state.stream.abort());
    return status;
}

void AudioStream::close() noexcept {
    // Destroying the stxlib stream aborts it and returns once no callback
    // runs; only then is the handler released.
    state_.reset();
}

AudioStreamState AudioStream::state() const noexcept {
    if (!is_open()) { return AudioStreamState::closed; }
    const AudioStreamState result = audio_bridge::standard_state((*state_).stream.state());
    return result;
}

AudioStreamFacts AudioStream::facts() const noexcept {
    if (!is_open()) { return AudioStreamFacts{}; }
    const AudioStreamFacts result = audio_bridge::standard_facts((*state_).stream.facts());
    return result;
}

AudioStreamCounters AudioStream::counters() const noexcept {
    if (!is_open()) { return AudioStreamCounters{}; }
    const AudioStreamCounters result = audio_bridge::standard_counters((*state_).stream.counters());
    return result;
}

std::string AudioStream::failure_message() const {
    if (!state_) { return std::string(); }
    const AudioDeviceStreamState& state = *state_;
    const stxlib::ErrorRecord* const record = state.stream.is_open() ? state.stream.failure() : nullptr;
    std::string text = stream_failure(record, state.failure);
    return text;
}

// ---- layer (b) ----------------------------------------------------------------

struct AudioBlockingStreamState final : public LibraryAllocated {
    std::string failure{};
    std::uint32_t output_channels{0};
    std::uint32_t input_channels{0};
    stxlib::audio::BlockingStream stream{};

    AudioStatus refused(const stxlib::ErrorRecord& record) noexcept {
        try {
            failure = audio_bridge::failure_text(record);
        } catch (const std::bad_alloc&) {
            failure.clear();
        }
        const AudioStatus result = audio_bridge::standard_status(record);
        return result;
    }

    AudioStatus refused(const stxlib::OperationStatus& status) noexcept {
        if (status.succeeded()) {
            return AudioStatus::ok;
        }
        const AudioStatus result = refused(*status.error());
        return result;
    }
};

AudioBlockingStream::AudioBlockingStream() noexcept = default;
AudioBlockingStream::~AudioBlockingStream() { close(); }
AudioBlockingStream::AudioBlockingStream(AudioBlockingStream&& other) noexcept = default;
AudioBlockingStream& AudioBlockingStream::operator=(AudioBlockingStream&& other) noexcept {
    if (this != &other) {
        close();
        state_ = std::move(other.state_);
    }
    return *this;
}

AudioStatus AudioBlockingStream::open(const AudioStreamConfig& config) {
    close();
    try {
        state_ = std::make_unique<AudioBlockingStreamState>();
    } catch (const std::bad_alloc&) {
        return AudioStatus::allocation_failed;
    }
    AudioBlockingStreamState& state = *state_;
    stxlib::audio::StreamConfig made{};
    std::string_view refused_field{};
    if (!audio_bridge::stxlib_config(config, made, refused_field)) {
        keep_refusal(refused_field, state.failure);
        return AudioStatus::invalid_value;
    }
    stxlib::OperationResult<stxlib::audio::BlockingStream> opened = stxlib::audio::BlockingStream::open(made);
    if (opened.failed()) {
        const AudioStatus status = state.refused(*opened.error());
        return status;
    }
    state.stream = std::move(opened).take_value();
    state.output_channels = config.output_channels;
    state.input_channels = config.input_channels;
    return AudioStatus::ok;
}

bool AudioBlockingStream::is_open() const noexcept {
    const bool open = state_ && (*state_).stream.is_open();
    return open;
}

AudioStatus AudioBlockingStream::start() {
    if (!is_open()) { return AudioStatus::closed; }
    AudioBlockingStreamState& state = *state_;
    const AudioStatus status = state.refused(state.stream.start());
    return status;
}

AudioStatus AudioBlockingStream::stop() {
    if (!is_open()) { return AudioStatus::closed; }
    AudioBlockingStreamState& state = *state_;
    const AudioStatus status = state.refused(state.stream.stop());
    return status;
}

void AudioBlockingStream::close() noexcept { state_.reset(); }

AudioTransfer AudioBlockingStream::write(const std::span<const float> frames, const std::chrono::nanoseconds timeout) {
    AudioTransfer result{};
    if (!is_open()) {
        result.status = AudioStatus::closed;
        return result;
    }
    AudioBlockingStreamState& state = *state_;
    if (state.output_channels == 0 || frames.size() % state.output_channels != 0) {
        result.status = AudioStatus::invalid_value;
        return result;
    }
    const stxlib::OperationResult<stxlib::usize> written =
        state.stream.write(platform::stxlib_view(frames), audio_bridge::stxlib_duration(timeout));
    if (written.failed()) {
        result.status = state.refused(*written.error());
        return result;
    }
    result.frames = static_cast<std::size_t>(*written.value());
    return result;
}

AudioTransfer AudioBlockingStream::read(const std::span<float> frames, const std::chrono::nanoseconds timeout) {
    AudioTransfer result{};
    if (!is_open()) {
        result.status = AudioStatus::closed;
        return result;
    }
    AudioBlockingStreamState& state = *state_;
    if (state.input_channels == 0 || frames.size() % state.input_channels != 0) {
        result.status = AudioStatus::invalid_value;
        return result;
    }
    const stxlib::OperationResult<stxlib::usize> read =
        state.stream.read(platform::stxlib_mutable_view(frames), audio_bridge::stxlib_duration(timeout));
    if (read.failed()) {
        result.status = state.refused(*read.error());
        return result;
    }
    result.frames = static_cast<std::size_t>(*read.value());
    return result;
}

std::size_t AudioBlockingStream::writable_frames() const noexcept {
    if (!is_open()) { return 0; }
    const std::size_t frames = static_cast<std::size_t>((*state_).stream.writable_frames());
    return frames;
}

std::size_t AudioBlockingStream::readable_frames() const noexcept {
    if (!is_open()) { return 0; }
    const std::size_t frames = static_cast<std::size_t>((*state_).stream.readable_frames());
    return frames;
}

AudioStreamState AudioBlockingStream::state() const noexcept {
    if (!is_open()) { return AudioStreamState::closed; }
    const AudioStreamState result = audio_bridge::standard_state((*state_).stream.state());
    return result;
}

AudioStreamFacts AudioBlockingStream::facts() const noexcept {
    if (!is_open()) { return AudioStreamFacts{}; }
    const AudioStreamFacts result = audio_bridge::standard_facts((*state_).stream.facts());
    return result;
}

AudioStreamCounters AudioBlockingStream::counters() const noexcept {
    if (!is_open()) { return AudioStreamCounters{}; }
    const AudioStreamCounters result = audio_bridge::standard_counters((*state_).stream.counters());
    return result;
}

std::string AudioBlockingStream::failure_message() const {
    if (!state_) { return std::string(); }
    std::string text = (*state_).failure;
    return text;
}

}
