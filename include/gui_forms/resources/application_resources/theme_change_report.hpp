#pragma once

// What a theme set on ApplicationResources did to the windows on other
// threads (the window-threads study, stage 2): the declared edge a window's
// refusal reaches its setter through. The setter's call returns the
// change's number at once; each window on another thread compiles its
// inline styles against the theme on its own thread and answers, and the
// report gathers the answers. The resources publish the report on every
// answer (ApplicationResources::theme_change_report, any thread) and raise
// ApplicationResources::theme_change_reported on the ATC thread once every
// window asked has answered. A window that refuses keeps the theme it
// showed; the refusal names it, says why and carries the compiler's
// findings. The MCP `themes` inspect section lists the report.
//
// Windows on the setter's own thread are asked before the theme changes
// and refuse for all, as ever: the setter's call throws then and nothing is
// reported here.

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/theme/theme_compiler/theme_compiler.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gui_forms {

class SurfaceRoot;

// One window that refused a theme set from another thread.
struct GUI_FORMS_API ThemeRefusal final {
    // The window, for comparison only (`&window == refusal.window`): it may
    // be gone by the time the report is read, so never dereference it.
    const SurfaceRoot* window{};
    // As a refusal on the setter's thread would have thrown it.
    std::string message{};
    // The findings of the inline styles that did not compile against it.
    std::vector<ThemeCompileDiagnostic> diagnostics{};
};

// One theme change's answers from the windows on other threads.
struct GUI_FORMS_API ThemeChangeReport final {
    // ApplicationResources::set_theme's return; 0 before any change.
    std::uint64_t change{};
    // The windows on other threads the theme was posted to, and of those
    // the ones that answered (took it, refused it, or were gone before
    // their turn, counted in unreached as well).
    std::size_t windows_asked{};
    std::size_t windows_answered{};
    std::size_t windows_unreached{};
    // Those that refused, in the order they answered.
    std::vector<ThemeRefusal> refusals{};

    [[nodiscard]] bool complete() const noexcept { return windows_answered == windows_asked; }
};

} // namespace gui_forms
