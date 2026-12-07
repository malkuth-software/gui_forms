#include "gui_forms/theme/owner_draw/owner_draw.hpp"

#include "gui_forms/control/control/control.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/theme/theme/theme.hpp"

// An item's content text colour for one control (style resolver): the
// control's effective theme read in the item's states. Moved from
// src/core/theme/owner_draw/owner_draw.cpp, which raises the paint event.

namespace gui_forms {

Color item_content_text(const Control& control, ControlVisualRole family, AnatomyStateSet states) noexcept {
    const ControlVisualContext context = part_visual_context(control, states);
    const Color text = control.effective_theme().resolve(family, context).text;
    return text;
}

} // namespace gui_forms
