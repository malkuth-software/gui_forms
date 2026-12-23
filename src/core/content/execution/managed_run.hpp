#ifndef GUI_FORMS_CORE_CONTENT_EXECUTION_MANAGED_RUN_HPP
#define GUI_FORMS_CORE_CONTENT_EXECUTION_MANAGED_RUN_HPP

// Starting content on a ManagedThread (content_execution.hpp). A refused
// start throws nothing: it is the run's failure, a sentence its owner
// records as content that failed (SubSurfaceThread, ContentWorker), so a
// full range or a refusing host fails one surface visibly and the window
// goes on.

#include "gui_forms/content/execution/content_execution.hpp"
#include "../../../platform/stxlib_bridge.hpp"

#include <stxlib/clocks.hpp>
#include <stxlib/error.hpp>
#include <stxlib/managed_thread.hpp>
#include <stxlib/result.hpp>

#include <cstdint>
#include <string>
#include <string_view>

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

// Starts `entry` on `thread`. Empty when it started; otherwise why not,
// after `what`, in a plain sentence naming the real cause: every slot held
// (only then the number: the build's slot count, the one GUI.Forms
// instantiates the range with), a guest module, or else what STXlib said
// (the range, a slot's pages or the thread refused by the system).
[[nodiscard]] inline std::string start_managed_run(stxlib::ManagedThread& thread,
                                                   const stxlib::ManagedThread::Entry entry, void* const context,
                                                   const ContentBudget budget, const std::string_view what) {
    std::string result;
    const stxlib::OperationStatus started = thread.start(entry, context, managed_budget(budget));
    if (started.failed()) {
        const stxlib::ErrorRecord& error = *started.error();
        result.assign(what);
        if (error.kind() == stxlib::ErrorKind::limit_exceeded &&
            error.code() == static_cast<std::uint32_t>(stxlib::ManagedThreadFailure::no_free_slot)) {
            result += ": the program already runs as many ManagedThread runs as it can (";
            result += std::to_string(stxlib::default_managed_thread_configuration().slot_count);
            result += ")";
        } else if (error.kind() == stxlib::ErrorKind::unsupported &&
                   error.code() == static_cast<std::uint32_t>(stxlib::ManagedThreadFailure::refused_in_guest)) {
            result += ": this module is a guest inside another program, and ManagedThread runs only in the program";
        } else if (error.message().count() != 0U) {
            result += ": ";
            result += platform::standard_text(error.message());
        } else {
            result += ": the system refused a thread for the ManagedThread run";
        }
    }
    return result;
}

} // namespace gui_forms::detail

#endif
