#pragma once

#include "gui_forms/anatomy/types/anatomy_types.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/theme/theme_compiler/theme_compiler.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace gui_forms::detail {

// What compiling a built-in theme's sheet gave: the theme (null when the
// sheet was refused), every diagnostic in the order found, and the
// compiler's work (ThemeCompileWork::operations) for the sheet.
struct BuiltInThemeCompilation final {
    std::shared_ptr<const Theme> theme{};
    std::vector<ThemeCompileDiagnostic> diagnostics{};
    std::uint64_t operations{};
};

// Compiles `sheet`, named `file` in its diagnostics, at the program
// theme's levels onto `floor` (its recipes, structure and other fields),
// against the control types `controls` (with the node canvas's anatomy
// where they lack it; cp31), and makes the theme, which keeps
// the sheet as its source for inline styles (T3 P12b) as a compiled
// package's does. `floor` is read, never changed; a refused sheet makes no
// theme. The built-in theme `gui-forms` is made this way (stage T4,
// decision T4-3: its sheets compiled at first use).
// `colours` are the host's colour hints the sheet's env() reads (a package's
// floor follows the host's accent as its sheets do); none by default.
[[nodiscard]] BuiltInThemeCompilation compile_built_in_theme(const ThemeDefinition& floor, std::string_view file,
                                                             std::string_view sheet,
                                                             std::span<const ControlAnatomy> controls,
                                                             const SystemColourHints& colours = {});

// What evaluating a floor sheet found (evaluate_floor_sheet): every
// diagnostic in the order found, the compiler's work, and whether the
// sheet compiled and so replaced the families' recipes.
struct FloorSheetEvaluation final {
    std::vector<ThemeCompileDiagnostic> diagnostics{};
    std::uint64_t operations{};
    bool evaluated{};
};

// Compiles floor sheet `sheet`, named `file` in its diagnostics, onto
// `definition` (read for the compile) against the stock control types and,
// when it compiles, replaces every family's recipes in `definition` with
// the sheet's, evaluated over `structure` (fill_family_recipes; T4 floor
// sheet, owner option 1). A refused sheet leaves `definition` unchanged.
// The built-in themes `gui-forms` and the Windows-familiar ones make their
// floors this way.
[[nodiscard]] FloorSheetEvaluation evaluate_floor_sheet(std::string_view file, std::string_view sheet,
                                                        const ControlVisualRecipe& structure,
                                                        ThemeDefinition& definition,
                                                        const SystemColourHints& colours = {});

// A theme's floor, evaluated (evaluate_floor_theme): its definition (the
// floor sheet's recipes over windows-professional's structural definition,
// its structure, and its dark sheet's records as authored dark ones), what
// evaluating it found, and whether the light floor compiled.
struct FloorTheme final {
    std::unique_ptr<ThemeDefinition> definition{};
    std::vector<ThemeCompileDiagnostic> diagnostics{};
    std::uint64_t operations{};
    bool evaluated{};
};

// Evaluates a theme's floor (runtime themes, owner 2026-11-29): the light
// floor sheet `sheet` (named `file`), and the dark one where `dark_sheet` is
// not empty, onto windows-professional's structural definition, as id `id`.
// The structure is `structure` when given, else the light floor's own
// `@structure` (SheetStructure; its defaults where it declares none): its
// compatibility colours and scroll arrows set the definition, its focus ring
// and pressed offset the recipes. A dark floor that compiles makes the
// theme light and dark, its records the authored dark ones; a refused one
// leaves it light only. A theme package with a floor and the
// Windows-familiar themes are built this way, one code path.
[[nodiscard]] FloorTheme evaluate_floor_theme(std::string_view id, std::string_view file, std::string_view sheet,
                                              std::string_view dark_file, std::string_view dark_sheet,
                                              const SheetStructure* structure,
                                              const SystemColourHints& colours = {});

// compile_theme_package with no library, adding the compiler's work (the
// floor's evaluation and each sheet compiled) to `operations`: for the
// built-in packages, whose builds report their work as every familiar
// theme's does.
[[nodiscard]] ThemeCompileResult compile_theme_package_counted(const ThemePackage& package, ImageRegistry& images,
                                                               const ThemeCompileOptions& options,
                                                               std::uint64_t& operations,
                                                               std::string_view treatment = {});

} // namespace gui_forms::detail
