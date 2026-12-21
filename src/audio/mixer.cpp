// The present mixer (audio.hpp, layer c): voices of clips and generators,
// mixed at the engine's rate and written by the engine's own mixer thread to
// an stxlib::audio::BlockingStream (layer b), or rendered offline on the
// control thread. It replaces miniaudio's ma_engine.
//
// The settle: every control call stores an intent (mixer_state.hpp); a block
// adopts the intents it finds when it starts and keeps them to its end, so a
// block never sees half a change and a call never waits on the audio thread.
// Only detaching waits, for the one block in flight.
//
// The rate: on a device the engine runs at the device's own rate (unless the
// options fix one), so the mix reaches it unconverted. A clip at another rate
// is converted once, when it first meets the engine, by
// AudioClipAccess::at_rate, and again by poll() when the device moves to
// another rate; never per block. Until poll() adopts a new device rate the
// stream converts each block, so the mix stays in tune meanwhile.
//
// The inventory: the mixer thread keeps `target_frames` queued in the
// stream's ring (whose size is the options' buffering), starting small,
// doubling on an underflow up to the ring, and halving after ten seconds
// without one. Its blocks are audio_device_block_frames long.
#include "gui_forms/audio/audio.hpp"
#include "audio_bridge.hpp"
#include "clip_access.hpp"
#include "mixer_state.hpp"
#ifdef GUI_FORMS_AUDIO_LOOP_TRANSPORT
#include "loop_transport/loop_transport_state.hpp"
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <span>
#include <string>
#include <utility>
#include <stxlib/audio.hpp>
#include <stxlib/clocks.hpp>
#include <stxlib/rounding.hpp>
#include <stxlib/threads.hpp>

namespace gui_forms {
namespace {

constexpr std::uint64_t one_frame = 1ULL << 32;
constexpr std::uint64_t fraction_mask = one_frame - 1U;
constexpr std::int64_t nanoseconds_per_second = 1000000000LL;
// How long without an underflow before the mixer gives back inventory.
constexpr std::int64_t calm_nanoseconds = 10LL * nanoseconds_per_second;
static_assert(std::atomic<std::uint32_t>::is_always_lock_free && std::atomic<std::uint64_t>::is_always_lock_free);

float gain_of(const AudioVoiceState& voice) noexcept {
    const float gain = std::bit_cast<float>(voice.gain_bits.load(std::memory_order_acquire));
    return gain;
}

double rate_of(const AudioVoiceState& voice) noexcept {
    const double rate = std::bit_cast<double>(voice.rate_bits.load(std::memory_order_acquire));
    return rate;
}

// Whole frames of `rate` in a non-negative duration.
std::uint64_t frames_in(const std::chrono::nanoseconds duration, const std::uint32_t rate) noexcept {
    const std::uint64_t count = static_cast<std::uint64_t>(duration.count());
    const std::uint64_t seconds = count / static_cast<std::uint64_t>(nanoseconds_per_second);
    const std::uint64_t rest = count % static_cast<std::uint64_t>(nanoseconds_per_second);
    const std::uint64_t frames = seconds * rate + rest * rate / static_cast<std::uint64_t>(nanoseconds_per_second);
    return frames;
}

// The time of `frames` at `rate`.
std::chrono::nanoseconds time_of(const std::uint64_t frames, const std::uint32_t rate) noexcept {
    if (rate == 0) { return std::chrono::nanoseconds(0); }
    const std::uint64_t seconds = frames / rate;
    const std::uint64_t rest = frames % rate;
    const std::uint64_t count = seconds * static_cast<std::uint64_t>(nanoseconds_per_second) +
                                rest * static_cast<std::uint64_t>(nanoseconds_per_second) / rate;
    const std::chrono::nanoseconds result(static_cast<std::int64_t>(count));
    return result;
}

// `frames` at `from` counted at `to`, to the nearest frame.
std::uint64_t rescaled_frames(const std::uint64_t frames, const std::uint32_t from, const std::uint32_t to) noexcept {
    if (from == to || from == 0) { return frames; }
    const std::uint64_t scaled = (frames * to + from / 2U) / from;
    return scaled;
}

void add_scaled(float* const output, const float* const input, const std::size_t samples, const float gain) noexcept {
    for (std::size_t index = 0; index < samples; ++index) {
        output[index] += input[index] * gain;
    }
}

// A clip voice's frames into `output`. A fixed-rate voice copies whole
// frames; a pitched one steps by its rate and reads between frames.
void render_clip(AudioVoiceState& voice, float* const output, const std::uint32_t frames, const float gain) noexcept {
    const AudioClip& clip = *voice.rendition;
    const std::span<const float> samples = clip.samples();
    const std::uint64_t total = clip.frames();
    // The frames not yet written; each frame takes its two samples from the
    // front. A clip frame is the two-sample run subspan gives at its index
    // (index < total, so the run lies inside the clip).
    std::span<float> unwritten(output, static_cast<std::size_t>(frames) * 2U);
    const bool pitched = voice.pitch_enabled;
    const double rate = pitched ? rate_of(voice) : 1.0;
    const std::uint64_t step = pitched ? static_cast<std::uint64_t>(stxlib::round_to_i64_saturated(rate * static_cast<double>(one_frame))) : one_frame;
    std::uint64_t cursor = voice.cursor;
    for (std::uint32_t frame = 0; frame < frames; ++frame) {
        std::uint64_t index = cursor >> 32U;
        if (index >= total) {
            if (!voice.loop) { break; }
            index %= total;
            cursor = (index << 32U) | (cursor & fraction_mask);
        }
        const std::span<const float> here = samples.subspan(static_cast<std::size_t>(index) * 2U, 2U);
        float left = here[0];
        float right = here[1];
        const std::uint64_t fraction = cursor & fraction_mask;
        if (pitched && fraction != 0) {
            std::uint64_t next = index + 1;
            if (next >= total) { next = voice.loop ? 0 : index; }
            const float weight = static_cast<float>(static_cast<double>(fraction) / static_cast<double>(one_frame));
            const std::span<const float> after = samples.subspan(static_cast<std::size_t>(next) * 2U, 2U);
            left += (after[0] - left) * weight;
            right += (after[1] - right) * weight;
        }
        const std::span<float> target = unwritten.first(2U);
        unwritten = unwritten.subspan(2U);
        target[0] += left * gain;
        target[1] += right * gain;
        cursor += step;
    }
    const std::uint64_t reached = cursor >> 32U;
    if (!voice.loop && reached >= total) {
        voice.ended.store(true, std::memory_order_release);
    }
    voice.cursor = cursor;
    voice.published_frame.store(std::min(reached, total), std::memory_order_release);
}

// One voice's block: adopt its intents, then play it if it plays.
void render_voice(AudioEngineState& engine, AudioVoiceState& voice, float* const output,
                  const std::uint32_t frames) noexcept {
    const std::uint64_t seek = voice.seek_request.exchange(0, std::memory_order_acq_rel);
    if (seek != 0) {
        voice.cursor = (seek - 1U) << 32U;
        voice.ended.store(false, std::memory_order_release);
        voice.published_frame.store(seek - 1U, std::memory_order_release);
    }
    if (!voice.wants_playing.load(std::memory_order_acquire)) { return; }
    const float gain = gain_of(voice);
    if (voice.generator) {
        AudioGenerator& generator = *voice.generator;
        if (voice.prepared_rate != engine.rate) {
            generator.prepare(engine.rate);
            voice.prepared_rate = engine.rate;
        }
        const std::size_t samples = static_cast<std::size_t>(frames) * 2;
        const std::span<float> scratch(engine.source.data(), samples);
        std::fill(scratch.begin(), scratch.end(), 0.0f);
        generator.render(scratch);
        add_scaled(output, engine.source.data(), samples, gain);
        return;
    }
    if (voice.ended.load(std::memory_order_relaxed)) { return; }
    render_clip(voice, output, frames, gain);
}

// A free slot, counting voices and transports, or the capacity.
std::size_t free_slot(const AudioEngineState& engine) noexcept {
    std::size_t slot = 0;
    while (slot < audio_voice_capacity) {
        bool taken = engine.voices[slot].load(std::memory_order_relaxed) != nullptr;
#ifdef GUI_FORMS_AUDIO_LOOP_TRANSPORT
        taken = taken || engine.transports[slot].load(std::memory_order_relaxed) != nullptr;
#endif
        if (!taken) { break; }
        ++slot;
    }
    return slot;
}

// Drops the renditions whose clip is gone.
void collect_renditions(AudioEngineState& engine) noexcept {
    std::size_t kept = 0;
    for (std::size_t index = 0; index < engine.renditions.size(); ++index) {
        if (!engine.renditions[index].source.expired()) {
            if (kept != index) { engine.renditions[kept] = std::move(engine.renditions[index]); }
            ++kept;
        }
    }
    while (engine.renditions.size() > kept) { engine.renditions.pop_back(); }
}

bool same_owner(const std::weak_ptr<const AudioClip>& left, const std::shared_ptr<const AudioClip>& right) noexcept {
    const bool same = !left.owner_before(right) && !right.owner_before(left);
    return same;
}

// The clip at the engine's rate: itself, a kept copy, or a new copy kept.
AudioClipResult engine_rendition(AudioEngineState& engine, const std::shared_ptr<const AudioClip>& clip) {
    if ((*clip).rate() == engine.rate) {
        AudioClipResult same{clip, AudioStatus::ok};
        return same;
    }
    collect_renditions(engine);
    for (const AudioRendition& kept : engine.renditions) {
        if (same_owner(kept.source, clip) && kept.copy && (*kept.copy).rate() == engine.rate) {
            AudioClipResult found{kept.copy, AudioStatus::ok};
            return found;
        }
    }
    AudioClipResult made = AudioClipAccess::at_rate(clip, engine.rate);
    if (made.status != AudioStatus::ok) { return made; }
    try {
        engine.renditions.push_back(AudioRendition{clip, made.clip});
    } catch (const std::bad_alloc&) {
        // Not kept: the voice still has its copy, and the next voice of the
        // clip converts again.
    }
    return made;
}

// Opens the engine's device stream at `rate`.
AudioStatus open_device(AudioEngineState& engine, const std::uint32_t rate) noexcept {
    AudioStreamConfig config{};
    config.rate = rate;
    config.output_channels = 2;
    config.input_channels = 0;
    config.buffering = engine.buffering;
    config.backend = engine.backend;
    config.output_device = engine.device;
    config.application_name = engine.application_name;
    stxlib::audio::StreamConfig made{};
    std::string_view refused{};
    if (!audio_bridge::stxlib_config(config, made, refused)) { return AudioStatus::invalid_value; }
    stxlib::OperationResult<stxlib::audio::BlockingStream> opened = stxlib::audio::BlockingStream::open(made);
    if (opened.failed()) {
        const AudioStatus status = audio_bridge::standard_status(*opened.error());
        return status;
    }
    engine.stream = std::move(opened).take_value();
    engine.rate = rate;
    const stxlib::usize ring = engine.stream.writable_frames();
    engine.ring_frames = static_cast<std::uint32_t>(std::min<stxlib::usize>(ring, std::numeric_limits<std::uint32_t>::max()));
    // About 10 ms, and two blocks at least, within the ring.
    const std::uint32_t wanted = std::max(2U * audio_device_block_frames, rate / 100U);
    engine.minimum_target_frames = std::min(engine.ring_frames, wanted);
    engine.target_frames = engine.minimum_target_frames;
    return AudioStatus::ok;
}

// The mixer thread's body: keeps the stream's inventory at its target.
void pump(const stxlib::StopSignal& stop, void* const context) noexcept {
    AudioEngineState& engine = *static_cast<AudioEngineState*>(context);
    const std::uint32_t block = std::max(1U, std::min(audio_device_block_frames, engine.ring_frames / 2U));
    const std::size_t block_samples = static_cast<std::size_t>(block) * 2;
    const stxlib::Duration nap = stxlib::Duration::nanoseconds(
        static_cast<std::int64_t>(block) * (nanoseconds_per_second / 2) / static_cast<std::int64_t>(engine.rate));
    std::uint64_t underflows = engine.stream.counters().output_underflows;
    stxlib::IntervalTime calm_since = stxlib::IntervalTime::now();
    while (!stop.requested()) {
        if (engine.status.load() != AudioStatus::ok) { return; }
        const stxlib::audio::StreamState state = engine.stream.state();
        if (state == stxlib::audio::StreamState::lost || state == stxlib::audio::StreamState::failed) {
            engine.callback_failure(AudioStatus::device_unavailable);
            return;
        }
        const std::uint64_t seen = engine.stream.counters().output_underflows;
        const stxlib::IntervalTime now = stxlib::IntervalTime::now();
        if (seen != underflows) {
            underflows = seen;
            engine.target_frames = std::min(engine.ring_frames, std::max(engine.target_frames * 2U, engine.minimum_target_frames));
            calm_since = now;
        } else if (now.since(calm_since).count_nanoseconds() > calm_nanoseconds &&
                   engine.target_frames > engine.minimum_target_frames) {
            engine.target_frames = std::max(engine.minimum_target_frames, engine.target_frames / 2U);
            calm_since = now;
        }
        const stxlib::usize writable = engine.stream.writable_frames();
        const stxlib::usize queued = writable >= engine.ring_frames ? 0 : engine.ring_frames - writable;
        if (queued >= engine.target_frames || writable < block) {
            stxlib::sleep_for(nap);
            continue;
        }
        const std::span<float> output(engine.mixed.data(), block_samples);
        engine.mix(output);
        const stxlib::OperationResult<stxlib::usize> written =
            engine.stream.write(stxlib::View<float>(engine.mixed.data(), block_samples), stxlib::Duration::nanoseconds(0));
        if (written.failed()) {
            const AudioStatus status = audio_bridge::standard_status(*written.error());
            engine.callback_failure(status == AudioStatus::closed ? AudioStatus::device_unavailable : status);
            return;
        }
    }
}

// Starts the stream, then the mixer thread.
AudioStatus start_mixing(AudioEngineState& engine) noexcept {
    const stxlib::OperationStatus started = engine.stream.start();
    if (started.failed()) {
        const AudioStatus status = audio_bridge::standard_status(started);
        return status;
    }
    engine.status.store(AudioStatus::ok);
    stxlib::OperationResult<stxlib::Thread> thread = stxlib::Thread::start(&pump, &engine);
    if (thread.failed()) {
        engine.status.store(AudioStatus::backend_error);
        return AudioStatus::backend_error;
    }
    engine.mixer_thread = std::move(thread).take_value();
    return AudioStatus::ok;
}

// Joins the mixer thread, then closes the stream at once.
void stop_mixing(AudioEngineState& engine) noexcept {
    engine.mixer_thread.request_stop();
    // stxc-wait: join stopped above: request_stop, which pump reads before every block; its only waits are a half-block sleep and a write that never waits (timeout zero)
    static_cast<void>(engine.mixer_thread.join());
    engine.stream = stxlib::audio::BlockingStream{};
}

bool loop_transport_open(const AudioEngineState& engine) noexcept {
#ifdef GUI_FORMS_AUDIO_LOOP_TRANSPORT
    for (const std::atomic<AudioLoopTransportState*>& slot : engine.transports) {
        if (slot.load(std::memory_order_relaxed) != nullptr) { return true; }
    }
#else
    static_cast<void>(engine);
#endif
    return false;
}

} // namespace

// ---- engine state ---------------------------------------------------------------

void AudioEngineState::callback_failure(const AudioStatus failure) noexcept {
    AudioStatus expected = AudioStatus::ok;
    static_cast<void>(status.compare_exchange_strong(expected, failure));
}

void AudioEngineState::mix(const std::span<float> stereo) noexcept {
    // The part of `stereo` not yet mixed; each block takes its run from the front.
    std::span<float> unmixed = stereo;
    while (!unmixed.empty()) {
        const std::size_t samples = std::min(source.size(), unmixed.size());
        const std::uint32_t frames = static_cast<std::uint32_t>(samples / 2);
        float* const output = unmixed.data();
        unmixed = unmixed.subspan(samples);
        static_cast<void>(mixing.fetch_add(1, std::memory_order_seq_cst));
        std::fill_n(output, samples, 0.0f);
        for (std::atomic<AudioVoiceState*>& slot : voices) {
            AudioVoiceState* const voice = slot.load(std::memory_order_seq_cst);
            if (voice != nullptr) { render_voice(*this, *voice, output, frames); }
        }
#ifdef GUI_FORMS_AUDIO_LOOP_TRANSPORT
        for (std::atomic<AudioLoopTransportState*>& slot : transports) {
            AudioLoopTransportState* const transport = slot.load(std::memory_order_seq_cst);
            if (transport != nullptr) {
                (*transport).render(source.data(), frames);
                add_scaled(output, source.data(), samples, 1.0f);
            }
        }
#endif
        for (std::size_t index = 0; index < samples; ++index) {
            output[index] = std::clamp(output[index], -1.0f, 1.0f);
        }
        static_cast<void>(mixing.fetch_add(1, std::memory_order_seq_cst));
    }
}

void AudioEngineState::wait_for_block() const noexcept {
    const std::uint64_t seen = mixing.load(std::memory_order_seq_cst);
    if ((seen & 1U) == 0) { return; }
    while (mixing.load(std::memory_order_seq_cst) == seen) {
        stxlib::yield_thread();
    }
}

void AudioVoiceState::close() noexcept {
    if (engine) {
        AudioEngineState& owner = *engine;
        AudioVoiceState* expected = this;
        static_cast<void>(owner.voices[slot].compare_exchange_strong(expected, nullptr, std::memory_order_seq_cst));
        owner.wait_for_block();
    }
    // The mixer no longer reads this voice: its state settles as a stop's
    // does (paused, at frame zero, no seek pending), so a closed voice
    // reports neither playing nor a position.
    wants_playing.store(false, std::memory_order_release);
    seek_request.store(0, std::memory_order_release);
    ended.store(false, std::memory_order_release);
    published_frame.store(0, std::memory_order_release);
    cursor = 0;
    open = false;
    generator.reset();
    rendition.reset();
    clip.reset();
}

AudioStatus AudioVoiceState::status() const noexcept {
    if (!open || !engine) { return AudioStatus::closed; }
    const AudioStatus result = (*engine).status.load();
    return result;
}

#ifdef GUI_FORMS_AUDIO_LOOP_TRANSPORT
AudioLoopStatus loop_engine_status(const AudioEngineState& engine) noexcept {
    const AudioStatus observed = engine.status.load();
    if (observed == AudioStatus::ok) { return AudioLoopStatus::ok; }
    if (observed == AudioStatus::closed) { return AudioLoopStatus::closed; }
    // This profile has no device-specific result: a lost device and a mixer
    // failure both mean the backend cannot advance transport time.
    return AudioLoopStatus::backend_error;
}
#ifdef GUI_FORMS_AUDIO_TESTING
void audio_loop_test_engine_failure(AudioEngineState& engine, AudioStatus failure) {
    engine.callback_failure(failure);
}
#endif
void release_loop_slot(AudioEngineState& engine, AudioLoopTransportState& transport, std::size_t slot) noexcept {
    AudioLoopTransportState* expected = &transport;
    static_cast<void>(engine.transports[slot].compare_exchange_strong(expected, nullptr, std::memory_order_seq_cst));
    engine.wait_for_block();
}
AudioClipResult loop_rendition(AudioEngineState& engine, const std::shared_ptr<const AudioClip>& clip) {
    AudioClipResult result = engine_rendition(engine, clip);
    return result;
}
#endif

#ifdef GUI_FORMS_AUDIO_TESTING
// Private regression seam: callback errors arriving after revocation.
AudioStatus audio_test_revoked_callback_status() {
    const std::unique_ptr<AudioEngineState> state = std::make_unique<AudioEngineState>();
    (*state).status.store(AudioStatus::closed);
    (*state).callback_failure(AudioStatus::backend_error);
    (*state).callback_failure(AudioStatus::device_unavailable);
    const AudioStatus result = (*state).status.load();
    return result;
}
#endif

void AudioGenerator::prepare(std::uint32_t) noexcept {}

// ---- voices ---------------------------------------------------------------------

AudioVoice::AudioVoice() = default;
AudioVoice::~AudioVoice() = default;
AudioVoice::AudioVoice(AudioVoice&&) noexcept = default;
AudioVoice& AudioVoice::operator=(AudioVoice&&) noexcept = default;

AudioStatus AudioVoice::play() {
    if (!state_) { return AudioStatus::closed; }
    if (const AudioStatus refused = (*state_).status(); refused != AudioStatus::ok) { return refused; }
    (*state_).wants_playing.store(true, std::memory_order_release);
    return AudioStatus::ok;
}

AudioStatus AudioVoice::pause() {
    if (!state_) { return AudioStatus::closed; }
    if (const AudioStatus refused = (*state_).status(); refused != AudioStatus::ok) { return refused; }
    (*state_).wants_playing.store(false, std::memory_order_release);
    return AudioStatus::ok;
}

AudioStatus AudioVoice::stop() {
    const AudioStatus paused = pause();
    if (paused != AudioStatus::ok) { return paused; }
    AudioVoiceState& state = *state_;
    if (!state.generator) {
        state.seek_request.store(1, std::memory_order_release);
    }
    return AudioStatus::ok;
}

AudioStatus AudioVoice::seek(const std::chrono::nanoseconds position) {
    if (!state_) { return AudioStatus::closed; }
    if (const AudioStatus refused = (*state_).status(); refused != AudioStatus::ok) { return refused; }
    AudioVoiceState& state = *state_;
    if (state.generator || position.count() < 0) { return AudioStatus::invalid_value; }
    const std::uint64_t total = (*state.rendition).frames();
    std::uint64_t frame = frames_in(position, (*state.engine).rate);
    if (state.loop) {
        frame %= total;
    } else if (frame > total) {
        frame = total;
    }
    state.seek_request.store(frame + 1U, std::memory_order_release);
    return AudioStatus::ok;
}

AudioStatus AudioVoice::set_gain(double gain) {
    if (!std::isfinite(gain) || gain < 0 || gain > 1) { return AudioStatus::invalid_value; }
    if (!state_) { return AudioStatus::closed; }
    if (const AudioStatus refused = (*state_).status(); refused != AudioStatus::ok) { return refused; }
    (*state_).gain_bits.store(std::bit_cast<std::uint32_t>(static_cast<float>(gain)), std::memory_order_release);
    return AudioStatus::ok;
}

AudioStatus AudioVoice::set_rate(double rate) {
    if (!std::isfinite(rate) || rate < .25 || rate > 4) { return AudioStatus::invalid_value; }
    if (!state_) { return AudioStatus::closed; }
    if (const AudioStatus refused = (*state_).status(); refused != AudioStatus::ok) { return refused; }
    if (!(*state_).pitch_enabled && rate != 1) { return AudioStatus::invalid_value; }
    (*state_).rate_bits.store(std::bit_cast<std::uint64_t>(rate), std::memory_order_release);
    return AudioStatus::ok;
}

bool AudioVoice::playing() const {
    if (!state_) { return false; }
    const AudioVoiceState& state = *state_;
    const bool ended = state.ended.load(std::memory_order_acquire) &&
                       state.seek_request.load(std::memory_order_acquire) == 0;
    const bool active = state.usable() && state.wants_playing.load(std::memory_order_acquire) && !ended;
    return active;
}

std::chrono::nanoseconds AudioVoice::position() const {
    if (!state_ || !(*state_).open || (*state_).generator || !(*state_).engine) { return std::chrono::nanoseconds(0); }
    const AudioVoiceState& state = *state_;
    const std::chrono::nanoseconds result =
        time_of(state.published_frame.load(std::memory_order_acquire), (*state.engine).rate);
    return result;
}

// ---- the engine -------------------------------------------------------------------

AudioEngine::AudioEngine() = default;
AudioEngine::~AudioEngine() { shutdown(); }

AudioStatus AudioEngine::open(const bool offline) {
    AudioEngineOptions options{};
    options.offline = offline;
    const AudioStatus result = open(options);
    return result;
}

AudioStatus AudioEngine::open(const AudioEngineOptions& options) {
    // Open is refused only while running. A faulted engine (its device lost,
    // its mixer failed) opens again: the old one is shut down first, so its
    // voices close, and a lost device is not sticky (state-machine audit
    // H11).
    if (state_ && (*state_).status.load() == AudioStatus::ok) { return AudioStatus::invalid_value; }
    if (state_) { shutdown(); }
    if (options.rate != 0 && (options.rate < audio_minimum_rate || options.rate > audio_maximum_rate)) {
        return AudioStatus::invalid_value;
    }
    if (!options.offline && (options.buffering < audio_minimum_buffering || options.buffering > audio_maximum_buffering)) {
        return AudioStatus::invalid_value;
    }
    try {
        state_ = detail::make_library_shared<AudioEngineState>();
        AudioEngineState& made = *state_;
        made.device = std::string(options.device);
        made.application_name = std::string(options.application_name);
    } catch (const std::bad_alloc&) {
        state_.reset();
        return AudioStatus::allocation_failed;
    }
    AudioEngineState& state = *state_;
    state.offline = options.offline;
    state.follow_device = options.rate == 0;
    state.backend = options.backend;
    state.buffering = options.buffering;
    const std::uint32_t asked = options.rate == 0 ? 48000U : options.rate;
    if (options.offline) {
        state.rate = asked;
        state.status.store(AudioStatus::ok);
        return AudioStatus::ok;
    }
    AudioStatus opened = open_device(state, asked);
    if (opened == AudioStatus::ok && state.follow_device) {
        // The device's own rate, so the mix reaches it unconverted.
        const std::uint32_t device_rate = state.stream.facts().output_rate;
        if (device_rate != asked && device_rate >= audio_minimum_rate && device_rate <= audio_maximum_rate) {
            state.stream = stxlib::audio::BlockingStream{};
            opened = open_device(state, device_rate);
        }
    }
    if (opened == AudioStatus::ok) {
        opened = start_mixing(state);
    }
    if (opened != AudioStatus::ok) {
        stop_mixing(state);
        state.status.store(opened);
        return opened;
    }
    return AudioStatus::ok;
}

AudioStatus AudioEngine::prepare(const std::shared_ptr<const AudioClip>& clip) {
    if (const AudioStatus refused = status(); refused != AudioStatus::ok) { return refused; }
    if (!clip || (*clip).frames() == 0) { return AudioStatus::invalid_value; }
    try {
        const AudioClipResult made = engine_rendition(*state_, clip);
        return made.status;
    } catch (const std::bad_alloc&) {
        return AudioStatus::allocation_failed;
    }
}

AudioStatus AudioEngine::voice(std::shared_ptr<const AudioClip> clip, bool loop, AudioVoice& output,
                               bool pitch_enabled) {
    if (const AudioStatus refused = status(); refused != AudioStatus::ok) { return refused; }
    if (!clip || (*clip).frames() == 0) { return AudioStatus::invalid_value; }
    AudioEngineState& engine = *state_;
    const std::size_t slot = free_slot(engine);
    if (slot == audio_voice_capacity) { return AudioStatus::quota_exceeded; }
    try {
        AudioClipResult rendition = engine_rendition(engine, clip);
        if (rendition.status != AudioStatus::ok) { return rendition.status; }
        std::unique_ptr<AudioVoiceState> candidate = std::make_unique<AudioVoiceState>();
        AudioVoiceState& state = *candidate;
        state.engine = state_;
        state.clip = std::move(clip);
        state.rendition = std::move(rendition.clip);
        state.slot = slot;
        state.loop = loop;
        state.pitch_enabled = pitch_enabled;
        state.open = true;
        output.state_ = std::move(candidate);
        engine.voices[slot].store(&(*output.state_), std::memory_order_seq_cst);
        return AudioStatus::ok;
    } catch (const std::bad_alloc&) {
        return AudioStatus::allocation_failed;
    }
}

AudioStatus AudioEngine::generator(std::shared_ptr<AudioGenerator> source, AudioVoice& output) {
    if (const AudioStatus refused = status(); refused != AudioStatus::ok) { return refused; }
    if (!source) { return AudioStatus::invalid_value; }
    AudioEngineState& engine = *state_;
    const std::size_t slot = free_slot(engine);
    if (slot == audio_voice_capacity) { return AudioStatus::quota_exceeded; }
    try {
        std::unique_ptr<AudioVoiceState> candidate = std::make_unique<AudioVoiceState>();
        AudioVoiceState& state = *candidate;
        state.engine = state_;
        state.generator = std::move(source);
        state.slot = slot;
        state.open = true;
        output.state_ = std::move(candidate);
        engine.voices[slot].store(&(*output.state_), std::memory_order_seq_cst);
        return AudioStatus::ok;
    } catch (const std::bad_alloc&) {
        return AudioStatus::allocation_failed;
    }
}

AudioStatus AudioEngine::render(std::span<float> stereo) {
    if (const AudioStatus refused = status(); refused != AudioStatus::ok) { return refused; }
    if (!(*state_).offline || stereo.size() % 2 != 0) { return AudioStatus::invalid_value; }
    (*state_).mix(stereo);
    const AudioStatus result = status();
    return result;
}

AudioStatus AudioEngine::poll() {
    if (!state_) { return AudioStatus::closed; }
    AudioEngineState& engine = *state_;
    const AudioStatus current = engine.status.load();
    if (current != AudioStatus::ok || engine.offline || !engine.follow_device) { return current; }
    collect_renditions(engine);
    const std::uint32_t device_rate = engine.stream.facts().output_rate;
    if (device_rate == engine.rate || device_rate < audio_minimum_rate || device_rate > audio_maximum_rate) {
        return AudioStatus::ok;
    }
    // A loop transport's queued clips are at the old rate; the stream keeps
    // converting until the transport closes.
    if (loop_transport_open(engine)) { return AudioStatus::ok; }
    // Convert every voice's clip first, while the old mix still plays: a
    // refusal leaves the engine as it was.
    std::array<std::shared_ptr<const AudioClip>, audio_voice_capacity> converted{};
    for (std::size_t slot = 0; slot < audio_voice_capacity; ++slot) {
        AudioVoiceState* const voice = engine.voices[slot].load(std::memory_order_relaxed);
        if (voice == nullptr || !(*voice).clip) { continue; }
        try {
            AudioClipResult made = AudioClipAccess::at_rate((*voice).clip, device_rate);
            if (made.status != AudioStatus::ok) { return made.status; }
            converted[slot] = std::move(made.clip);
        } catch (const std::bad_alloc&) {
            return AudioStatus::allocation_failed;
        }
    }
    const std::uint32_t old_rate = engine.rate;
    stop_mixing(engine);
    AudioStatus reopened = open_device(engine, device_rate);
    if (reopened != AudioStatus::ok) {
        // Back to the old rate, where the clips still are.
        if (open_device(engine, old_rate) != AudioStatus::ok) {
            engine.callback_failure(AudioStatus::device_unavailable);
            return AudioStatus::device_unavailable;
        }
    } else {
        engine.renditions.clear();
        for (std::size_t slot = 0; slot < audio_voice_capacity; ++slot) {
            AudioVoiceState* const voice = engine.voices[slot].load(std::memory_order_relaxed);
            if (voice == nullptr) { continue; }
            AudioVoiceState& state = *voice;
            if (converted[slot]) {
                const std::uint64_t frame = rescaled_frames(state.cursor >> 32U, old_rate, device_rate);
                state.cursor = frame << 32U;
                state.published_frame.store(frame, std::memory_order_release);
                const std::uint64_t pending = state.seek_request.load(std::memory_order_acquire);
                if (pending != 0) {
                    const std::uint64_t target = rescaled_frames(pending - 1U, old_rate, device_rate);
                    state.seek_request.store(target + 1U, std::memory_order_release);
                }
                state.rendition = std::move(converted[slot]);
                if (state.rendition != state.clip) {
                    try {
                        engine.renditions.push_back(AudioRendition{state.clip, state.rendition});
                    } catch (const std::bad_alloc&) {
                        // Not kept: only a later voice of the clip converts again.
                    }
                }
            }
        }
    }
    const AudioStatus started = start_mixing(engine);
    if (started != AudioStatus::ok) {
        engine.callback_failure(started);
        return started;
    }
    return AudioStatus::ok;
}

std::uint32_t AudioEngine::rate() const noexcept {
    if (!state_ || (*state_).status.load() == AudioStatus::closed) { return 0; }
    return (*state_).rate;
}

AudioStatus AudioEngine::status() const noexcept {
    const AudioStatus result = state_ ? (*state_).status.load() : AudioStatus::closed;
    return result;
}

AudioStreamFacts AudioEngine::facts() const noexcept {
    if (!state_ || (*state_).offline || !(*state_).stream.is_open()) { return AudioStreamFacts{}; }
    const AudioStreamFacts result = audio_bridge::standard_facts((*state_).stream.facts());
    return result;
}

AudioStreamCounters AudioEngine::counters() const noexcept {
    if (!state_ || (*state_).offline || !(*state_).stream.is_open()) { return AudioStreamCounters{}; }
    const AudioStreamCounters result = audio_bridge::standard_counters((*state_).stream.counters());
    return result;
}

#ifdef GUI_FORMS_AUDIO_LOOP_TRANSPORT
AudioLoopStatus AudioEngine::loop_transport(AudioLoopTransport& output) {
    if (!state_ || status() != AudioStatus::ok) { return AudioLoopStatus::closed; }
    AudioEngineState& engine = *state_;
    if (stxlib::current_thread() != engine.control_thread) { return AudioLoopStatus::wrong_thread; }
    const std::size_t slot = free_slot(engine);
    if (slot == audio_voice_capacity) { return AudioLoopStatus::quota_exceeded; }
    static std::atomic<std::uint64_t> next_epoch{1};
    std::uint64_t epoch = next_epoch.load();
    while (epoch != 0) {
        const std::uint64_t next = epoch == std::numeric_limits<std::uint64_t>::max() ? 0 : epoch + 1;
        const bool assigned = next_epoch.compare_exchange_weak(epoch, next);
        if (assigned) { break; }
    }
    if (epoch == 0) { return AudioLoopStatus::overflow; }
    try {
        std::unique_ptr<AudioLoopTransportState> candidate = std::make_unique<AudioLoopTransportState>(epoch);
        (*candidate).engine = state_;
        (*candidate).engine_slot = slot;
        const AudioLoopStatus initialized = (*candidate).initialize();
        if (initialized != AudioLoopStatus::ok) { return initialized; }
        output.state_ = std::move(candidate);
        engine.transports[slot].store(&(*output.state_), std::memory_order_seq_cst);
        return AudioLoopStatus::ok;
    } catch (const std::bad_alloc&) { return AudioLoopStatus::quota_exceeded; }
}
#endif

void AudioEngine::shutdown() {
    if (!state_) { return; }
    AudioEngineState& state = *state_;
    state.status.store(AudioStatus::closed);
    stop_mixing(state);
    for (std::atomic<AudioVoiceState*>& slot : state.voices) {
        AudioVoiceState* const voice = slot.load(std::memory_order_seq_cst);
        if (voice != nullptr) { (*voice).close(); }
    }
#ifdef GUI_FORMS_AUDIO_LOOP_TRANSPORT
    for (std::atomic<AudioLoopTransportState*>& slot : state.transports) {
        AudioLoopTransportState* const transport = slot.load(std::memory_order_seq_cst);
        if (transport != nullptr) { (*transport).close(); }
    }
#endif
    state.renditions.clear();
    state.status.store(AudioStatus::closed);
}

}
