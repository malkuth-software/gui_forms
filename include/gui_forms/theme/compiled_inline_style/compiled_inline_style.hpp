#pragma once
// An inline style compiled at build time (gui_forms_add_inline_styles,
// cmake/GUIFormsThemeBakes.cmake): the rules its text compiles to against
// the program's baked theme, as Control::set_inline_style(text) would
// compile them at run time. Control::set_inline_style(const
// CompiledInlineStyle&) applies it with no theme compiler, so a program
// that declares FIXED_THEME keeps its inline styles.
//
// The generated function for each style returns one of these over static
// storage. A style compiled against a theme's own names (it reads or
// defines a custom property, theme_bound) is lowered against the theme in
// effect when it is applied; it is not compiled again when that theme
// changes, as a style set from text is.
#include "gui_forms/export/application_export.hpp"
#include <span>
#include <string_view>

namespace gui_forms {

struct GUI_FORMS_API CompiledInlineStyle final {
    // The style's text, as Control::inline_style() reports it.
    std::string_view text{};
    // The compiled rule sheet's bake (theme_bake.hpp).
    std::span<const unsigned char> sheet{};
    bool theme_bound{};
};

} // namespace gui_forms
