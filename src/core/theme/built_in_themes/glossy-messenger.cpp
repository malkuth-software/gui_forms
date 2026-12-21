#include "code_theme_registration.hpp"

// The `glossy-messenger` theme's place in the built-in registry
// (code_theme_registration.hpp): the lavender instant-messenger look of the
// late 2000s, light only. Its sheets and build are
// FamiliarTheme::glossy_messenger's (src/core/theme/familiar_themes).

namespace gui_forms::detail {
namespace {

const FamiliarThemeBuild& build_glossy_messenger() {
    return familiar_theme_build(FamiliarTheme::glossy_messenger);
}

} // namespace

extern const CodeThemeRegistration built_in_theme_registration_glossy_messenger;
constexpr CodeThemeRegistration built_in_theme_registration_glossy_messenger{
    .id = "glossy-messenger", .title = "Glossy messenger", .order = 70U, .build = build_glossy_messenger,
    .deprecated = true};

} // namespace gui_forms::detail
