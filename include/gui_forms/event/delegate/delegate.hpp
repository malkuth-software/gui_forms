#pragma once

#include "gui_forms/detail/fail_fast_gate.hpp"

#include <utility>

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
// nothing.
template <typename... Arguments>
class Delegate final {
public:
    using Thunk = void (*)(void*, Arguments...) noexcept;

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

    constexpr void operator()(Arguments... arguments) const noexcept {
        if (thunk_ != nullptr) {
            thunk_(context_, std::forward<Arguments>(arguments)...);
        }
    }

private:
    constexpr Delegate(void* context, Thunk thunk) noexcept
        : context_(context), thunk_(thunk) {}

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

    template <typename Object, void (Object::*Method)(Arguments...)>
    static void invoke_member(void* context, Arguments... arguments) noexcept {
        const MemberCall<Object, Method> call{static_cast<Object*>(context)};
        detail::call_object_failing_fast("delegate.callback", call, arguments...);
    }

    template <typename Object, void (Object::*Method)(Arguments...) const>
    static void invoke_const_member(void* context, Arguments... arguments) noexcept {
        const ConstMemberCall<Object, Method> call{static_cast<const Object*>(context)};
        detail::call_object_failing_fast("delegate.callback", call, arguments...);
    }

    template <void (*Function)(Arguments...)>
    static void invoke_function(void*, Arguments... arguments) noexcept {
        const FunctionCall<Function> call{};
        detail::call_object_failing_fast("delegate.callback", call, arguments...);
    }

    void* context_{};
    Thunk thunk_{};
};

} // namespace gui_forms
