#include "code_theme_registration.hpp"

// The `modern-flat` theme's place in the built-in registry
// (code_theme_registration.hpp): a flat modern look whose boundaries, hover,
// focus and input stay unequivocal. Its sheets and build are
// FamiliarTheme::modern_flat's (src/core/theme/familiar_themes).

namespace gui_forms::detail {
namespace {

const FamiliarThemeBuild& build_modern_flat() {
    return familiar_theme_build(FamiliarTheme::modern_flat);
}

} // namespace

extern const CodeThemeRegistration built_in_theme_registration_modern_flat;
constexpr CodeThemeRegistration built_in_theme_registration_modern_flat{
    .id = "modern-flat", .title = "Modern flat", .order = 30U, .build = build_modern_flat, .deprecated = true};

} // namespace gui_forms::detail
