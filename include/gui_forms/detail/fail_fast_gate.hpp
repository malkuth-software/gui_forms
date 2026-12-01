#pragma once

#include "gui_forms/export/application_export.hpp"

#include <stxlib/error.hpp>
#include <stxlib/gate.hpp>

#include <exception>
#include <optional>
#include <type_traits>
#include <utility>

// The fail-fast gate for calls into application code that public headers
// make: an event's handler, a delegate's target, a binding adapter's
// callable. Such a call is a call into foreign code (STXC A5, class (b);
// tools/check_exception_edges.py: "std::function dispatch is an edge"). An
// exception leaving the callee is a defect in it: STXlib records it, GUI.Forms'
// reporter writes the whole record to standard error, and the process ends
// (owner: "I accept fail fast stop"). Nothing unwinds into the library's
// frames, so a noexcept frame above never meets an exception it cannot pass.
//
// The gate is inline and allocates nothing: one call to install the reporter
// (a function-local static after the first), one shadow frame on the
// thread's fixed frame stack, and the call. Event dispatch pays that per
// handler.
//
// Not public API (namespace detail). The library's own boundary header,
// src/core/failure/fail_fast.hpp, includes this one and adds the gates for
// native callback entries (call_failing_fast).

// Marks a fail-fast gate that takes the function it calls by name
// (call_failing_fast): the exception graph's facts
// (tools/exception_graph/exception_facts.cpp) read a function named in its
// arguments as called inside the gate, not taken by the caller. Clang only;
// other compilers see nothing.
#if defined(__clang__)
#define GUI_FORMS_GATE [[clang::annotate("gui_forms.gate")]]
#else
#define GUI_FORMS_GATE
#endif

namespace gui_forms::detail {

// Installs GUI.Forms' reporter as the process's STXlib fail-fast reporter,
// once; later calls do nothing. Every fail-fast gate calls it first, so the
// reporter is in place before any of them can fail fast. When another
// reporter was installed first, it stays and reports. Any thread.
GUI_FORMS_API void ensure_fail_fast_reporter() noexcept;

// The fail-fast gates' classifier: it keeps STXlib's standard classification
// and copies the exception's whole what() (failure_snapshot_message_capacity
// bytes) into the calling thread's fail-fast message, which the reporter
// prints in place of the record's 200 bytes.
extern GUI_FORMS_API const stxlib::ExceptionClassifier fail_fast_classifier;

// Calls a callable object the caller holds (a std::function a component
// keeps, a named function object) behind the fail-fast gate and returns its
// result; an exception ends the process. For a noexcept path that calls out
// (STXC-CPP-2; STXC A5, class (b)): the callee's exception is a defect,
// reported and stopped, never swallowed. The caller checks that a
// std::function is set; an empty one reaching the gate is reported as
// std::bad_function_call. The arguments reach the target as lvalues.
template <typename Target, typename... Arguments>
std::invoke_result_t<Target&, Arguments&...> call_object_failing_fast(const stxlib::Operation site, Target& target,
                                                                      Arguments&... arguments) noexcept {
    ensure_fail_fast_reporter();
    const stxlib::GateFrame frame{.operation = site};
    return stxlib::invoke_callback_classified(fail_fast_classifier, frame, target, arguments...);
}

// The delivering gate's target: calls `target` and keeps a standard
// exception it throws in `delivered` instead of letting it reach the gate.
// Anything else (an exception not derived from std::exception) passes on to
// the gate, which reports it and ends the process.
template <typename Target>
struct DeliveringCall final {
    Target* target;
    std::exception_ptr* delivered;

    template <typename... Given>
    void operator()(Given&... given) const {
        try {
            (*target)(given...);
        } catch (const std::exception&) {
            *delivered = std::current_exception();
        }
    }
};

// For a call into application code whose contract gives an exception a
// channel (a Value's validating handler rejects the write, BackgroundWorker
// work fills its completion's error, a binding's format or parse handler
// completes the binding with its error): calls `target(arguments...)` behind
// the fail-fast gate, and a std::exception it throws is kept in `delivered`
// for the caller to deliver there (owner ruling, "with clean goodbyes":
// deliver where there is a channel, fail fast where there is none). The
// caller passes `delivered` empty. Inline; nothing is allocated unless an
// exception is kept.
template <typename Target, typename... Arguments>
void call_object_delivering(const stxlib::Operation site, Target& target, std::exception_ptr& delivered,
                            Arguments&... arguments) noexcept {
    const DeliveringCall<Target> call{&target, &delivered};
    call_object_failing_fast(site, call, arguments...);
}

// Rethrows what a delivering call kept, for its channel (Event's
// emit_delivering: a Value's validating, a binding's format and parse). Only
// a std::exception is ever kept, and the handler says so: the exception
// graph (tools/check_exception_edges.py) reads the rethrow as a
// std::exception reaching the caller, so the channel stays modelled. Not a
// gate edge (tools/exception_edges.toml).
[[noreturn]] inline void rethrow_delivered(const std::exception_ptr& delivered) {
    try {
        std::rethrow_exception(delivered);
    } catch (const std::exception&) {
        throw;
    }
}

// The relaying gate's target: as DeliveringCall, keeping the target's
// result as well.
template <typename Target, typename Result>
struct RelayingCall final {
    Target* target;
    std::exception_ptr* delivered;
    std::optional<Result>* result;

    template <typename... Given>
    void operator()(Given&... given) const {
        try {
            (*result).emplace((*target)(given...));
        } catch (const std::exception&) {
            *delivered = std::current_exception();
        }
    }
};

// For a call into application code whose std::exception the caller's own
// contract passes on (a registered property's getter or setter: the
// caller of property_value or set_property_value receives it): calls
// `target(arguments...)` behind the fail-fast gate, rethrows a
// std::exception it threw, and returns its result. Anything else fails
// fast. Not a gate edge: what it rethrows is the caller's (owner ruling
// 2026-11-30, deliver where there is a channel). Inline; nothing is
// allocated unless an exception is kept. The result is a value, not a
// reference. The arguments may be temporaries; the target receives each as
// an lvalue (a by-value parameter is copied from it).
template <typename Target, typename... Arguments>
std::invoke_result_t<Target&, std::remove_reference_t<Arguments>&...> call_object_relaying(
    const stxlib::Operation site, Target& target, Arguments&&... arguments) {
    using Result = std::invoke_result_t<Target&, std::remove_reference_t<Arguments>&...>;
    static_assert(!std::is_reference_v<Result>, "call_object_relaying: the target returns a value");
    std::exception_ptr delivered{};
    if constexpr (std::is_void_v<Result>) {
        call_object_delivering(site, target, delivered, arguments...);
        if (delivered) rethrow_delivered(delivered);
    } else {
        std::optional<Result> result{};
        const RelayingCall<Target, Result> call{&target, &delivered, &result};
        call_object_failing_fast(site, call, arguments...);
        if (delivered) rethrow_delivered(delivered);
        return std::move(*result);
    }
}

} // namespace gui_forms::detail
