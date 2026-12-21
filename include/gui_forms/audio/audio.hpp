#pragma once
// GUIForms::Audio: devices, streams, clips and the present mixer, in std
// types. It is the membrane over STXlib's stxlib::audio (the owner's rulings,
// interview 2026-12-06): no STXlib or platform type crosses this header, and
// nothing here needs a GUI.Forms Application, a window or a UI thread, so a
// headless program, a test or a C program through the C ABI uses it as is.
//
// Three layers, each on the one below:
// - (a) AudioStream: a device stream that calls the program's
//   AudioStreamHandler on an audio thread, playback, capture or both at once
//   (full duplex);
// - (b) AudioBlockingStream: blocking write and read on (a);
// - (c) AudioEngine: the present mixer on (b): clips and generators played by
//   voices, with gain, rate (pitch), looping and seeking.
//
// Shared mode always: one consistent shared latency on every host, no
// exclusive mode. Latency is a control, not a mode: `buffering` is the
// inventory a stream may hold to keep its rate while the machine is busy
// (default 100 ms, 5 ms to 2 s); AudioStreamFacts reports what the device
// granted. Device formats are PCM s16, s24 (packed or in 32 bits), s32 and
// f32, one or two channels, 44.1 to 192 kHz; the program always works in
// interleaved 32-bit float at its own rate, and conversion is the library's.
//
// Backends: WASAPI (shared, event-driven) on Windows, CoreAudio's AUHAL on
// macOS, PulseAudio's native protocol (which PipeWire serves) and then the
// kernel's ALSA interface on Linux, with no libpulse or libasound, Web Audio
// (an AudioWorklet) under Emscripten, OSS on FreeBSD, and the null backend
// everywhere, which paces a stream on the clock with no device (tests and
// headless rendering).
//
// Migrating from PortAudio: docs/user/audio-portaudio.md maps every Pa_* call
// to this header and to the C ABI's GF_TABLE_AUDIO. There is no Pa_* shim.
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/threading.hpp"
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#ifdef GUI_FORMS_AUDIO_LOOP_TRANSPORT
#include "gui_forms/audio/loop_transport/loop_transport.hpp"
#endif

namespace gui_forms {
// The result of every audio operation. The list only grows.
enum class AudioStatus {
    ok, invalid_format, invalid_value, file_error, allocation_failed,
    quota_exceeded, device_unavailable, backend_error, closed, cancelled,
    // The backend is not built here, or the host cannot do what was asked.
    unsupported,
    // No device has the id asked for, or the host has no device at all.
    not_found,
    // The host refused: a sound server of another user, capture without consent.
    permission_denied,
    // The device is held by another program.
    device_busy
};

// ---- devices ----------------------------------------------------------------

inline constexpr std::uint32_t audio_minimum_rate = 44100;
inline constexpr std::uint32_t audio_maximum_rate = 192000;
inline constexpr std::uint32_t audio_maximum_channels = 2;
// The largest block a handler is given, and the largest fixed block a stream
// may ask for.
inline constexpr std::uint32_t audio_maximum_block_frames = 8192;
inline constexpr std::chrono::milliseconds audio_default_buffering{100};
inline constexpr std::chrono::milliseconds audio_minimum_buffering{5};
inline constexpr std::chrono::milliseconds audio_maximum_buffering{2000};

enum class AudioBackend : std::uint8_t {
    automatic = 0, // the host's order: Linux tries pulse, then alsa
    null = 1,
    pulse = 2,
    alsa = 3,
    wasapi = 4,
    core_audio = 5,
    web_audio = 6,
    oss = 7,
    haiku = 8,
};
// "pulse", "wasapi", ...; "unknown" for a value outside the set.
[[nodiscard]] std::string_view audio_backend_name(AudioBackend backend) noexcept;
// Whether this build has the backend's code (it may still find no server or
// device when it runs). automatic and null are always built.
[[nodiscard]] bool audio_backend_built(AudioBackend backend) noexcept;

enum class AudioDirection : std::uint8_t { playback = 0, capture = 1 };

enum class AudioSampleFormat : std::uint8_t {
    s16 = 0,        // signed 16-bit little-endian
    s24_packed = 1, // signed 24-bit little-endian in 3 bytes
    s24_in_32 = 2,  // signed 24-bit in the low 3 bytes of a 32-bit word
    s32 = 3,        // signed 32-bit little-endian
    f32 = 4,        // IEEE 754 binary32 little-endian
};

struct AudioDevice final {
    // Stable while the device exists, for the backend: the Pulse sink or
    // source name, ALSA "hw:<card>,<device>", the WASAPI endpoint id, the
    // CoreAudio device UID, the OSS device path. Store this, not the name.
    std::string id{};
    // For people: the description the host gives.
    std::string name{};
    AudioBackend backend{AudioBackend::null};
    AudioDirection direction{AudioDirection::playback};
    bool is_default{false};
    // At most audio_maximum_channels: a device with more is offered as stereo.
    std::uint32_t channels{0};
    // The device's own rate where the host says, else 0.
    std::uint32_t rate{0};
};

// A snapshot of one backend's devices, playback and capture.
struct AudioDeviceList final {
    std::vector<AudioDevice> devices{};
    // More devices existed than the backend lists (64); the rest were left out.
    bool truncated{false};
    // ok, unsupported (the backend is not built), not_found (no server or
    // device answers), backend_error (the host's failure) or allocation_failed.
    AudioStatus status{AudioStatus::ok};
};
// The devices of `backend` (automatic: the backend a stream would open). Any
// thread. A hot-plugged device shows in the next call.
[[nodiscard]] AudioDeviceList list_audio_devices(AudioBackend backend = AudioBackend::automatic);

// ---- layer (a): the device stream ---------------------------------------------

// What the handler is asked to do in one call. Times are nanoseconds on one
// monotonic clock, comparable with each other across the stream's blocks.
struct AudioBlock final {
    std::uint32_t frames{0};
    // Program-rate frames handed out before this block.
    std::uint64_t position{0};
    // When the block was asked for.
    std::chrono::nanoseconds now{};
    // Estimates: when this block's first output frame will be heard, and
    // when its first input frame was captured. Equal to `now` where the
    // backend cannot say.
    std::chrono::nanoseconds output_time{};
    std::chrono::nanoseconds input_time{};
    // Since the previous block: the device played silence for lack of
    // output; input frames were dropped (the inventory was full); input was
    // missing and silence stands in for it.
    bool output_underflow{false};
    bool input_overflow{false};
    bool input_underflow{false};
};

enum class AudioBlockAnswer : std::uint8_t {
    carry_on = 0,
    drain = 1, // this was the last block: play what is queued, then stop
    abort = 2, // stop now; queued output is dropped
};

enum class AudioStreamState : std::uint8_t {
    stopped = 0,  // open, not running (after open, stop, drain or abort)
    running = 1,
    draining = 2, // the handler answered drain; queued output still plays
    lost = 3,     // the device or the server is gone; the handler is not called
    failed = 4,   // the backend failed in a way that is not a loss
    closed = 5,   // not open
};

enum class AudioNoticeKind : std::uint8_t {
    state_changed = 0,
    device_lost = 1,    // the stream's device went away (state lost)
    device_changed = 2, // a default-following stream moved to the new default
    server_lost = 3,    // the sound server closed the connection (state lost)
};

struct AudioStreamNotice final {
    AudioNoticeKind kind{AudioNoticeKind::state_changed};
    AudioStreamState state{AudioStreamState::stopped};
    AudioDirection direction{AudioDirection::playback};
};

// The program's side of a stream. Both functions run on the audio thread,
// one call at a time, never on a UI thread: process for each block, changed
// between blocks. Neither may block, allocate, take a lock another thread
// holds for long, or throw. Where the host lets the library (Pulse, ALSA,
// WASAPI, OSS, Web, null) that thread is the stream's own, raised to the
// host's audio priority; on CoreAudio it is the HAL's.
class AudioStreamHandler {
public:
    // `input` holds frames * input_channels interleaved samples (empty
    // without input); `output` holds frames * output_channels, zeroed before
    // the call. Both are valid only during the call.
    virtual AudioBlockAnswer process(const AudioBlock& block, std::span<const float> input,
                                     std::span<float> output) noexcept = 0;
    // The default ignores the notice.
    virtual void changed(const AudioStreamNotice& notice) noexcept;
protected:
    AudioStreamHandler() = default;
    AudioStreamHandler(const AudioStreamHandler&) = default;
    AudioStreamHandler& operator=(const AudioStreamHandler&) = default;
    AudioStreamHandler(AudioStreamHandler&&) = default;
    AudioStreamHandler& operator=(AudioStreamHandler&&) = default;
    ~AudioStreamHandler() = default;
};

struct AudioStreamConfig final {
    // The program's rate and channel counts. 0 output channels opens a
    // capture-only stream; 0 input channels a playback-only one.
    std::uint32_t rate{48000};
    std::uint32_t output_channels{2};
    std::uint32_t input_channels{0};
    // Frames per call: 0 lets the device choose per call (at most
    // audio_maximum_block_frames); otherwise every call has exactly this many.
    std::uint32_t block_frames{0};
    // The inventory ceiling (audio_minimum_buffering to audio_maximum_buffering).
    std::chrono::nanoseconds buffering{audio_default_buffering};
    // Empty: the default device, followed when it changes. Otherwise an
    // AudioDevice::id. Borrowed for the call to open, which copies it.
    std::string_view output_device{};
    std::string_view input_device{};
    AudioBackend backend{AudioBackend::automatic};
    // Shown by sound servers that list clients (Pulse's application.name).
    std::string_view application_name{};
};

// What the device granted, fixed while the stream stays on its device.
struct AudioStreamFacts final {
    AudioBackend backend{AudioBackend::null};
    std::uint32_t output_rate{0};
    std::uint32_t input_rate{0};
    AudioSampleFormat output_format{AudioSampleFormat::f32};
    AudioSampleFormat input_format{AudioSampleFormat::f32};
    std::uint32_t output_channels{0};
    std::uint32_t input_channels{0};
    // Device latency plus the library's own buffering, each way.
    std::chrono::nanoseconds output_latency{};
    std::chrono::nanoseconds input_latency{};
};

// Counters only grow.
struct AudioStreamCounters final {
    std::uint64_t blocks{0};
    std::uint64_t frames{0};
    std::uint64_t output_underflows{0};
    std::uint64_t input_overflows{0};
    std::uint64_t input_underflows{0};
    std::uint64_t device_losses{0};
    std::uint64_t device_changes{0};
};

struct AudioDeviceStreamState;
// A device stream, layer (a). One owner thread opens, starts, stops and
// closes it; state, facts, counters and failure_message may be read from any
// thread while the owner keeps it open.
class AudioStream final {
public:
    AudioStream() noexcept;
    // Closes: stops at once, and no handler call runs after it returns.
    ~AudioStream();
    AudioStream(AudioStream&& other) noexcept;
    AudioStream& operator=(AudioStream&& other) noexcept;
    AudioStream(const AudioStream&) = delete;
    AudioStream& operator=(const AudioStream&) = delete;
    // Opens the devices and negotiates formats; the stream is stopped. The
    // handler is borrowed until close: it must outlive the stream's open
    // life. A stream already open is closed first. Failures: invalid_value
    // for a config outside the limits (failure_message names the field),
    // unsupported, not_found, permission_denied, device_busy,
    // allocation_failed, backend_error.
    [[nodiscard]] AudioStatus open(const AudioStreamConfig& config, AudioStreamHandler& handler);
    AudioStatus open(const AudioStreamConfig& config, AudioStreamHandler&& handler) = delete;
    [[nodiscard]] bool is_open() const noexcept;
    // stopped -> running. closed when not open; device_unavailable once lost
    // or failed.
    [[nodiscard]] AudioStatus start();
    // Plays what is queued, then stops; returns once stopped.
    [[nodiscard]] AudioStatus stop();
    // Stops at once, dropping queued output; returns once the handler is no
    // longer called.
    [[nodiscard]] AudioStatus abort();
    void close() noexcept;
    [[nodiscard]] AudioStreamState state() const noexcept;
    [[nodiscard]] AudioStreamFacts facts() const noexcept;
    [[nodiscard]] AudioStreamCounters counters() const noexcept;
    // For people: why the last open, start or stop failed, or why the stream
    // failed; empty otherwise.
    [[nodiscard]] std::string failure_message() const;
private:
    std::unique_ptr<AudioDeviceStreamState> state_{};
};

// ---- layer (b): blocking write and read on (a) --------------------------------

// What a blocking write or read moved: the whole frames transferred, and ok,
// or the failure that stopped it (frames moved before it are counted).
struct AudioTransfer final {
    std::size_t frames{0};
    AudioStatus status{AudioStatus::ok};
};

struct AudioBlockingStreamState;
// A blocking stream, layer (b): the stream's own handler moves frames between
// the device and two rings of `config.buffering` each; block_frames is the
// device side's block. One thread writes and one reads (the owner may be
// either); the rest is as AudioStream.
class AudioBlockingStream final {
public:
    AudioBlockingStream() noexcept;
    ~AudioBlockingStream();
    AudioBlockingStream(AudioBlockingStream&& other) noexcept;
    AudioBlockingStream& operator=(AudioBlockingStream&& other) noexcept;
    AudioBlockingStream(const AudioBlockingStream&) = delete;
    AudioBlockingStream& operator=(const AudioBlockingStream&) = delete;
    // As AudioStream::open.
    [[nodiscard]] AudioStatus open(const AudioStreamConfig& config);
    [[nodiscard]] bool is_open() const noexcept;
    [[nodiscard]] AudioStatus start();
    [[nodiscard]] AudioStatus stop();
    void close() noexcept;
    // Queues interleaved frames (frames.size() / output_channels of them),
    // waiting while the ring is full until all are queued or `timeout`
    // passes. invalid_value for a span that is not whole frames; closed when
    // not open; device_unavailable once lost or failed.
    [[nodiscard]] AudioTransfer write(std::span<const float> frames, std::chrono::nanoseconds timeout);
    // Reads interleaved frames into `frames`, waiting until it is full or
    // `timeout` passes.
    [[nodiscard]] AudioTransfer read(std::span<float> frames, std::chrono::nanoseconds timeout);
    // Frames that can be written or read now without waiting.
    [[nodiscard]] std::size_t writable_frames() const noexcept;
    [[nodiscard]] std::size_t readable_frames() const noexcept;
    [[nodiscard]] AudioStreamState state() const noexcept;
    [[nodiscard]] AudioStreamFacts facts() const noexcept;
    [[nodiscard]] AudioStreamCounters counters() const noexcept;
    [[nodiscard]] std::string failure_message() const;
private:
    std::unique_ptr<AudioBlockingStreamState> state_{};
};

// ---- clips ----------------------------------------------------------------------

class AudioClip;
struct AudioClipResult final {
    std::shared_ptr<const AudioClip> clip{};
    AudioStatus status{AudioStatus::ok};
};
// Immutable interleaved L,R samples at one rate (44.1 to 192 kHz). Up to 600
// seconds per clip; the live clip payload, with the mixer's converted copies,
// is limited to 512 MiB in all, including external owners.
class AudioClip final : public LibraryAllocated {
public:
    ~AudioClip();
    AudioClip(const AudioClip&) = delete;
    AudioClip& operator=(const AudioClip&) = delete;
    AudioClip(AudioClip&&) = delete;
    AudioClip& operator=(AudioClip&&) = delete;
    [[nodiscard]] static AudioClipResult copy(std::span<const float> stereo, std::uint32_t rate = 48000);
    // Synchronous bounded file I/O: never call on an audio thread or a UI
    // latency-sensitive path. Little-endian RIFF PCM16/float32 stereo,
    // 44.1 to 192 kHz.
    [[nodiscard]] static AudioClipResult load_wav(const std::filesystem::path& path,
                                                 std::uint64_t trim_frames = 0);
    // Single-stream Ogg Vorbis, stereo, 44.1 to 192 kHz, <=64 MiB encoded
    // input and <=600 seconds decoded. Owns input plus a 16 MiB codec arena
    // until close. Output is charged to the live-clip budget before
    // allocation. Vorbis overshoot is saturated to [-1,1]. Failure publishes
    // no partial clip. Synchronous: use a background executor.
    [[nodiscard]] static AudioClipResult load_ogg(const std::filesystem::path& path);
    // As load_ogg, cancellable: the flag is observed between reads, pages and
    // <=4096-frame decode calls and before publication, and borrowed until
    // this call returns. Codec open and decode calls cannot be interrupted.
    [[nodiscard]] static AudioClipResult load_ogg(const std::filesystem::path& path,
                                                 const CancellationFlag& cancellation);
    [[nodiscard]] std::span<const float> samples() const noexcept;
    [[nodiscard]] std::uint64_t frames() const noexcept;
    [[nodiscard]] std::uint32_t rate() const noexcept;
private:
    // clip.cpp's loaders and the mixer's converted copies make clips.
    friend struct AudioClipAccess;
    AudioClip() = default;
    // From the library's allocator, released by the destructor.
    float* samples_{nullptr};
    std::size_t sample_count_{0};
    std::uint32_t rate_{48000};
    std::uint64_t charged_bytes_{0};
};

// ---- layer (c): the present mixer -------------------------------------------------

// A live source: the mixer pulls interleaved L,R frames from it, at the
// engine's rate, instead of reading a clip. prepare() and render() run on the
// thread that mixes (the engine's mixer thread, or inside offline
// AudioEngine::render), never on the control thread: render() must fill the
// whole span with finite samples and must not block, allocate, lock or throw.
// Hand it its controls through atomics. It is mixed like a clip and the mix
// is clamped to [-1,1]. It is only pulled while its voice plays; a paused
// voice freezes it.
#define GUI_FORMS_AUDIO_GENERATOR 1
class AudioGenerator {
public:
    virtual void render(std::span<float> stereo) noexcept = 0;
    // Called before the first render at a rate, and again when the engine's
    // rate changes (its device moved to one with another rate): render then
    // gives frames at that rate. The default ignores it, and such a
    // generator's frames play at whatever rate the engine runs.
    virtual void prepare(std::uint32_t rate) noexcept;
protected:
    AudioGenerator() = default;
    AudioGenerator(const AudioGenerator&) = default;
    AudioGenerator& operator=(const AudioGenerator&) = default;
    AudioGenerator(AudioGenerator&&) = default;
    AudioGenerator& operator=(AudioGenerator&&) = default;
    ~AudioGenerator() = default;
};

struct AudioEngineState;
struct AudioVoiceState;
// One sound in the mix. Every call records the program's intent; the mixer
// adopts it at its next block boundary, the mix's settle, so a call never
// waits for the audio thread and a block never sees half a change.
class AudioVoice final {
public:
    AudioVoice();
    ~AudioVoice();
    AudioVoice(AudioVoice&&) noexcept;
    AudioVoice& operator=(AudioVoice&&) noexcept;
    AudioVoice(const AudioVoice&) = delete;
    AudioVoice& operator=(const AudioVoice&) = delete;
    AudioStatus play(); // Resume; at the end of a clip, seek to zero before replaying.
    AudioStatus pause(); // Retain the position.
    AudioStatus stop(); // Pause and rewind to zero. A generator only pauses.
    // Moves the clip's play position to `position` from its start (a looping
    // clip's position is taken modulo its length; past a one-shot clip's end
    // it ends). invalid_value for a negative position or a generator.
    AudioStatus seek(std::chrono::nanoseconds position);
    AudioStatus set_gain(double gain); // Finite [0,1]. Mix clips to [-1,1].
    AudioStatus set_rate(double rate); // Finite [.25,4], linear interpolation.
    // Whether it plays, as the mixer last adopted and played it: false once
    // a one-shot clip has played to its end.
    bool playing() const;
    // The play position as the mixer last published it (a block behind at
    // most); zero for a generator.
    [[nodiscard]] std::chrono::nanoseconds position() const;
private:
    friend class AudioEngine;
    std::unique_ptr<AudioVoiceState> state_{};
};

// How an engine opens. Independent options, each with a valid default.
struct AudioEngineOptions final {
    // An offline engine has no device: AudioEngine::render produces its mix.
    bool offline{false};
    // The mixer's rate. 0: offline, 48 kHz; on a device, the device's own
    // rate, so the mix reaches it unconverted. Otherwise 44.1 to 192 kHz, and
    // a device at another rate converts each block.
    std::uint32_t rate{0};
    AudioBackend backend{AudioBackend::automatic};
    // Empty: the default device, followed when it changes. Borrowed for open.
    std::string_view device{};
    // The device stream's inventory ceiling. The mixer itself keeps a
    // smaller inventory queued, grown towards this on an underflow and given
    // back when the device has kept up for a while.
    std::chrono::nanoseconds buffering{audio_default_buffering};
    std::string_view application_name{};
};

// All public engine and voice operations belong to one control thread. The
// mix runs on the engine's own mixer thread, which writes it to an
// AudioBlockingStream (layer b), or on the control thread in offline render,
// which is exclusive with device use. At most 64 live voice objects,
// including paused and stopped voices. Files are not streamed; a generator
// voice synthesizes as it plays.
//
// Clips play at the mixer's rate: a clip at another rate is converted once,
// when it first meets the engine (voice, or prepare beforehand), and again
// when the engine's rate changes; never per block. The converted copy is
// kept while the clip lives and counts against the clip budget.
class AudioEngine final {
public:
    AudioEngine();
    ~AudioEngine();
    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;
    AudioEngine(AudioEngine&&) = delete;
    AudioEngine& operator=(AudioEngine&&) = delete;
    // open(AudioEngineOptions{.offline = offline}). invalid_value while the
    // engine runs (status ok). An engine that failed (device_unavailable
    // after its device was lost, or a mixer failure) opens again: it is
    // shut down first, closing its voices.
    AudioStatus open(bool offline = false);
    AudioStatus open(const AudioEngineOptions& options);
    // Converts `clip` to the engine's rate now, so a later voice of it does
    // not; ok at once when the rates already agree.
    AudioStatus prepare(const std::shared_ptr<const AudioClip>& clip);
    // Pitch-enabled voices read between frames by linear interpolation.
    // Fixed-rate voices bypass it, preserving exact PCM sample positions.
    AudioStatus voice(std::shared_ptr<const AudioClip> clip, bool loop, AudioVoice& output,
                      bool pitch_enabled = false);
    // Fixed rate, no seek, no loop point. The voice shares ownership of the source
    // and releases it, after the mixer has stopped reading, when closed.
    AudioStatus generator(std::shared_ptr<AudioGenerator> source, AudioVoice& output);
#ifdef GUI_FORMS_AUDIO_LOOP_TRANSPORT
    [[nodiscard]] AudioLoopStatus loop_transport(AudioLoopTransport& output);
#endif
    // Offline only: mixes interleaved stereo frames into `stereo`.
    AudioStatus render(std::span<float> stereo);
    // Control-thread upkeep, from the program's own frame or timer: when the
    // device moved to one with another rate, the clips are converted again,
    // the stream reopened at the new rate and every voice kept at its
    // position. Until then the stream converts each block, so the mix stays
    // in tune. ok when there is nothing to adopt.
    AudioStatus poll();
    // The mixer's rate (0 when closed).
    [[nodiscard]] std::uint32_t rate() const noexcept;
    // ok while running, closed before open and after shutdown, otherwise
    // the failure that stopped it. Operations on the engine and its voices
    // refuse with this status while it is not ok (closed for a closed
    // voice).
    AudioStatus status() const noexcept;
    // The device stream's facts and counters (empty offline or closed).
    [[nodiscard]] AudioStreamFacts facts() const noexcept;
    [[nodiscard]] AudioStreamCounters counters() const noexcept;
    // Immediately stop output, stop the mixer thread, then release the
    // voices. Held voice handles become closed. No audible drain or auto-reopen.
    void shutdown();
private:
    std::shared_ptr<AudioEngineState> state_{};
};
}
