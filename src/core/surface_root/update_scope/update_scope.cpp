#include "gui_forms/surface_root/update_scope/update_scope.hpp"

#include "gui_forms/surface_root/surface_root.hpp"
#include "../access/surface_handle_access.hpp"
#include "../../failure/fail_fast.hpp"

#include <utility>

namespace gui_forms {

// Leaving the scope flushes the deferred layout; from a destructor or a
// move a throw there is a defect, stopped at the gate.
UpdateScope::~UpdateScope() {
    detail::call_failing_fast("update_scope.close", &UpdateScope::close, *this);
}

UpdateScope::UpdateScope(UpdateScope&& other) noexcept
    : window_(std::exchange(other.window_, nullptr)) {}

UpdateScope& UpdateScope::operator=(UpdateScope&& other) noexcept {
    if (this != &other) {
        detail::call_failing_fast("update_scope.close", &UpdateScope::close, *this);
        window_ = std::exchange(other.window_, nullptr);
    }
    return *this;
}

void UpdateScope::perform_layout() {
    if (window_ != nullptr) {
        (*window_).perform_layout();
    }
}

void UpdateScope::abandon() noexcept {
    window_ = nullptr;
}

void UpdateScope::close() {
    if (window_ != nullptr) {
        SurfaceRoot* closing = std::exchange(window_, nullptr);
        detail::SurfaceHandleAccess::leave_update_scope(*closing);
    }
}

} // namespace gui_forms
