#pragma once

// The process environment, read through one seam. Every variable GUI.Forms
// reads (diagnostic switches such as GUI_FORMS_TRACE_PRESS, presentation
// policies such as GUI_FORMS_PRESENT, the font directory override, the
// locale variables, HOME and TMPDIR for the dialogs and printing) goes
// through environment_value, never std::getenv itself.
//
// A guest build (GUI_FORMS_GUEST_BUILD: GUIForms::Guest, docs/user/
// guest-ui.md) reads nothing: the embedder owns the process, and its
// environment says nothing about the guest (owner, 2026-12-21, the guest's
// process citizenship). Every variable then reads as unset, so each
// switch takes its default and each override its built-in value.

#include <cstdlib>

namespace gui_forms::detail {

// The value of the environment variable `name`, or null when it is unset;
// always null in a guest build. Borrowed from the C library's environment
// block: valid until the environment changes.
[[nodiscard]] inline const char* environment_value(const char* const name) noexcept {
#if defined(GUI_FORMS_GUEST_BUILD)
    static_cast<void>(name);
    return nullptr;
#else
    const char* const value = std::getenv(name);
    return value;
#endif
}

#if defined(_WIN32)
// environment_value for a UTF-16 name and value (Windows' own form).
[[nodiscard]] inline const wchar_t* environment_value_wide(const wchar_t* const name) noexcept {
#if defined(GUI_FORMS_GUEST_BUILD)
    static_cast<void>(name);
    return nullptr;
#else
    const wchar_t* const value = ::_wgetenv(name);
    return value;
#endif
}
#endif

} // namespace gui_forms::detail
