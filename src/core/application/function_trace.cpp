#include "function_trace.hpp"
#include "gui_forms/detail/environment.hpp"

#include <stxlib/tracing.hpp>

#include <cstdio>

namespace gui_forms::detail {

#if !defined(GUI_FORMS_HIGH_INTEGRITY)
namespace {

bool begin_trace_if_asked() noexcept {
    if (!diagnostic_on(Diagnostic::functions)) {
        return false;
    }
    const bool began = stxlib::trace::begin_trace();
    if (!began) {
        // Nowhere to report a failed write to standard error.
        static_cast<void>(
            std::fputs("GUI.Forms: GUI_FORMS_DIAGNOSTICS=functions, but function tracing did not start\n", stderr));
    }
    return began;
}

} // namespace
#endif

void begin_requested_function_trace() noexcept {
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    // Once a process: a program may run its windows more than once.
    static const bool started = begin_trace_if_asked();
    static_cast<void>(started);
#endif
}

} // namespace gui_forms::detail
