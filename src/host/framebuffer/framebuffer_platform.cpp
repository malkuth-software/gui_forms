// What a native host provides the Application, for an Application whose
// only host is the framebuffer (GUI_FORMS_ENABLE_FRAMEBUFFER_HOST without
// the X11 host): the fonts' lookup (offscreen_font_lookup.hpp). Where the
// X11 host is built beside it, that host's lookup serves both.
#include "../offscreen_font_lookup.hpp"
#include "gui_forms/detail/environment.hpp"

#include <array>
#include <cstdlib>

namespace gui_forms::host {

// The places the X11 host reads (linux_host.cpp fonts_location): a
// development build's GUI_FORMS_FONT_DIR, the source tree's fonts, else the
// embedded font pack.
gui_forms::detail::BundledFontLocation offscreen_bundled_font_location() {
    std::array<gui_forms::detail::BundledFontCandidate, 2> candidates{};
    candidates[0].source = gui_forms::BundledFontSource::environment;
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    // A high-integrity build reads no environment variable (cmake/HighIntegrity.cmake).
    if (gui_forms::detail::start_value_set(gui_forms::detail::StartVariable::font_directory)) {
        const std::string_view override_path =
            gui_forms::detail::start_value(gui_forms::detail::StartVariable::font_directory);
        candidates[0].directory = std::filesystem::path(
            std::u8string(reinterpret_cast<const char8_t*>(override_path.data()), override_path.size()));
    }
#endif
    candidates[1].source = gui_forms::BundledFontSource::source_tree;
    candidates[1].directory = gui_forms::detail::development_source_font_directory();
    const gui_forms::detail::BundledFontLocation location = gui_forms::detail::locate_bundled_fonts(candidates);
    return location;
}

} // namespace gui_forms::host
