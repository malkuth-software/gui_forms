#include "code_theme_registration.hpp"

// The `windows-professional` theme's place in the built-in registry
// (code_theme_registration.hpp): the stock Windows-familiar theme, light and
// dark. Its sheets and build are FamiliarTheme::windows_professional's
// (src/core/theme/familiar_themes).

namespace gui_forms::detail {
namespace {

const FamiliarThemeBuild& build_windows_professional() {
    return familiar_theme_build(FamiliarTheme::windows_professional);
}

} // namespace

extern const CodeThemeRegistration built_in_theme_registration_windows_professional;
constexpr CodeThemeRegistration built_in_theme_registration_windows_professional{
    .id = "windows-professional", .title = "Windows professional", .order = 10U, .build = build_windows_professional,
    .deprecated = true};

} // namespace gui_forms::detail
