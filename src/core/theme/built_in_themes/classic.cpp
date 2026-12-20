#include "code_theme_registration.hpp"

// The `classic` theme's place in the built-in registry
// (code_theme_registration.hpp): the Windows 2000 look, its system colors
// and bevels on #D4D0C8. Its sheets and build are FamiliarTheme::classic's
// (src/core/theme/familiar_themes).

namespace gui_forms::detail {
namespace {

const FamiliarThemeBuild& build_classic() {
    return familiar_theme_build(FamiliarTheme::classic);
}

} // namespace

extern const CodeThemeRegistration built_in_theme_registration_classic;
constexpr CodeThemeRegistration built_in_theme_registration_classic{
    .id = "classic", .title = "Classic", .order = 20U, .build = build_classic, .deprecated = true};

} // namespace gui_forms::detail
