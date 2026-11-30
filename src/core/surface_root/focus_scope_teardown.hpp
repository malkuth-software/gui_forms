#pragma once

// Ending a focus scope from a noexcept teardown path (a menu, a flyout or an
// overlay closing; STXC A5, class (b)). SurfaceRoot::end_focus_scope
// restores focus and notifies (focus listeners, the scope's owner), so it
// calls application code. From teardown, an exception it lets out is a
// listener's defect: the call goes through the fail-fast gate, which
// reports it at the caller's site and ends the process (owner: "I accept
// fail fast stop"). It was swallowed by an empty catch (...) before
// (STXC-CPP-2). Private to the library.

#include "gui_forms/surface_root/surface_root.hpp"

#include "../failure/fail_fast.hpp"

#include <stxlib/error.hpp>

namespace gui_forms::detail {

// The fail-fast gate's target: SurfaceRoot::end_focus_scope with its root,
// scope and reason.
struct FocusScopeEnding final {
    SurfaceRoot* root;
    FocusScopeId scope;
    FocusScopeCloseReason reason;

    bool operator()() const {
        const bool ended = (*root).end_focus_scope(scope, reason);
        return ended;
    }
};

// Ends `scope` on `root` behind the fail-fast gate and says whether it was
// open; an exception from the scope's notifications ends the process,
// reported at `site`.
inline bool end_focus_scope_failing_fast(const stxlib::Operation site, SurfaceRoot& root, const FocusScopeId scope,
                                         const FocusScopeCloseReason reason =
                                             FocusScopeCloseReason::explicit_close) noexcept {
    const FocusScopeEnding ending{&root, scope, reason};
    const bool ended = call_object_failing_fast(site, ending);
    return ended;
}

} // namespace gui_forms::detail
