#include "theme_compiler_seam.hpp"
#include "../../failure/fail_fast.hpp"
#include "../../resources/theme_bakes/theme_bakes.hpp"
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The compiling functions, each through the program's compiler entries
// (theme_compiler_seam.hpp). This file names no compiler function: a
// program that declares FIXED_THEME carries none.
namespace gui_forms {
namespace {

[[nodiscard]] const detail::ThemeCompilerEntries* compiler() noexcept {
    const detail::ThemeCompilerEntries* const entries = detail::program_theme_bakes().compiler;
    return entries;
}

[[nodiscard]] ThemeCompileDiagnostic left_out_diagnostic(const std::string_view entry) {
    ThemeCompileDiagnostic made{};
    made.code = "E990";
    made.name = "theme_compiler_left_out";
    made.severity = ThemeDiagnosticSeverity::error;
    made.detail = std::string(detail::program_theme_bakes().declaration) +
                  " declares FIXED_THEME: the program carries no theme compiler, so " + std::string(entry) +
                  " compiles nothing";
    return made;
}

[[nodiscard]] ThemeCompileResult left_out(const std::string_view entry) {
    std::vector<ThemeCompileDiagnostic> diagnostics{};
    diagnostics.push_back(left_out_diagnostic(entry));
    return ThemeCompileResult::refused(std::move(diagnostics));
}

// A fixed program's build proves it never reaches these: a code theme's
// floor has no refusal to give.
[[noreturn]] void left_out_fatally(const std::string_view entry) noexcept {
    detail::fail_fast(stxlib::Operation{"theme_compiler.left_out"}, entry);
}

} // namespace

ThemeCompileResult compile_theme_package(const ThemePackage& package, const ThemeLibrary& library,
                                         ImageRegistry& images, const ThemeCompileOptions& options) {
    const detail::ThemeCompilerEntries* const entries = compiler();
    if (entries == nullptr) {
        return left_out("compile_theme_package");
    }
    return (*(*entries).compile_theme_package)(package, library, images, options);
}

ThemeValidation validate_theme_packages(std::span<const ThemePackage> packages, const ThemeLibrary& library,
                                        const ThemeCompileOptions& options) {
    const detail::ThemeCompilerEntries* const entries = compiler();
    if (entries == nullptr) {
        ThemeValidation refused{};
        refused.diagnostics.push_back(left_out_diagnostic("validate_theme_packages"));
        return refused;
    }
    return (*(*entries).validate_theme_packages)(packages, library, options);
}

ThemeCompileResult compile_theme_packages(std::span<const ThemePackage> packages, const ThemeLibrary& library,
                                          ImageRegistry& images, const ThemeCompileOptions& options) {
    const detail::ThemeCompilerEntries* const entries = compiler();
    if (entries == nullptr) {
        return left_out("compile_theme_packages");
    }
    return (*(*entries).compile_theme_packages)(packages, library, images, options);
}

ThemeCompileResult compile_installed_theme(std::string_view name, const ThemeLibrary& library, ImageRegistry& images,
                                           const ThemeCompileOptions& options) {
    const detail::ThemeCompilerEntries* const entries = compiler();
    if (entries == nullptr) {
        return left_out("compile_installed_theme");
    }
    return (*(*entries).compile_installed_theme)(name, library, images, options);
}

ThemeCompileResult compile_user_theme(const UserThemeFiles& files, const ThemeLibrary& program, ImageRegistry& images,
                                      const ThemeCompileOptions& options, ThemeRuleSet set, UserThemeHeader* header) {
    const detail::ThemeCompilerEntries* const entries = compiler();
    if (entries == nullptr) {
        return left_out("compile_user_theme");
    }
    return (*(*entries).compile_user_theme)(files, program, images, options, set, header);
}

namespace detail {

ThemeCompileResult compile_theme_package_counted(const ThemePackage& package, ImageRegistry& images,
                                                 const ThemeCompileOptions& options, std::uint64_t& operations) {
    const ThemeCompilerEntries* const entries = compiler();
    if (entries == nullptr) {
        return left_out("a built-in theme package's compile");
    }
    return (*(*entries).compile_theme_package_counted)(package, images, options, operations);
}

std::shared_ptr<const ControlInlineStyle> compile_inline_style(std::string_view text, const ControlAnatomy& anatomy,
                                                               std::string_view stable_id, std::string_view file,
                                                               const Theme& theme,
                                                               std::vector<ThemeCompileDiagnostic>& diagnostics) {
    const ThemeCompilerEntries* const entries = compiler();
    if (entries == nullptr) {
        ThemeCompileDiagnostic made = left_out_diagnostic("set_inline_style(text)");
        made.file = std::string(file);
        diagnostics.push_back(std::move(made));
        return nullptr;
    }
    return (*(*entries).compile_inline_style)(text, anatomy, stable_id, file, theme, diagnostics);
}

std::shared_ptr<const CompiledThemeRules> compile_theme_look(std::string_view text, std::string_view file,
                                                             std::span<const ControlAnatomy> controls,
                                                             const Theme& theme,
                                                             std::vector<ThemeCompileDiagnostic>& diagnostics) {
    const ThemeCompilerEntries* const entries = compiler();
    if (entries == nullptr) {
        ThemeCompileDiagnostic made = left_out_diagnostic("a composite control's look");
        made.file = std::string(file);
        diagnostics.push_back(std::move(made));
        return nullptr;
    }
    return (*(*entries).compile_theme_look)(text, file, controls, theme, diagnostics);
}

BuiltInThemeCompilation compile_built_in_theme(const ThemeDefinition& floor, std::string_view file,
                                               std::string_view sheet, std::span<const ControlAnatomy> controls,
                                               const SystemColourHints& colours) {
    const ThemeCompilerEntries* const entries = compiler();
    if (entries == nullptr) {
        left_out_fatally("a code theme's parts sheet reached in a FIXED_THEME program (declare the theme in THEMES)");
    }
    return (*(*entries).compile_built_in_theme)(floor, file, sheet, controls, colours);
}

FloorTheme evaluate_floor_theme(std::string_view id, std::string_view file, std::string_view sheet,
                                std::string_view dark_file, std::string_view dark_sheet,
                                const SheetStructure* structure, const SystemColourHints& colours) {
    const ThemeCompilerEntries* const entries = compiler();
    if (entries == nullptr) {
        left_out_fatally("a code theme's floor reached in a FIXED_THEME program (declare the theme in THEMES)");
    }
    return (*(*entries).evaluate_floor_theme)(id, file, sheet, dark_file, dark_sheet, structure, colours);
}

FloorSheetEvaluation evaluate_floor_sheet(std::string_view file, std::string_view sheet,
                                          const ControlVisualRecipe& structure, ThemeDefinition& definition,
                                          const SystemColourHints& colours) {
    const ThemeCompilerEntries* const entries = compiler();
    if (entries == nullptr) {
        left_out_fatally("a code theme's floor sheet reached in a FIXED_THEME program (declare the theme in THEMES)");
    }
    return (*(*entries).evaluate_floor_sheet)(file, sheet, structure, definition, colours);
}

} // namespace detail
} // namespace gui_forms
