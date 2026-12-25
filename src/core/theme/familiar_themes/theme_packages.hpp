#pragma once

#include "gui_forms/theme/familiar_themes/familiar_themes.hpp"
#include "gui_forms/theme/theme_compiler/theme_compiler.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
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

// One embedded package as the built-in registry lists it (built_in_themes):
// its id (its directory's name, which its manifest's `name` repeats), the
// manifest's title (the id where it gives none), order (`ordered` false
// where it gives none) and accent, 0xRRGGBB (`has_accent` false where it
// gives none): the colour a package that is no FamiliarTheme is compiled
// at, and its build's palettes are derived from.
struct EmbeddedThemePackage final {
    std::string_view id{};
    std::string_view title{};
    std::uint32_t order{};
    bool ordered{};
    std::uint32_t accent{};
    bool has_accent{};
    // The manifest's `deprecated`: resolved by id, not offered.
    bool deprecated{};
};

// Every package in assets/themes, by id (cmake/embed_theme_packages.cmake).
[[nodiscard]] std::span<const EmbeddedThemePackage> built_in_theme_packages() noexcept;

// The built-in package `id` (its manifest and every file it names), or an
// empty package (no manifest) where no package of that id ships.
[[nodiscard]] ThemePackage built_in_theme_package(std::string_view id);

// GUI.Theme built from `seed` as build_gui_theme builds it, the theme
// alone: without the seed inspector's palettes, depth reading and report,
// which only build_gui_theme's callers read. The host-accent rebuild
// (ApplicationResources::install_host_accent_theme) takes it.
[[nodiscard]] std::shared_ptr<const Theme> gui_theme_alone(const GuiThemeSeed& seed);

// The built-in package `id`'s variant `variant` (its manifest's
// `variants`), verified against its hash; empty where the package or the
// variant is absent or does not verify.
[[nodiscard]] std::string built_in_theme_variant(std::string_view id, std::string_view variant);

} // namespace gui_forms::detail
