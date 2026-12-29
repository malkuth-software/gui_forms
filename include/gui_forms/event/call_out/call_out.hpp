#pragma once

// The one call-out.
//
// Every place GUI.Forms runs application code goes through this header: an
// event's handlers (Event::emit, emit_delivering), a control's overridable
// handlers and paint routines, layout callbacks, and the C ABI's callbacks.
// The caller names what it is (CallOutCaller: a component, a window, or
// both); the call returns, [[nodiscard]], whether the caller survived the
// application code. A caller that did not survive touches nothing of
// itself afterwards: its storage may be gone.
//
// The tail forms (call_out_last, call_out_last_to) are for a call-out after
// which the caller uses nothing of itself: the statement after one is the
// end of the function or a return of nothing the caller owns. They hold no
// token; tools/check_call_outs.py checks the statement that follows.
//
// A raw invocation of application code anywhere else (an emit, a
// delegate's call, an overridable handler of Control called directly:
// on_*, measure, arrange) fails tools/check_call_outs.py.
//
// What survived means: the caller's storage still exists. A component
// carries a lifetime cell (Component::lifetime_cell_, made on its first
// call-out), cleared by its destructor; a window's lifetime (WindowLifetime)
// names the window until the window's destructor clears it. A disposed but
// living component survived; the caller checks is_alive() itself where a
// disposed state matters.
//
// Execution: the caller's thread (the root's, for a window or control).

#include "gui_forms/component/component/component.hpp"
#include "gui_forms/detail/fail_fast_gate.hpp"
#include "gui_forms/event/delegate/delegate.hpp"
#include "gui_forms/event/event/event.hpp"
#include "gui_forms/scheduler/types/scheduler_types.hpp"

#include <exception>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

namespace gui_forms {
class Window;
} // namespace gui_forms

namespace gui_forms::detail {

// A delegate goes through its own forms below, never the generic ones.
template <typename Type>
inline constexpr bool is_delegate_v = false;

template <typename... DelegateArguments>
inline constexpr bool is_delegate_v<Delegate<DelegateArguments...>> = true;

class GUI_FORMS_API CallOutCaller final {
public:
    CallOutCaller() noexcept = default;

    // The component `component` (a control, a timer, a binding source...).
    // Makes its lifetime cell on first use (one allocation per component).
    [[nodiscard]] static CallOutCaller of(const Component& component);
    // The window or sub-surface whose lifetime is `lifetime` and which
    // `presenting` named when the call-out began (SurfaceRoot's
    // presenting window; null for a root presented otherwise).
    [[nodiscard]] static CallOutCaller of_window(const std::shared_ptr<WindowLifetime>& lifetime,
                                                 const Window* presenting) noexcept;
    // This caller and the component `component` both: survived only while
    // both do (a window's call-out into one of its controls, whose state the
    // window reads afterwards).
    [[nodiscard]] CallOutCaller with(const Component& component) const;

    // A caller that application code cannot destroy during the call: a
    // value its own caller holds across it (a registry or resolver on the
    // stack or in an object the caller keeps), or a free function holding
    // nothing. Always survives; the site's comment says who holds it.
    [[nodiscard]] static CallOutCaller held_by_caller() noexcept { return CallOutCaller{}; }

    // Whether everything the caller names still exists.
    [[nodiscard]] bool survived() const noexcept;

private:
    std::shared_ptr<const ComponentLifetime> component_{};
    std::shared_ptr<const ComponentLifetime> second_{};
    std::shared_ptr<const WindowLifetime> window_{};
    const Window* presenting_{};
    bool names_window_{};
};

// The survival token (audit 2026-12-20, the CALLER group): how code reaches
// its target after it has run application code through a member call that
// returns nothing of survival (a raiser such as Window::release_pointer, a
// focus move, a property write whose handlers run at once). Each step
// after such a call takes the target again through reach(), which is null
// once anything the caller names is gone, so "gone" is a value every step
// handles and no step can forget the test. A position held across a
// call-out is not kept in the token: it is an identity looked up again
// through the reached target.
template <typename Target>
class [[nodiscard]] Survival final {
public:
    Survival(const CallOutCaller& caller, Target& target) noexcept : caller_(caller), target_(&target) {}

    // The target while everything the caller names exists; null after.
    [[nodiscard]] Target* reach() const noexcept {
        if (!caller_.survived()) {
            return nullptr;
        }
        return target_;
    }
    [[nodiscard]] bool survived() const noexcept { return caller_.survived(); }
    [[nodiscard]] const CallOutCaller& caller() const noexcept { return caller_; }

private:
    CallOutCaller caller_;
    Target* target_;
};

// A component's token: the component itself as the caller.
template <typename Target>
[[nodiscard]] Survival<Target> survival_of(Target& component) {
    const Survival<Target> token(CallOutCaller::of(component), component);
    return token;
}

// Raises `event` with `arguments` (Event::emit); whether `caller` survived.
// The arguments take the event's own parameter types (not deduced), as
// Event::emit does, so a braced argument names the event's type.
template <typename... EventArguments>
[[nodiscard]] bool call_out(const CallOutCaller& caller, Event<EventArguments...>& event,
                            std::type_identity_t<EventArguments>... arguments) {
    event.emit(std::forward<EventArguments>(arguments)...);
    const bool survived = caller.survived();
    return survived;
}

// As call_out, through Event::emit_delivering: a handler's std::exception is
// rethrown here for the caller to deliver (the caller then did survive).
template <typename... EventArguments>
[[nodiscard]] bool call_out_delivering(const CallOutCaller& caller, Event<EventArguments...>& event,
                                       std::type_identity_t<EventArguments>... arguments) {
    event.emit_delivering(std::forward<EventArguments>(arguments)...);
    const bool survived = caller.survived();
    return survived;
}

// Runs application code that is not an event: an overridable handler, a
// paint routine, a layout callback, an ABI callback (`function` invoked
// with `arguments`, as std::invoke); whether `caller` survived. The
// function's own result, where it has one, is written to `*result` by the
// overload below.
template <typename Function, typename... Passed>
    requires std::is_invocable_v<Function, Passed...> && (!is_delegate_v<std::remove_cvref_t<Function>>)
[[nodiscard]] bool call_out_to(const CallOutCaller& caller, Function&& function, Passed&&... arguments) {
    std::invoke(std::forward<Function>(function), std::forward<Passed>(arguments)...);
    const bool survived = caller.survived();
    return survived;
}

template <typename Result, typename Function, typename... Passed>
    requires std::is_invocable_v<Function, Passed...> && (!is_delegate_v<std::remove_cvref_t<Function>>)
[[nodiscard]] bool call_out_for(const CallOutCaller& caller, Result& result, Function&& function,
                                Passed&&... arguments) {
    result = std::invoke(std::forward<Function>(function), std::forward<Passed>(arguments)...);
    const bool survived = caller.survived();
    return survived;
}

// A delegate's target (the delegate's own call-out, behind its gate);
// whether `caller` survived. The arguments take the delegate's parameter
// types, as the delegate does.
template <typename... DelegateArguments>
[[nodiscard]] bool call_out_to(const CallOutCaller& caller, const Delegate<DelegateArguments...>& delegate,
                               std::type_identity_t<DelegateArguments>... arguments) {
    return delegate(caller, std::forward<DelegateArguments>(arguments)...);
}

// As call_out_to for a delegate, through Delegate::call_delivering: a
// std::exception from the target is kept in `delivered` (passed empty) for
// the caller to deliver through its contract's channel.
template <typename... DelegateArguments>
[[nodiscard]] bool call_out_delivering(const CallOutCaller& caller, const Delegate<DelegateArguments...>& delegate,
                                       std::exception_ptr& delivered,
                                       std::type_identity_t<DelegateArguments>... arguments) {
    return delegate.call_delivering(caller, delivered, std::forward<DelegateArguments>(arguments)...);
}

// Runs application code held as a callable object (a timer's callback, a
// live surface's handler) behind the fail-fast gate at `site`
// (call_object_refusing: a refusal from it is noted for the turn, any other
// exception ends the process); whether `caller` survived.
template <typename Target, typename... Arguments>
[[nodiscard]] bool call_out_gated(const CallOutCaller& caller, const GateSite site, Target& target,
                                  Arguments&... arguments) noexcept {
    call_object_refusing(site, target, arguments...);
    const bool survived = caller.survived();
    return survived;
}

// As call_out_gated, for a target that returns a value: written to `result`.
template <typename Result, typename Target, typename... Arguments>
[[nodiscard]] bool call_out_gated_for(const CallOutCaller& caller, Result& result, const GateSite site, Target& target,
                                      Arguments&... arguments) noexcept(std::is_nothrow_move_assignable_v<Result>) {
    result = call_object_failing_fast(site, target, arguments...);
    const bool survived = caller.survived();
    return survived;
}

// As call_out_gated, through call_object_relaying: a std::exception from the
// target is rethrown here for the caller to deliver (the caller survived).
template <typename Target, typename... Arguments>
[[nodiscard]] bool call_out_relaying(const CallOutCaller& caller, const GateSite site, Target& target,
                                     Arguments&... arguments) {
    call_object_relaying(site, target, arguments...);
    const bool survived = caller.survived();
    return survived;
}

template <typename Result, typename Target, typename... Arguments>
[[nodiscard]] bool call_out_relaying_for(const CallOutCaller& caller, Result& result, const GateSite site,
                                         Target& target, Arguments&... arguments) {
    result = call_object_relaying(site, target, arguments...);
    const bool survived = caller.survived();
    return survived;
}

// The held and tail gated forms take their arguments as given (a temporary
// too) and pass them on as lvalues, as the gate does.
//
// The held forms: application code called from a caller that the code
// cannot destroy (CallOutCaller::held_by_caller: a value its own caller
// holds across the call, or a free function or functor holding nothing of
// its own). No token; each site says who holds the caller.
template <typename... EventArguments>
void call_out_held(Event<EventArguments...>& event, std::type_identity_t<EventArguments>... arguments) {
    event.emit(std::forward<EventArguments>(arguments)...);
}

template <typename... EventArguments>
void call_out_held_delivering(Event<EventArguments...>& event, std::type_identity_t<EventArguments>... arguments) {
    event.emit_delivering(std::forward<EventArguments>(arguments)...);
}

// Application code that is not an event (an overridable handler, a layout
// callback, a delegate) from a held caller; gives the function's result.
template <typename Function, typename... Passed>
    requires std::is_invocable_v<Function, Passed...> && (!is_delegate_v<std::remove_cvref_t<Function>>)
std::invoke_result_t<Function, Passed...> call_out_held_to(Function&& function, Passed&&... arguments) {
    return std::invoke(std::forward<Function>(function), std::forward<Passed>(arguments)...);
}

template <typename... DelegateArguments>
void call_out_held_to(const Delegate<DelegateArguments...>& delegate,
                      std::type_identity_t<DelegateArguments>... arguments) {
    static_cast<void>(delegate(std::forward<DelegateArguments>(arguments)...));
}

template <typename... DelegateArguments>
void call_out_held_delivering(const Delegate<DelegateArguments...>& delegate, std::exception_ptr& delivered,
                              std::type_identity_t<DelegateArguments>... arguments) {
    static_cast<void>(delegate.call_delivering(delivered, std::forward<DelegateArguments>(arguments)...));
}

template <typename Target, typename... Arguments>
std::invoke_result_t<Target&, Arguments&...> call_out_held_gated(const GateSite site, Target& target,
                                                                 Arguments&&... arguments) noexcept {
    return call_object_failing_fast(site, target, arguments...);
}

template <typename Target, typename... Arguments>
std::invoke_result_t<Target&, Arguments&...> call_out_held_relaying(const GateSite site, Target& target,
                                                                    Arguments&&... arguments) {
    return call_object_relaying(site, target, arguments...);
}

// The tail forms: nothing of the caller is used after them (the header).
// call_out_last_to, call_out_last_gated and call_out_last_relaying give the
// target's result, which the caller may return
// (`return call_out_last_to(&Control::measure, child, available);`).
template <typename... EventArguments>
void call_out_last(Event<EventArguments...>& event, std::type_identity_t<EventArguments>... arguments) {
    event.emit(std::forward<EventArguments>(arguments)...);
}

template <typename... EventArguments>
void call_out_last_delivering(Event<EventArguments...>& event, std::type_identity_t<EventArguments>... arguments) {
    event.emit_delivering(std::forward<EventArguments>(arguments)...);
}

template <typename Function, typename... Passed>
    requires std::is_invocable_v<Function, Passed...> && (!is_delegate_v<std::remove_cvref_t<Function>>)
std::invoke_result_t<Function, Passed...> call_out_last_to(Function&& function, Passed&&... arguments) {
    return std::invoke(std::forward<Function>(function), std::forward<Passed>(arguments)...);
}

template <typename... DelegateArguments>
void call_out_last_to(const Delegate<DelegateArguments...>& delegate,
                      std::type_identity_t<DelegateArguments>... arguments) {
    static_cast<void>(delegate(std::forward<DelegateArguments>(arguments)...));
}

template <typename Target, typename... Arguments>
std::invoke_result_t<Target&, Arguments&...> call_out_last_gated(const GateSite site, Target& target,
                                                                 Arguments&&... arguments) noexcept {
    return call_object_failing_fast(site, target, arguments...);
}

template <typename Target, typename... Arguments>
std::invoke_result_t<Target&, Arguments&...> call_out_last_relaying(const GateSite site, Target& target,
                                                                    Arguments&&... arguments) {
    return call_object_relaying(site, target, arguments...);
}

} // namespace gui_forms::detail
