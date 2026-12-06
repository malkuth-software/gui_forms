#pragma once

// A host's draw is not re-entrant (callback lifetimes, audit M4). A draw
// indexes lists it took at its start (the pending live presentations, the
// live frames and their regions); a nested event loop run from inside it (a
// modal dialog opened by a paint routine, a native call that pumps messages)
// would run another draw that replaces those lists under the first. The
// guard fails fast at the second entry instead: the process ends with the
// nested draw's stack, where the cause is.
//
// One flag per host view or window, held by the host; the guard sets it for
// the draw's extent and clears it at the end. Execution: the view's thread.

#include "../../core/failure/fail_fast.hpp"

namespace gui_forms::host {

class DrawReentryGuard final {
public:
    DrawReentryGuard(bool& drawing, const stxlib::Operation site) noexcept : drawing_(&drawing) {
        if (*drawing_) {
            gui_forms::detail::fail_fast(site,
                                         "a host draw was entered again from inside itself "
                                         "(a nested event loop ran during a paint)");
        }
        *drawing_ = true;
    }
    ~DrawReentryGuard() { *drawing_ = false; }
    DrawReentryGuard(const DrawReentryGuard&) = delete;
    DrawReentryGuard& operator=(const DrawReentryGuard&) = delete;
    DrawReentryGuard(DrawReentryGuard&&) = delete;
    DrawReentryGuard& operator=(DrawReentryGuard&&) = delete;

private:
    bool* drawing_;
};

} // namespace gui_forms::host
