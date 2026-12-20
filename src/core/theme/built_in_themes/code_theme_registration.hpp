#pragma once

#include "gui_forms/theme/familiar_themes/familiar_themes.hpp"

#include <cstdint>
#include <string_view>

// Internal: how a theme written in C++ joins the built-in registry
// (built_in_themes; owner, 2026-12-16: the registry accumulates the themes,
// no list kept by hand). Each C++ theme registers itself in its own file,
// src/core/theme/built_in_themes/<id>.cpp, by defining
//
//     extern const CodeThemeRegistration built_in_theme_registration_<id>;
//
// with `<id>` the file's name as a C identifier (modern-flat.cpp defines
// built_in_theme_registration_modern_flat). The build collects the folder
// (CMakeLists.txt, CONFIGURE_DEPENDS) and writes the table of every
// registration, code_themes.inc, which the registry reads; writing the
// file is the whole change. The table, not a static initializer, is what
// gathers them: Core is a static library, and a linker keeps no object
// that nothing references, so a registration that ran from its own
// constructor would vanish from every program that never names it.

namespace gui_forms::detail {

// Builds the theme on its first call and keeps it for the life of the
// program (thread-safe), as familiar_theme_build does.
using CodeThemeBuild = const FamiliarThemeBuild& (*)();

struct CodeThemeRegistration final {
    // The theme's id, its file's name.
    std::string_view id{};
    // The title a program shows for it.
    std::string_view title{};
    // Where the registry lists it, lowest first; ties by id.
    std::uint32_t order{};
    CodeThemeBuild build{};
    // Kept for compatibility: built_in_theme_named resolves it, and
    // built_in_themes does not offer it.
    bool deprecated{};
};

} // namespace gui_forms::detail
