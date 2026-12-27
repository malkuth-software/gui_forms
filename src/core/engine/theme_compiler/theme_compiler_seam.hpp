#pragma once
// The theme compiler's run-time entry points, reached only through the
// program's theme bakes (theme_bakes.hpp, ProgramThemeBakes::compiler), so
// that a program which declares a fixed theme
// (gui_forms_theme_bakes(<target> ... FIXED_THEME)) links no theme compiler:
// nothing in Core names the compiler's functions except the table below,
// and only a program's generated bakes source (or the archive
// gui_forms_theme_bakes_all, for every other program) names the table.
//
// The public and internal functions that compile (compile_theme_package,
// compile_user_theme, compile_inline_style, ...) keep their declarations;
// theme_compiler_seam.cpp defines them, each calling its entry here, or,
// in a fixed program, refusing with E990 theme_compiler_left_out (a
// ThemeCompileResult or a null style), or failing fast where the caller
// has no refusal to give (a code theme's floor, which a fixed program's
// build proves it never reaches). The compiling definitions are those in
// theme_compiler.cpp, named in detail::compiler_entry.
#include "built_in_theme.hpp"
#include "composite_look_compile.hpp"
#include "control_inline_style.hpp"
#include "../../resources/theme_bakes/theme_bakes.hpp"
#include "gui_forms/theme/familiar_themes/familiar_themes.hpp"
#include "gui_forms/theme/theme_compiler/theme_compiler.hpp"
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace gui_forms::detail {

namespace compiler_entry {

[[nodiscard]] ThemeCompileResult compile_theme_package(const ThemePackage& package, const ThemeLibrary& library,
                                                       ImageRegistry& images, const ThemeCompileOptions& options);
[[nodiscard]] ThemeCompileResult compile_theme_package_counted(const ThemePackage& package, ImageRegistry& images,
                                                               const ThemeCompileOptions& options,
                                                               std::uint64_t& operations);
[[nodiscard]] ThemeValidation validate_theme_packages(std::span<const ThemePackage> packages,
                                                      const ThemeLibrary& library, const ThemeCompileOptions& options);
[[nodiscard]] ThemeCompileResult compile_theme_packages(std::span<const ThemePackage> packages,
                                                        const ThemeLibrary& library, ImageRegistry& images,
                                                        const ThemeCompileOptions& options);
[[nodiscard]] ThemeCompileResult compile_installed_theme(std::string_view name, const ThemeLibrary& library,
                                                         ImageRegistry& images, const ThemeCompileOptions& options);
[[nodiscard]] ThemeCompileResult compile_user_theme(const UserThemeFiles& files, const ThemeLibrary& program,
                                                    ImageRegistry& images, const ThemeCompileOptions& options,
                                                    ThemeRuleSet set, UserThemeHeader* header);
[[nodiscard]] std::shared_ptr<const ControlInlineStyle> compile_inline_style(
    std::string_view text, const ControlAnatomy& anatomy, std::string_view stable_id, std::string_view file,
    const Theme& theme, std::vector<ThemeCompileDiagnostic>& diagnostics);
[[nodiscard]] std::shared_ptr<const CompiledThemeRules> compile_theme_look(
    std::string_view text, std::string_view file, std::span<const ControlAnatomy> controls, const Theme& theme,
    std::vector<ThemeCompileDiagnostic>& diagnostics);
[[nodiscard]] BuiltInThemeCompilation compile_built_in_theme(const ThemeDefinition& floor, std::string_view file,
                                                             std::string_view sheet,
                                                             std::span<const ControlAnatomy> controls,
                                                             const SystemColourHints& colours);
[[nodiscard]] FloorTheme evaluate_floor_theme(std::string_view id, std::string_view file, std::string_view sheet,
                                              std::string_view dark_file, std::string_view dark_sheet,
                                              const SheetStructure* structure, const SystemColourHints& colours);
[[nodiscard]] FloorSheetEvaluation evaluate_floor_sheet(std::string_view file, std::string_view sheet,
                                                        const ControlVisualRecipe& structure,
                                                        ThemeDefinition& definition, const SystemColourHints& colours);

// familiar_themes.cpp: a built-in package's read and compile.
[[nodiscard]] ThemeCompileResult compile_built_in_package(std::string_view id, Color accent,
                                                          ThemeAccentSeeding seeding, PerceptualThemeBuild& result);

} // namespace compiler_entry

// The built-in package `id` for `accent` and `seeding`: the program's baked
// theme of its key where it carries one (`result`'s theme set, a compiled
// result), else compiled through the program's compiler, else refused
// (E990). Not a compiler function: it names the compiler only through the
// program's entries.
[[nodiscard]] ThemeCompileResult compile_built_in_package(std::string_view id, Color accent,
                                                          ThemeAccentSeeding seeding, PerceptualThemeBuild& result);

// An inline style's rule sheet, compiled as compile_inline_style compiles it
// before lowering (with the theme's readers appended where it is bound):
// what gui_forms_add_inline_styles bakes (theme_check --inline-style). A
// compiler function: only a program or tool that keeps the compiler calls it.
[[nodiscard]] bool compile_inline_style_sheet(std::string_view text, const ControlAnatomy& anatomy,
                                              std::string_view stable_id, std::string_view file, const Theme& theme,
                                              std::vector<ThemeCompileDiagnostic>& diagnostics, ThemeRuleSheet& sheet,
                                              bool& bound);

struct ThemeCompilerEntries final {
    decltype(&compiler_entry::compile_theme_package) compile_theme_package{};
    decltype(&compiler_entry::compile_theme_package_counted) compile_theme_package_counted{};
    decltype(&compiler_entry::validate_theme_packages) validate_theme_packages{};
    decltype(&compiler_entry::compile_theme_packages) compile_theme_packages{};
    decltype(&compiler_entry::compile_installed_theme) compile_installed_theme{};
    decltype(&compiler_entry::compile_user_theme) compile_user_theme{};
    decltype(&compiler_entry::compile_inline_style) compile_inline_style{};
    decltype(&compiler_entry::compile_theme_look) compile_theme_look{};
    decltype(&compiler_entry::compile_built_in_theme) compile_built_in_theme{};
    decltype(&compiler_entry::evaluate_floor_theme) evaluate_floor_theme{};
    decltype(&compiler_entry::evaluate_floor_sheet) evaluate_floor_sheet{};
    decltype(&compiler_entry::compile_built_in_package) compile_built_in_package{};
};

} // namespace gui_forms::detail
