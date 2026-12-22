/* Kit part: device audio (GF_TABLE_AUDIO, since 1.10) on the null backend,
 * which paces a stream on the clock with no device on every host. The
 * checks, by class: every refusal the table states (null outputs, records
 * below their size, configurations outside each limit, a token never opened
 * or closed, a token of the other kind); the buffer rule of the device list
 * and the backend name; a callback stream's blocks reach process with whole
 * frames and the configured channels, and release runs once at close; a
 * blocking stream moves the frames it says it moved, both ways. A library
 * built without audio has no table, and the part checks only that. */

/* glibc declares usleep only with _DEFAULT_SOURCE under strict C11; macOS
 * and MinGW declare it regardless; the Microsoft target uses Sleep. Must precede every include. */
#define _DEFAULT_SOURCE 1

#include "gf_conformance_internal.h"

#include "gf_conformance_pthread.h"
#include <stdatomic.h>
#include <string.h>
#if defined(_WIN32) && !defined(__MINGW32__)
static void wait_one_millisecond(void) { Sleep(1); }
#else
#include <unistd.h>
static void wait_one_millisecond(void) { usleep(1000); }
#endif

/* The audio table, held by name as the kit's own tables are, so each call
 * reads (*tables).audio.<slot> (abi_audit coverage). The part loads it
 * itself: a library built without audio has none. */
typedef struct gf_kit_audio_tables {
    gf_audio_table audio;
} gf_kit_audio_tables;

/* How long the kit waits for the null backend's blocks, one millisecond at a time. */
enum { poll_limit = 5000 };

/* What a callback stream's callbacks saw. */
typedef struct audio_recorder {
    atomic_uint blocks;
    atomic_uint bad_blocks;
    atomic_uint released;
    uint32_t output_channels;
    uint32_t input_channels;
} audio_recorder;

static gf_audio_block_answer GF_CALL record_block(void* context, const gf_audio_block* block, const float* input,
                                                  float* output) {
    audio_recorder* recorder = (audio_recorder*)context;
    int bad = (*block).struct_size < (uint32_t)sizeof(gf_audio_block) || (*block).frames == 0u ||
              (*block).frames > GF_AUDIO_MAXIMUM_BLOCK_FRAMES;
    bad = bad || ((*recorder).output_channels != 0u) != (output != NULL);
    bad = bad || ((*recorder).input_channels != 0u) != (input != NULL);
    if (!bad && output != NULL) {
        /* The output arrives zeroed. */
        const uint64_t samples = (uint64_t)(*block).frames * (*recorder).output_channels;
        for (uint64_t index = 0u; index < samples; ++index) {
            if (output[index] != 0.0f) {
                bad = 1;
                break;
            }
            output[index] = 0.25f;
        }
    }
    if (bad) {
        (void)atomic_fetch_add(&(*recorder).bad_blocks, 1u);
    }
    (void)atomic_fetch_add(&(*recorder).blocks, 1u);
    return GF_AUDIO_CARRY_ON;
}

static void GF_CALL record_release(void* context) {
    audio_recorder* recorder = (audio_recorder*)context;
    (void)atomic_fetch_add(&(*recorder).released, 1u);
}

static gf_audio_stream_config null_config(uint32_t output_channels, uint32_t input_channels) {
    gf_audio_stream_config config;
    memset(&config, 0, sizeof(config));
    config.struct_size = (uint32_t)sizeof(config);
    config.backend = GF_AUDIO_BACKEND_NULL;
    config.output_channels = output_channels;
    config.input_channels = input_channels;
    return config;
}

/* Every configuration field outside its limit is refused, by both opens. */
static void audio_refusals(gf_kit* kit, const gf_kit_audio_tables* tables) {
    gf_audio_stream stream = 0u;
    gf_audio_stream_config config = null_config(2u, 0u);
    gf_kit_status(kit, (*tables).audio.open_blocking_stream(NULL, &stream), GF_STATUS_INVALID_ARGUMENT,
                  "audio: open refuses a null configuration");
    gf_kit_status(kit, (*tables).audio.open_blocking_stream(&config, NULL), GF_STATUS_INVALID_ARGUMENT,
                  "audio: open refuses a null output");
    config.struct_size = 8u;
    gf_kit_status(kit, (*tables).audio.open_blocking_stream(&config, &stream), GF_STATUS_INVALID_ARGUMENT,
                  "audio: open refuses a configuration below its 1.10 size");
    /* One case per limit: rate below and above, channels past two each way,
     * no channels at all, a block past the maximum, buffering below and
     * above, a backend outside the set, text that is not UTF-8. */
    gf_audio_stream_config cases[10];
    for (size_t index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        cases[index] = null_config(2u, 0u);
    }
    cases[0].rate = GF_AUDIO_MINIMUM_RATE - 1u;
    cases[1].rate = GF_AUDIO_MAXIMUM_RATE + 1u;
    cases[2].output_channels = GF_AUDIO_MAXIMUM_CHANNELS + 1u;
    cases[3].input_channels = GF_AUDIO_MAXIMUM_CHANNELS + 1u;
    cases[4].output_channels = 0u;
    cases[5].block_frames = GF_AUDIO_MAXIMUM_BLOCK_FRAMES + 1u;
    cases[6].buffering_nanoseconds = 1000000;          /* 1 ms */
    cases[7].buffering_nanoseconds = 3000000000;       /* 3 s */
    cases[8].backend = GF_AUDIO_BACKEND_HAIKU + 1u;
    static const char not_utf8[] = {(char)0xc3, (char)0x28};
    cases[9].output_device.data = not_utf8;
    cases[9].output_device.size = sizeof(not_utf8);
    audio_recorder recorder;
    memset(&recorder, 0, sizeof(recorder));
    gf_audio_stream_callbacks callbacks;
    memset(&callbacks, 0, sizeof(callbacks));
    callbacks.struct_size = (uint32_t)sizeof(callbacks);
    callbacks.context = &recorder;
    callbacks.process = &record_block;
    callbacks.release = &record_release;
    for (size_t index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        stream = 0u;
        gf_kit_status(kit, (*tables).audio.open_blocking_stream(&cases[index], &stream), GF_STATUS_INVALID_ARGUMENT,
                      "audio: a blocking open refuses a configuration outside a limit");
        gf_kit_check(kit, stream == 0u, "audio: a refused open gives no token");
        gf_kit_status(kit, (*tables).audio.open_stream(&cases[index], &callbacks, &stream), GF_STATUS_INVALID_ARGUMENT,
                      "audio: a callback open refuses a configuration outside a limit");
    }
    /* Every refused callback open released its context, once each. */
    gf_kit_check(kit, atomic_load(&recorder.released) == (unsigned)(sizeof(cases) / sizeof(cases[0])),
                 "audio: a refused callback open releases its context");
    gf_kit_check(kit, atomic_load(&recorder.blocks) == 0u, "audio: a refused open runs no block");
    callbacks.process = NULL;
    config = null_config(2u, 0u);
    gf_kit_status(kit, (*tables).audio.open_stream(&config, &callbacks, &stream), GF_STATUS_INVALID_ARGUMENT,
                  "audio: a callback open refuses callbacks without process");
    /* Tokens never opened. */
    gf_audio_stream_state state = 0u;
    gf_kit_status(kit, (*tables).audio.start(0u), GF_STATUS_STALE_HANDLE, "audio: start refuses token zero");
    gf_kit_status(kit, (*tables).audio.close(0xffffffffu), GF_STATUS_STALE_HANDLE, "audio: close refuses a token never opened");
    gf_kit_status(kit, (*tables).audio.state(0xffffffffu, &state), GF_STATUS_STALE_HANDLE,
                  "audio: state refuses a token never opened");
}

/* The device list and the backend name keep the buffer rule. */
static void audio_devices(gf_kit* kit, const gf_kit_audio_tables* tables) {
    uint32_t built = 0u;
    gf_kit_status(kit, (*tables).audio.backend_built(GF_AUDIO_BACKEND_NULL, &built), GF_STATUS_OK, "audio: backend_built");
    gf_kit_check(kit, built == 1u, "audio: the null backend is built everywhere");
    gf_kit_status(kit, (*tables).audio.backend_built(GF_AUDIO_BACKEND_NULL, NULL), GF_STATUS_INVALID_ARGUMENT,
                  "audio: backend_built refuses a null output");
    char name[16];
    uint64_t required = 0u;
    gf_kit_status(kit, (*tables).audio.backend_name(GF_AUDIO_BACKEND_NULL, name, 1u, &required), GF_STATUS_BUFFER_TOO_SMALL,
                  "audio: backend_name keeps the buffer rule");
    gf_kit_check(kit, required == 4u, "audio: backend_name gives the size it needs");
    gf_kit_status(kit, (*tables).audio.backend_name(GF_AUDIO_BACKEND_NULL, name, sizeof(name), &required), GF_STATUS_OK,
                  "audio: backend_name");
    gf_kit_check(kit, required == 4u && memcmp(name, "null", 4u) == 0, "audio: the null backend is named null");
    uint64_t count = 0u;
    uint64_t text = 0u;
    uint32_t truncated = 1u;
    gf_kit_status(kit, (*tables).audio.list_devices(GF_AUDIO_BACKEND_NULL, NULL, 0u, &count, NULL, 0u, &text, &truncated),
                  GF_STATUS_BUFFER_TOO_SMALL, "audio: list_devices keeps the buffer rule");
    gf_kit_check(kit, count >= 2u && text != 0u && truncated == 0u,
                 "audio: the null backend lists a playback and a capture device");
    gf_audio_device devices[8];
    char buffer[2048];
    memset(devices, 0, sizeof(devices));
    for (size_t index = 0u; index < sizeof(devices) / sizeof(devices[0]); ++index) {
        devices[index].struct_size = (uint32_t)sizeof(gf_audio_device);
    }
    if (count <= sizeof(devices) / sizeof(devices[0]) && text <= sizeof(buffer)) {
        gf_kit_status(kit,
                      (*tables).audio.list_devices(GF_AUDIO_BACKEND_NULL, devices, sizeof(devices) / sizeof(devices[0]), &count,
                                            buffer, sizeof(buffer), &text, &truncated),
                      GF_STATUS_OK, "audio: list_devices");
        int playback = 0;
        int capture = 0;
        for (uint64_t index = 0u; index < count; ++index) {
            const gf_audio_device* device = &devices[index];
            gf_kit_check(kit, (*device).id.size != 0u && (*device).id.data >= buffer &&
                                  (*device).id.data + (*device).id.size <= buffer + text,
                         "audio: a device's id points into the caller's text buffer");
            gf_kit_check(kit, (*device).channels >= 1u && (*device).channels <= GF_AUDIO_MAXIMUM_CHANNELS,
                         "audio: a device has one or two channels");
            playback = playback || (*device).direction == GF_AUDIO_DIRECTION_PLAYBACK;
            capture = capture || (*device).direction == GF_AUDIO_DIRECTION_CAPTURE;
        }
        gf_kit_check(kit, playback && capture, "audio: the list has both directions");
    }
}

/* A callback stream: blocks arrive whole and shaped, the stream answers
 * its state, a blocking-only slot refuses it, release runs once at close. */
static void audio_callback_stream(gf_kit* kit, const gf_kit_audio_tables* tables) {
    audio_recorder recorder;
    memset(&recorder, 0, sizeof(recorder));
    recorder.output_channels = 2u;
    recorder.input_channels = 1u;
    gf_audio_stream_callbacks callbacks;
    memset(&callbacks, 0, sizeof(callbacks));
    callbacks.struct_size = (uint32_t)sizeof(callbacks);
    callbacks.context = &recorder;
    callbacks.process = &record_block;
    callbacks.release = &record_release;
    gf_audio_stream_config config = null_config(2u, 1u);
    gf_audio_stream stream = 0u;
    gf_kit_status(kit, (*tables).audio.open_stream(&config, &callbacks, &stream), GF_STATUS_OK, "audio: open a duplex stream");
    if (stream == 0u) {
        return;
    }
    gf_audio_stream_state state = GF_AUDIO_STREAM_FAILED;
    gf_kit_status(kit, (*tables).audio.state(stream, &state), GF_STATUS_OK, "audio: state");
    gf_kit_check(kit, state == GF_AUDIO_STREAM_STOPPED, "audio: an opened stream is stopped");
    gf_kit_status(kit, (*tables).audio.start(stream), GF_STATUS_OK, "audio: start");
    for (int attempt = 0; attempt < poll_limit && atomic_load(&recorder.blocks) < 4u; ++attempt) {
        wait_one_millisecond();
    }
    gf_kit_check(kit, atomic_load(&recorder.blocks) >= 4u, "audio: a started stream calls process");
    gf_kit_check(kit, atomic_load(&recorder.bad_blocks) == 0u, "audio: every block is whole, shaped and zeroed");
    gf_audio_stream_facts facts;
    memset(&facts, 0, sizeof(facts));
    facts.struct_size = (uint32_t)sizeof(facts);
    gf_kit_status(kit, (*tables).audio.facts(stream, &facts), GF_STATUS_OK, "audio: facts");
    gf_kit_check(kit, facts.backend == GF_AUDIO_BACKEND_NULL, "audio: the facts name the null backend");
    facts.struct_size = 4u;
    gf_kit_status(kit, (*tables).audio.facts(stream, &facts), GF_STATUS_INVALID_ARGUMENT,
                  "audio: facts refuses a record below its size");
    uint64_t frames = 0u;
    gf_kit_status(kit, (*tables).audio.write(stream, NULL, 0u, 0, &frames), GF_STATUS_WRONG_HANDLE_KIND,
                  "audio: write refuses a callback stream");
    gf_kit_status(kit, (*tables).audio.abort(stream), GF_STATUS_OK, "audio: abort");
    const unsigned after_abort = atomic_load(&recorder.blocks);
    for (int attempt = 0; attempt < 20; ++attempt) {
        wait_one_millisecond();
    }
    gf_kit_check(kit, atomic_load(&recorder.blocks) == after_abort, "audio: no block runs after abort returns");
    gf_kit_status(kit, (*tables).audio.close(stream), GF_STATUS_OK, "audio: close");
    gf_kit_check(kit, atomic_load(&recorder.released) == 1u, "audio: close releases the context once");
    gf_kit_status(kit, (*tables).audio.start(stream), GF_STATUS_STALE_HANDLE, "audio: a closed token is stale");
    gf_kit_status(kit, (*tables).audio.close(stream), GF_STATUS_STALE_HANDLE, "audio: a closed token closes once");
}

/* A blocking stream moves the frames it reports, and refuses the callback
 * stream's slot. */
static void audio_blocking_stream(gf_kit* kit, const gf_kit_audio_tables* tables) {
    gf_audio_stream_config config = null_config(2u, 2u);
    gf_audio_stream stream = 0u;
    gf_kit_status(kit, (*tables).audio.open_blocking_stream(&config, &stream), GF_STATUS_OK, "audio: open a blocking stream");
    if (stream == 0u) {
        return;
    }
    uint64_t writable = 0u;
    gf_kit_status(kit, (*tables).audio.writable_frames(stream, &writable), GF_STATUS_OK, "audio: writable_frames");
    gf_kit_check(kit, writable > 0u, "audio: a stopped blocking stream has room to write");
    uint64_t readable = 0u;
    gf_kit_status(kit, (*tables).audio.readable_frames(stream, &readable), GF_STATUS_OK, "audio: readable_frames");
    gf_kit_status(kit, (*tables).audio.readable_frames(stream, NULL), GF_STATUS_INVALID_ARGUMENT,
                  "audio: readable_frames refuses a null count");
    gf_kit_status(kit, (*tables).audio.abort(stream), GF_STATUS_WRONG_HANDLE_KIND, "audio: abort refuses a blocking stream");
    gf_kit_status(kit, (*tables).audio.start(stream), GF_STATUS_OK, "audio: start the blocking stream");
    float block[2 * 480];
    memset(block, 0, sizeof(block));
    uint64_t moved = 0u;
    gf_kit_status(kit, (*tables).audio.write(stream, block, 480u, 2000000000, &moved), GF_STATUS_OK, "audio: write");
    gf_kit_check(kit, moved == 480u, "audio: write queues every frame it was given");
    gf_kit_status(kit, (*tables).audio.read(stream, block, 480u, 2000000000, &moved), GF_STATUS_OK, "audio: read");
    gf_kit_check(kit, moved == 480u, "audio: read fills every frame it was given");
    gf_kit_status(kit, (*tables).audio.write(stream, NULL, 1u, 0, &moved), GF_STATUS_INVALID_ARGUMENT,
                  "audio: write refuses null frames");
    gf_audio_stream_counters counters;
    memset(&counters, 0, sizeof(counters));
    counters.struct_size = (uint32_t)sizeof(counters);
    gf_kit_status(kit, (*tables).audio.counters(stream, &counters), GF_STATUS_OK, "audio: counters");
    /* A block is counted once its process returns, after it wakes the reader. */
    for (int attempt = 0; attempt < poll_limit && counters.blocks == 0u; ++attempt) {
        wait_one_millisecond();
        (void)(*tables).audio.counters(stream, &counters);
    }
    gf_kit_check(kit, counters.blocks > 0u, "audio: a running stream counts its blocks");
    gf_kit_status(kit, (*tables).audio.stop(stream), GF_STATUS_OK, "audio: stop");
    gf_kit_status(kit, (*tables).audio.close(stream), GF_STATUS_OK, "audio: close the blocking stream");
    gf_kit_status(kit, (*tables).audio.writable_frames(stream, &writable), GF_STATUS_STALE_HANDLE,
                  "audio: a closed blocking token is stale");
    gf_kit_status(kit, (*tables).audio.readable_frames(stream, &readable), GF_STATUS_STALE_HANDLE,
                  "audio: readable_frames on a closed token is stale");
}

void gf_kit_audio(gf_kit* kit) {
    gf_kit_audio_tables tables;
    memset(&tables, 0, sizeof(tables));
    const gf_status loaded =
        gf_abi_get_table(GF_TABLE_AUDIO, GF_ABI_MAJOR, GF_ABI_MINOR, &tables.audio, sizeof(tables.audio));
    if (loaded == GF_STATUS_NOT_FOUND) {
        /* A library built without GUIForms::Audio. */
        gf_kit_check(kit, 1, "audio: the table is absent from a library without audio");
        return;
    }
    gf_kit_status(kit, loaded, GF_STATUS_OK, "load the audio table");
    if (loaded != GF_STATUS_OK) {
        return;
    }
    audio_refusals(kit, &tables);
    audio_devices(kit, &tables);
    audio_callback_stream(kit, &tables);
    audio_blocking_stream(kit, &tables);
}
