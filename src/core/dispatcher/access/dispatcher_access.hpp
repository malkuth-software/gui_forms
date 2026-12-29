#pragma once

// The core's entries to the dispatcher's public handles (restructure plan
// section 4.5): the blocking waits of a DispatchOperation and the making of
// a WindowDispatcher, which those classes once gave Window, SurfaceRoot,
// Control and WindowDispatcher by friendship. The dispatcher names none of
// them now.
//
// Holder: the library's own Invoke paths (SurfaceRoot::invoke,
// Control::invoke, WindowDispatcher::invoke) for DispatchOperationAccess;
// SurfaceRoot::dispatcher for DispatcherHandleAccess.
//
// Rights: wait without pumping for an operation's terminal state, or wait
// and rethrow its fault (cancellation as DispatchCancelledError); make a
// handle on a dispatcher state. Nothing else of either class.
//
// Stale use: the caller holds the operation for the wait; a handle holds its
// state by shared ownership, so it may outlive the window by design. The
// functions are static, inline, one call each and keep nothing.

#include "gui_forms/dispatcher/operation/dispatch_operation.hpp"
#include "gui_forms/dispatcher/window_dispatcher/window_dispatcher.hpp"

#include <functional>
#include <memory>

namespace gui_forms::detail {

struct DispatcherState;

class DispatchOperationAccess final {
public:
    DispatchOperationAccess() = delete;

    [[nodiscard]] static DispatchOperationState wait_terminal(const DispatchOperation& operation) {
        return operation.wait_terminal();
    }
    static void wait_and_rethrow(const DispatchOperation& operation) { operation.wait_and_rethrow(); }
};

class DispatcherHandleAccess final {
public:
    DispatcherHandleAccess() = delete;

    // A handle sharing `state` (a copy of the pointer, which the handle
    // keeps).
    [[nodiscard]] static WindowDispatcher make(const std::shared_ptr<DispatcherState>& state) noexcept {
        WindowDispatcher handle(state);
        return handle;
    }
    // The state `handle` shares; null for an unbound handle.
    [[nodiscard]] static const std::shared_ptr<DispatcherState>& state(const WindowDispatcher& handle) noexcept {
        return handle.state_;
    }
};

// The library's own post of work that may be dropped (a wake, a notice):
// posts `callback` to `dispatcher`'s window and returns whether it was
// posted. A full queue, a closed dispatcher and a refusal are the false
// result, never an exception, so a post behind a fail-fast gate or on
// another thread cannot end the process for a state that clears by itself;
// each caller says what a dropped post means for it. An unbound handle is
// false. A failed host wake still throws (post_dispatch_outcome). The
// throwing WindowDispatcher::begin_invoke is the program's.
[[nodiscard]] bool post_droppable(const WindowDispatcher& dispatcher, std::function<void()> callback);

} // namespace gui_forms::detail
