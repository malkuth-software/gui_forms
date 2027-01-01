#pragma once
#include "gui_forms/audio/audio.hpp"
#include "scheduler.hpp"
#include "../mixer_state.hpp"
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <stxlib/threads.hpp>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms {
// The engine's side (loop_engine_status, release_loop_slot, loop_rendition)
// is mixer_state.hpp's: the mixer pulls a transport as one more source.
enum class LoopSlotOwner { free, published, retired };
enum class LoopReceiptOwner { free, queued, callback, terminal };
struct LoopPayload final {
    std::atomic<LoopSlotOwner> owner{LoopSlotOwner::free};
    // Assigned/released only by control; descriptor immutable until retirement.
    // The clip at the engine's rate (the program's clip when the rates agree).
    std::shared_ptr<const AudioClip> clip{};
    const float* samples{};
    audio_experiment::ClipShape shape{};
};
struct LoopReceiptCell final {
    std::atomic<LoopReceiptOwner> owner{LoopReceiptOwner::free};
    std::atomic<std::uint64_t> sequence{}, id{}, epoch{}, admission{}, application{};
    std::atomic<AudioLoopPhase> phase{AudioLoopPhase::queued};
    std::atomic<AudioLoopStatus> reason{AudioLoopStatus::ok};
};
struct LoopCommandCell final {
    audio_experiment::CommandKind kind{};
    std::uint64_t id{}, target{};
    std::size_t payload{32}, receipt{};
    audio_experiment::ChangeTiming timing{};
    double gain{1};
};
struct AudioLoopTransportState final : public LibraryAllocated {
    explicit AudioLoopTransportState(std::uint64_t epoch);
    AudioLoopTransportState(const AudioLoopTransportState&) = delete;
    AudioLoopTransportState& operator=(const AudioLoopTransportState&) = delete;
    AudioLoopTransportState(AudioLoopTransportState&&) = delete;
    AudioLoopTransportState& operator=(AudioLoopTransportState&&) = delete;
    ~AudioLoopTransportState();
    std::shared_ptr<AudioEngineState> engine{};
    std::size_t engine_slot{};
    const stxlib::ThreadIdentity control_thread;
    const std::uint64_t epoch;
    std::atomic<bool> closing{};
    std::atomic<AudioLoopStatus> failure{AudioLoopStatus::ok};
    std::atomic<std::uint64_t> rendered_frame{};
    std::array<LoopPayload, audio_experiment::LoopScheduler::payload_capacity> payloads{};
    std::array<LoopReceiptCell, 64> receipts{};
    std::array<LoopCommandCell, 16> commands{};
    std::atomic<std::uint64_t> written{}, read{};
    std::uint64_t next_id{1}; // Control thread only; zero means exhausted.
    std::size_t receipt_cursor{};
    audio_experiment::LoopScheduler scheduler; // Callback exclusive until detach.
    // One slot table (state-machine audit H10): the model plays the
    // transport's own slot (LoopScheduler::change_in), so a plan's index is
    // a slot of `payloads`. The payload it names, or null for no_payload or
    // a slot the model does not hold. Callback only.
    [[nodiscard]] const LoopPayload* planned(std::size_t index) const noexcept {
        const bool held = index < payloads.size() &&
                          scheduler.payload_phase(index) != audio_experiment::PayloadPhase::free;
        return held ? &payloads[index] : nullptr;
    }
    std::array<AudioLoopPhase, 64> last_phase{}; // Callback-only publication cache.
    [[nodiscard]] AudioLoopStatus initialize() noexcept;
    [[nodiscard]] AudioLoopStatus status() const noexcept;
    [[nodiscard]] AudioLoopCommand enqueue(LoopCommandCell command,
                                          std::shared_ptr<const AudioClip> clip = {});
    [[nodiscard]] AudioLoopReceipt poll(std::uint64_t id);
    void collect() noexcept;
    void render(float* samples, std::size_t frames) noexcept;
    void ingest() noexcept;
    void publish_receipts() noexcept;
    void retire_payloads() noexcept;
    void close() noexcept;
};
#ifdef GUI_FORMS_AUDIO_TESTING
void audio_loop_test_engine_failure(AudioEngineState& engine, AudioStatus failure);
// Simulates the engine's mixer thread: mixes the transport's engine into
// `samples`. The caller keeps the engine alive until joined and never overlaps
// a public offline render or device use.
AudioLoopStatus audio_loop_test_native_render(AudioLoopTransport& transport, std::span<float> samples);
#endif
}
