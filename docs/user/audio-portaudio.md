# Migrating from PortAudio

GUIForms::Audio covers what a PortAudio program uses, with fewer calls. There
is no `Pa_*` shim: each call maps to a GUI.Forms one, or to nothing. C++
programs use `gui_forms/audio/audio.hpp`; C and C# programs use
`GF_TABLE_AUDIO` in `gui_forms/c/gf_abi.h` (ABI 1.10). See
[Audio](audio.md) for the API itself.

## What differs

- **No library state.** There is no initialise or terminate call. The first
  open or device list starts what it needs; nothing is left to tear down.
- **No host-API layer.** Each platform has one backend per kind of system
  (`AudioBackend`: WASAPI, Core Audio, PipeWire, PulseAudio, ALSA, sndio,
  Web Audio, null). `automatic` picks the platform's first that opens. A
  PortAudio program that chose MME, DirectSound or WASAPI gets WASAPI shared
  mode on Windows.
- **Devices by id, not index.** `AudioDevice::id` is stable across runs and
  device changes; store it, not a list position. An empty device string
  follows the system default, and the stream follows it when the default
  changes.
- **One sample format at the edge.** Streams always carry interleaved
  `float` in [-1, 1]. The backend converts to the device's s16, s24, s32 or
  f32. Output is clipped and never dithered.
- **Limits.** 44.1 kHz to 192 kHz, one or two channels each way, blocks up
  to 8192 frames, buffering 5 ms to 2 s. PortAudio's `paInt8`, `paUInt8`,
  non-interleaved buffers and more than two channels are out of scope.
- **Failures are values.** Every call returns an `AudioStatus` (C:
  `gf_status`); `failure_message()` (C: the runtime table's `error_detail`) names the
  cause. Nothing throws.

## Call by call

| PortAudio | GUI.Forms C++ | C ABI (`gf_audio_table`) |
|---|---|---|
| `Pa_Initialize`, `Pa_Terminate` | none | none |
| `Pa_GetVersion`, `Pa_GetVersionInfo` | GUI.Forms' own version | the runtime table's `version` |
| `Pa_GetHostApiCount`, `Pa_GetHostApiInfo`, `Pa_GetDefaultHostApi`, `Pa_HostApiTypeIdToHostApiIndex` | `AudioBackend`, `audio_backend_built`, `audio_backend_name` | `backend_built`, `backend_name` |
| `Pa_GetDeviceCount`, `Pa_GetDeviceInfo` | `list_audio_devices(backend)` | `list_devices` |
| `Pa_GetDefaultOutputDevice`, `Pa_GetDefaultInputDevice` | `AudioDevice::is_default`, or an empty device string | `gf_audio_device.is_default`, or an empty `gf_utf8_view` |
| `PaDeviceInfo::defaultLow/HighOutputLatency` | `AudioStreamFacts::output_latency` after open | `facts` |
| `Pa_IsFormatSupported` | every float stream within the limits opens; a refused open says why | as C++ |
| `Pa_OpenStream`, `Pa_OpenDefaultStream` (with a callback) | `AudioStream::open(config, handler)` | `open_stream(config, callbacks, &stream)` |
| `Pa_OpenStream` (no callback) | `AudioBlockingStream::open(config)` | `open_blocking_stream` |
| `PaStreamParameters::suggestedLatency` | `AudioStreamConfig::buffering` | `buffering_nanoseconds` |
| `framesPerBuffer` | `AudioStreamConfig::block_frames` (0: the device's) | `block_frames` |
| `PaStreamCallback` | `AudioStreamHandler::process` | `gf_audio_stream_callbacks.process` |
| `paContinue`, `paComplete`, `paAbort` | `AudioBlockAnswer::carry_on`, `drain`, `abort` | `GF_AUDIO_CARRY_ON`, `GF_AUDIO_DRAIN`, `GF_AUDIO_ABORT` |
| `PaStreamCallbackTimeInfo` | `AudioBlock::now`, `output_time`, `input_time` | `gf_audio_block` times |
| `paOutputUnderflow`, `paInputOverflow`, `paInputUnderflow` | `AudioBlock` flags, `AudioStreamCounters` | `gf_audio_block` flags, `counters` |
| `Pa_SetStreamFinishedCallback` | `AudioStreamHandler::changed` (state notices) | `changed` |
| `Pa_StartStream`, `Pa_StopStream`, `Pa_AbortStream` | `start`, `stop`, `abort` | `start`, `stop`, `abort` |
| `Pa_CloseStream` | `close`, or the destructor | `close` (then `release` runs) |
| `Pa_IsStreamActive`, `Pa_IsStreamStopped` | `state()` | `state` |
| `Pa_GetStreamInfo` | `facts()` | `facts` |
| `Pa_GetStreamTime` | `AudioBlock::now`, or `std::chrono::steady_clock` | `gf_audio_block.now_nanoseconds` |
| `Pa_GetStreamCpuLoad` | none; time the callback yourself | none |
| `Pa_WriteStream`, `Pa_ReadStream` | `AudioBlockingStream::write`, `read` with a timeout | `write`, `read` |
| `Pa_GetStreamWriteAvailable`, `Pa_GetStreamReadAvailable` | `writable_frames`, `readable_frames` | `writable_frames`, `readable_frames` |
| `Pa_GetErrorText`, `Pa_GetLastHostErrorInfo` | `failure_message()` | the runtime table's `error_detail` |
| `Pa_GetSampleSize` | always `sizeof(float)` | as C++ |
| `Pa_Sleep` | `std::this_thread::sleep_for` | the platform's sleep |
| `paClipOff`, `paDitherOff`, `paNeverDropInput` | none: output is clipped, never dithered, input is never dropped silently (counted instead) | as C++ |
| `PaWasapi_*`, `PaMacCore_*`, `PaAlsa_*`, `PaJack_*` | none; one behaviour on every platform | none |
| `Pa_UpdateAvailableDeviceList` | none; each `list_audio_devices` is a fresh snapshot | as C++ |

## A blocking program, before and after

```cpp
// PortAudio
Pa_Initialize();
PaStream* stream = nullptr;
Pa_OpenDefaultStream(&stream, 0, 2, paFloat32, 48000, 256, nullptr, nullptr);
Pa_StartStream(stream);
Pa_WriteStream(stream, samples, frames);
Pa_StopStream(stream);
Pa_CloseStream(stream);
Pa_Terminate();
```

```cpp
// GUIForms::Audio
gui_forms::AudioBlockingStream stream;
gui_forms::AudioStreamConfig config;  // 48 kHz stereo output, the default device
if (stream.open(config) == gui_forms::AudioStatus::ok && stream.start() == gui_forms::AudioStatus::ok) {
    const gui_forms::AudioTransfer sent = stream.write(samples, std::chrono::seconds(1));
}
// The destructor stops and closes the stream.
```

## A callback program

A PortAudio callback becomes an `AudioStreamHandler`. `process` gets the
block's facts and spans already sized to whole frames; the output arrives
zeroed. The same rules hold as in PortAudio: no blocking, locking,
allocation or throwing inside it.

```cpp
class Tone final : public gui_forms::AudioStreamHandler {
public:
    gui_forms::AudioBlockAnswer process(const gui_forms::AudioBlock&, std::span<const float>,
                                        std::span<float> output) noexcept override {
        for (std::size_t index = 0; index < output.size(); index += 2) {
            const float sample = 0.2f * std::sin(phase_);
            output[index] = sample;
            output[index + 1] = sample;
            phase_ += 2.0f * 3.14159265f * 440.0f / 48000.0f;
            if (phase_ > 2.0f * 3.14159265f) { phase_ -= 2.0f * 3.14159265f; }
        }
        return gui_forms::AudioBlockAnswer::carry_on;
    }

private:
    float phase_{0.0f};
};
```

The handler must outlive the stream; `open` refuses a temporary.
