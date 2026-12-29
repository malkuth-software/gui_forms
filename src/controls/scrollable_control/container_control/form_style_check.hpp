#pragma once

// The CSS layout panels' style checks for the form model (E831
// form_layout_style_refused): each reads a `style` or an `item_style`
// written in a document with the layout style reader and applies the
// panel's admitted set, the rule its run-time write applies, without making
// a control. Set on the panels' schema types by the form catalog
// (FormSchemaType::check_style). Internal to the controls library.

#include "../../../core/theme_language/diagnostics/theme_diagnostics.hpp"

#include <string>
#include <string_view>

namespace gui_forms::layout_style_property {

// Checks `text` written as the panel's `property` (registered name: `style`,
// or `item_style` on a child whose registered type is `child_type`). The
// reader's diagnostics go to `diagnostics`; with none, the answer is the
// panel's refusal ("does not admit ...") or empty when it admits the style.
[[nodiscard]] std::string flex_panel_style_check(std::string_view property, std::string_view text,
                                                 std::string_view child_type,
                                                 theme_language::ThemeDiagnosticList& diagnostics);
[[nodiscard]] std::string grid_panel_style_check(std::string_view property, std::string_view text,
                                                 std::string_view child_type,
                                                 theme_language::ThemeDiagnosticList& diagnostics);
[[nodiscard]] std::string block_panel_style_check(std::string_view property, std::string_view text,
                                                  std::string_view child_type,
                                                  theme_language::ThemeDiagnosticList& diagnostics);

} // namespace gui_forms::layout_style_property
