#include "code_theme_registration.hpp"

// The `windows7-style` theme's place in the built-in registry
// (code_theme_registration.hpp): an Aero-like look, its windows opaque until
// glass arrives. Its sheets and build are FamiliarTheme::windows7_style's
// (src/core/theme/familiar_themes).

namespace gui_forms::detail {
namespace {

const FamiliarThemeBuild& build_windows7_style() {
    return familiar_theme_build(FamiliarTheme::windows7_style);
}

} // namespace

extern const CodeThemeRegistration built_in_theme_registration_windows7_style;
constexpr CodeThemeRegistration built_in_theme_registration_windows7_style{
    .id = "windows7-style", .title = "Windows 7 style", .order = 50U, .build = build_windows7_style,
    .deprecated = true};

} // namespace gui_forms::detail
