# GUI.Forms Audio

GUI.Forms Audio gives C++ applications sample-accurate playback,
live synthesis and offline mixing on Windows, macOS and Linux. Link
one library to play a sound, mix up to 64 voices or render the output
directly into memory. You can use it independently of the GUI.Forms
window system.

**You can test the sound your application delivers, down to a single
stereo frame.** The device callback and the offline renderer use the
same mixer. A test can render as fast as the processor allows,
change a voice at an exact frame and examine the samples on either
side of the change. It runs on a build machine without an audio device.

[PlaySuite tested its sound library](https://github.com/malkuth-software/stx/blob/f02cbd9a6ece4de6df60c87805ee0275b237fce9/stx_vorbis/docs/PRODUCTION.md)
through the installed GUI.Forms SDK. All 424 Ogg files decoded.
All 27 music loops had the expected length, with zero measured
sample error at the repeat point in offline playback.

## Precise timing at a predictable cost

GUI.Forms does the expensive work of opening, validating and decoding
a recording once. Every voice that plays it shares the same immutable
samples and keeps its own position and gain. Playing a sound over
itself costs another voice. The recording occupies exactly as much
memory as it did the first time.

At the mixer's native 48 kHz rate, a voice advances in whole frames
and bypasses interpolation. A loop returns directly to its first
frame. A pause preserves the next frame, even if the rest of the mix
plays on for hours. Only voices created with pitch control enabled
run the variable-speed interpolator.

Live sources participate in the same mix. An `AudioGenerator` can
synthesize sound as the device asks for it, however long the program
runs. Pausing its voice suspends generation as well as playback.

## Why GUI.Forms has its own Vorbis decoder

We wrote `stx_vorbis` because we could not establish that the other
decoders we evaluated met GUI.Forms’ requirements for high-integrity
code.

Those requirements apply even when a file is damaged. The decoder
checks the tables a file supplies before using them, accounts for
its working memory and limits the work any one packet can demand.
It reconstructs the waveform with STXlib’s
[shifted Fourier transform](fourier.md), which runs without allocating.

The GUI.Forms loader checks the Ogg page checksums and stream
structure, reserves space for the decoded samples and verifies the
exact frame count before making the clip available. If loading fails
or the application cancels it, the caller receives a status and no
partial clip. Audio already playing can continue uninterrupted.

## High-fidelity sample rate conversion

The project's standalone fractional resampler preserves the top of
the audible band while suppressing the unwanted tones that conversion
can introduce. At 44.1 kHz its measured response stayed within
**0.1 dB through approximately 20.4 kHz**. In the test sweep, input
tones above the destination's frequency limit left an output at
**−126.7 dB or below**.

The converter can follow a drifting audio clock while the stream
plays. Most of the filtering runs at fixed ratios. A six-sample
interpolator then places each output sample at the instant the new
clock requires. Small timing adjustments take effect between blocks
without rebuilding the filters.

Conversion between 44.1 and 48 kHz added **1.3 to 3.5 ms** of filter
delay. On an M4, mono conversion from 48 to 44.1 kHz ran at **785 times
playback speed**. The [measurement details](#resampler-results) cover
the wider range of rates.

The resampler is complete as a separate implementation. The current
GUI.Forms clip API takes stereo audio already prepared at 48 kHz.
Its variable-speed control changes pitch and speed together.

(clip-playback)=
## Using the audio component

Build GUI.Forms with `-DGUI_FORMS_BUILD_AUDIO=ON`. Link the installed
component and include `<gui_forms/audio/audio.hpp>`.

```cmake
find_package(GUIForms CONFIG REQUIRED COMPONENTS Audio)
target_link_libraries(my_app PRIVATE GUIForms::Audio)
```

1. **Prepare a clip.** Call `AudioClip::load_wav` or `load_ogg` on a
   worker. For interleaved left and right samples already in memory,
   use `AudioClip::copy`. Check the returned `AudioStatus` before using
   the clip.
2. **Choose the output.** Call `AudioEngine::open()` for device playback
   or `open(true)` for offline rendering. Offline, pass a span of floats
   to `render()`, two per frame. Changes made between calls take effect
   on the next render.
3. **Create a voice.** Pass the clip and a loop flag to `voice()`,
   or supply a live source to `generator()`. Call `play()` and keep
   the voice alive. Destroying it frees its slot.

| Voice operation | Effect |
|---|---|
| `pause()` | Preserve the playback position. Use `play()` to resume. |
| `stop()` | Rewind a clip to frame zero. A generator pauses. |
| `set_gain()` | Set gain from 0 to 1. Allow headroom for overlapping voices. The final mix is clamped to −1 through 1. |
| `set_rate()` | Set playback speed from 0.25 to 4 times normal. Enable pitch control at voice creation to use linear interpolation. |

### Playback and loading limits

| Resource | Limit |
|---|---|
| WAV | Little-endian RIFF, stereo 48 kHz, 16-bit PCM or 32-bit float |
| Ogg Vorbis | One logical stream, stereo 48 kHz, up to 64 MiB encoded |
| Decoded clips | 600 seconds each. All live sample data together may occupy 512 MiB, including clips retained by the application. |
| Voices | 64 live slots per engine, including paused and stopped voices |

Keep engine and voice operations on one control thread. Finish each
offline render before changing the mix. Both file loaders decode the
entire recording into memory. For cancellable Ogg loading, pass a
`CancellationFlag`. The loader checks it between reads, pages and
decode blocks of up to 4,096 frames, and before publishing the clip.
See {src}`examples/reference/audio_worker.cpp`.

During device playback, `AudioGenerator::render` runs on the audio
callback. Prepare storage in advance, pass controls through atomics
and fill the entire span with finite samples. The callback must never
block, allocate, acquire a lock or throw.

## Changing loops on a musical boundary

The optional `AudioLoopTransport` lets the application choose **what
plays next** and the audio clock determine **when it starts**. A
change can land on a bar boundary even when the UI thread is busy
at that instant.

Enable this development component with
`-DGUI_FORMS_BUILD_AUDIO_LOOP_TRANSPORT=ON`. Submit a clip, its bar
length, a lead time and a fade length. The current clip supplies
the timing grid. The mixer selects the first eligible boundary after
the lead time and starts the new clip at frame zero. The new clip's
bar length governs the next change.

Poll the receipt to distinguish a queued request from one the mixer
has admitted or applied. The incoming clip starts at full gain while
the old clip fades. Polling or submitting another command reclaims
retired clips on the control thread, keeping their destruction off
the device callback. See {src}`include/gui_forms/audio/loop_transport/loop_transport.hpp`.

## Device and decoder configuration

The static library uses GUI.Forms threading and memory services.
The miniaudio backend selects Core Audio on macOS, WASAPI on Windows
and ALSA on Linux.

The installed SDK uses `-DGUI_FORMS_AUDIO_VORBIS_BACKEND=stx`.
To use stb_vorbis 1.22, select `stb`, rebuild and reinstall. Only
the selected decoder is linked. Both expose the same clip API.

The default Vorbis decoder's memory bound is 128 MiB plus the exact
size of the transform plans for the largest legal stream. STXlib
reports the plan sizes on the running machine. The budget includes
those bytes even when the caller supplies a separate codec arena.

See the [Audio API reference](../api/library.audio.rst),
[Consume the SDK](consume-the-sdk.md) and `stx_vorbis/README.md`
in the revision pinned by {src}`stx.lock`.

(resampler-results)=
## Resampler measurements

The standalone converter accepts one or two floating-point channels
and nominal ratios up to 64 to 1 in either direction. The study swept
96 tones across the input band for each of 16 rate pairs. For each
tone the destination could reproduce, the test fitted and removed
the desired sinusoid. The largest remaining absolute sample was the
peak residual. For tones above the output Nyquist limit, the entire
output counted as unwanted sound.

| Measurement | Result |
|---|---|
| Worst peak residual | −109.8 dB at 192 to 44.1 kHz |
| Signal-to-residual ratio at the 1 kHz test point | 132 to 140 dB |
| Total harmonic distortion | −145 to −132 dB |
| Filter delay at 192 to 8 kHz | 27 ms |

Filter delay excludes device buffering and scheduling.
