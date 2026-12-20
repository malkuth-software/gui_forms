// GF_TABLE_DIAGNOSTICS: the calling thread's shadow frames and failure
// snapshot, and the process's debugging switches. See gf_abi.h.

#include "abi_records.hpp"
#include "abi_tables.hpp"

#include "../failure/abi_failure.hpp"
#include "../registry/abi_registry.hpp"
#include "../../caller_buffer.hpp"
#include "../ic/abi_diagnostics_ic_checks.hpp"

#include "../../../core/failure/failure_snapshot.hpp"

#include "gui_forms/components/business_card/business_card.hpp"
#include "gui_forms/diagnostics/invalidation_overlay/invalidation_overlay.hpp"
#include "gui_forms/diagnostics/shadow_frames/shadow_frames.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

namespace gui_forms::abi1 {
namespace {

constexpr SlotIdentity shadow_frames_slot{GF_TABLE_DIAGNOSTICS, 0U};
constexpr SlotIdentity set_invalidation_overlay_slot{GF_TABLE_DIAGNOSTICS, 1U};
constexpr SlotIdentity invalidation_overlay_slot{GF_TABLE_DIAGNOSTICS, 2U};
constexpr SlotIdentity failure_snapshot_slot{GF_TABLE_DIAGNOSTICS, 3U};
constexpr SlotIdentity set_exception_reflection_slot{GF_TABLE_DIAGNOSTICS, 5U};
constexpr SlotIdentity exception_reflection_slot{GF_TABLE_DIAGNOSTICS, 6U};
constexpr SlotIdentity raise_native_exception_slot{GF_TABLE_DIAGNOSTICS, 7U};
constexpr SlotIdentity failure_detail_slot{GF_TABLE_DIAGNOSTICS, 8U};
constexpr SlotIdentity set_diagnostic_overlay_slot{GF_TABLE_DIAGNOSTICS, 9U};

// The 1.5 failure detail record; its capacities are the core snapshot's.
constexpr std::uint32_t failure_detail_size_1_5 = 544U;
static_assert(sizeof(gf_failure_detail) == failure_detail_size_1_5);
static_assert(GF_FAILURE_TYPE_CAPACITY == detail::failure_type_capacity);
static_assert(GF_FAILURE_TRACE_CAPACITY == detail::failure_trace_capacity);
static_assert(sizeof(gf_failure_detail{}.type) == detail::failure_type_capacity);
static_assert(sizeof(gf_failure_detail{}.trace) / sizeof(std::uint64_t) == detail::failure_trace_capacity);

// The 1.2 snapshot record.
constexpr std::uint32_t failure_snapshot_size_1_2 = 104U;
static_assert(sizeof(gf_failure_snapshot) == failure_snapshot_size_1_2);
static_assert(sizeof(gf_failure_snapshot{}.site) == detail::failure_site_capacity);

// The 1.0 sizes: the fixed frame stride and the state record.
constexpr std::size_t shadow_frame_size_1_0 = 112U;
constexpr std::uint32_t shadow_stack_info_size_1_0 = 24U;
static_assert(sizeof(gf_shadow_frame) == shadow_frame_size_1_0);
static_assert(sizeof(gf_shadow_stack_info) == shadow_stack_info_size_1_0);

// The C record's capacities and kind values are the core's.
static_assert(GF_SHADOW_FRAME_SUBJECT_CAPACITY == shadow_frame_subject_capacity);
static_assert(GF_SHADOW_FRAME_NAME_CAPACITY == shadow_frame_name_capacity);
static_assert(GF_SHADOW_STACK_CAPACITY == shadow_stack_capacity);
static_assert(sizeof(gf_shadow_frame{}.subject) == shadow_frame_subject_capacity);
static_assert(sizeof(gf_shadow_frame{}.name) == shadow_frame_name_capacity);
static_assert(GF_SHADOW_FRAME_KIND_LIBRARY_CALL == static_cast<std::uint32_t>(ShadowFrameKind::library_call));
static_assert(GF_SHADOW_FRAME_KIND_INPUT_DISPATCH == static_cast<std::uint32_t>(ShadowFrameKind::input_dispatch));
static_assert(GF_SHADOW_FRAME_KIND_EVENT_CALLBACK == static_cast<std::uint32_t>(ShadowFrameKind::event_callback));
static_assert(GF_SHADOW_FRAME_KIND_LAYOUT_PASS == static_cast<std::uint32_t>(ShadowFrameKind::layout_pass));
static_assert(GF_SHADOW_FRAME_KIND_PAINT_PASS == static_cast<std::uint32_t>(ShadowFrameKind::paint_pass));
static_assert(GF_SHADOW_FRAME_KIND_GATE == static_cast<std::uint32_t>(ShadowFrameKind::gate));
static_assert(GF_SHADOW_FRAME_KIND_POSTED_CALLBACK == static_cast<std::uint32_t>(ShadowFrameKind::posted_callback));
static_assert(GF_SHADOW_FRAME_SUBJECT_TRUNCATED == static_cast<std::uint32_t>(ShadowFrameFlags::subject_truncated));
static_assert(GF_SHADOW_FRAME_NAME_TRUNCATED == static_cast<std::uint32_t>(ShadowFrameFlags::name_truncated));

// One frame as the C record, its unused text bytes zero. The texts are
// copied whole, by the fields' own extent (equal by the static_asserts
// above): the frame's bytes past its sizes are zero, so no size field
// decides how far a copy writes.
gf_shadow_frame c_frame(const ShadowFrame& frame) noexcept {
    gf_shadow_frame record{};
    record.kind = static_cast<gf_shadow_frame_kind>(frame.kind);
    record.flags = frame.flags;
    record.table_id = frame.interface_id;
    record.slot_index = frame.function_index;
    record.sequence = frame.sequence;
    record.subject_size = static_cast<std::uint32_t>(frame.subject.size());
    record.name_size = static_cast<std::uint32_t>(frame.name.size());
    // Whole fields: their sizes are the texts' capacities (static_asserts above).
    std::memcpy(record.subject, frame.subject.bytes().data(), sizeof(record.subject));
    std::memcpy(record.name, frame.name.bytes().data(), sizeof(record.name));
    return record;
}

// Opens no frame of its own, so the copy shows the caller's stack.
gf_status GF_CALL diagnostics_shadow_frames(gf_shadow_frame* frames, std::uint64_t capacity, std::uint64_t* required,
                                            gf_shadow_stack_info* info) noexcept {
    if (!ic_diagnostics::admits_shadow_frames_buffer(frames, capacity, required)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, shadow_frames_slot,
                    "shadow_frames needs a required output, and frames when capacity is not zero");
    }
    const gf_status checked = check_record(info, shadow_frames_slot);
    if (checked != GF_STATUS_OK) {
        return checked;
    }
    // The thread's frames are copied whole first: the copy is a snapshot,
    // and nothing below opens a frame.
    std::array<ShadowFrame, shadow_stack_capacity> snapshot;
    ShadowStackState state{};
    const std::size_t recorded = copy_shadow_frames(std::span<ShadowFrame>(snapshot), state);
    if (capacity < recorded) {
        *required = recorded;
        return fail(GF_STATUS_BUFFER_TOO_SMALL, shadow_frames_slot, "the frames buffer is smaller than the stack");
    }
    for (std::size_t index = 0U; index < recorded; ++index) {
        frames[index] = c_frame(snapshot[index]);
    }
    gf_shadow_stack_info complete{};
    complete.struct_size = sizeof(gf_shadow_stack_info);
    complete.depth = state.depth;
    complete.pushed = state.pushed;
    complete.dropped = state.dropped;
    write_record(complete, info);
    *required = recorded;
    return GF_STATUS_OK;
}

// The process switch (set_invalidation_overlay_default): any thread, no
// frame of its own.
gf_status GF_CALL diagnostics_set_invalidation_overlay(std::uint32_t enabled) noexcept {
    if (!ic_diagnostics::admits_set_invalidation_overlay_enabled(enabled)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, set_invalidation_overlay_slot, "enabled must be 0 or 1");
    }
    set_invalidation_overlay_default(enabled == 1U);
    return GF_STATUS_OK;
}

gf_status GF_CALL diagnostics_invalidation_overlay(std::uint32_t* enabled) noexcept {
    if (!ic_diagnostics::admits_invalidation_overlay_enabled(enabled)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, invalidation_overlay_slot, "invalidation_overlay needs an output");
    }
    *enabled = invalidation_overlay_default() ? 1U : 0U;
    return GF_STATUS_OK;
}

// The diagnostic overlay (since 1.5): the same process switch, with the
// counters card whenever it is on (business_card.hpp). Any thread, no
// frame of its own.
gf_status GF_CALL diagnostics_set_diagnostic_overlay(std::uint32_t enabled) noexcept {
    if (!ic_diagnostics::admits_set_diagnostic_overlay_enabled(enabled)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, set_diagnostic_overlay_slot, "enabled must be 0 or 1");
    }
    gui_forms::set_diagnostic_overlay(enabled == 1U);
    return GF_STATUS_OK;
}

gf_status GF_CALL diagnostics_toggle_diagnostic_overlay(std::uint32_t* enabled) noexcept {
    const bool now = gui_forms::toggle_diagnostic_overlay();
    if (enabled != nullptr) {
        *enabled = now ? 1U : 0U;
    }
    return GF_STATUS_OK;
}

// Copies the thread's snapshot out: the record, the frames and the message,
// or, when a buffer is short, only the sizes. Opens no frame of its own.
gf_status GF_CALL diagnostics_failure_snapshot(gf_failure_snapshot* snapshot, gf_shadow_frame* frames,
                                               std::uint64_t frame_capacity, std::uint64_t* frames_required,
                                               char* message_buffer, std::uint64_t message_capacity,
                                               std::uint64_t* message_required) noexcept {
    if (!ic_diagnostics::admits_failure_snapshot_buffers(frames, frame_capacity, frames_required, message_buffer,
                                                         message_capacity, message_required)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, failure_snapshot_slot,
                    "failure_snapshot needs both size outputs, and each buffer whose capacity is not zero");
    }
    const gf_status checked = check_record(snapshot, failure_snapshot_slot);
    if (checked != GF_STATUS_OK) {
        return checked;
    }
    // The thread's own storage, read on its thread; nothing below records a
    // snapshot before the copies are made.
    const detail::FailureSnapshot& source = detail::thread_failure_snapshot();
    if (frame_capacity < source.frame_count || message_capacity < source.message_size) {
        *frames_required = source.frame_count;
        *message_required = source.message_size;
        return fail(GF_STATUS_BUFFER_TOO_SMALL, failure_snapshot_slot,
                    "the frames or message buffer is smaller than the snapshot");
    }
    for (std::uint32_t index = 0U; index < source.frame_count; ++index) {
        frames[index] = c_frame(source.frames[index]);
    }
    // It fits: the size was checked above.
    CallerBuffer output(message_buffer, message_capacity);
    static_cast<void>(output.append(std::string_view(source.message.data(), source.message_size)));
    gf_failure_snapshot complete{};
    complete.struct_size = sizeof(gf_failure_snapshot);
    complete.status = source.status;
    complete.table_id = source.interface_id;
    complete.slot_index = source.function_index;
    complete.sequence = source.sequence;
    complete.frame_count = source.frame_count;
    complete.depth = source.depth;
    complete.site_size = source.site_size;
    complete.message_size = source.message_size;
    std::memcpy(complete.site, source.site.data(), source.site.size());
    write_record(complete, snapshot);
    *frames_required = source.frame_count;
    *message_required = source.message_size;
    return GF_STATUS_OK;
}

gf_status GF_CALL diagnostics_clear_failure_snapshot() noexcept {
    detail::clear_failure_snapshot();
    return GF_STATUS_OK;
}

// The process switch: any thread, no frame of its own.
gf_status GF_CALL diagnostics_set_exception_reflection(std::uint32_t enabled) noexcept {
    if (!ic_diagnostics::admits_set_exception_reflection_enabled(enabled)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, set_exception_reflection_slot, "enabled must be 0 or 1");
    }
    detail::set_exception_reflection(enabled == 1U);
    return GF_STATUS_OK;
}

gf_status GF_CALL diagnostics_exception_reflection(std::uint32_t* enabled) noexcept {
    if (!ic_diagnostics::admits_exception_reflection_enabled(enabled)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, exception_reflection_slot, "exception_reflection needs an output");
    }
    *enabled = detail::exception_reflection() ? 1U : 0U;
    return GF_STATUS_OK;
}

// Throws inside the slot gate every slot has, under the slot's frame, so a
// binding sees exactly what a real failure gives it.
gf_status raise_native_exception_body(std::string_view message) {
    throw std::runtime_error(std::string(message));
}

gf_status GF_CALL diagnostics_raise_native_exception(gf_utf8_view message) noexcept {
    std::string_view text;
    const gf_status read = read_text(message, raise_native_exception_slot, text);
    if (read != GF_STATUS_OK) {
        return read;
    }
    if (text.size() > GF_FAILURE_MESSAGE_CAPACITY) {
        return fail(GF_STATUS_INVALID_ARGUMENT, raise_native_exception_slot,
                    "the message is longer than GF_FAILURE_MESSAGE_CAPACITY bytes");
    }
    return call_slot(raise_native_exception_slot, raise_native_exception_body, text);
}

// gf_failure_detail's first 1.5 size, before flags and reserved (provisional,
// gf_abi.h): a caller compiled then is still served, with the bytes that fit.
constexpr std::uint32_t failure_detail_size_first_1_5 = ic_diagnostics::failure_detail_size_1_5;
static_assert(offsetof(gf_failure_detail, flags) == failure_detail_size_first_1_5);

// Copies the thread's failure detail out. Opens no frame of its own.
gf_status GF_CALL diagnostics_failure_detail(gf_failure_detail* output) noexcept {
    if (!ic_diagnostics::admits_failure_detail_output(output) ||
        !ic_diagnostics::admits_failure_detail_output_size((*output).struct_size)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, failure_detail_slot,
                    "the output record is null or smaller than its first 1.5 size");
    }
    // The thread's own storage, read on its thread.
    const detail::FailureSnapshot& source = detail::thread_failure_snapshot();
    gf_failure_detail complete{};
    complete.struct_size = sizeof(gf_failure_detail);
    complete.status = source.status;
    complete.sequence = source.status == 0 ? 0U : source.sequence;
    complete.flags = GF_FAILURE_DETAIL_FLAGS_NONE;
    if (source.status != 0) {
        complete.type_size = source.type_size;
        complete.trace_count = source.trace_count;
        std::memcpy(complete.type, source.type.data(), source.type.size());
        for (std::uint32_t index = 0U; index < source.trace_count; ++index) {
            complete.trace[index] = source.trace[index];
        }
        if (source.frames_lost_at_park) {
            complete.flags = complete.flags | GF_FAILURE_DETAIL_FLAGS_FRAMES_LOST_AT_PARK;
        }
    }
    // The fields after struct_size that the caller's record holds; struct_size
    // and any later bytes stay as the caller set them (abi_records.hpp).
    const std::size_t skipped = sizeof(std::uint32_t);
    const std::size_t known = sizeof(gf_failure_detail);
    const std::size_t written = (*output).struct_size < known ? (*output).struct_size : known;
    unsigned char* destination = reinterpret_cast<unsigned char*>(output);
    const unsigned char* bytes = reinterpret_cast<const unsigned char*>(&complete);
    std::memcpy(destination + skipped, bytes + skipped, written - skipped);
    return GF_STATUS_OK;
}

constexpr gf_diagnostics_table table{
    .struct_size = sizeof(gf_diagnostics_table),
    .abi_minor = GF_ABI_MINOR,
    .shadow_frames = &diagnostics_shadow_frames,
    .set_invalidation_overlay = &diagnostics_set_invalidation_overlay,
    .invalidation_overlay = &diagnostics_invalidation_overlay,
    .failure_snapshot = &diagnostics_failure_snapshot,
    .clear_failure_snapshot = &diagnostics_clear_failure_snapshot,
    .set_exception_reflection = &diagnostics_set_exception_reflection,
    .exception_reflection = &diagnostics_exception_reflection,
    .raise_native_exception = &diagnostics_raise_native_exception,
    .failure_detail = &diagnostics_failure_detail,
    .set_diagnostic_overlay = &diagnostics_set_diagnostic_overlay,
    .toggle_diagnostic_overlay = &diagnostics_toggle_diagnostic_overlay,
};

} // namespace

const gf_diagnostics_table& diagnostics_table() noexcept {
    return table;
}

} // namespace gui_forms::abi1
