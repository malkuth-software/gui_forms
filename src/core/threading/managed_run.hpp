#ifndef GUI_FORMS_CORE_THREADING_MANAGED_RUN_HPP
#define GUI_FORMS_CORE_THREADING_MANAGED_RUN_HPP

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

#include <new>
#include <system_error>

namespace gui_forms::detail {

[[nodiscard]] inline stxlib::ManagedThreadBudget managed_budget(const ContentBudget budget) noexcept {
    stxlib::ManagedThreadBudget result{};
    result.deadline = stxlib::Duration::milliseconds(budget.deadline.count());
    result.heartbeat = stxlib::Duration::milliseconds(budget.heartbeat.count());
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

} // namespace gui_forms::detail

#endif
