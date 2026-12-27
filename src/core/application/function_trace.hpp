#pragma once

namespace gui_forms::detail {

// Switches STXlib's function tracing on (stxlib/tracing.hpp) when the
// environment asks for it: GUI_FORMS_TRACE=1. Application::run calls it
// before anything of the run. A high-integrity build reads no environment
// variable and never traces.
void begin_requested_function_trace() noexcept;

} // namespace gui_forms::detail
