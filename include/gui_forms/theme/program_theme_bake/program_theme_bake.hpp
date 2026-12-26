#pragma once
// A program's own theme package, compiled at build time (owner ruling
// 2026-12-26: the program's packages bake as GUI.Theme does). A package
// declared with gui_forms_add_theme(<target> <package> ... BASE <base>) in a
// program that declares gui_forms_theme_bakes(... FIXED_THEME) is compiled
// onto its base by GUIForms::theme_check --bake when the program is built,
// and the program carries the theme's definition as a theme bake, keyed by
// the package's name (theme.json's "name"). read_program_theme_bake makes
// the theme from it with no theme language, as compiling the package with
// ApplicationResources::compile_theme_packages would at run time. A program
// shows it under a subtree (Control::set_theme_override) or in a window.
//
// The theme keeps the accent it was compiled at: it does not follow the
// host's.
#include "gui_forms/export/application_export.hpp"

#include <memory>
#include <string_view>

namespace gui_forms {

class Theme;

// The theme of the program's baked package `package_name`, made afresh on
// each call; null when the program carries no bake of that name. A bake this
// engine cannot read (written for another version) is a build fault: it is
// reported once (a debug build fails fast) and answered null.
[[nodiscard]] GUI_FORMS_API std::shared_ptr<const Theme> read_program_theme_bake(std::string_view package_name);

} // namespace gui_forms
