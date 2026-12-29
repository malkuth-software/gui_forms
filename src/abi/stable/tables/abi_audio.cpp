// GF_TABLE_AUDIO (since 1.10): device audio over the C++ GUIForms::Audio
// (gui_forms/audio/audio.hpp). See gf_abi.h.
//
// A stream is a token, not a registry object: the registry is the UI
// thread's, and audio runs on any thread with no UI loop. The tokens live in
// one process-wide table under a mutex, count from one and are never reused,
// so a closed token stays stale. A call takes its stream's shared entry
// under the mutex and works on it after the mutex is released, so a blocking
// write on one stream never holds another stream's call. A callback stream's
// entry holds the C callbacks behind an AudioStreamHandler; the stream is
// declared after them and closes first, so release runs after the last
// process call.
//
// A callback that fails (dispatch.callback_failed) ends its stream: process
// answers silence and abort from then on, and the next call about the stream
// returns the failure. The place it waits in (StreamHome) is made as the
// stream opens, so the device's thread takes no lock and allocates nothing
// of the library's.

#include "abi_records.hpp"
#include "abi_tables.hpp"

#include "../ic/abi_audio_ic_checks.hpp"

#include "../failure/abi_failure.hpp"
#include "../registry/abi_registry.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/audio/audio.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <stxlib/threads.hpp>
#include <type_traits>
#include <utility>
#include <vector>

namespace gui_forms::abi1 {
namespace {

constexpr SlotIdentity backend_built_slot{GF_TABLE_AUDIO, 0U};
constexpr SlotIdentity backend_name_slot{GF_TABLE_AUDIO, 1U};
constexpr SlotIdentity list_devices_slot{GF_TABLE_AUDIO, 2U};
constexpr SlotIdentity open_stream_slot{GF_TABLE_AUDIO, 3U};
constexpr SlotIdentity open_blocking_stream_slot{GF_TABLE_AUDIO, 4U};
constexpr SlotIdentity start_slot{GF_TABLE_AUDIO, 5U};
constexpr SlotIdentity stop_slot{GF_TABLE_AUDIO, 6U};
constexpr SlotIdentity abort_slot{GF_TABLE_AUDIO, 7U};
constexpr SlotIdentity close_slot{GF_TABLE_AUDIO, 8U};
constexpr SlotIdentity state_slot{GF_TABLE_AUDIO, 9U};
constexpr SlotIdentity facts_slot{GF_TABLE_AUDIO, 10U};
constexpr SlotIdentity counters_slot{GF_TABLE_AUDIO, 11U};
constexpr SlotIdentity write_slot{GF_TABLE_AUDIO, 12U};
constexpr SlotIdentity read_slot{GF_TABLE_AUDIO, 13U};
constexpr SlotIdentity writable_frames_slot{GF_TABLE_AUDIO, 14U};
constexpr SlotIdentity readable_frames_slot{GF_TABLE_AUDIO, 15U};

// The 1.10 sizes of the records a caller passes in.
constexpr std::uint32_t config_size_1_10 = static_cast<std::uint32_t>(sizeof(gf_audio_stream_config));
constexpr std::uint32_t callbacks_size_1_10 = static_cast<std::uint32_t>(sizeof(gf_audio_stream_callbacks));

static_assert(GF_AUDIO_MINIMUM_RATE == audio_minimum_rate);
static_assert(GF_AUDIO_MAXIMUM_RATE == audio_maximum_rate);
static_assert(GF_AUDIO_MAXIMUM_CHANNELS == audio_maximum_channels);
static_assert(GF_AUDIO_MAXIMUM_BLOCK_FRAMES == audio_maximum_block_frames);
static_assert(GF_AUDIO_BACKEND_HAIKU == static_cast<std::uint32_t>(AudioBackend::haiku));
static_assert(GF_AUDIO_FORMAT_F32 == static_cast<std::uint32_t>(AudioSampleFormat::f32));
static_assert(GF_AUDIO_STREAM_FAILED == static_cast<std::uint32_t>(AudioStreamState::failed));
static_assert(GF_AUDIO_NOTICE_SERVER_LOST == static_cast<std::uint32_t>(AudioNoticeKind::server_lost));
static_assert(GF_AUDIO_ABORT == static_cast<std::uint32_t>(AudioBlockAnswer::abort));

// The program's C callbacks as a GUIForms::Audio handler. release runs once,
// when the handler goes.
class CallbackHandler final : public AudioStreamHandler, public LibraryAllocated {
public:
    // `place` outlives the handler (StreamEntry closes it).
    CallbackHandler(const gf_audio_stream_callbacks& callbacks, StreamHome& place) noexcept
        : callbacks_(callbacks), place_(place) {}
    CallbackHandler(const CallbackHandler&) = delete;
    CallbackHandler& operator=(const CallbackHandler&) = delete;
    CallbackHandler(CallbackHandler&&) = delete;
    CallbackHandler& operator=(CallbackHandler&&) = delete;
    ~CallbackHandler() { release_client("audio stream", callbacks_.release, callbacks_.context); }
    // The call that made the handler failed: the library has not taken the
    // callbacks (gf_abi.h, "Callbacks"), so release never runs.
    void give_back() noexcept { callbacks_.release = nullptr; }

    AudioBlockAnswer process(const AudioBlock& block, std::span<const float> input,
                             std::span<float> output) noexcept override {
        gf_audio_block record{};
        record.struct_size = static_cast<std::uint32_t>(sizeof(gf_audio_block));
        record.frames = block.frames;
        record.position = block.position;
        record.now_nanoseconds = static_cast<std::int64_t>(block.now.count());
        record.output_time_nanoseconds = static_cast<std::int64_t>(block.output_time.count());
        record.input_time_nanoseconds = static_cast<std::int64_t>(block.input_time.count());
        record.output_underflow = block.output_underflow ? 1U : 0U;
        record.input_overflow = block.input_overflow ? 1U : 0U;
        record.input_underflow = block.input_underflow ? 1U : 0U;
        const float* const in = input.empty() ? nullptr : input.data();
        float* const out = output.empty() ? nullptr : output.data();
        gf_audio_block_answer answer = GF_AUDIO_ABORT;
        // A failed changed has ended the stream already.
        if (!place_.home.failed()) {
            answer = call_process(record, in, out);
        }
        if (place_.home.failed()) {
            // The block is not whole.
            std::fill(output.begin(), output.end(), 0.0F);
            return AudioBlockAnswer::abort;
        }
        if (answer == GF_AUDIO_CARRY_ON) { return AudioBlockAnswer::carry_on; }
        if (answer == GF_AUDIO_DRAIN) { return AudioBlockAnswer::drain; }
        return AudioBlockAnswer::abort;
    }

    void changed(const AudioStreamNotice& notice) noexcept override {
        if (callbacks_.changed == nullptr) { return; }
        gf_audio_notice record{};
        record.struct_size = static_cast<std::uint32_t>(sizeof(gf_audio_notice));
        record.kind = static_cast<gf_audio_notice_kind>(notice.kind);
        record.state = static_cast<gf_audio_stream_state>(notice.state);
        record.direction = static_cast<gf_audio_direction>(notice.direction);
        call_changed(record);
    }

private:
    // The program's functions behind the fail-fast gate: a C function does
    // not throw, and an exception a C++ program lets out is reported and
    // stops the process, on the device's thread too. The stream holds this
    // object across both calls.
    gf_audio_block_answer call_process(const gf_audio_block& record, const float* const in,
                                       float* const out) noexcept {
        const StreamCallbackScope running(place_.process_thread);
        const gf_audio_block* const block = &record;
        const gf_audio_block_answer answer = gui_forms::detail::call_out_held_gated(
            "audio.process", callbacks_.process, callbacks_.context, block, in, out);
        return answer;
    }
    void call_changed(const gf_audio_notice& record) noexcept {
        const StreamCallbackScope running(place_.notice_thread);
        const gf_audio_notice* const notice = &record;
        gui_forms::detail::call_out_held_gated("audio.changed", callbacks_.changed, callbacks_.context, notice);
    }

    gf_audio_stream_callbacks callbacks_;
    StreamHome& place_;
};

// One open stream. Exactly one of the two streams is used, by `blocking`.
struct StreamEntry final : public LibraryAllocated {
    gf_audio_stream token{0};
    bool blocking{false};
    std::uint32_t output_channels{0};
    std::uint32_t input_channels{0};
    // Where a callback's failure waits; null for a blocking stream.
    StreamHome* place{nullptr};
    std::unique_ptr<CallbackHandler> handler{};
    // After the handler: closed first.
    AudioStream stream{};
    AudioBlockingStream blocking_stream{};
    StreamEntry() = default;
    StreamEntry(const StreamEntry&) = delete;
    StreamEntry& operator=(const StreamEntry&) = delete;
    StreamEntry(StreamEntry&&) = delete;
    StreamEntry& operator=(StreamEntry&&) = delete;
    ~StreamEntry() {
        blocking_stream.close();
        stream.close();
        // No callback runs now. The stream's own failure is told before one
        // its release makes; both go to the call that ends the entry.
        if (place != nullptr) {
            deliver_failure((*place).home);
            handler.reset();
            close_stream_home(*place);
        }
    }
};

using EntryPointer = std::shared_ptr<StreamEntry>;

struct StreamTable final {
    stxlib::Mutex mutex{};
    std::vector<EntryPointer, LibraryAllocator<EntryPointer>> entries{};
    gf_audio_stream last_token{0};
};

using HeldStreamTable = gui_forms::detail::ProcessStatic<StreamTable>;
static_assert(std::is_trivially_destructible_v<HeldStreamTable>);

StreamTable& stream_table() noexcept {
    // Never destroyed (termination releases none of our state, rule 1): no
    // program callback is released by a static destructor at exit.
    static const HeldStreamTable held{};
    return held.get();
}

// The entry of `token`, or null for a token not open.
EntryPointer find_entry(const gf_audio_stream token) {
    StreamTable& table = stream_table();
    const stxlib::ScopedLock lock(table.mutex);
    for (const EntryPointer& entry : table.entries) {
        if ((*entry).token == token) {
            EntryPointer found = entry;
            return found;
        }
    }
    return EntryPointer{};
}

// Adds an opened entry and gives its token.
gf_audio_stream add_entry(EntryPointer entry) {
    StreamTable& table = stream_table();
    const stxlib::ScopedLock lock(table.mutex);
    table.entries.reserve(table.entries.size() + 1U);
    table.last_token += 1U;
    (*entry).token = table.last_token;
    const gf_audio_stream token = (*entry).token;
    table.entries.push_back(std::move(entry));
    return token;
}

// Takes `token`'s entry out of the table; null for a token not open.
EntryPointer remove_entry(const gf_audio_stream token) noexcept {
    StreamTable& table = stream_table();
    const stxlib::ScopedLock lock(table.mutex);
    for (std::size_t index = 0; index < table.entries.size(); ++index) {
        if ((*table.entries[index]).token == token) {
            EntryPointer removed = std::move(table.entries[index]);
            table.entries[index] = std::move(table.entries.back());
            table.entries.pop_back();
            return removed;
        }
    }
    return EntryPointer{};
}

gf_status status_of(const AudioStatus status) noexcept {
    switch (status) {
    case AudioStatus::ok: return GF_STATUS_OK;
    case AudioStatus::invalid_format: return GF_STATUS_INVALID_ARGUMENT;
    case AudioStatus::invalid_value: return GF_STATUS_INVALID_ARGUMENT;
    case AudioStatus::allocation_failed: return GF_STATUS_OUT_OF_MEMORY;
    case AudioStatus::quota_exceeded: return GF_STATUS_LIMIT_EXCEEDED;
    case AudioStatus::device_busy: return GF_STATUS_LIMIT_EXCEEDED;
    case AudioStatus::device_unavailable: return GF_STATUS_REMOVED;
    case AudioStatus::closed: return GF_STATUS_INVALID_STATE;
    case AudioStatus::cancelled: return GF_STATUS_CANCELLED;
    case AudioStatus::unsupported: return GF_STATUS_UNSUPPORTED_CAPABILITY;
    case AudioStatus::permission_denied: return GF_STATUS_UNSUPPORTED_CAPABILITY;
    case AudioStatus::not_found: return GF_STATUS_NOT_FOUND;
    case AudioStatus::file_error: return GF_STATUS_INTERNAL;
    case AudioStatus::backend_error: return GF_STATUS_INTERNAL;
    default: return GF_STATUS_INTERNAL; // Not an AudioStatus value.
    }
}

// A failed call's status, with the stream's own words as the detail.
gf_status refused(const AudioStatus status, const SlotIdentity slot, const std::string& message) noexcept {
    const gf_status code = status_of(status);
    if (code == GF_STATUS_OK) { return GF_STATUS_OK; }
    const std::string_view text = message.empty() ? std::string_view("the audio stream refused the call") : message;
    const gf_status failed = fail(code, slot, text);
    return failed;
}

bool backend_known(const gf_audio_backend backend) noexcept {
    const bool known = backend <= GF_AUDIO_BACKEND_HAIKU;
    return known;
}

// The C configuration as GUIForms::Audio's; its text borrows the caller's.
gf_status read_config(const gf_audio_stream_config& config, const SlotIdentity slot, AudioStreamConfig& result) {
    if (config.struct_size < config_size_1_10) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "a stream configuration of at least the 1.10 size is needed");
    }
    if (!backend_known(config.backend)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "backend is not a gf_audio_backend");
    }
    if (config.buffering_nanoseconds < 0) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "buffering_nanoseconds is negative");
    }
    AudioStreamConfig made{};
    made.rate = config.rate == 0U ? 48000U : config.rate;
    made.output_channels = config.output_channels;
    made.input_channels = config.input_channels;
    made.block_frames = config.block_frames;
    made.backend = static_cast<AudioBackend>(config.backend);
    if (config.buffering_nanoseconds == 0) {
        made.buffering = audio_default_buffering;
    } else {
        made.buffering = std::chrono::nanoseconds(config.buffering_nanoseconds);
    }
    gf_status read = read_text(config.output_device, slot, made.output_device);
    if (read != GF_STATUS_OK) { return read; }
    read = read_text(config.input_device, slot, made.input_device);
    if (read != GF_STATUS_OK) { return read; }
    read = read_text(config.application_name, slot, made.application_name);
    if (read != GF_STATUS_OK) { return read; }
    result = made;
    return GF_STATUS_OK;
}

// The entry of a stream for a call that takes either kind, or a refusal.
gf_status open_entry(const gf_audio_stream token, const SlotIdentity slot, EntryPointer& entry) {
    entry = find_entry(token);
    if (!entry) {
        return fail(GF_STATUS_STALE_HANDLE, slot, "the stream is not open");
    }
    if ((*entry).place != nullptr) {
        deliver_failure((*(*entry).place).home);
    }
    return GF_STATUS_OK;
}

// As open_entry, for a call of one kind only.
gf_status kind_entry(const gf_audio_stream token, const bool blocking, const SlotIdentity slot, EntryPointer& entry) {
    const gf_status found = open_entry(token, slot, entry);
    if (found != GF_STATUS_OK) { return found; }
    if ((*entry).blocking != blocking) {
        const std::string_view message = blocking ? std::string_view("this call takes a blocking stream")
                                                  : std::string_view("this call takes a callback stream");
        return fail(GF_STATUS_WRONG_HANDLE_KIND, slot, message);
    }
    return GF_STATUS_OK;
}

gf_audio_stream_facts facts_record(const AudioStreamFacts& facts) noexcept {
    gf_audio_stream_facts record{};
    record.struct_size = static_cast<std::uint32_t>(sizeof(gf_audio_stream_facts));
    record.backend = static_cast<gf_audio_backend>(facts.backend);
    record.output_rate = facts.output_rate;
    record.input_rate = facts.input_rate;
    record.output_format = static_cast<gf_audio_sample_format>(facts.output_format);
    record.input_format = static_cast<gf_audio_sample_format>(facts.input_format);
    record.output_channels = facts.output_channels;
    record.input_channels = facts.input_channels;
    record.output_latency_nanoseconds = static_cast<std::int64_t>(facts.output_latency.count());
    record.input_latency_nanoseconds = static_cast<std::int64_t>(facts.input_latency.count());
    return record;
}

gf_audio_stream_counters counters_record(const AudioStreamCounters& counters) noexcept {
    gf_audio_stream_counters record{};
    record.struct_size = static_cast<std::uint32_t>(sizeof(gf_audio_stream_counters));
    record.blocks = counters.blocks;
    record.frames = counters.frames;
    record.output_underflows = counters.output_underflows;
    record.input_overflows = counters.input_overflows;
    record.input_underflows = counters.input_underflows;
    record.device_losses = counters.device_losses;
    record.device_changes = counters.device_changes;
    return record;
}

// ---- bodies ---------------------------------------------------------------------

gf_status backend_built_body(const gf_audio_backend backend, std::uint32_t* const built) {
    if (!ic_audio::admits_backend_built_output(built)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, backend_built_slot, "backend_built needs an output");
    }
    if (!backend_known(backend)) {
        *built = 0U;
        return GF_STATUS_OK;
    }
    *built = audio_backend_built(static_cast<AudioBackend>(backend)) ? 1U : 0U;
    return GF_STATUS_OK;
}

gf_status backend_name_body(const gf_audio_backend backend, char* const buffer, const std::uint64_t capacity,
                            std::uint64_t* const required) {
    const std::string_view name = backend_known(backend) ? audio_backend_name(static_cast<AudioBackend>(backend))
                                                         : std::string_view("unknown");
    const gf_status written = write_text(name, buffer, capacity, required, backend_name_slot);
    return written;
}

gf_status list_devices_body(const gf_audio_backend backend, gf_audio_device* const devices,
                            const std::uint64_t device_capacity, std::uint64_t* const device_count,
                            char* const text_buffer, const std::uint64_t text_capacity,
                            std::uint64_t* const text_required, std::uint32_t* const truncated) {
    if (!ic_audio::admits_list_devices_outputs(device_count, text_required, truncated)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, list_devices_slot, "list_devices needs its three outputs");
    }
    if (!backend_known(backend)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, list_devices_slot, "backend is not a gf_audio_backend");
    }
    const AudioDeviceList list = list_audio_devices(static_cast<AudioBackend>(backend));
    if (list.status != AudioStatus::ok) {
        return refused(list.status, list_devices_slot, std::string("the backend listed no devices"));
    }
    std::uint64_t text_bytes = 0;
    for (const AudioDevice& device : list.devices) {
        text_bytes += static_cast<std::uint64_t>(device.id.size()) + static_cast<std::uint64_t>(device.name.size());
    }
    const std::uint64_t count = static_cast<std::uint64_t>(list.devices.size());
    *device_count = count;
    *text_required = text_bytes;
    *truncated = list.truncated ? 1U : 0U;
    if (device_capacity < count || text_capacity < text_bytes) {
        return fail(GF_STATUS_BUFFER_TOO_SMALL, list_devices_slot, "a buffer is smaller than the snapshot");
    }
    if (text_bytes != 0U && text_buffer == nullptr) {
        return fail(GF_STATUS_INVALID_ARGUMENT, list_devices_slot, "a text buffer is needed for the devices' text");
    }
    ArrayStride stride{};
    const gf_status checked = check_array(devices, count, static_cast<std::uint32_t>(sizeof(gf_audio_device)),
                                          list_devices_slot, stride);
    if (checked != GF_STATUS_OK) { return checked; }
    std::uint64_t offset = 0;
    for (std::uint64_t index = 0; index < count; ++index) {
        const AudioDevice& device = list.devices[static_cast<std::size_t>(index)];
        gf_audio_device record{};
        record.struct_size = static_cast<std::uint32_t>(sizeof(gf_audio_device));
        record.backend = static_cast<gf_audio_backend>(device.backend);
        record.direction = static_cast<gf_audio_direction>(device.direction);
        record.is_default = device.is_default ? 1U : 0U;
        record.channels = device.channels;
        record.rate = device.rate;
        char* const id = text_buffer + offset;
        std::memcpy(id, device.id.data(), device.id.size());
        offset += device.id.size();
        char* const name = text_buffer + offset;
        std::memcpy(name, device.name.data(), device.name.size());
        offset += device.name.size();
        record.id = gf_utf8_view{id, static_cast<std::uint64_t>(device.id.size())};
        record.name = gf_utf8_view{name, static_cast<std::uint64_t>(device.name.size())};
        write_record(record, &mutable_element_at(devices, stride, index));
    }
    return GF_STATUS_OK;
}

gf_status open_stream_body(const gf_audio_stream_config* const config, const gf_audio_stream_callbacks* const callbacks,
                           gf_audio_stream* const stream) {
    if (!ic_audio::admits_open_stream_inputs(config, callbacks, stream)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, open_stream_slot, "open_stream needs a configuration, callbacks and an output");
    }
    if ((*callbacks).struct_size < callbacks_size_1_10 || (*callbacks).process == nullptr) {
        return fail(GF_STATUS_INVALID_ARGUMENT, open_stream_slot, "callbacks of at least the 1.10 size with a process are needed");
    }
    // A failed call takes nothing (gf_abi.h, "Callbacks"): the configuration
    // is read first, and until the stream opens the handler gives the
    // callbacks back on failure, so release runs only for a stream made.
    AudioStreamConfig made{};
    const gf_status read = read_config(*config, open_stream_slot, made);
    if (read != GF_STATUS_OK) {
        return read;
    }
    EntryPointer entry{};
    try {
        entry = gui_forms::detail::make_library_shared<StreamEntry>();
        (*entry).place = open_stream_home();
        (*entry).handler = std::make_unique<CallbackHandler>(*callbacks, *(*entry).place);
    } catch (const std::bad_alloc&) {
        if (entry && (*entry).handler) {
            (*(*entry).handler).give_back();
        }
        return fail(GF_STATUS_OUT_OF_MEMORY, open_stream_slot, "the stream's state could not be allocated");
    }
    const AudioStatus opened = (*entry).stream.open(made, *(*entry).handler);
    if (opened != AudioStatus::ok) {
        (*(*entry).handler).give_back();
        return refused(opened, open_stream_slot, (*entry).stream.failure_message());
    }
    (*entry).output_channels = made.output_channels;
    (*entry).input_channels = made.input_channels;
    *stream = add_entry(std::move(entry));
    return GF_STATUS_OK;
}

gf_status open_blocking_stream_body(const gf_audio_stream_config* const config, gf_audio_stream* const stream) {
    if (!ic_audio::admits_open_blocking_stream_inputs(config, stream)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, open_blocking_stream_slot, "open_blocking_stream needs a configuration and an output");
    }
    AudioStreamConfig made{};
    const gf_status read = read_config(*config, open_blocking_stream_slot, made);
    if (read != GF_STATUS_OK) { return read; }
    EntryPointer entry = gui_forms::detail::make_library_shared<StreamEntry>();
    (*entry).blocking = true;
    const AudioStatus opened = (*entry).blocking_stream.open(made);
    if (opened != AudioStatus::ok) {
        return refused(opened, open_blocking_stream_slot, (*entry).blocking_stream.failure_message());
    }
    (*entry).output_channels = made.output_channels;
    (*entry).input_channels = made.input_channels;
    *stream = add_entry(std::move(entry));
    return GF_STATUS_OK;
}

gf_status start_body(const gf_audio_stream stream) {
    EntryPointer entry{};
    const gf_status found = open_entry(stream, start_slot, entry);
    if (found != GF_STATUS_OK) { return found; }
    StreamEntry& owner = *entry;
    if (owner.blocking) {
        const AudioStatus started = owner.blocking_stream.start();
        return refused(started, start_slot, owner.blocking_stream.failure_message());
    }
    const AudioStatus started = owner.stream.start();
    return refused(started, start_slot, owner.stream.failure_message());
}

gf_status stop_body(const gf_audio_stream stream) {
    EntryPointer entry{};
    const gf_status found = open_entry(stream, stop_slot, entry);
    if (found != GF_STATUS_OK) { return found; }
    StreamEntry& owner = *entry;
    if (owner.blocking) {
        const AudioStatus stopped = owner.blocking_stream.stop();
        return refused(stopped, stop_slot, owner.blocking_stream.failure_message());
    }
    const AudioStatus stopped = owner.stream.stop();
    return refused(stopped, stop_slot, owner.stream.failure_message());
}

gf_status abort_body(const gf_audio_stream stream) {
    EntryPointer entry{};
    const gf_status found = kind_entry(stream, false, abort_slot, entry);
    if (found != GF_STATUS_OK) { return found; }
    const AudioStatus aborted = (*entry).stream.abort();
    return refused(aborted, abort_slot, (*entry).stream.failure_message());
}

gf_status close_body(const gf_audio_stream stream) {
    EntryPointer entry = remove_entry(stream);
    if (!entry) {
        return fail(GF_STATUS_STALE_HANDLE, close_slot, "the stream is not open");
    }
    // The last owner closes the stream, then releases the callbacks; a call
    // in flight on another thread holds its own owner until it returns.
    entry.reset();
    return GF_STATUS_OK;
}

gf_status state_body(const gf_audio_stream stream, gf_audio_stream_state* const state) {
    if (!ic_audio::admits_state_output(state)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, state_slot, "state needs an output");
    }
    EntryPointer entry{};
    const gf_status found = open_entry(stream, state_slot, entry);
    if (found != GF_STATUS_OK) { return found; }
    const AudioStreamState current = (*entry).blocking ? (*entry).blocking_stream.state() : (*entry).stream.state();
    if (current == AudioStreamState::closed) {
        return fail(GF_STATUS_STALE_HANDLE, state_slot, "the stream is not open");
    }
    *state = static_cast<gf_audio_stream_state>(current);
    return GF_STATUS_OK;
}

gf_status facts_body(const gf_audio_stream stream, gf_audio_stream_facts* const facts) {
    if (!ic_audio::admits_facts_output(facts)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, facts_slot, "facts needs an output");
    }
    const gf_status sized = check_record(facts, facts_slot);
    if (sized != GF_STATUS_OK) { return sized; }
    EntryPointer entry{};
    const gf_status found = open_entry(stream, facts_slot, entry);
    if (found != GF_STATUS_OK) { return found; }
    const AudioStreamFacts current = (*entry).blocking ? (*entry).blocking_stream.facts() : (*entry).stream.facts();
    write_record(facts_record(current), facts);
    return GF_STATUS_OK;
}

gf_status counters_body(const gf_audio_stream stream, gf_audio_stream_counters* const counters) {
    if (!ic_audio::admits_counters_output(counters)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, counters_slot, "counters needs an output");
    }
    const gf_status sized = check_record(counters, counters_slot);
    if (sized != GF_STATUS_OK) { return sized; }
    EntryPointer entry{};
    const gf_status found = open_entry(stream, counters_slot, entry);
    if (found != GF_STATUS_OK) { return found; }
    const AudioStreamCounters current =
        (*entry).blocking ? (*entry).blocking_stream.counters() : (*entry).stream.counters();
    write_record(counters_record(current), counters);
    return GF_STATUS_OK;
}

// The samples of `frames` frames of `channels`, or false past the address space.
bool sample_count(const std::uint64_t frames, const std::uint32_t channels, std::size_t& samples) noexcept {
    if (channels == 0U || frames > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max()) / channels) {
        return false;
    }
    samples = static_cast<std::size_t>(frames) * channels;
    return true;
}

gf_status write_body(const gf_audio_stream stream, const float* const frames, const std::uint64_t frame_count,
                     const std::int64_t timeout_nanoseconds, std::uint64_t* const written) {
    if (!ic_audio::admits_write_buffers(frames, frame_count, written)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, write_slot, "write needs frames (unless none) and an output");
    }
    *written = 0U;
    EntryPointer entry{};
    const gf_status found = kind_entry(stream, true, write_slot, entry);
    if (found != GF_STATUS_OK) { return found; }
    StreamEntry& owner = *entry;
    std::size_t samples = 0;
    if (!sample_count(frame_count, owner.output_channels, samples)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, write_slot, "the stream has no output, or the frames pass the address space");
    }
    const std::span<const float> view(frames, samples);
    const AudioTransfer moved = owner.blocking_stream.write(view, std::chrono::nanoseconds(timeout_nanoseconds));
    *written = static_cast<std::uint64_t>(moved.frames);
    return refused(moved.status, write_slot, owner.blocking_stream.failure_message());
}

gf_status read_body(const gf_audio_stream stream, float* const frames, const std::uint64_t frame_count,
                    const std::int64_t timeout_nanoseconds, std::uint64_t* const read) {
    if (!ic_audio::admits_read_buffers(frames, frame_count, read)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, read_slot, "read needs frames (unless none) and an output");
    }
    *read = 0U;
    EntryPointer entry{};
    const gf_status found = kind_entry(stream, true, read_slot, entry);
    if (found != GF_STATUS_OK) { return found; }
    StreamEntry& owner = *entry;
    std::size_t samples = 0;
    if (!sample_count(frame_count, owner.input_channels, samples)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, read_slot, "the stream has no input, or the frames pass the address space");
    }
    const std::span<float> view(frames, samples);
    const AudioTransfer moved = owner.blocking_stream.read(view, std::chrono::nanoseconds(timeout_nanoseconds));
    *read = static_cast<std::uint64_t>(moved.frames);
    return refused(moved.status, read_slot, owner.blocking_stream.failure_message());
}

gf_status writable_frames_body(const gf_audio_stream stream, std::uint64_t* const frames) {
    if (!ic_audio::admits_writable_frames_output(frames)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, writable_frames_slot, "writable_frames needs an output");
    }
    EntryPointer entry{};
    const gf_status found = kind_entry(stream, true, writable_frames_slot, entry);
    if (found != GF_STATUS_OK) { return found; }
    *frames = static_cast<std::uint64_t>((*entry).blocking_stream.writable_frames());
    return GF_STATUS_OK;
}

gf_status readable_frames_body(const gf_audio_stream stream, std::uint64_t* const frames) {
    if (!ic_audio::admits_readable_frames_output(frames)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, readable_frames_slot, "readable_frames needs an output");
    }
    EntryPointer entry{};
    const gf_status found = kind_entry(stream, true, readable_frames_slot, entry);
    if (found != GF_STATUS_OK) { return found; }
    *frames = static_cast<std::uint64_t>((*entry).blocking_stream.readable_frames());
    return GF_STATUS_OK;
}

// ---- slots ------------------------------------------------------------------------

gf_status GF_CALL audio_backend_built_slot(gf_audio_backend backend, std::uint32_t* built) noexcept {
    return call_slot(backend_built_slot, backend_built_body, backend, built);
}

gf_status GF_CALL audio_backend_name_slot(gf_audio_backend backend, char* buffer, std::uint64_t capacity,
                                          std::uint64_t* required) noexcept {
    return call_slot(backend_name_slot, backend_name_body, backend, buffer, capacity, required);
}

gf_status GF_CALL audio_list_devices(gf_audio_backend backend, gf_audio_device* devices, std::uint64_t device_capacity,
                                     std::uint64_t* device_count, char* text_buffer, std::uint64_t text_capacity,
                                     std::uint64_t* text_required, std::uint32_t* truncated) noexcept {
    return call_slot(list_devices_slot, list_devices_body, backend, devices, device_capacity, device_count,
                     text_buffer, text_capacity, text_required, truncated);
}

gf_status GF_CALL audio_open_stream(const gf_audio_stream_config* config, const gf_audio_stream_callbacks* callbacks,
                                    gf_audio_stream* stream) noexcept {
    return call_slot(open_stream_slot, open_stream_body, config, callbacks, stream);
}

gf_status GF_CALL audio_open_blocking_stream(const gf_audio_stream_config* config, gf_audio_stream* stream) noexcept {
    return call_slot(open_blocking_stream_slot, open_blocking_stream_body, config, stream);
}

gf_status GF_CALL audio_start(gf_audio_stream stream) noexcept {
    return call_slot(start_slot, start_body, stream);
}

gf_status GF_CALL audio_stop(gf_audio_stream stream) noexcept {
    return call_slot(stop_slot, stop_body, stream);
}

gf_status GF_CALL audio_abort(gf_audio_stream stream) noexcept {
    return call_slot(abort_slot, abort_body, stream);
}

gf_status GF_CALL audio_close(gf_audio_stream stream) noexcept {
    return call_slot(close_slot, close_body, stream);
}

gf_status GF_CALL audio_state(gf_audio_stream stream, gf_audio_stream_state* state) noexcept {
    return call_slot(state_slot, state_body, stream, state);
}

gf_status GF_CALL audio_facts(gf_audio_stream stream, gf_audio_stream_facts* facts) noexcept {
    return call_slot(facts_slot, facts_body, stream, facts);
}

gf_status GF_CALL audio_counters(gf_audio_stream stream, gf_audio_stream_counters* counters) noexcept {
    return call_slot(counters_slot, counters_body, stream, counters);
}

gf_status GF_CALL audio_write(gf_audio_stream stream, const float* frames, std::uint64_t frame_count,
                              std::int64_t timeout_nanoseconds, std::uint64_t* written) noexcept {
    return call_slot(write_slot, write_body, stream, frames, frame_count, timeout_nanoseconds, written);
}

gf_status GF_CALL audio_read(gf_audio_stream stream, float* frames, std::uint64_t frame_count,
                             std::int64_t timeout_nanoseconds, std::uint64_t* read) noexcept {
    return call_slot(read_slot, read_body, stream, frames, frame_count, timeout_nanoseconds, read);
}

gf_status GF_CALL audio_writable_frames(gf_audio_stream stream, std::uint64_t* frames) noexcept {
    return call_slot(writable_frames_slot, writable_frames_body, stream, frames);
}

gf_status GF_CALL audio_readable_frames(gf_audio_stream stream, std::uint64_t* frames) noexcept {
    return call_slot(readable_frames_slot, readable_frames_body, stream, frames);
}

constexpr gf_audio_table table{
    .struct_size = sizeof(gf_audio_table),
    .abi_minor = GF_ABI_MINOR,
    .backend_built = &audio_backend_built_slot,
    .backend_name = &audio_backend_name_slot,
    .list_devices = &audio_list_devices,
    .open_stream = &audio_open_stream,
    .open_blocking_stream = &audio_open_blocking_stream,
    .start = &audio_start,
    .stop = &audio_stop,
    .abort = &audio_abort,
    .close = &audio_close,
    .state = &audio_state,
    .facts = &audio_facts,
    .counters = &audio_counters,
    .write = &audio_write,
    .read = &audio_read,
    .writable_frames = &audio_writable_frames,
    .readable_frames = &audio_readable_frames,
};

} // namespace

const gf_audio_table& audio_table() noexcept {
    return table;
}

} // namespace gui_forms::abi1
