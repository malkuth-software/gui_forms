#include "../../control/control/control_tree_access.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "../../dispatcher/state/dispatcher_state.hpp"
#include "../../failure/fail_fast.hpp"
#include "../../image/picture_decode_queue.hpp"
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
    if (!(*state).accepting()) {
        throw std::logic_error("GUI.Forms dispatcher is shut down");
    }
    (*state).synchronous_invocations.add();
    (*state).inline_invocations.add();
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

    // The turn is a FIFO snapshot: the work posted now, up to the bound, by
    // the order the root took it in. Each item leaves the held list only
    // when it runs, so a callback that runs a nested loop (a modal dialog)
    // leaves the rest of the turn held, where the nested loop's turns reach
    // it; taken out as one batch, it waited behind the nested loop (round
    // 3: an MCP act's step behind Plan Paint's modal Resize dialog).
    // A callback may close and destroy this window (a window that posts its
    // own disposal): the state is held by the turn, so the queue outlives
    // the root, and the turn ends at once when the window is gone, touching
    // nothing of the root (call_out.hpp: a caller that did not survive
    // touches nothing of itself).
    const std::shared_ptr<detail::DispatcherState> held_state = dispatcher_state_;
    detail::DispatcherState& state = *held_state;
    detail::DispatchPostQueue& posts = state.posts;
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    posts.take();
    const std::size_t count = std::min(maximum_callbacks, posts.held());
    const std::uint64_t last_ordinal = count != 0U ? posts.ordinal_at(count - 1U) : 0U;

    DispatchDrainResult result;
    while (last_ordinal != 0U) {
        const detail::DispatchWork* const next = posts.front();
        if (next == nullptr || (*next).taken_ordinal > last_ordinal) {
            break;
        }
        // Work still held behind this callback keeps a wake asked while it
        // runs: if it enters a nested loop, that loop's turns drain it. The
        // wake this turn answered covered work posted before it, and
        // nothing else would wake the nested loop for that work. Asked
        // before the pop. The drain is the host's own turn: a wake that
        // throws here has no caller to reach, a defect stopped at the gate.
        if (posts.held() > 1U && state.accepting() && posts.ask_wake()) {
            detail::call_failing_fast("dispatcher.drain_wake", &detail::wake_host, state);
        }
        const std::shared_ptr<gui_forms::detail::DispatchWork> work = posts.pop_front();
        DispatchOperationState expected = DispatchOperationState::pending;
        if (!(*work).state.compare_exchange(
                expected, DispatchOperationState::running,
                stxlib::MemoryOrder::acquire_release, stxlib::MemoryOrder::acquire)) {
            if (expected == DispatchOperationState::cancelled) {
                // A post that withdrew its work failed as a whole: counted
                // nowhere.
                if ((*work).withdrawn.load(stxlib::MemoryOrder::relaxed) == 0U) {
                    ++result.cancelled;
                }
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
            // The work runs on the path it was posted on, and only that
            // one (M6): a post made by the model's act is the model's, any
            // other post the program's, even inside the act's nested loop.
            const detail::ModelCauseScope cause((*work).model_cause);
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
        if ((*lifetime).window != presenting) {
            state.invoked.add(result.invoked);
            state.cancelled.add(result.cancelled);
            state.faulted.add(result.faulted);
            result.remaining = posts.pending();
            return result;
        }
        metrics_.record_callback_emitted();
    }

    state.invoked.add(result.invoked);
    state.cancelled.add(result.cancelled);
    state.faulted.add(result.faulted);
    // The pictures this turn's work asked for (load_png_async, such as the
    // files that arrived together) go to the decode queue now, before the
    // frame this turn leads to; the flush posted with the first of them
    // then finds none.
    if (held_decodes_) {
        detail::flush_picture_decodes(*held_decodes_);
    }
    // Explicitly cancelled work beyond this turn's snapshot does not
    // consume future dispatch capacity.
    const std::size_t removed = posts.remove_cancelled();
    state.cancelled.add(removed);
    result.cancelled += removed;
    result.remaining = posts.pending();
    if (state.accepting() && result.remaining != 0U && posts.ask_wake()) {
        detail::call_failing_fast("dispatcher.drain_wake", &detail::wake_host, state);
    }
    result.wake_requested = posts.wake_asked();
    return result;
}

DispatcherSnapshot SurfaceRoot::dispatcher_snapshot() const noexcept {
    if (!dispatcher_state_) {
        return {};
    }
    const detail::DispatcherState& state = *dispatcher_state_;
    return {
        state.posted.load(),
        state.invoked.load(),
        state.cancelled.load(),
        state.faulted.load(),
        state.wake_requests.load(),
        state.coalesced_wakes.load(),
        state.synchronous_invocations.load(),
        state.inline_invocations.load(),
        state.marshalled_invocations.load(),
        state.posts.pending(),
        static_cast<std::size_t>(state.maximum_pending.load()),
        state.teardown_refusals.load(),
        state.accepting(),
        state.posts.wake_asked(),
    };
}

void SurfaceRoot::set_dispatch_wake_handler(std::function<void()> wake_handler) {
    // Root thread only, by contract: a call elsewhere is a defect, ended at
    // its own site.
    if (!check_access()) {
        detail::fail_fast("dispatcher.wake_handler_off_root_thread",
                          "GUI.Forms: set_dispatch_wake_handler called off the window's root thread");
    }
    detail::DispatcherState& state = *dispatcher_state_;
    const stxlib::ScopedLock lock(state.mutex);
    // A synchronous invoke is queued under this lock (post_dispatch_outcome):
    // taken here, every one posted is held and seen.
    state.posts.take();
    if (!wake_handler && state.posts.holds_waiting_invoke()) {
        throw std::logic_error(
            "GUI.Forms cannot remove a host wake handler while a "
            "synchronous Invoke is pending");
    }
    state.wake = std::move(wake_handler);
    // The take answered any wake asked; the new handler is woken for what
    // is pending.
    if (state.accepting() && state.posts.pending() != 0U && state.posts.ask_wake()) {
        detail::wake_host_locked(state);
    }
}

void SurfaceRoot::begin_dispatcher_teardown() noexcept {
    if (!dispatcher_state_) {
        return;
    }
    const stxlib::ScopedLock lock((*dispatcher_state_).mutex);
    (*dispatcher_state_).closing_word.store(1U, stxlib::MemoryOrder::release);
    // No host is woken from here on: the host may be going too. Work posted
    // during the teardown is queued and then cancelled by the shutdown that
    // ends it.
    (*dispatcher_state_).wake = {};
}

void SurfaceRoot::close_dispatcher() noexcept {
    // Root thread only, by contract: the held list is the root's alone
    // (DispatchPostQueue), so a close elsewhere is a defect, ended at its
    // own site.
    if (!check_access()) {
        detail::fail_fast("dispatcher.close_off_root_thread",
                          "GUI.Forms: close_dispatcher called off the window's root thread");
    }
    if (!dispatcher_state_) {
        return;
    }
    detail::close_dispatcher_state(*dispatcher_state_);
}

void detail::close_dispatcher_state(DispatcherState& state) noexcept {
    if (!state.accepting()) {
        return;
    }
    {
        const stxlib::ScopedLock lock(state.mutex);
        state.wake = {};
    }
    // The seal: every later post refuses, and everything posted is held.
    state.posts.close();
    std::uint64_t cancelled = 0U;
    while (state.posts.held() != 0U) {
        const std::shared_ptr<gui_forms::detail::DispatchWork> work = state.posts.pop_front();
        DispatchOperationState expected = DispatchOperationState::pending;
        if ((*work).state.compare_exchange(
                expected, DispatchOperationState::cancelled,
                stxlib::MemoryOrder::acquire_release, stxlib::MemoryOrder::acquire)) {
            (*work).callback = {};
            (*work).state.notify_all();
            ++cancelled;
        } else if (expected == DispatchOperationState::cancelled) {
            (*work).callback = {};
        }
    }
    state.cancelled.add(cancelled);
}

// The root's dispatcher handle (made through DispatcherHandleAccess; the
// handle's own members are in dispatcher_handle.cpp).
WindowDispatcher SurfaceRoot::dispatcher() const {
    WindowDispatcher handle = detail::DispatcherHandleAccess::make(dispatcher_state_);
    return handle;
}

} // namespace gui_forms
