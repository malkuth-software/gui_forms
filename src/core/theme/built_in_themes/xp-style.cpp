#include "code_theme_registration.hpp"

// The `xp-style` theme's place in the built-in registry
// (code_theme_registration.hpp): a Luna-like look, white-to-beige plates
// with navy frames. Its sheets and build are FamiliarTheme::xp_style's
// (src/core/theme/familiar_themes).

namespace gui_forms::detail {
namespace {

const FamiliarThemeBuild& build_xp_style() {
    return familiar_theme_build(FamiliarTheme::xp_style);
}

} // namespace

extern const CodeThemeRegistration built_in_theme_registration_xp_style;
constexpr CodeThemeRegistration built_in_theme_registration_xp_style{
    .id = "xp-style", .title = "XP style", .order = 40U, .build = build_xp_style, .deprecated = true};

} // namespace gui_forms::detail
