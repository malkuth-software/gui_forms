#pragma once

// Internal: which primitive registry a theme compile reads (application
// primitives, the theme extension). A program's registry starts from the
// built-ins (holds_builtin_primitives), so the one chosen always holds
// every built-in primitive.

#include "gui_forms/engine/primitive_registry/primitive_registry.hpp"

namespace gui_forms::detail {

// `given` (ThemeCompileOptions::primitives), or the built-in registry where
// it is null. A registry that does not start from the built-ins is the
// program's bug and fails fast ("theme.primitives").
[[nodiscard]] const PrimitiveRegistry& chosen_primitive_registry(const PrimitiveRegistry* given);

// The registry a control's own sheet, inline style or look compiles
// against, beside a theme compiled against `theme_registry`: that registry
// where it is a program's, else the process's installed one, else the
// built-in one.
[[nodiscard]] const PrimitiveRegistry& sheet_primitive_registry(const PrimitiveRegistry& theme_registry);

} // namespace gui_forms::detail
