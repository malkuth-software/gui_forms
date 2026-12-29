#include "program_theme_bake.hpp"

#include "gui_forms/resources/image_registry/image_registry.hpp"
#include "gui_forms/theme/theme/theme.hpp"

#include <memory>
#include <utility>

namespace gui_forms::detail {

ProgramThemeBake bake_program_theme(const std::span<const ThemePackage> packages, const ThemeLibrary& library,
                                    const ThemeCompileOptions& options) {
    ProgramThemeBake result{};
    // The images a package names live in this registry only while the
    // definition is written: a bake carries a bundled image by its name.
    ImageRegistry images{};
    const ThemeCompileResult compiled = compile_theme_packages(packages, library, images, options);
    result.diagnostics.assign(compiled.diagnostics().begin(), compiled.diagnostics().end());
    if (!compiled.succeeded()) {
        return result;
    }
    const std::shared_ptr<const Theme> theme = compiled.theme();
    ThemeDefinition definition = (*theme).definition();
    definition.accent_seeding.follows_host = false;
    const theme_language::RolePalette& palette = theme_palette(*theme);
    result.written = write_theme_bake(definition, palette);
    if (!result.written.refusal.empty()) {
        return result;
    }
    ThemeDefinition read{};
    theme_language::RolePalette read_palette{};
    if (!read_theme_bake(result.written.bytes, read, read_palette) || !(read == definition) ||
        read_palette.roles != palette.roles) {
        result.written.refusal = "its bake does not read back as the theme it was written from";
        return result;
    }
    result.baked = true;
    return result;
}

} // namespace gui_forms::detail
