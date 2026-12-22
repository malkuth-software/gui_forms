// GF_TABLE_DISPATCH: callbacks posted to the UI thread, and a callback's
// failure given back to its client. See gf_abi.h.

#include "abi_tables.hpp"

#include "../failure/abi_callback_failure.hpp"
#include "../registry/abi_registry.hpp"
#include "../ic/abi_dispatch_ic_checks.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"


#include <cstdint>
#include <memory>

namespace gui_forms::abi1 {
namespace {

constexpr SlotIdentity begin_invoke_slot{GF_TABLE_DISPATCH, 0U};
constexpr SlotIdentity run_pending_slot{GF_TABLE_DISPATCH, 1U};

gf_status dispatch_begin_invoke_body(gf_object target, const gf_callback* callback) {
    gf_callback copy{};
    const gf_status read = read_callback(callback, begin_invoke_slot, copy);
    if (read != GF_STATUS_OK) {
        return read;
    }
    // The binding goes to the target's thread and may outlive a ManagedThread
    // that posts it: the process heap's.
    std::unique_ptr<CallbackBinding> binding;
    {
        const gui_forms::detail::ProcessMemoryScope process;
        binding = std::make_unique<CallbackBinding>(copy);
    }
    gf_status posted = GF_STATUS_INVALID_STATE;
    try {
        posted = registry().post(target, binding, begin_invoke_slot);
    } catch (...) {
        // Not queued (post moves the binding only once it is): the
        // caller keeps the callback, and no release follows (N34).
        if (binding) {
            (*binding).disarm();
        }
        throw;
    }
    if (posted != GF_STATUS_OK && binding) {
        // Not taken: the caller keeps the callback.
        (*binding).disarm();
    }
    return posted;
}

gf_status GF_CALL dispatch_begin_invoke(gf_object target, const gf_callback* callback) noexcept {
    return call_slot(begin_invoke_slot, dispatch_begin_invoke_body, target, callback);
}

gf_status dispatch_run_pending_body(std::uint64_t* invoked) {
    if (!ic_dispatch::admits_run_pending_invoked(invoked)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, run_pending_slot, "run_pending needs an output");
    }
    const gf_status entered = registry().enter_ui(run_pending_slot, false);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    *invoked = registry().run_posted(maximum_posted_callbacks);
    return GF_STATUS_OK;
}

gf_status GF_CALL dispatch_run_pending(std::uint64_t* invoked) noexcept {
    return call_slot(run_pending_slot, dispatch_run_pending_body, invoked);
}

// A callback's failure (since 1.13). These four are not library calls in the
// sense they report on: they go through no slot gate, so they neither drop
// the failure of the call that returned last nor change the thread's error
// detail. None throws.

gf_status GF_CALL dispatch_callback_failed(gf_callback_failure* failure) noexcept {
    if (!ic_dispatch::admits_callback_failed_failure(failure)) {
        return GF_STATUS_INVALID_ARGUMENT;
    }
    const gf_status kept = keep_callback_failure(*failure);
    return kept;
}

gf_status GF_CALL dispatch_take_callback_failure(const void* owner, void** exception,
                                                 std::uint64_t* report) noexcept {
    if (!ic_dispatch::admits_take_callback_failure_outputs(owner, exception)) {
        return GF_STATUS_INVALID_ARGUMENT;
    }
    const gf_status taken = take_returned_failure(owner, exception, report);
    return taken;
}

gf_status GF_CALL dispatch_write_failure_report(std::uint64_t report) noexcept {
    const gf_status written = write_failure_report(report);
    return written;
}

gf_status GF_CALL dispatch_failure_route(gf_failure_route* route) noexcept {
    if (!ic_dispatch::admits_failure_route_route(route)) {
        return GF_STATUS_INVALID_ARGUMENT;
    }
    *route = failure_route();
    return GF_STATUS_OK;
}

constexpr gf_dispatch_table table{
    .struct_size = sizeof(gf_dispatch_table),
    .abi_minor = GF_ABI_MINOR,
    .begin_invoke = &dispatch_begin_invoke,
    .run_pending = &dispatch_run_pending,
    .callback_failed = &dispatch_callback_failed,
    .take_callback_failure = &dispatch_take_callback_failure,
    .write_failure_report = &dispatch_write_failure_report,
    .failure_route = &dispatch_failure_route,
};

} // namespace

const gf_dispatch_table& dispatch_table() noexcept {
    return table;
}

} // namespace gui_forms::abi1
