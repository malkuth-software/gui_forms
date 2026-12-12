#pragma once

#include "../../core/collections/vector.hpp"
#include "gui_forms/semantics/types/semantic_types.hpp"

#include <vector>

namespace gui_forms::menu_detail {

// Whether a part in `role` is a command a pointer rests on: a button of any
// kind, or a gallery's item.
[[nodiscard]] inline bool names_command(SemanticRole role) noexcept {
    const bool command = role == SemanticRole::button || role == SemanticRole::split_button ||
                         role == SemanticRole::menu_button || role == SemanticRole::list_item;
    return command;
}

// The tooltip parts (Control::tool_tip_items) of a control that draws its
// commands itself (Ribbon, its group overlay, RibbonGallery, ToolStrip):
// every command part among `nodes` and their children that has no tooltip
// of its own shows its name, as Windows Forms' AutoToolTip shows an item's
// Text. A command drawn as an icon alone is otherwise unnamed to the pointer.
// A name that is only the part's stable ID (a gallery item without a label)
// names nothing and shows no tooltip.
// The semantic snapshot keeps its own nodes; only these copies change.
// Walks with an explicit stack of the levels still to visit: the pointers
// borrow `nodes`' child vectors, which nothing resizes during the walk.
inline void name_command_tool_tips(std::vector<SemanticNode>& nodes) {
    stx::Vector<std::vector<SemanticNode>*> pending{};
    pending.append_or_throw(&nodes);
    while (!pending.empty()) {
        std::vector<SemanticNode>& level = *pending.take_last();
        for (SemanticNode& node : level) {
            const bool unnamed = node.name.empty() || node.name == node.stable_id;
            if (names_command(node.role) && node.tool_tip.empty() && !unnamed) {
                node.tool_tip = node.name;
            }
            if (!node.children.empty()) {
                pending.append_or_throw(&node.children);
            }
        }
    }
}

} // namespace gui_forms::menu_detail
