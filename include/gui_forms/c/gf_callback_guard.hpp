// Header-only: a C++ client's exceptions around the GUI.Forms C ABI
// (gf_abi.h, "A callback's failure"; docs/user/client-exceptions.md). Built
// by the client's compiler with the client's runtime; the library sees only
// C records and addresses.
//
// A callback runs its body through CallbackGuard::run or answer. An exception
// the body lets out stops at that edge: the guard parks it, tells the library
// and returns. The library call the client is waiting in then returns
// GF_STATUS_CALLBACK_FAILED, and CallbackGuard::settle rethrows the parked
// exception from there.
//
// With a library older than C ABI 1.13 nothing is parked: the exception goes
// on out of the callback, and the library reports it and stops the process.
#pragma once
#include "gui_forms/c/gf_c_shield_begin.h"

#include "gui_forms/c/gf_abi.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <memory>
#include <new>
#include <typeinfo>
#include <utility>

// One module's own copy. Without it an inline variable, or an inline function
// that names one, is one object across the shared libraries of a process, and
// two client modules would share an owner. A DLL always has its own.
#if defined(_MSC_VER)
#define GF_GUARD_MODULE_LOCAL
#else
#define GF_GUARD_MODULE_LOCAL __attribute__((visibility("hidden")))
#endif

// Microsoft's runtime keeps a terminate handler per thread, others one.
#if defined(_MSC_VER)
#define GF_GUARD_TERMINATE_SCOPE thread_local
#else
#define GF_GUARD_TERMINATE_SCOPE
#endif

namespace gui_forms::abi {

// What an exception settle rethrows does when nothing catches it.
enum class Uncaught {
    // The client's runtime ends the process as it always does.
    leave_alone,
    // The library's report of the failure (control, event, stack at the
    // callback) goes to standard error first. Installs a terminate handler
    // that runs the previous one after it.
    write_report,
};

namespace guard_detail {

// Its address names this module: a failure goes back only to the module that
// parked it.
GF_GUARD_MODULE_LOCAL inline constexpr char module_owner = 0;

// What a callback hands the library for a failure, and settle takes back.
struct Parked final {
    std::exception_ptr exception{};
    uint64_t likeness{};
};

// The last exception settle rethrew on this thread, and its report, so that
// an exception crossing several callbacks keeps its first report, and for the
// terminate handler; it keeps that exception alive until the next.
//
// Two captures of one exception compare equal on the Itanium C++ ABI only:
// Microsoft's runtime copies the exception at every rethrow and capture. So
// an outer callback knows the exception by `taken`, which says that settle
// rethrew one while its body ran, and `likeness`, its type and message; the
// terminate handler knows it by `searching`.
struct Taken final {
    std::exception_ptr exception{};
    uint64_t report{};
    uint64_t likeness{};
    uint64_t taken{};
    bool searching{};
};
GF_GUARD_MODULE_LOCAL inline thread_local Taken last_taken{};

// Set while the runtime looks for a handler of the exception settle rethrows.
// Unwinding starts once one is found and destroys this first, so in a
// terminate handler a set flag means that nothing catches that exception.
class Searching final {
public:
    GF_GUARD_MODULE_LOCAL Searching() noexcept { last_taken.searching = true; }
    GF_GUARD_MODULE_LOCAL ~Searching() { last_taken.searching = false; }
    Searching(const Searching&) = delete;
    Searching& operator=(const Searching&) = delete;
};

// FNV-1a over the type's name and the message, a zero byte between them.
[[nodiscard]] GF_GUARD_MODULE_LOCAL inline uint64_t likeness_of(const char* const type,
                                                                const char* const message) noexcept {
    uint64_t hash = 14695981039346656037u;
    for (const char* const text : {type, message}) {
        for (const char* at = text; at != nullptr && *at != '\0'; ++at) {
            hash = (hash ^ static_cast<unsigned char>(*at)) * 1099511628211u;
        }
        hash *= 1099511628211u;
    }
    return hash;
}

using WriteReport = gf_status (GF_CALL*)(uint64_t report);

// The terminate handler write_report installs, and what it calls.
GF_GUARD_MODULE_LOCAL inline GF_GUARD_TERMINATE_SCOPE std::atomic<bool> terminate_installed{false};
GF_GUARD_MODULE_LOCAL inline GF_GUARD_TERMINATE_SCOPE std::atomic<std::terminate_handler> terminate_previous{nullptr};
GF_GUARD_MODULE_LOCAL inline GF_GUARD_TERMINATE_SCOPE std::atomic<WriteReport> terminate_write{nullptr};

[[noreturn]] GF_GUARD_MODULE_LOCAL inline void report_and_terminate() {
    const WriteReport write = terminate_write.load(std::memory_order_acquire);
    // Unwound into a noexcept function, the exception counts as caught there.
    const std::exception_ptr current = std::current_exception();
    const bool uncaught = last_taken.searching || (current != nullptr && current == last_taken.exception);
    if (write != nullptr && last_taken.report != 0u && uncaught) {
        static_cast<void>(write(last_taken.report));
    }
    const std::terminate_handler previous = terminate_previous.load(std::memory_order_acquire);
    if (previous != nullptr) {
        previous();
    }
    std::abort();
}

// Once per module (per thread where the runtime keeps one per thread), and
// never removed: a rethrown exception may end the process long after run
// returned.
GF_GUARD_MODULE_LOCAL inline void install_terminate_report(const WriteReport write) noexcept {
    terminate_write.store(write, std::memory_order_release);
    if (terminate_installed.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    terminate_previous.store(std::set_terminate(&report_and_terminate), std::memory_order_release);
}

GF_GUARD_MODULE_LOCAL inline void GF_CALL drop_exception(void* const exception) {
    const std::unique_ptr<Parked> dropped(static_cast<Parked*>(exception));
}

[[nodiscard]] GF_GUARD_MODULE_LOCAL inline gf_utf8_view text_view(const char* const text) noexcept {
    gf_utf8_view view{};
    view.data = text;
    view.size = text == nullptr ? 0u : static_cast<uint64_t>(std::strlen(text));
    return view;
}

// The type as the client's compiler names it; empty without type information.
[[nodiscard]] GF_GUARD_MODULE_LOCAL inline const char* type_name(const std::exception& exception) noexcept {
#if defined(__cpp_rtti) || defined(_CPPRTTI)
    const char* const name = typeid(exception).name();
    return name;
#else
    static_cast<void>(exception);
    return "";
#endif
}

} // namespace guard_detail

// The callback edge and the call edge of one library. A small value: copy it
// into each callback's context. Any thread.
class CallbackGuard final {
public:
    // Carries nothing, as with an older library.
    CallbackGuard() noexcept = default;

    // Fills `output` from the dispatch table the library serves. An older
    // library refuses this header's minor, so the lowest one is asked for
    // then, and the guard carries nothing. A refusal leaves such a guard too.
    [[nodiscard]] static gf_status negotiate(CallbackGuard& output) noexcept {
        output = CallbackGuard{};
        gf_dispatch_table table{};
        gf_status negotiated =
            gf_abi_get_table(GF_TABLE_DISPATCH, GF_ABI_MAJOR, GF_ABI_MINOR, &table, sizeof(table));
        if (negotiated == GF_STATUS_UNSUPPORTED_VERSION) {
            table = gf_dispatch_table{};
            negotiated = gf_abi_get_table(GF_TABLE_DISPATCH, GF_ABI_MAJOR, 0u, &table, sizeof(table));
        }
        if (negotiated == GF_STATUS_OK) {
            output = adopt(table);
        }
        return negotiated;
    }

    // From a dispatch table the client negotiated.
    [[nodiscard]] static CallbackGuard adopt(const gf_dispatch_table& table) noexcept {
        CallbackGuard adopted{};
        if (table.struct_size >= served_size) {
            adopted.failed_ = table.callback_failed;
            adopted.take_ = table.take_callback_failure;
            adopted.write_ = table.write_failure_report;
        }
        return adopted;
    }

    // Whether the library carries failures (C ABI 1.13).
    [[nodiscard]] bool carries_failures() const noexcept {
        const bool carries = failed_ != nullptr && take_ != nullptr && write_ != nullptr;
        return carries;
    }

    // Runs a callback's body: `body()`. An exception it lets out is parked
    // and the callback returns; the callback must do nothing after run. With
    // no library call to return it (or an older library, or no memory to
    // park it) the exception goes on, which ends the process with a report.
    template <typename Body>
    GF_GUARD_MODULE_LOCAL void run(Body&& body) const {
        const uint64_t before = guard_detail::last_taken.taken;
        try {
            std::forward<Body>(body)();
        } catch (const std::exception& exception) {
            if (!park(guard_detail::type_name(exception), exception.what(), before)) {
                throw;
            }
        } catch (...) {
            if (!park("", "an exception that is not a std::exception", before)) {
                throw;
            }
        }
    }

    // As run, for a callback with a result: the body's, or `failed` when the
    // body threw. The library does not use the result of a failed callback.
    template <typename Result, typename Body>
    [[nodiscard]] GF_GUARD_MODULE_LOCAL Result answer(Result failed, Body&& body) const {
        const uint64_t before = guard_detail::last_taken.taken;
        try {
            Result result = std::forward<Body>(body)();
            return result;
        } catch (const std::exception& exception) {
            if (!park(guard_detail::type_name(exception), exception.what(), before)) {
                throw;
            }
        } catch (...) {
            if (!park("", "an exception that is not a std::exception", before)) {
                throw;
            }
        }
        return failed;
    }

    // Takes a library call's status, before any other library call on the
    // thread. Rethrows the exception this module parked in a callback the
    // call ran, whether the call succeeded otherwise
    // (GF_STATUS_CALLBACK_FAILED) or failed for its own reason, which
    // runtime.error_detail still tells. Otherwise returns `status`:
    // GF_STATUS_CALLBACK_FAILED when the callback was another module's.
    GF_GUARD_MODULE_LOCAL gf_status settle(const gf_status status,
                                           const Uncaught uncaught = Uncaught::leave_alone) const {
        if (status == GF_STATUS_OK || !carries_failures()) {
            return status;
        }
        void* parked = nullptr;
        uint64_t report = 0u;
        const gf_status taken = take_(&guard_detail::module_owner, &parked, &report);
        if (taken != GF_STATUS_OK) {
            return status;
        }
        std::exception_ptr exception{};
        {
            const std::unique_ptr<guard_detail::Parked> kept(static_cast<guard_detail::Parked*>(parked));
            exception = (*kept).exception;
            guard_detail::last_taken.likeness = (*kept).likeness;
        }
        guard_detail::last_taken.exception = exception;
        guard_detail::last_taken.report = report;
        ++guard_detail::last_taken.taken;
        if (uncaught == Uncaught::write_report) {
            guard_detail::install_terminate_report(write_);
        }
        const guard_detail::Searching searching{};
        std::rethrow_exception(exception);
    }

private:
    // The dispatch table through write_failure_report (C ABI 1.13).
    static constexpr uint32_t served_size = 48u;

    // Inside a catch block: parks the exception being handled. False when it
    // must go on. `before` is last_taken.taken as the callback's body began.
    [[nodiscard]] GF_GUARD_MODULE_LOCAL bool park(const char* const type, const char* const message,
                                                  const uint64_t before) const noexcept {
        if (!carries_failures()) {
            return false;
        }
        // Null for an exception that is not C++'s.
        const std::exception_ptr current = std::current_exception();
        if (current == nullptr) {
            return false;
        }
        const uint64_t likeness = guard_detail::likeness_of(type, message);
        const guard_detail::Taken& last = guard_detail::last_taken;
        const bool crossing = last.taken != before && last.likeness == likeness;
        std::unique_ptr<guard_detail::Parked> kept(new (std::nothrow) guard_detail::Parked{current, likeness});
        if (kept == nullptr) {
            return false;
        }
        gf_callback_failure failure{};
        failure.struct_size = static_cast<uint32_t>(sizeof(failure));
        failure.owner = &guard_detail::module_owner;
        failure.exception = kept.get();
        failure.drop = &guard_detail::drop_exception;
        failure.report = crossing ? last.report : 0u;
        failure.type = guard_detail::text_view(type);
        failure.message = guard_detail::text_view(message);
        const gf_status told = failed_(&failure);
        if (told != GF_STATUS_OK) {
            return false;
        }
        // The library's now: settle takes it back, or drop_exception ends it.
        static_cast<void>(kept.release());
        return true;
    }

    gf_status (GF_CALL* failed_)(gf_callback_failure* failure) = nullptr;
    gf_status (GF_CALL* take_)(const void* owner, void** exception, uint64_t* report) = nullptr;
    gf_status (GF_CALL* write_)(uint64_t report) = nullptr;
};

// A gf_callback over a C++ handler called as `handler(gf_event*)`, its
// exceptions behind the guard.
template <typename Handler>
class GuardedCallback final {
public:
    // The callback owns `handler`: the library releases it once it has taken
    // the callback, and discard does when the library refused it. Throws
    // std::bad_alloc.
    [[nodiscard]] GF_GUARD_MODULE_LOCAL static gf_callback make(const CallbackGuard& guard, Handler handler) {
        std::unique_ptr<GuardedCallback> made(new GuardedCallback(guard, std::move(handler)));
        gf_callback callback{};
        callback.struct_size = static_cast<uint32_t>(sizeof(callback));
        callback.invoke = &invoke;
        callback.release = &release;
        callback.context = made.release();
        return callback;
    }

    // Ends a callback the library refused, which it never releases.
    // GF_STATUS_CALLBACK_FAILED is no refusal.
    GF_GUARD_MODULE_LOCAL static void discard(const gf_callback& callback) {
        const std::unique_ptr<GuardedCallback> refused(static_cast<GuardedCallback*>(callback.context));
    }

private:
    GuardedCallback(const CallbackGuard& guard, Handler&& handler) : guard_(guard), handler_(std::move(handler)) {}

    struct Call final {
        GuardedCallback& callback;
        gf_event* event;
        void operator()() const { callback.handler_(event); }
    };
    struct Release final {
        void* context;
        void operator()() const {
            const std::unique_ptr<GuardedCallback> released(static_cast<GuardedCallback*>(context));
        }
    };

    GF_GUARD_MODULE_LOCAL static void GF_CALL invoke(void* const context, gf_event* const event) {
        GuardedCallback& callback = *static_cast<GuardedCallback*>(context);
        const CallbackGuard guard = callback.guard_;
        guard.run(Call{callback, event});
    }
    GF_GUARD_MODULE_LOCAL static void GF_CALL release(void* const context) {
        const CallbackGuard guard = (*static_cast<const GuardedCallback*>(context)).guard_;
        guard.run(Release{context});
    }

    CallbackGuard guard_;
    Handler handler_;
};

} // namespace gui_forms::abi

#undef GF_GUARD_MODULE_LOCAL
#undef GF_GUARD_TERMINATE_SCOPE

#include "gui_forms/c/gf_c_shield_end.h"
