#pragma once
// Applying a build-time inline style (CompiledInlineStyle): its baked rule
// sheet read and lowered for a theme, with no theme language.
#include "../../engine/theme_compiler/control_inline_style.hpp"
#include "gui_forms/theme/compiled_inline_style/compiled_inline_style.hpp"
#include <memory>
#include <string_view>
#include <vector>

namespace gui_forms::detail {

// The style lowered against `theme` (its primitives, and its rules where the
// style is theme bound); null, with one diagnostic, when the bake does not
// read.
[[nodiscard]] std::shared_ptr<const ControlInlineStyle> baked_inline_style(
    const CompiledInlineStyle& style, const Theme& theme, std::vector<ThemeCompileDiagnostic>& diagnostics);

// `current` made again for `theme`: its bake lowered again where it was read
// from one, else its text compiled (compile_inline_style).
[[nodiscard]] std::shared_ptr<const ControlInlineStyle> restyled_inline_style(
    const ControlInlineStyle& current, const ControlAnatomy& anatomy, std::string_view stable_id,
    std::string_view file, const Theme& theme, std::vector<ThemeCompileDiagnostic>& diagnostics);

} // namespace gui_forms::detail
