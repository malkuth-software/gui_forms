#include "code_theme_registration.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/theme/gui_forms_theme/gui_forms_theme.hpp"

#include <type_traits>

// Keep the original build available to explicit requests for the
// Prototype base, including programs that saved its earlier id.
namespace gui_forms::detail {
namespace {

FamiliarThemeBuild describe_prototype() {
    const GuiFormsThemeBuild& base = gui_forms_theme_build();
    FamiliarThemeBuild build{};
    build.theme = base.theme;
    build.diagnostics = base.diagnostics;
    build.compile_operations = base.floor_compile_operations + base.compile_operations;
    build.build_time = base.build_time;
    return build;
}

using HeldPrototype = ProcessStatic<const FamiliarThemeBuild>;
static_assert(std::is_trivially_destructible_v<HeldPrototype>);

const FamiliarThemeBuild& prototype_build() {
    static const HeldPrototype held{describe_prototype};
    return held.get();
}

} // namespace

extern const CodeThemeRegistration built_in_theme_registration_gui_forms;
constexpr CodeThemeRegistration built_in_theme_registration_gui_forms{
    .id = "gui-forms", .title = "Gui.Prototype", .order = 0U, .build = prototype_build, .deprecated = true};

} // namespace gui_forms::detail
