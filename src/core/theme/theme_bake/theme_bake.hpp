#pragma once
// Theme bakes: a compiled theme, written at build time and read at run time
// without the theme language (owner rulings 2026-12-25: "opt in plus
// styles"). The CHECK path's compile (GUIForms::theme_check) keeps its result
// as a bake instead of discarding it, and a program that declares a fixed
// theme (gui_forms_theme_bakes(<target> ... FIXED_THEME)) carries the bakes
// in its own generated source and links no theme compiler.
//
// Two kinds of bake, one encoding:
// - a theme: its ThemeDefinition, as Theme::definition() holds it. The
//   reader's definition made into a theme (Theme::create) is the compiled
//   theme again: the forced high-contrast and derived dark records are made
//   again from the ordinary ones, as they were made at the compile.
// - an inline style: the ThemeRuleSheet its text compiles to against a baked
//   theme (gui_forms_add_inline_styles), which Control::set_inline_style
//   lowers at run time (CompiledThemeRules::compile_inline).
//
// The encoding (theme_bake.cpp) walks the field lists in theme_bake_fields.hpp:
// integers and enums as LEB128, doubles as zero, a float32 or a float64,
// strings and vectors with their lengths, optionals with a presence byte. A
// bundled image is written by its name and a font family by its name, since
// their ids depend on what a program carries; the reader finds them again by
// name (find_bundled_image, font_family_named). A bake holds no program
// primitives, no stock icon replacements and no application font families:
// the writer refuses a theme that has any.
#include "gui_forms/theme/theme_rules/theme_rules.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/theme/types/theme_types.hpp"
#include "../../theme_language/value/theme_value.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::detail {

// No field written as its default (theme_bake_write's default_field).
inline constexpr std::size_t theme_bake_every_field = static_cast<std::size_t>(-1);

struct ThemeBakeWrite final {
    std::vector<std::byte> bytes{};
    // Why the writer refused, or empty.
    std::string refusal{};
    // How many fields it wrote (the leaves of the walk): the negative
    // control's range.
    std::size_t fields{};
    // Whether the dropped field lies in a part the value's equality leaves
    // out by design (a rule's provenance, an entry past a bounded array's
    // live count): such a drop reads back equal.
    bool dropped_uncompared{};
};

// Writes `definition`. `default_field`, below `fields`, writes that one field
// as its type's default instead: the class test's negative control, a writer
// that drops a field.
[[nodiscard]] ThemeBakeWrite write_theme_bake(ThemeDefinition definition,
                                              std::size_t default_field = theme_bake_every_field);
// Writes `definition` and, after it, the palette section: the palette the
// theme's compilation resolved (its ThemeSourceRecord's, base sheet and
// packages), every slot's variants with their media conditions, which an
// inline style's role() reads against the baked theme as it does against
// the compiled one, its dark variants included.
[[nodiscard]] ThemeBakeWrite write_theme_bake(ThemeDefinition definition, const theme_language::KeptPalette& palette);
[[nodiscard]] ThemeBakeWrite write_rule_sheet_bake(ThemeRuleSheet sheet,
                                                   std::size_t default_field = theme_bake_every_field);

// Reads a bake into `definition` (or `sheet`). False, leaving it
// unspecified, for bytes that are not a whole bake of that kind written for
// this engine version.
[[nodiscard]] bool read_theme_bake(std::span<const std::byte> bytes, ThemeDefinition& definition);
[[nodiscard]] bool read_rule_sheet_bake(std::span<const std::byte> bytes, ThemeRuleSheet& sheet);
// As above, with the palette section into `palette`. A bake written before
// the section (or by write_theme_bake without a palette) reads as an empty
// palette, and the theme made from it refuses an inline role() (E415), as
// such a theme always did.
[[nodiscard]] bool read_theme_bake(std::span<const std::byte> bytes, ThemeDefinition& definition,
                                   theme_language::KeptPalette& palette);

// The theme a bake holds: Theme::create of its definition, keeping the
// record an inline style's role() reads, the palette and the definition's
// application roles, as a compiled theme keeps it.
[[nodiscard]] std::shared_ptr<const Theme> theme_from_bake(const ThemeDefinition& definition,
                                                           const theme_language::KeptPalette& palette);
// The palette `theme` keeps for inline styles (empty for a theme made from a
// definition alone): what a bake of it writes.
[[nodiscard]] const theme_language::KeptPalette& theme_palette(const Theme& theme) noexcept;

// The key a built-in theme's bake is carried under (BakedTheme::key): its id,
// with "/color" for GUI.Theme's Color mode.
[[nodiscard]] inline std::string built_in_theme_bake_key(const std::string_view id, const GuiThemeMode mode) {
    std::string key(id);
    if (mode == GuiThemeMode::color) {
        key.append("/color");
    }
    return key;
}

// The key a program's own theme package's bake is carried under
// (gui_forms_add_theme BASE, read_program_theme_bake): "package:" and the
// package's name, as its theme.json gives it.
[[nodiscard]] inline std::string program_theme_bake_key(const std::string_view package_name) {
    std::string key("package:");
    key.append(package_name);
    return key;
}

} // namespace gui_forms::detail
