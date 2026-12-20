# GUI.Forms Audio

GUI.Forms Audio (`GUIForms::Audio`) is device audio for C++ and C
programs: playback, capture and full duplex on every GUI.Forms host, a
blocking stream for programs that push and pull samples, and a mixer of
clips and live generators. It needs no window, no `Application` and no
UI thread, so a headless service, a test or a command-line tool links it
as is. Its public header uses std types only.

Underneath it is STXlib's `stxlib::audio`, which talks to each host's
audio system directly: WASAPI in shared mode on Windows, CoreAudio's
AUHAL on macOS, PulseAudio's native protocol (which PipeWire serves) on
Linux with the kernel's ALSA interface as the fallback, OSS on FreeBSD,
and an AudioWorklet under Emscripten. No libpulse, libasound or other
audio library is loaded. A null backend paces a stream on the clock with
no device, on every host, for tests and headless rendering.

Programs moving from PortAudio: [Migrating from PortAudio](audio-portaudio.md)
maps each `Pa_*` call to this API and to the C ABI.

## Three layers

| Layer | Type | For |
|---|---|---|
| (a) device stream | `AudioStream` with an `AudioStreamHandler` | a program that renders or analyses each block itself, playback, capture or duplex |
| (b) blocking stream | `AudioBlockingStream` | a program with its own loop that writes and reads frames, as with `Pa_WriteStream` and `Pa_ReadStream` |
| (c) mixer | `AudioEngine`, `AudioVoice`, `AudioClip`, `AudioGenerator` | a game, a player or a UI that plays sounds and music |

Each layer is built on the one before it. The mixer writes its mix to a
blocking stream from its own thread.

The program always works in interleaved 32-bit float at its own rate,
with one or two channels. The device may run s16, s24, s32 or f32, at
44.1 to 192 kHz. The conversion of format, channel count and rate is the
library's. `AudioStreamFacts` reports what the device granted.

## Latency is a control

Every stream is shared mode, with one consistent shared latency on every
host. There is no exclusive mode. `AudioStreamConfig::buffering` is the
inventory a stream may hold to keep its rate while the machine is busy:
100 ms by default, from 5 ms to 2 s. The facts report the latency the
device and the library's own buffering add, each way.

The mixer keeps less than its ceiling queued. It starts at about 10 ms,
doubles its inventory when the device runs dry and halves it after ten
seconds without a dry spell. A busy machine buys steadiness with
latency, and a calm one gets the latency back.

## Devices

```cpp
gui_forms::AudioDeviceList list = gui_forms::list_audio_devices();
for (const gui_forms::AudioDevice& device : list.devices) {
    // device.id: stable, for settings files. device.name: for people.
}
```

`AudioDevice::id` stays the same while the device exists: the Pulse
sink or source name, ALSA `hw:<card>,<device>`, the WASAPI endpoint id,
the CoreAudio device UID or the OSS device path. Store the id, not the
name or a list position. An empty device in a configuration means the
default device; the stream then follows the default when it changes, and
its handler gets `AudioNoticeKind::device_changed`. A hot-plugged device
shows in the next list.

## A device stream

```cpp
struct Tone final : gui_forms::AudioStreamHandler {
    double phase{0};
    gui_forms::AudioBlockAnswer process(const gui_forms::AudioBlock& block,
                                        std::span<const float> input,
                                        std::span<float> output) noexcept override {
        for (std::uint32_t frame = 0; frame < block.frames; ++frame) {
            const float sample = static_cast<float>(0.2 * std::sin(phase));
            output[frame * 2] = sample;
            output[frame * 2 + 1] = sample;
            phase += 2 * 3.141592653589793 * 440.0 / 48000.0;
        }
        return gui_forms::AudioBlockAnswer::carry_on;
    }
};

Tone tone;
gui_forms::AudioStream stream;
gui_forms::AudioStreamConfig config{};          // 48 kHz, stereo out, no input
if (stream.open(config, tone) == gui_forms::AudioStatus::ok) {
    static_cast<void>(stream.start());
}
```

`process` runs on the stream's audio thread, raised to the host's audio
priority, and `changed` runs there between blocks. Neither may block,
allocate, take a lock another thread holds for long, or throw. Set
`input_channels` for capture or duplex: `input` then holds the block's
captured frames, and `AudioBlock::input_time` says when they were
captured. Return `drain` to play what is queued and stop, or `abort` to
stop at once. `AudioBlock` carries the underflow and overflow flags raised
after the previous block, and `AudioStream::counters()` totals them.

A stream whose device or sound server goes away moves to `lost`, and its
handler is told with `device_lost` or `server_lost`. It is not reopened
for you: close it, list the devices and open again.

## A blocking stream

```cpp
gui_forms::AudioBlockingStream stream;
gui_forms::AudioStreamConfig config{};
config.input_channels = 2;                       // duplex
if (stream.open(config) == gui_forms::AudioStatus::ok && stream.start() == gui_forms::AudioStatus::ok) {
    std::array<float, 2 * 480> block{};
    const gui_forms::AudioTransfer read = stream.read(block, std::chrono::milliseconds(50));
    const gui_forms::AudioTransfer written = stream.write(block, std::chrono::milliseconds(50));
}
```

`write` waits while the ring is full and `read` while it is empty, up to
the timeout, and both return the whole frames they moved.
`writable_frames` and `readable_frames` say what moves without waiting.
One thread writes and one reads.

## The mixer

1. **Prepare a clip.** `AudioClip::load_wav` and `load_ogg` decode a
   whole file on a worker, and `AudioClip::copy` takes samples already in
   memory. A clip is stereo at 44.1 to 192 kHz. Check the returned
   `AudioStatus` before using the clip.
2. **Open the engine.** `AudioEngine::open()` opens the default device;
   `open(true)` opens offline, where `render()` produces the mix into a
   span of floats, two per frame. `AudioEngineOptions` chooses a fixed
   rate, a backend, a device and the buffering ceiling.
3. **Create a voice.** Pass the clip and a loop flag to `voice()`, or a
   live source to `generator()`. Call `play()` and keep the voice alive.
   Destroying it frees its slot.

| Voice operation | Effect |
|---|---|
| `pause()` | Keep the playback position; `play()` resumes. |
| `stop()` | Pause and rewind a clip to its start. A generator pauses. |
| `seek()` | Move a clip to any position: modulo its length when it loops, to its end when it does not. |
| `set_gain()` | Gain from 0 to 1. Leave headroom for overlapping voices; the mix is clamped to −1 through 1. |
| `set_rate()` | Speed and pitch together, 0.25 to 4 times, on a voice created with pitch control. |

Each call records the program's intent and returns. The mixer adopts it
at the start of its next block and keeps it to the block's end, so a
block never sees half a change and the control thread never waits for
the audio thread. `playing()` and `position()` report what the mixer
last played.

**One rate, converted once.** On a device the mixer runs at the device's
own rate, so the mix reaches the device unconverted. A clip at another
rate is converted when it first meets the engine, through `prepare()` or
its first voice, by STXlib's resampler (within 0.1 dB to about 20 kHz
at 44.1 kHz, with alias products below −120 dB), and the copy is kept
while the clip lives. When the device moves to one at another rate, the
stream converts each block until the program's next `AudioEngine::poll()`,
which converts the clips again and reopens at the new rate with every
voice at its position. Nothing is converted per block in the steady
state.

A fixed-rate voice advances whole frames and bypasses interpolation, so
a loop returns to its exact first frame and a pause keeps the exact next
frame. A pitch-enabled voice reads between frames by linear
interpolation.

**Generators.** An `AudioGenerator` synthesizes as the mixer asks. Its
`render` runs on the engine's mixer thread, or inside offline `render`,
and must fill the whole span without blocking, allocating, locking or
throwing; pass it its controls through atomics. `prepare(rate)` tells it
the rate before its first block and when the rate changes. A paused
generator voice is not pulled.

**Offline.** An offline engine runs at 48 kHz, or at the rate its
options name. A test renders as fast as the processor allows, changes a
voice between two renders and checks the samples on either side. It
needs no audio device.

Keep engine and voice calls on one control thread, and finish each
offline render before changing the mix. For cancellable Ogg loading,
pass a `CancellationFlag`: the loader checks it between reads, pages and
decode blocks of up to 4,096 frames, and before publishing the clip. See
{src}`examples/reference/audio_worker.cpp`.

### Limits

| Resource | Limit |
|---|---|
| WAV | Little-endian RIFF, stereo, 44.1 to 192 kHz, 16-bit PCM or 32-bit float |
| Ogg Vorbis | One logical stream, stereo, 44.1 to 192 kHz, up to 64 MiB encoded |
| Decoded clips | 600 seconds each. All live sample data, the mixer's converted copies included, may occupy 512 MiB, counting clips the program retains. |
| Voices | 64 live slots per engine, paused and stopped voices included |
| Streams | 1 or 2 channels each way, 44.1 to 192 kHz, blocks up to 8,192 frames |

## Changing loops on a musical boundary

The optional `AudioLoopTransport` lets the program choose **what plays
next** and the audio clock decide **when it starts**. A change lands on
a bar boundary even when the UI thread is busy at that instant.

The component is off by default; build it with
`-DGUI_FORMS_BUILD_AUDIO_LOOP_TRANSPORT=ON` and link
`GUIForms::AudioLoopTransport`. Submit a clip, its bar
length, a lead time and a fade length, counted in the clip's own frames.
The current clip supplies the timing grid. The mixer picks the first
eligible boundary after the lead time and starts the new clip at its
first frame. Receipts count the engine's frames. While a transport is
open the engine keeps its rate: `poll()` defers a device rate change
until the transport closes. See
{src}`include/gui_forms/audio/loop_transport/loop_transport.hpp`.

## The Vorbis decoder

`stx_vorbis` is GUI.Forms' own decoder, written to GUI.Forms'
integrity rules. It checks the tables a file supplies before using
them, accounts for its working memory, bounds the work any one packet
can demand, and reconstructs the waveform with STXlib's
[shifted Fourier transform](fourier.md), which does not allocate. The
loader checks the Ogg page checksums and stream structure, reserves the
decoded samples' space and verifies the exact frame count before it
publishes the clip. A failed or cancelled load returns a status and no
partial clip, and audio already playing continues.

Its memory bound is 128 MiB plus the exact size of the transform plans
for the largest legal stream; STXlib reports the plan sizes on the
running machine.

## Building and linking

Build GUI.Forms with `-DGUI_FORMS_BUILD_AUDIO=ON`. `stxlib::audio` and
`stx_vorbis` come from the stx package `stx.lock` pins; nothing else is
fetched. Link the installed component and include
`<gui_forms/audio/audio.hpp>`.

```cmake
find_package(GUIForms CONFIG REQUIRED COMPONENTS Audio)
target_link_libraries(my_app PRIVATE GUIForms::Audio)
```

C programs and other languages use the C ABI's `GF_TABLE_AUDIO` table
(`include/gui_forms/c/gf_abi.h`): the device list, callback and blocking
streams. See the [Audio API reference](../api/library.audio.rst) and
[Consume the SDK](consume-the-sdk.md).

(resampler-results)=
## Resampler measurements

The converter accepts one or two floating-point channels and nominal
ratios up to 64 to 1 either way. The measurement swept 96 tones across the
input band for each of 16 rate pairs. For each tone the destination
could reproduce, the test fitted and removed the desired sinusoid; the
largest remaining absolute sample was the peak residual. For tones
above the output Nyquist limit, the whole output counted as unwanted.

| Measurement | Result |
|---|---|
| Passband at 44.1 kHz | within 0.1 dB through about 20.4 kHz |
| Alias products | −126.7 dB or below |
| Worst peak residual | −109.8 dB at 192 to 44.1 kHz |
| Signal-to-residual ratio at the 1 kHz test point | 132 to 140 dB |
| Total harmonic distortion | −145 to −132 dB |
| Filter delay, 44.1 and 48 kHz either way | 1.3 to 3.5 ms |
| Filter delay at 192 to 8 kHz | 27 ms |
| Speed, mono 48 to 44.1 kHz on an M4 | 785 times playback |

Filter delay excludes device buffering and scheduling.
