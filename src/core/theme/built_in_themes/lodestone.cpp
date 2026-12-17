#include "code_theme_registration.hpp"

// The `lodestone` theme's place in the built-in registry
// (code_theme_registration.hpp): the self-adjusting theme, derived from one
// colour by the perceptual depth rules. Its sheets and build are
// FamiliarTheme::lodestone's (src/core/theme/familiar_themes).

namespace gui_forms::detail {
namespace {

const FamiliarThemeBuild& build_lodestone() {
    return familiar_theme_build(FamiliarTheme::lodestone);
}

} // namespace

extern const CodeThemeRegistration built_in_theme_registration_lodestone;
constexpr CodeThemeRegistration built_in_theme_registration_lodestone{
    .id = "lodestone", .title = "Lodestone", .order = 80U, .build = build_lodestone};

} // namespace gui_forms::detail
