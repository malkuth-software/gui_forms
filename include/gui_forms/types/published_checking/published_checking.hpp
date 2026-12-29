#pragma once

#include "gui_forms/export/application_export.hpp"

namespace gui_forms::detail {

// Whether every read of an answer the framework sampled from a control's
// virtuals (its type constants, tracker::TypeConstants) also asks the
// virtual and ends the process, naming the control's type and the
// question, when the two differ; off by default. For tests: the suite runs
// once with it on. It is also on when the environment variable
// GUI_FORMS_DIAGNOSTICS names published-checking at the first query (not in a
// high-integrity build). Below every area that checks (control, display,
// surface_root), so that none names another for the switch.
GUI_FORMS_API void set_published_checking(bool checking) noexcept;
[[nodiscard]] GUI_FORMS_API bool published_checking() noexcept;

} // namespace gui_forms::detail
