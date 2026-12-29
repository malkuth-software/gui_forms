#pragma once

#include "gui_forms/anatomy/types/anatomy_types.hpp"
#include "gui_forms/types/engine_types/engine_types.hpp"
#include "gui_forms/types/geometry/geometry.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"
#include "gui_forms/theme/theme_rules/theme_rules.hpp"
#include "../../theme_language/syntax_tree/theme_syntax_tree.hpp"
#include "../../theme_language/value/theme_value.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Internal: what a compiled theme package keeps of its source (T3 P12b),
// so that a control's inline style defining custom properties can be
// compiled against the theme: the theme's rules reading those properties
// are lowered again with the style's definitions.

namespace gui_forms::detail {

// One image resource of the theme, as its compilation read it. The image
// is the theme's own (its lease keeps it in the registry while the theme
// lives).
struct ThemeSourceImage final {
    std::string resource{};
    ImageId image{};
    Size pixel_size{};
};

// One sheet of a closure's combined text: the name its diagnostics give
// it, and where its bytes are in ThemeSourceRecord::text.
struct ThemeSourceSheet final {
    std::string file{};
    std::size_t start{};
    std::size_t length{};
};

// Every theme keeps one (owner, 2026-10-31: the default theme keeps its
// source like any other). A theme made from a definition alone, the
// built-in default among them, keeps the empty sheet's: its rules read no
// custom properties, so an inline style compiled against it reads its own
// definitions only. Once the default theme is written as sheets (T4),
// their text goes here as a package's does.
struct ThemeSourceRecord final {
    // The closure's sheets as one text (compile_closure's combined text),
    // and the name its diagnostics give it.
    std::string text{};
    std::string file{};
    // Preserve the boundary between base and program palette budgets
    // when recompiling an inline style or a composite look.
    std::optional<std::uint32_t> base_end{};
    // The theme's compilation's tokens and tree of `text` (P12b): an
    // inline style compiled against the theme tokenizes and parses only its
    // own rules after them (ThemeCompileInput::prefix_parse). Empty for a
    // theme made from a definition alone, whose text is empty.
    theme_language::ThemeSheetParse parse{};
    // The closure's sheets in `text`, in order, to place the diagnostics of
    // a compilation of it in their own sheets; empty for one sheet.
    std::vector<ThemeSourceSheet> sheets{};
    // The custom property names the theme defines, sorted: an inline style
    // reading one it does not define reads the theme's (P12b).
    std::vector<std::string> defined_names{};
    // The theme's palette as its compilation resolved it (each slot's
    // variants, the base sheet's and its packages'), and its application
    // roles in slot order: an inline style's role() reads them
    // (ThemeCompileInput::theme_palette). A theme made from a bake keeps
    // the bake's; one made from a definition alone, none.
    theme_language::KeptPalette palette{};
    std::vector<ApplicationColourRole> application_roles{};
    std::vector<std::string> published_values{};
    std::vector<ThemeSourceImage> images{};
    // A user theme's icon overrides, `resource` naming the icon: each one
    // checked (compile_user_theme) and held by the theme as its images are.
    std::vector<ThemeSourceImage> icons{};
    // The control types the theme's selectors could name. Each anatomy's
    // spans refer to static storage (ControlAnatomy), so the copies stay
    // valid.
    std::vector<ControlAnatomy> controls{};
    EngineVersion requires_engine{};
};

// The record of a theme made from a definition alone: the empty sheet's.
[[nodiscard]] std::shared_ptr<const ThemeSourceRecord> empty_theme_source();

} // namespace gui_forms::detail
