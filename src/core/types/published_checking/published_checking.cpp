#include "gui_forms/types/published_checking/published_checking.hpp"
#include "gui_forms/detail/environment.hpp"

#include <atomic>
#include <cstdlib>

namespace gui_forms {

namespace detail {

// Read inline by ControlTreeAccess::type_constants on the root's walks
// (declared in src/core/control/control/control_tree_access.hpp).
extern std::atomic<bool> published_checking_flag;

} // namespace detail

namespace {

// Whether GUI_FORMS_DIAGNOSTICS named published-checking when the library's
// statics were made: how the whole suite is run with published checking on. A
// high-integrity build reads no environment variable.
bool published_checking_from_environment() noexcept {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    return false;
#else
    const bool checking = gui_forms::detail::diagnostic_on(gui_forms::detail::Diagnostic::published_checking);
    return checking;
#endif
}

} // namespace

std::atomic<bool> detail::published_checking_flag{published_checking_from_environment()};

void detail::set_published_checking(bool checking) noexcept {
    published_checking_flag.store(checking, std::memory_order_relaxed);
}

bool detail::published_checking() noexcept {
    const bool checking = published_checking_flag.load(std::memory_order_relaxed);
    return checking;
}

} // namespace gui_forms
