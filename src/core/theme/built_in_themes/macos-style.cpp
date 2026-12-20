#include "code_theme_registration.hpp"

// The `macos-style` theme's place in the built-in registry
// (code_theme_registration.hpp): a macOS-like look after Puppertino, light
// and dark. Its sheets and build are FamiliarTheme::macos_style's
// (src/core/theme/familiar_themes).

namespace gui_forms::detail {
namespace {

const FamiliarThemeBuild& build_macos_style() {
    return familiar_theme_build(FamiliarTheme::macos_style);
}

} // namespace

extern const CodeThemeRegistration built_in_theme_registration_macos_style;
constexpr CodeThemeRegistration built_in_theme_registration_macos_style{
    .id = "macos-style", .title = "macOS style", .order = 60U, .build = build_macos_style, .deprecated = true};

} // namespace gui_forms::detail
