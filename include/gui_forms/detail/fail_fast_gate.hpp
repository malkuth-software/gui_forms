#pragma once

#include "gui_forms/diagnostics/shadow_frames/shadow_frames.hpp"
#include "gui_forms/export/application_export.hpp"

#include <cstddef>
#include <exception>
#include <new>
#include <optional>
#include <string_view>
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
// The gate is inline and allocates nothing: one shadow frame on the
// thread's fixed frame stack (gui_forms::ShadowFrameCall, a gate frame named
// by the site) and the call. Event dispatch pays that per handler. Only a
// failing call goes out of line, to fail_fast_at_gate, which installs the
// reporter and records the exception through STXlib.
//
// This header names no STXlib type or header (the membrane: event.hpp and
// delegate.hpp reach consumers through it, and a consumer compiles them
// with GUI.Forms' include directory alone). The site is GUI.Forms' own
// GateSite; fail_fast.cpp turns it into STXlib's operation.
//
// Not public API (namespace detail). The library's own boundary header,
// src/core/failure/fail_fast.hpp, includes this one and adds the gates for
// native callback entries (call_failing_fast) and the classifier.

namespace gui_forms::detail {

// A fail-fast gate's site, as the report prints it ("<area>.<entry>", for
// example "delegate.callback"): a string literal, checked when it is
// compiled, so the record that keeps it never outlives its text.
class GUI_FORMS_API GateSite final {
public:
    template <std::size_t Count>
    consteval GateSite(const char (&name)[Count]) noexcept : name_(name, Count - 1U) {}

    // The literal's text, which lives as long as the process; read from a
    // named site.
    [[nodiscard]] constexpr std::string_view name() const& noexcept { return name_; }
    std::string_view name() const&& = delete;

private:
    std::string_view name_;
};

// Installs GUI.Forms' reporter as the process's STXlib fail-fast reporter,
// once; later calls do nothing. Every fail-fast stop calls it before it
// fails fast. When another reporter was installed first, it stays and
// reports. Any thread.
GUI_FORMS_API void ensure_fail_fast_reporter() noexcept;

// The gates' failure: called from a catch (...) handler, it records the
// exception being handled at `site` with GUI.Forms' classifier (STXlib's
// standard classification, the whole what() kept for the report), reports
// it and ends the process. A thread cancellation fails fast as STXlib's own
// gates fail it. Never returns.
[[noreturn]] GUI_FORMS_API void fail_fast_at_gate(GateSite site) noexcept;

// An emission that would nest past maximum_nested_event_emissions on its
// thread (event.hpp): a failed turn, which ends the program with the
// reason (owner, 2026-12-29: a failed turn ends the program). Never
// returns.
[[noreturn]] GUI_FORMS_API void fail_fast_nested_emissions() noexcept;

// Calls a callable object the caller holds (a std::function a component
// keeps, a named function object) behind the fail-fast gate and returns its
// result; an exception ends the process. For a noexcept path that calls out
// (STXC-CPP-2; STXC A5, class (b)): the callee's exception is a defect,
// reported and stopped, never swallowed. The caller checks that a
// std::function is set; an empty one reaching the gate is reported as
// std::bad_function_call. The arguments reach the target as lvalues.
template <typename Target, typename... Arguments>
std::invoke_result_t<Target&, Arguments&...> call_object_failing_fast(const GateSite site, Target& target,
                                                                      Arguments&... arguments) noexcept {
    using Result = std::invoke_result_t<Target&, Arguments&...>;
#if defined(__cpp_exceptions)
    try {
#endif
        // Closed when the target returns; an exception leaving the target
        // finds it open and takes the throw-site capture there.
        ShadowFrameCall frame(ShadowFrameKind::gate, std::string_view{}, site.name(), 0U);
        if constexpr (std::is_void_v<Result>) {
            target(arguments...);
            frame.returned();
        } else {
            // Not const: a const local is copied, not moved, on return.
            Result result = target(arguments...);
            frame.returned();
            return result;
        }
#if defined(__cpp_exceptions)
    } catch (...) {
        fail_fast_at_gate(site);
    }
#endif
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
void call_object_delivering(const GateSite site, Target& target, std::exception_ptr& delivered,
                            Arguments&... arguments) noexcept {
    const DeliveringCall<Target> call{&target, &delivered};
    call_object_failing_fast(site, call, arguments...);
}

// A refusal is not a defect (owner, 2026-12-29: memory refusals recover in
// place; every other error ends the program). A gate whose callee runs in a
// turn (an event's handler, a delegate's target, a timer's call-out, the
// host session's delivery) takes a std::bad_alloc from it as a refusal: the
// callee's work is dropped, the refusal is noted on the calling thread, and
// the gate returns. The turn that made the call takes the note
// (take_memory_refused) and recovers as for a refusal it caught itself: the
// caches give back what they hold, the record or the frame is dropped, and
// the windows draw again. Any other exception still ends the process at the
// gate. The note is a flag on the thread and allocates nothing. A thread
// that runs no turn (one that has never taken a note: a worker under an
// event's handler or a delegate's target) has nobody to recover; its
// refusal is said once on stderr, never dropped silently.
GUI_FORMS_API void note_memory_refused() noexcept;
// Whether a refusal was noted on this thread since the last take, and
// clears the note.
[[nodiscard]] GUI_FORMS_API bool take_memory_refused() noexcept;

// The refusing gate's target: calls `target`, and notes a refusal it throws
// instead of letting it reach the gate. Its result, if any, is dropped.
template <typename Target>
struct RefusingCall final {
    Target* target;

    template <typename... Given>
    void operator()(Given&... given) const {
        try {
            static_cast<void>((*target)(given...));
        } catch (const std::bad_alloc&) {
            note_memory_refused();
        }
    }
};

// As call_object_failing_fast for a call whose result is not used, with a
// refusal noted (note_memory_refused) instead of ending the process.
template <typename Target, typename... Arguments>
void call_object_refusing(const GateSite site, Target& target, Arguments&... arguments) noexcept {
    const RefusingCall<Target> call{&target};
    call_object_failing_fast(site, call, arguments...);
}

// Rethrows what a delivering call kept, for its channel (Event's
// emit_delivering: a Value's validating, a binding's format and parse). Only
// a std::exception is ever kept, and the handler says so: the exception
// graph (tools/check_exception_edges.py) reads the rethrow as a
// std::exception reaching the caller, so the channel stays modeled. Not a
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
    const GateSite site, Target& target, Arguments&&... arguments) {
    using Result = std::invoke_result_t<Target&, std::remove_reference_t<Arguments>&...>;
    static_assert(!std::is_reference_v<Result>, "call_object_relaying: the target returns a value");
    std::exception_ptr delivered{};
    if constexpr (std::is_void_v<Result>) {
        call_object_delivering(site, target, delivered, arguments...);
        if (delivered) {
            rethrow_delivered(delivered);
        }
    } else {
        std::optional<Result> result{};
        const RelayingCall<Target, Result> call{&target, &delivered, &result};
        call_object_failing_fast(site, call, arguments...);
        if (delivered) {
            rethrow_delivered(delivered);
        }
        return std::move(*result);
    }
}

// Library code behind the fail-fast gate: a noexcept boundary around a
// library functor that runs no application code (a read of the library's
// own state). Not a call-out, so tools/check_call_outs.py does not take it;
// a target that can run application code (an event, a handler, a callback
// the application supplied) goes through gui_forms/event/call_out/call_out.hpp.
template <typename Target, typename... Arguments>
std::invoke_result_t<Target&, Arguments&...> call_library_failing_fast(const GateSite site, Target& target,
                                                                       Arguments&... arguments) noexcept {
    return call_object_failing_fast(site, target, arguments...);
}

} // namespace gui_forms::detail
