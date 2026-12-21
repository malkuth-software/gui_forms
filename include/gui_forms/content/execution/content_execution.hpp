#pragma once

// Which thread content runs on (owner, 2026-12-20: "a sub surface must
// either be a managedthread or a gui.forms thread"): a closed choice, made
// by the content's type, for sub-surface content (SubSurfaceContent) and
// content programs (ContentProgram) alike. There is no third way.
//
//   - A ManagedThread (stxlib/managed_thread.hpp), the default and the only
//     choice for content GUI.Forms did not write: content that hangs,
//     spins, misses its budget or crashes is preempted, and its memory,
//     handles and locks are reclaimed. A stop that the content does not
//     honor within the termination grace kills it (state killed); a fault
//     in it ends it as crashed, not the process.
//   - A GUI.Forms thread, for GUI.Forms' own content only (the key that
//     names it is the library's): a stop that its code does not honor
//     within the grace abandons the thread, which runs on until its code
//     returns.
//
// See docs/user/managed-threads.md.

#include "gui_forms/export/application_export.hpp"

#include <chrono>
#include <cstdint>

namespace gui_forms {

namespace detail {
// The library's key to a GUI.Forms thread; defined inside GUI.Forms only.
class LibraryThreadKey;
} // namespace detail

enum class ContentThread : std::uint8_t {
    gui_forms_thread = 0,
    managed_thread = 1,
};

// A ManagedThread's budgets; zero is none. The run is killed once
// `deadline` has passed since it started, or once `heartbeat` has passed
// since its last heartbeat (each turn of a sub-surface's loop, each frame or
// heartbeat a content program publishes, or stxlib::ManagedThread::heartbeat).
struct GUI_FORMS_API ContentBudget final {
    std::chrono::milliseconds deadline{0};
    std::chrono::milliseconds heartbeat{0};
};

class GUI_FORMS_API ContentExecution final {
public:
    [[nodiscard]] static ContentExecution managed_thread(ContentBudget budget = ContentBudget{}) noexcept;
    // For GUI.Forms' own content (DataGridViewCellsContent without a text
    // provider, the plot's live content).
    [[nodiscard]] static ContentExecution gui_forms_thread(const detail::LibraryThreadKey& key) noexcept;

    [[nodiscard]] ContentThread thread() const noexcept { return thread_; }
    [[nodiscard]] ContentBudget budget() const noexcept { return budget_; }

private:
    ContentExecution(ContentThread thread, ContentBudget budget) noexcept : thread_(thread), budget_(budget) {}

    ContentThread thread_;
    ContentBudget budget_;
};

} // namespace gui_forms
