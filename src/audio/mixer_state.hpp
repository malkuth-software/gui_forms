#pragma once
// The present mixer's state (audio.hpp, layer c), shared by mixer.cpp and
// the loop transport. The control thread writes intents; the thread that
// mixes adopts them at the start of each block, the mix's settle, and
// publishes what it played. A block runs between two increments of `mixing`
// (odd while it runs), so the control thread detaches a voice or a transport
// by clearing its slot and waiting out the block in flight, if any.
#include "gui_forms/audio/audio.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>
#include <stxlib/audio.hpp>
#include <stxlib/threads.hpp>

namespace gui_forms {
struct AudioEngineState;
struct AudioLoopTransportState;

inline constexpr std::size_t audio_voice_capacity = 64;
// Frames per block the mixer thread writes to the device stream.
inline constexpr std::uint32_t audio_device_block_frames = 256;
// Frames per block of an offline render; the scratch size.
inline constexpr std::uint32_t audio_mix_block_frames = 4096;

struct AudioVoiceState final : public LibraryAllocated {
    std::shared_ptr<AudioEngineState> engine{};
    // The program's clip, and its copy at the engine's rate (the clip itself
    // when the rates agree). Changed only while no block runs.
    std::shared_ptr<const AudioClip> clip{};
    std::shared_ptr<const AudioClip> rendition{};
    std::shared_ptr<AudioGenerator> generator{};
    std::size_t slot{0};
    bool loop{false};
    bool pitch_enabled{false};
    bool open{false}; // Control thread only.
    // Intents, written by the control thread. gain and rate are the bits of
    // a float and a double, so every target has them lock-free.
    std::atomic<std::uint32_t> gain_bits{0x3f800000U}; // 1.0f
    std::atomic<std::uint64_t> rate_bits{0x3ff0000000000000ULL}; // 1.0
    std::atomic<bool> wants_playing{false};
    // A requested play position: the frame plus one; 0 is none.
    std::atomic<std::uint64_t> seek_request{0};
    // The mixer's own: the play position in 32.32 fixed-point frames, and
    // the rate the generator was prepared for.
    std::uint64_t cursor{0};
    std::uint32_t prepared_rate{0};
    // Published by the mixer.
    std::atomic<bool> ended{false};
    std::atomic<std::uint64_t> published_frame{0};

    AudioVoiceState() = default;
    AudioVoiceState(const AudioVoiceState&) = delete;
    AudioVoiceState& operator=(const AudioVoiceState&) = delete;
    AudioVoiceState(AudioVoiceState&&) = delete;
    AudioVoiceState& operator=(AudioVoiceState&&) = delete;
    ~AudioVoiceState() { close(); }
    // Detaches from the mix and releases the sources. Control thread.
    void close() noexcept;
    // closed for a voice closed or without an engine; otherwise the
    // engine's status, so a voice of an engine whose device was lost
    // answers device_unavailable, not closed (state-machine audit H11).
    [[nodiscard]] AudioStatus status() const noexcept;
    [[nodiscard]] bool usable() const noexcept { return status() == AudioStatus::ok; }
};

// A clip's copy at the engine's rate, kept while the clip lives.
struct AudioRendition final {
    std::weak_ptr<const AudioClip> source{};
    std::shared_ptr<const AudioClip> copy{};
};

struct AudioEngineState final : public LibraryAllocated {
    std::array<std::atomic<AudioVoiceState*>, audio_voice_capacity> voices{};
#ifdef GUI_FORMS_AUDIO_LOOP_TRANSPORT
    std::array<std::atomic<AudioLoopTransportState*>, audio_voice_capacity> transports{};
    const stxlib::ThreadIdentity control_thread{stxlib::current_thread()};
#endif
    std::atomic<AudioStatus> status{AudioStatus::closed};
    // Odd while a block runs.
    std::atomic<std::uint64_t> mixing{0};
    // The mixer's rate; changed only while no block runs.
    std::uint32_t rate{0};
    bool offline{false};
    bool follow_device{true};
    // How the device stream opens, copied from the options.
    AudioBackend backend{AudioBackend::automatic};
    std::string device{};
    std::string application_name{};
    std::chrono::nanoseconds buffering{audio_default_buffering};
    // Control thread only.
    std::vector<AudioRendition, LibraryAllocator<AudioRendition>> renditions{};
    // The device side: the stream's ring in frames, and the inventory the
    // mixer thread keeps queued in it. Mixer thread only once it runs.
    stxlib::audio::BlockingStream stream{};
    std::uint32_t ring_frames{0};
    std::uint32_t target_frames{0};
    std::uint32_t minimum_target_frames{0};
    // Scratch for one block: the mix, and one source's frames.
    std::array<float, 2 * audio_mix_block_frames> mixed{};
    std::array<float, 2 * audio_mix_block_frames> source{};
    // Declared last, so it is joined before the rest goes.
    stxlib::Thread mixer_thread{};

    AudioEngineState() = default;
    AudioEngineState(const AudioEngineState&) = delete;
    AudioEngineState& operator=(const AudioEngineState&) = delete;
    AudioEngineState(AudioEngineState&&) = delete;
    AudioEngineState& operator=(AudioEngineState&&) = delete;
    ~AudioEngineState() = default;
    // The first failure wins; a closed engine stays closed.
    void callback_failure(AudioStatus failure) noexcept;
    // Mixes into interleaved stereo, in blocks. The thread that mixes.
    void mix(std::span<float> stereo) noexcept;
    // Returns once no block that may hold a cleared slot runs. Control thread.
    void wait_for_block() const noexcept;
};

#ifdef GUI_FORMS_AUDIO_LOOP_TRANSPORT
// The engine's side of a loop transport (mixer.cpp).
AudioLoopStatus loop_engine_status(const AudioEngineState& engine) noexcept;
// Clears the transport's slot and waits out the block in flight.
void release_loop_slot(AudioEngineState& engine, AudioLoopTransportState& transport, std::size_t slot) noexcept;
// The clip at the engine's rate, through the engine's renditions.
[[nodiscard]] AudioClipResult loop_rendition(AudioEngineState& engine, const std::shared_ptr<const AudioClip>& clip);
#endif
}
