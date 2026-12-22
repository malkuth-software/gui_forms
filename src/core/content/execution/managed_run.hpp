#ifndef GUI_FORMS_CORE_CONTENT_EXECUTION_MANAGED_RUN_HPP
#define GUI_FORMS_CORE_CONTENT_EXECUTION_MANAGED_RUN_HPP

// Starting content on a ManagedThread (content_execution.hpp), as
// start_library_thread starts a GUI.Forms thread and fails the same way:
// std::bad_alloc when STXlib's allocator is exhausted, std::system_error
// (resource_unavailable_try_again) when no ManagedThread slot is free or
// the host refuses the thread.

#include "gui_forms/content/execution/content_execution.hpp"

#include <stxlib/clocks.hpp>
#include <stxlib/error.hpp>
#include <stxlib/managed_thread.hpp>
#include <stxlib/result.hpp>
#include <stxlib/threads.hpp>

#include <cstdint>
#include <new>
#include <system_error>

namespace gui_forms::detail {

[[nodiscard]] inline stxlib::ManagedThreadBudget managed_budget(const ContentBudget budget) noexcept {
    stxlib::ManagedThreadBudget result{};
    result.deadline = stxlib::Duration::milliseconds(budget.deadline.count());
    result.heartbeat = stxlib::Duration::milliseconds(budget.heartbeat.count());
    return result;
}

// What an owner reports for a run STXlib let go without reclaiming it
// (stxlib/managed_thread.hpp, "The bounded abandon"): the run is outside
// every safe point, or crashed, and its own root reclaims it only when it
// reaches one. The owner lets it go at once, so nothing waits on it.
enum class ManagedLetGo : std::uint8_t {
    // Running, condemned and about to be taken, or reclaimed (the root's
    // hook reports those).
    no,
    killed,
    crashed,
};

[[nodiscard]] inline ManagedLetGo managed_let_go(const stxlib::ManagedThread& thread) noexcept {
    const stxlib::ManagedThreadState state = thread.state();
    ManagedLetGo result = ManagedLetGo::no;
    if (state == stxlib::ManagedThreadState::crashed_abandoned) {
        result = ManagedLetGo::crashed;
    } else if (state == stxlib::ManagedThreadState::abandoned_unsafe ||
               state == stxlib::ManagedThreadState::unkillable_abandoned) {
        result = ManagedLetGo::killed;
    }
    return result;
}

inline void start_managed_run(stxlib::ManagedThread& thread, const stxlib::ManagedThread::Entry entry,
                              void* const context, const ContentBudget budget, const char* const what) {
    const stxlib::OperationStatus started = thread.start(entry, context, managed_budget(budget));
    if (started.failed()) {
        if ((*started.error()).kind() == stxlib::ErrorKind::out_of_memory) {
            throw std::bad_alloc();
        }
        throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again), what);
    }
}

// The managed form of joining a thread that said it is done: waits for a
// run whose entry has nothing left but to return. Its owner calls it before
// it lets the ManagedThread go, whose destructor condemns a run that has
// not returned yet: an orderly end would become a kill, and blocks the run
// handed out would go with its arena. Bounded, for a run the host does not
// schedule; one still running past it is killed as before.
inline constexpr stxlib::Duration managed_return_limit = stxlib::Duration::milliseconds(250);

inline void await_managed_return(const stxlib::ManagedThread& thread) noexcept {
    const stxlib::IntervalTime started = stxlib::IntervalTime::now();
    while (thread.state() != stxlib::ManagedThreadState::idle && !thread.let_go()) {
        if (managed_return_limit < stxlib::IntervalTime::now().since(started)) {
            return;
        }
        stxlib::yield_thread();
    }
}

} // namespace gui_forms::detail

#endif
