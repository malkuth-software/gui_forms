#pragma once

// The color-scheme vocabulary (T3 EC3, T4 theme variants), apart from the
// presentation settings so that the theme rules and the host's compositor
// report can name it without the window's types.

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include <cstdint>
#include <stxlib/optional.hpp>
#include <string_view>

namespace gui_forms {

// The color scheme a window prefers (T3 EC3): light unless the
// application, or a host that reports one, says dark. A theme reads it
// through `@media (prefers-color-scheme: ...)`. A window whose theme has
// no variant for its scheme shows GUI.Forms' own theme in that scheme
// instead (Window::theme_fallback, T4 theme variants).
enum class ColourScheme : std::uint8_t {
    light,
    dark,
};

[[nodiscard]] constexpr std::string_view colour_scheme_name(ColourScheme scheme) noexcept {
    return scheme == ColourScheme::dark ? std::string_view("dark") : std::string_view("light");
}

// The color schemes a theme has variants for (T4 theme variants): a
// theme sheet declares them with `:root { color-scheme: light dark }`, a
// definition built in code sets them. Light alone by default. A set with
// neither is invalid (Theme::create refuses it).
struct GUI_FORMS_API ColourSchemeSet final {
    bool light{true};
    bool dark{};

    [[nodiscard]] constexpr bool contains(ColourScheme scheme) const noexcept {
        const bool held = scheme == ColourScheme::dark ? dark : light;
        return held;
    }
    friend constexpr bool operator==(const ColourSchemeSet& left, const ColourSchemeSet& right) noexcept {
        return left.light == right.light && left.dark == right.dark;
    }
};

// The palette GUI.Forms' high-contrast mode draws with (forced high
// contrast, PresentationSettings::high_contrast), named after the Win32
// system colours a host fills it from. `window` and `window_text` are the
// paper and its ink and lines; `button_face` and `button_text` the chrome
// plates and their ink; `highlight` and `highlight_text` a selection (and
// a pressed part); `gray_text` disabled ink; `hot_light` the focus cue and
// a hot or pending edge. Three state colours the system has no names for
// are kept apart: the pressed edge, the disabled edge and the invalid
// edge. gui_forms_high_contrast_palette() is GUI.Forms' own; a host whose
// platform has a high-contrast palette reports it in SystemColourHints::
// high_contrast while that mode is on.
struct GUI_FORMS_API HighContrastPalette final {
    Color window{};
    Color window_text{};
    Color button_face{};
    Color button_text{};
    Color highlight{};
    Color highlight_text{};
    Color gray_text{};
    Color hot_light{};
    Color pressed_edge{};
    Color disabled_edge{};
    Color invalid{};

    friend bool operator==(const HighContrastPalette& left, const HighContrastPalette& right) noexcept {
        return left.window == right.window && left.window_text == right.window_text &&
               left.button_face == right.button_face && left.button_text == right.button_text &&
               left.highlight == right.highlight && left.highlight_text == right.highlight_text &&
               left.gray_text == right.gray_text && left.hot_light == right.hot_light &&
               left.pressed_edge == right.pressed_edge && left.disabled_edge == right.disabled_edge &&
               left.invalid == right.invalid;
    }
};

// GUI.Forms' own high-contrast palette: white ink and lines on black,
// cyan cues, an inverse (white) selection, yellow pressed edges. Used on
// every host that reports no palette.
[[nodiscard]] constexpr HighContrastPalette gui_forms_high_contrast_palette() noexcept {
    HighContrastPalette palette{};
    palette.window = Color::rgba(0, 0, 0);
    palette.window_text = Color::rgba(255, 255, 255);
    palette.button_face = Color::rgba(0, 0, 0);
    palette.button_text = Color::rgba(255, 255, 255);
    palette.highlight = Color::rgba(255, 255, 255);
    palette.highlight_text = Color::rgba(0, 0, 0);
    palette.gray_text = Color::rgba(160, 160, 160);
    palette.hot_light = Color::rgba(0, 255, 255);
    palette.pressed_edge = Color::rgba(255, 255, 0);
    palette.disabled_edge = Color::rgba(128, 128, 128);
    palette.invalid = Color::rgba(255, 96, 96);
    return palette;
}

// The host's system colors, as hints a theme may read with
// `env(system-accent, <fallback>)` and `env(system-highlight, <fallback>)`
// (T4 theme variants, owner 2026-11-04): the accent color and the text
// selection color. Each is empty where the host reports none, and a
// theme then reads its fallback. They are hints: a theme may use,
// override or ignore them. GUI.Theme reads the accent in Color
// (`env(palette-accent, ...)`) and neither hint in Depth.
struct GUI_FORMS_API SystemColourHints final {
    stxlib::Optional<Color> accent{};
    stxlib::Optional<Color> highlight{};
    // The platform's high-contrast palette while its high-contrast mode is
    // on (Windows: GetSysColor, the active contrast theme, edited or not);
    // none otherwise and on hosts without one. Every window of the
    // resources then draws high contrast in it (ApplicationResources).
    stxlib::Optional<HighContrastPalette> high_contrast{};

    friend bool operator==(const SystemColourHints& left, const SystemColourHints& right) noexcept {
        return left.accent == right.accent && left.highlight == right.highlight &&
               left.high_contrast == right.high_contrast;
    }
};

} // namespace gui_forms
