#include "function_trace.hpp"

#include <stxlib/tracing.hpp>

#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace gui_forms::detail {

#if !defined(GUI_FORMS_HIGH_INTEGRITY)
namespace {

bool begin_trace_if_asked() noexcept {
    const char* const asked = std::getenv("GUI_FORMS_TRACE");
    if (asked == nullptr || std::string_view(asked) != "1") {
        return false;
    }
    const bool began = stxlib::trace::begin_trace();
    if (!began) {
        // Nowhere to report a failed write to standard error.
        static_cast<void>(
            std::fputs("GUI.Forms: GUI_FORMS_TRACE=1, but function tracing did not start\n", stderr));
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
