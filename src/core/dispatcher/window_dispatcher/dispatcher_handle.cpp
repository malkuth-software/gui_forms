#include "../access/dispatcher_access.hpp"
#include "../state/dispatcher_state.hpp"
#include "window_dispatcher_ic_checks.hpp"

#include "gui_forms/dispatcher/window_dispatcher/window_dispatcher.hpp"

#include <stdexcept>
#include <stxlib/threads.hpp>
#include <utility>

namespace gui_forms {

namespace {

namespace ic = detail::ic::window_dispatcher;

// Whether the window still accepts work: its dispatcher has not been shut
// down and its teardown has not begun.
bool accepting_work(detail::DispatcherState& state) {
    const bool accepting = state.accepting() && !state.closing();
    return accepting;
}

// Counts one inline Invoke, as Window::invoke does, when the window still
// accepts work; returns false, counting nothing, when it does not.
bool record_inline_invoke(detail::DispatcherState& state) {
    if (!state.accepting() || state.closing()) {
        return false;
    }
    state.synchronous_invocations.add();
    state.inline_invocations.add();
    return true;
}

} // namespace

WindowDispatcher::WindowDispatcher(std::shared_ptr<detail::DispatcherState> state) noexcept
    : state_(std::move(state)) {}

bool detail::post_droppable(const WindowDispatcher& dispatcher, std::function<void()> callback) {
    const std::shared_ptr<detail::DispatcherState>& state = detail::DispatcherHandleAccess::state(dispatcher);
    if (state == nullptr || !callback) {
        return false;
    }
    DispatchOperation operation;
    const detail::PostOutcome outcome =
        detail::post_dispatch_outcome(state, {}, false, std::move(callback), false, true, operation);
    return outcome == detail::PostOutcome::posted;
}

DispatchOperation WindowDispatcher::begin_invoke(std::function<void()> callback) const {
    if (!ic::admits_bound(state_ != nullptr)) {
        throw std::logic_error("GUI.Forms WindowDispatcher is bound to no window");
    }
    DispatchOperation operation =
        detail::post_dispatch(state_, {}, false, std::move(callback), false, true);
    return operation;
}

DispatchInvokeResult WindowDispatcher::invoke(std::function<void()> callback) const {
    if (!ic::admits_bound(state_ != nullptr)) {
        throw std::logic_error("GUI.Forms WindowDispatcher is bound to no window");
    }
    if (!callback) {
        throw std::invalid_argument("GUI.Forms Invoke requires a callback");
    }
    // On the UI thread the window cannot close during the call except from
    // inside the callback, so a window accepting work at the check is alive
    // when the callback starts.
    if (stxlib::current_thread() == (*state_).ui_thread) {
        if (!record_inline_invoke(*state_)) {
            return DispatchInvokeResult::window_gone;
        }
        callback();
        return DispatchInvokeResult::completed;
    }
    const DispatchOperation operation =
        detail::post_dispatch(state_, {}, false, std::move(callback), true, true);
    const DispatchOperationState final_state = detail::DispatchOperationAccess::wait_terminal(operation);
    if (final_state == DispatchOperationState::completed) {
        return DispatchInvokeResult::completed;
    }
    if (final_state == DispatchOperationState::faulted) {
        const std::exception_ptr fault = operation.exception();
        if (fault) {
            std::rethrow_exception(fault);
        }
        throw std::runtime_error("GUI.Forms synchronous Invoke faulted without an exception");
    }
    return DispatchInvokeResult::window_gone;
}

bool WindowDispatcher::window_alive() const noexcept {
    if (!state_) {
        return false;
    }
    const bool alive = accepting_work(*state_);
    return alive;
}

WindowDispatcherState WindowDispatcher::state() const noexcept {
    if (!ic::admits_bound(state_ != nullptr)) {
        return WindowDispatcherState::unbound;
    }
    if (accepting_work(*state_)) {
        return WindowDispatcherState::accepting;
    }
    return WindowDispatcherState::gone;
}

} // namespace gui_forms
