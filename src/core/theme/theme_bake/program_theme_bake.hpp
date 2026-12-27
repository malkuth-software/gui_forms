#pragma once
// A program's own theme packages baked at build time (gui_forms_add_theme
// BASE, under gui_forms_theme_bakes FIXED_THEME): the packages compiled onto
// their base as ApplicationResources::compile_theme_packages compiles them
// at run time, and the theme's definition written as a theme bake
// (theme_bake.hpp). The program carries it under program_theme_bake_key(<the
// package's name>) and makes the theme from it with read_program_theme_bake
// (gui_forms/theme/program_theme_bake), with no theme language.
//
// This source reaches the theme compiler. Only theme_check's --bake and the
// tests name it, so a FIXED_THEME program, which links neither, carries no
// compiler through it.
#include "theme_bake.hpp"

#include "gui_forms/theme/theme_compiler/theme_compiler.hpp"

#include <span>
#include <vector>

namespace gui_forms::detail {

// What baking a program's packages gave: the bake (its refusal empty), or a
// refusal, with the compile's findings either way.
struct ProgramThemeBake final {
    // The compile succeeded and the bake was written and read back equal.
    bool baked{};
    ThemeBakeWrite written{};
    std::vector<ThemeCompileDiagnostic> diagnostics{};
};

// Compiles `packages` onto `options.base` as one cascade, with `library`
// and `options` as compile_theme_packages takes them, and writes the
// theme's definition as a bake. A baked theme keeps the accent it was
// compiled at: it does not follow the host's. Refused (baked false) when the
// compile refuses, when the definition cannot be baked (a program
// primitive, a stock icon replacement or an application font family;
// written.refusal says which), or when the bake does not read back as the
// definition it was written from.
[[nodiscard]] ProgramThemeBake bake_program_theme(std::span<const ThemePackage> packages, const ThemeLibrary& library,
                                                  const ThemeCompileOptions& options);

} // namespace gui_forms::detail
