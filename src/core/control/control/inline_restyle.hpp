#pragma once

#include "../../engine/theme_compiler/control_inline_style.hpp"

#include <memory>

// Internal: the theme switch's work item for one control's inline style,
// collected and installed by Control::collect_inline_restyles and
// commit_inline_restyles (and SurfaceRoot's, which hand the tree to them).
// The compiled style is the compiler's (control_inline_style.hpp); the item
// names the control, so it lives with the control.

namespace gui_forms {
class Control;
} // namespace gui_forms

namespace gui_forms::detail {

// A control's inline style compiled again for another theme in effect
// (P12b), until installed. The control is borrowed: collection and
// installation run with no user code between.
struct InlineRestyle final {
    Control* control{};
    std::shared_ptr<const ControlInlineStyle> style{};
};

} // namespace gui_forms::detail
