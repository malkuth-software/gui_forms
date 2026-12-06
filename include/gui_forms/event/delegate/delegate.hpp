#pragma once

#include "gui_forms/detail/fail_fast_gate.hpp"

#include <concepts>
#include <exception>
#include <utility>

namespace gui_forms::detail {
class CallOutCaller;
} // namespace gui_forms::detail

namespace gui_forms {

// A Delegate binds invocation only. It neither owns nor extends the lifetime of
// its target; Event subscription and Component revocation remain separate.
// Binding stores one object/context pointer and one compile-time-selected thunk.
//
// The target is application code: the thunk calls it behind the fail-fast
// gate (gui_forms/detail/fail_fast_gate.hpp, site "delegate.callback"), so an
// exception leaving it is reported and ends the process instead of
// unwinding into the library frame that invoked the delegate (STXC A5,
// class (b)). Invoking a delegate therefore never throws, and allocates
// nothing. Where the caller's contract gives an exception a channel (a
// BackgroundWorker's work, a binding's format or parse handler, a Value's
// validating handler), the caller invokes through call_delivering instead,
// and a std::exception from the target comes back to it to deliver there.
//
// Invoking a delegate is itself a call-out (gui_forms/event/call_out/
// call_out.hpp): the library passes its caller's token
// (`delegate(caller, arguments...)`), and the call returns, [[nodiscard]],
// whether that caller survived the target, so the compiler holds every
// raise to the check. A site that cannot continue returns through its
// declared edge. The caller-less form is for application code and for a
// caller that the target cannot destroy (CallOutCaller::held_by_caller);
// it returns true.
template <typename... Arguments>
class Delegate final {
public:
    // The thunk's second parameter is null for a plain call, or where a
    // delivering call keeps a std::exception from the target.
    using Thunk = void (*)(void*, std::exception_ptr*, Arguments...) noexcept;

    constexpr Delegate() noexcept = default;

    template <typename Object, void (Object::*Method)(Arguments...)>
    [[nodiscard]] static constexpr Delegate bind(Object& object) noexcept {
        return Delegate(static_cast<void*>(&object),
                        &invoke_member<Object, Method>);
    }

    template <typename Object, void (Object::*Method)(Arguments...) const>
    [[nodiscard]] static constexpr Delegate bind(const Object& object) noexcept {
        return Delegate(static_cast<void*>(const_cast<Object*>(&object)),
                        &invoke_const_member<Object, Method>);
    }

    template <void (*Function)(Arguments...)>
    [[nodiscard]] static constexpr Delegate bind() noexcept {
        return Delegate(nullptr, &invoke_function<Function>);
    }

    [[nodiscard]] explicit constexpr operator bool() const noexcept {
        return thunk_ != nullptr;
    }

    // Runs the target; whether `caller` survived it. The caller type is a
    // template parameter only so that this header need not include
    // call_out.hpp, which includes it.
    template <std::same_as<detail::CallOutCaller> Caller>
    [[nodiscard]] bool operator()(const Caller& caller, Arguments... arguments) const noexcept {
        run(nullptr, arguments...);
        const bool survived = caller.survived();
        return survived;
    }

    // Runs the target from application code or a held caller: true.
    [[nodiscard]] bool operator()(Arguments... arguments) const noexcept {
        run(nullptr, arguments...);
        return true;
    }

    // As the call, but a std::exception the target throws is kept in
    // `delivered` (passed empty) for the caller to deliver through its
    // contract's channel; any other exception still fails fast.
    template <std::same_as<detail::CallOutCaller> Caller>
    [[nodiscard]] bool call_delivering(const Caller& caller, std::exception_ptr& delivered,
                                       Arguments... arguments) const noexcept {
        run(&delivered, arguments...);
        const bool survived = caller.survived();
        return survived;
    }

    [[nodiscard]] bool call_delivering(std::exception_ptr& delivered, Arguments... arguments) const noexcept {
        run(&delivered, arguments...);
        return true;
    }

private:
    constexpr Delegate(void* context, Thunk thunk) noexcept
        : context_(context), thunk_(thunk) {}

    void run(std::exception_ptr* const delivered, Arguments&... arguments) const noexcept {
        if (thunk_ != nullptr) {
            thunk_(context_, delivered, std::forward<Arguments>(arguments)...);
        }
    }

    // The gate's targets: the bound call, with the gate's lvalue arguments
    // passed on as the delegate's own parameters (a by-value argument moves
    // on, as it did before the gate).
    template <typename Object, void (Object::*Method)(Arguments...)>
    struct MemberCall final {
        Object* object;

        template <typename... Given>
        void operator()(Given&... given) const {
            ((*object).*Method)(std::forward<Arguments>(given)...);
        }
    };

    template <typename Object, void (Object::*Method)(Arguments...) const>
    struct ConstMemberCall final {
        const Object* object;

        template <typename... Given>
        void operator()(Given&... given) const {
            ((*object).*Method)(std::forward<Arguments>(given)...);
        }
    };

    template <void (*Function)(Arguments...)>
    struct FunctionCall final {
        template <typename... Given>
        void operator()(Given&... given) const {
            Function(std::forward<Arguments>(given)...);
        }
    };

    // Calls `call` behind the gate: plainly, or keeping a std::exception in
    // `*delivered` when the caller delivers.
    template <typename Call>
    static void call_gated(const Call& call, std::exception_ptr* const delivered, Arguments&... arguments) noexcept {
        if (delivered == nullptr) {
            detail::call_object_failing_fast("delegate.callback", call, arguments...);
        } else {
            detail::call_object_delivering("delegate.callback", call, *delivered, arguments...);
        }
    }

    template <typename Object, void (Object::*Method)(Arguments...)>
    static void invoke_member(void* context, std::exception_ptr* delivered, Arguments... arguments) noexcept {
        const MemberCall<Object, Method> call{static_cast<Object*>(context)};
        call_gated(call, delivered, arguments...);
    }

    template <typename Object, void (Object::*Method)(Arguments...) const>
    static void invoke_const_member(void* context, std::exception_ptr* delivered, Arguments... arguments) noexcept {
        const ConstMemberCall<Object, Method> call{static_cast<const Object*>(context)};
        call_gated(call, delivered, arguments...);
    }

    template <void (*Function)(Arguments...)>
    static void invoke_function(void*, std::exception_ptr* delivered, Arguments... arguments) noexcept {
        const FunctionCall<Function> call{};
        call_gated(call, delivered, arguments...);
    }

    void* context_{};
    Thunk thunk_{};
};

} // namespace gui_forms
