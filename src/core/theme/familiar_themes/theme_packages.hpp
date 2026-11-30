#pragma once

#include "gui_forms/theme/theme_compiler/theme_compiler.hpp"

#include <cstddef>
#include <span>
#include <string_view>

// Internal: the theme packages that ship with GUI.Forms (runtime themes,
// owner 2026-11-29: a theme that cannot be loaded at run time is a design
// fault). Each built-in theme that has become a package is a directory in
// assets/themes (theme.json, floor.css, floor-dark.css where it has one,
// parts.css), compiled into Core as bytes (cmake/embed_theme_packages.cmake)
// and built through compile_theme_package, exactly as a program that loads
// the same directory from disk builds it.

namespace gui_forms::detail {

// One embedded file: its theme, its path in the package, its bytes.
struct EmbeddedThemeFile final {
    std::string_view theme{};
    std::string_view path{};
    std::span<const unsigned char> bytes{};
};

// The built-in package `id` (its manifest and every file it names), or an
// empty package (no manifest) where no package of that id ships.
[[nodiscard]] ThemePackage built_in_theme_package(std::string_view id);

} // namespace gui_forms::detail
