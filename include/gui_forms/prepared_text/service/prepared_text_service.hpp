#pragma once

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/prepared_text/layout/prepared_text_layout.hpp"
#include <cstdint>

namespace gui_forms {
// Adapter for posting a coalesced UI-dispatch wake (the text-mask session's,
// TextMaskService::open_session). Called on the worker; it must only enqueue
// a wake, never execute consumer/UI work or reenter session control. The
// target must survive until the session's begin_close returns. The wake
// carries no payload: the UI then inspects and adopts what is ready.
class GUI_FORMS_API PreparedTextWakeTarget {
public:
    virtual ~PreparedTextWakeTarget() = default;
    virtual void post_prepared_text_wake() noexcept = 0;
};

} // namespace gui_forms
