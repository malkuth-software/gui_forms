#pragma once

// gf_managed_diagnostics (C ABI 1.12) from a ManagedThread's diagnostics:
// written by the subsurfaces table's managed_diagnostics and the content
// table's program_diagnostics.

#include "gui_forms/c/gf_abi.h"

#include "abi_records.hpp"

#include <stxlib/clocks.hpp>
#include <stxlib/managed_thread.hpp>

#include <algorithm>
#include <cstdint>

namespace gui_forms::abi1 {

// gf_abi.h spells the array's extent as a literal (abi_audit's dialect);
// the macro, the array and STXlib's capacity are one number.
static_assert(GF_MANAGED_STACK_SAMPLE_CAPACITY == 16U);
static_assert(sizeof(gf_managed_diagnostics::stack_sample) / sizeof(std::uint64_t) == GF_MANAGED_STACK_SAMPLE_CAPACITY);
static_assert(GF_MANAGED_STACK_SAMPLE_CAPACITY == stxlib::managed_stack_sample_capacity);
static_assert(GF_MANAGED_STATE_ENDED == static_cast<std::uint32_t>(stxlib::ManagedThreadState::ended));
static_assert(GF_MANAGED_STATE_ABANDONED_UNSAFE ==
              static_cast<std::uint32_t>(stxlib::ManagedThreadState::abandoned_unsafe));
static_assert(GF_MANAGED_STATE_CRASHED_ABANDONED ==
              static_cast<std::uint32_t>(stxlib::ManagedThreadState::crashed_abandoned));
static_assert(GF_MANAGED_REASON_CRASH == static_cast<std::uint32_t>(stxlib::ManagedThreadReason::crash));

// The span from `from` to `to` (to now when `to` is unset), in
// nanoseconds; zero for an unset `from` or a negative span.
[[nodiscard]] inline std::uint64_t managed_span(const stxlib::IntervalTime from, const stxlib::IntervalTime to) noexcept {
    if (from.count_nanoseconds() == 0) {
        return 0U;
    }
    const stxlib::IntervalTime end = to.count_nanoseconds() == 0 ? stxlib::IntervalTime::now() : to;
    const std::int64_t span = end.count_nanoseconds() - from.count_nanoseconds();
    const std::uint64_t result = span < 0 ? 0U : static_cast<std::uint64_t>(span);
    return result;
}

[[nodiscard]] inline gf_managed_diagnostics managed_diagnostics_value(const stxlib::ManagedThreadDiagnostics& source) noexcept {
    gf_managed_diagnostics value{};
    value.state = static_cast<gf_managed_state>(source.state);
    value.reason = static_cast<gf_managed_reason>(source.reason);
    value.preempt_attempts = source.preempt_attempts;
    value.lifetime_ns = managed_span(source.started, source.finished);
    const stxlib::IntervalTime beat =
        source.last_heartbeat.count_nanoseconds() == 0 ? source.started : source.last_heartbeat;
    value.since_heartbeat_ns = managed_span(beat, source.finished);
    const std::int64_t cpu = source.cpu_time.count_nanoseconds();
    value.cpu_time_ns = cpu < 0 ? 0U : static_cast<std::uint64_t>(cpu);
    value.arena_bytes_in_use = source.arena_bytes_in_use;
    value.arena_bytes_peak = source.arena_bytes_peak;
    value.arena_bytes_committed = source.arena_bytes_committed;
    value.late_releases_dropped = source.late_releases_dropped;
    value.handles_held = source.handles_held;
    value.handles_refused = source.handles_refused;
    value.handles_closed_at_kill = source.handles_closed_at_kill;
    value.locks_broken = source.locks_broken;
    value.crash_code = source.crash_code;
    value.crash_address = static_cast<std::uint64_t>(source.crash_address);
    value.preempt_pc = static_cast<std::uint64_t>(source.preempt_pc);
    value.overrun_count = source.overrun_count;
    const std::uint32_t samples = std::min<std::uint32_t>(source.stack_sample_count, GF_MANAGED_STACK_SAMPLE_CAPACITY);
    value.stack_sample_count = samples;
    for (std::uint32_t index = 0U; index < samples; ++index) {
        value.stack_sample[index] = static_cast<std::uint64_t>(source.stack_sample[index]);
    }
    return value;
}

// Checks and writes the caller's record.
[[nodiscard]] inline gf_status write_managed_diagnostics(const stxlib::ManagedThreadDiagnostics& source,
                                                         gf_managed_diagnostics* diagnostics, SlotIdentity slot) {
    const gf_status checked = check_record(diagnostics, slot);
    if (checked != GF_STATUS_OK) {
        return checked;
    }
    const gf_managed_diagnostics value = managed_diagnostics_value(source);
    write_record(value, diagnostics);
    return GF_STATUS_OK;
}

} // namespace gui_forms::abi1
