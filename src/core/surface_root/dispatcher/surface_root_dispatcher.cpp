#include "../../control/control/control_tree_access.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "../../dispatcher/state/dispatcher_state.hpp"
#include "../../failure/fail_fast.hpp"
#include "../../dispatcher/access/dispatcher_access.hpp"

#include "gui_forms/detail/fail_fast_gate.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
// Complete Window: a control's back link is still its Window (stage S1
// moves it to the surface root with the segment).
#include "gui_forms/window.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <stxlib/threads.hpp>
#include <utility>
#include <vector>

namespace gui_forms {

namespace {
void record_inline_invoke(
    const std::shared_ptr<detail::DispatcherState>& state) {
    const stxlib::ScopedLock lock((*state).mutex);
    if (!(*state).accepting) {
        throw std::logic_error("GUI.Forms dispatcher is shut down");
    }
    ++(*state).synchronous_invocations;
    ++(*state).inline_invocations;
}

// The control a work item belongs to. The dispatcher keeps only the
// owner's DispatchOwner base (D11); Control is the one class deriving from
// it (its constructor is protected and nothing else names it as a base), so
// the downcast is exact. The one place the root turns an owner back into
// its control.
const Control& control_of_owner(const detail::DispatchOwner& owner) noexcept {
    const Control& control = static_cast<const Control&>(owner);
    return control;
}

} // namespace

DispatchOperation SurfaceRoot::begin_invoke(std::function<void()> callback) {
    return detail::post_dispatch(dispatcher_state_, {}, false,
                                 std::move(callback));
}

DispatchOperation SurfaceRoot::begin_invoke(const Control::Ptr& owner,
                                       std::function<void()> callback) {
    if (!owner) {
        throw std::invalid_argument(
            "GUI.Forms owned BeginInvoke requires a control");
    }
    return detail::post_dispatch(dispatcher_state_, owner, true,
                                 std::move(callback));
}

void SurfaceRoot::invoke(std::function<void()> callback) {
    if (!callback) {
        throw std::invalid_argument("GUI.Forms Invoke requires a callback");
    }
    if (check_access()) {
        record_inline_invoke(dispatcher_state_);
        // Invoke rethrows the callback's std::exception on the calling
        // thread, as documented (relayed through the gate).
        detail::call_out_last_relaying("surface_root.invoke", callback);
        return;
    }
    DispatchOperation operation = detail::post_dispatch(
        dispatcher_state_, {}, false, std::move(callback), true);
    detail::DispatchOperationAccess::wait_and_rethrow(operation);
}

void SurfaceRoot::invoke(const Control::Ptr& owner,
                    std::function<void()> callback) {
    if (!owner) {
        throw std::invalid_argument("GUI.Forms owned Invoke requires a control");
    }
    if (!callback) {
        throw std::invalid_argument("GUI.Forms Invoke requires a callback");
    }
    if (check_access()) {
        if (!(*owner).is_alive() || !detail::ControlTreeAccess::indexed_by(*owner, segment())) {
            throw std::logic_error(
                "GUI.Forms owned Invoke requires an attached live control");
        }
        record_inline_invoke(dispatcher_state_);
        detail::call_out_last_relaying("surface_root.invoke", callback);
        return;
    }
    DispatchOperation operation = detail::post_dispatch(
        dispatcher_state_, owner, true, std::move(callback), true);
    detail::DispatchOperationAccess::wait_and_rethrow(operation);
}

DispatchDrainResult SurfaceRoot::drain_posted_work(std::size_t maximum_callbacks) {
    require_root_thread("posted callback drain");
    if (maximum_callbacks == 0U ||
        maximum_callbacks > maximum_callbacks_per_dispatch_turn) {
        throw std::invalid_argument(
            "GUI.Forms dispatch turn callback bound is invalid");
    }

    // The turn is a FIFO snapshot: the work queued now, up to the bound, by
    // its last post sequence. Each item leaves the queue only when it runs,
    // so a callback that runs a nested loop (a modal dialog) leaves the rest
    // of the turn queued, where the nested loop's turns reach it; taken out
    // as one batch, it waited behind the nested loop (round 3: an MCP act's
    // step behind Plan Paint's modal Resize dialog).
    std::uint64_t last_sequence = 0U;
    {
        const stxlib::ScopedLock lock((*dispatcher_state_).mutex);
        (*dispatcher_state_).wake_pending = false;
        const std::size_t count = std::min(
            maximum_callbacks, (*dispatcher_state_).queue.size());
        if (count != 0U) last_sequence = (*(*dispatcher_state_).queue[count - 1U]).sequence;
    }

    DispatchDrainResult result;
    while (last_sequence != 0U) {
        std::shared_ptr<gui_forms::detail::DispatchWork> work;
        {
            const stxlib::ScopedLock lock((*dispatcher_state_).mutex);
            if ((*dispatcher_state_).queue.empty() ||
                (*(*dispatcher_state_).queue.front()).sequence > last_sequence) {
                break;
            }
            // Work still queued behind this callback keeps a wake pending
            // while it runs: if it enters a nested loop, that loop's turns
            // drain the queue. The wake this turn answered covered work
            // posted before it, and nothing else would wake the nested loop
            // for that work. Asked before the pop.
            if ((*dispatcher_state_).queue.size() > 1U && (*dispatcher_state_).accepting &&
                (*dispatcher_state_).wake && !(*dispatcher_state_).wake_pending) {
                // The drain is the host's own turn: a wake that throws here
                // has no caller to reach, a defect stopped at the gate.
                detail::call_failing_fast("dispatcher.drain_wake", &detail::wake_host_locked, *dispatcher_state_);
            }
            work = std::move((*dispatcher_state_).queue.front());
            (*dispatcher_state_).queue.pop_front();
        }
        DispatchOperationState expected = DispatchOperationState::pending;
        if (!(*work).state.compare_exchange(
                expected, DispatchOperationState::running,
                stxlib::MemoryOrder::acquire_release, stxlib::MemoryOrder::acquire)) {
            if (expected == DispatchOperationState::cancelled) {
                ++result.cancelled;
                (*work).callback = {};
            }
            continue;
        }

        // Held for the callback, as the control was before D11: the same
        // control block, so the owner stays alive while its work runs.
        const std::shared_ptr<const detail::DispatchOwner> owner = (*work).owner.lock();
        if ((*work).requires_owner &&
            (!owner || !control_of_owner(*owner).is_alive() ||
             !detail::ControlTreeAccess::indexed_by(control_of_owner(*owner), segment()))) {
            (*work).callback = {};
            (*work).state.store(DispatchOperationState::cancelled,
                              stxlib::MemoryOrder::release);
            (*work).state.notify_all();
            ++result.cancelled;
            continue;
        }

        try {
            // Moving a std::function need not empty its source (libc++
            // copies a callable kept in its small buffer), so the work item
            // is emptied explicitly: a completed operation must not keep the
            // callable, or what it owns, alive.
            std::function<void()> callback = std::move((*work).callback);
            (*work).callback = {};
            callback();
            (*work).state.store(DispatchOperationState::completed,
                              stxlib::MemoryOrder::release);
            (*work).state.notify_all();
            ++result.invoked;
        } catch (...) {
            // Published by the release store of `faulted` below.
            (*work).fault = std::current_exception();
            (*work).callback = {};
            (*work).state.store(DispatchOperationState::faulted,
                              stxlib::MemoryOrder::release);
            (*work).state.notify_all();
            ++result.faulted;
        }
        metrics_.record_callback_emitted();
    }

    {
        const stxlib::ScopedLock lock((*dispatcher_state_).mutex);
        (*dispatcher_state_).invoked += result.invoked;
        (*dispatcher_state_).cancelled += result.cancelled;
        (*dispatcher_state_).faulted += result.faulted;

        // Explicitly cancelled work that was beyond this turn's snapshot does
        // not consume future dispatch capacity.
        for (detail::DispatcherState::Queue::iterator current =
                 (*dispatcher_state_).queue.begin();
             current != (*dispatcher_state_).queue.end();) {
            if ((*(*current)).state.load(stxlib::MemoryOrder::acquire) ==
                DispatchOperationState::cancelled) {
                (*(*current)).callback = {};
                current = (*dispatcher_state_).queue.erase(current);
                ++(*dispatcher_state_).cancelled;
                ++result.cancelled;
            } else {
                ++current;
            }
        }

        result.remaining = (*dispatcher_state_).queue.size();
        if ((*dispatcher_state_).accepting && result.remaining != 0U &&
            (*dispatcher_state_).wake && !(*dispatcher_state_).wake_pending) {
            detail::call_failing_fast("dispatcher.drain_wake", &detail::wake_host_locked, *dispatcher_state_);
        }
        result.wake_requested = (*dispatcher_state_).wake_pending;
    }
    return result;
}

DispatcherSnapshot SurfaceRoot::dispatcher_snapshot() const noexcept {
    if (!dispatcher_state_) return {};
    const stxlib::ScopedLock lock((*dispatcher_state_).mutex);
    return {
        (*dispatcher_state_).posted,
        (*dispatcher_state_).invoked,
        (*dispatcher_state_).cancelled,
        (*dispatcher_state_).faulted,
        (*dispatcher_state_).wake_requests,
        (*dispatcher_state_).coalesced_wakes,
        (*dispatcher_state_).synchronous_invocations,
        (*dispatcher_state_).inline_invocations,
        (*dispatcher_state_).marshalled_invocations,
        (*dispatcher_state_).queue.size(),
        (*dispatcher_state_).maximum_pending,
        (*dispatcher_state_).teardown_refusals,
        (*dispatcher_state_).accepting,
        (*dispatcher_state_).wake_pending,
    };
}

void SurfaceRoot::set_dispatch_wake_handler(std::function<void()> wake_handler) {
    require_root_thread("dispatcher wake-handler mutation");
    {
        const stxlib::ScopedLock lock((*dispatcher_state_).mutex);
        if (!wake_handler) {
            bool synchronous_waiter{};
            for (const std::shared_ptr<detail::DispatchWork>& work :
                 (*dispatcher_state_).queue) {
                if ((*work).synchronous &&
                    (*work).state.load(stxlib::MemoryOrder::acquire) ==
                        DispatchOperationState::pending) {
                    synchronous_waiter = true;
                    break;
                }
            }
            if (synchronous_waiter) {
                throw std::logic_error(
                    "GUI.Forms cannot remove a host wake handler while a "
                    "synchronous Invoke is pending");
            }
        }
        (*dispatcher_state_).wake = std::move(wake_handler);
        (*dispatcher_state_).wake_pending = false;
        if ((*dispatcher_state_).accepting && !(*dispatcher_state_).queue.empty() &&
            (*dispatcher_state_).wake) {
            detail::wake_host_locked(*dispatcher_state_);
        }
    }
}

void SurfaceRoot::begin_dispatcher_teardown() noexcept {
    if (!dispatcher_state_) return;
    const stxlib::ScopedLock lock((*dispatcher_state_).mutex);
    (*dispatcher_state_).closing = true;
    // No host is woken from here on: the host may be going too. Work posted
    // during the teardown is queued and then cancelled by the shutdown that
    // ends it.
    (*dispatcher_state_).wake = {};
    (*dispatcher_state_).wake_pending = false;
}

void SurfaceRoot::close_dispatcher() noexcept {
    if (!dispatcher_state_) return;
    std::deque<std::shared_ptr<detail::DispatchWork>> pending;
    {
        const stxlib::ScopedLock lock((*dispatcher_state_).mutex);
        if (!(*dispatcher_state_).accepting) return;
        (*dispatcher_state_).accepting = false;
        (*dispatcher_state_).wake_pending = false;
        (*dispatcher_state_).wake = {};
        pending.swap((*dispatcher_state_).queue);
    }
    std::uint64_t cancelled = 0U;
    for (const std::shared_ptr<gui_forms::detail::DispatchWork>& work : pending) {
        DispatchOperationState expected = DispatchOperationState::pending;
        if ((*work).state.compare_exchange(
                expected, DispatchOperationState::cancelled,
                stxlib::MemoryOrder::acquire_release, stxlib::MemoryOrder::acquire)) {
            (*work).callback = {};
            (*work).state.notify_all();
            ++cancelled;
        }
    }
    if (cancelled != 0U) {
        const stxlib::ScopedLock lock((*dispatcher_state_).mutex);
        (*dispatcher_state_).cancelled += cancelled;
    }
}

// The root's dispatcher handle (made through DispatcherHandleAccess; the
// handle's own members are in dispatcher_handle.cpp).
WindowDispatcher SurfaceRoot::dispatcher() const {
    WindowDispatcher handle = detail::DispatcherHandleAccess::make(dispatcher_state_);
    return handle;
}

} // namespace gui_forms
