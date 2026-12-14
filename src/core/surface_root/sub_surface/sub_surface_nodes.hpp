#pragma once

// The node helpers of a control that publishes another tree's semantic
// snapshot as its virtual children (SubSurfaceHost, HostedDocument): the
// translation of the other tree's nodes into the window, and the lookup of
// the node an action names. Private to GUI.Forms (src/).

#include "gui_forms/semantics/types/semantic_types.hpp"
#include "gui_forms/types/geometry/geometry.hpp"
#include "gui_forms/types/runtime_id/runtime_id.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::detail {

// Where an action for one translated node goes in the other tree.
struct SubSurfaceNodeTarget final {
    const SemanticNode* node{};
    // The node's control, or the nearest control above a virtual child.
    RuntimeId control{};
    // The virtual child's stable identity; empty for a control's own node.
    std::string_view virtual_child{};
};

// Translates the other tree's nodes into the window, in place: `prefix` is
// the publishing control's stable identity and a '.', `offset` where the
// other tree's origin lies in the window and `scale` its content scale
// there, `keep_focus` whether the other tree has keyboard focus. Each node
// gets a virtual runtime ID derived from the prefix and its own.
void translate_sub_surface_nodes(std::vector<SemanticNode>& nodes, const std::string& prefix, Point offset,
                                 double scale, bool keep_focus);

// Finds the node of the other tree's own snapshot whose stable identity is
// `inner`, depth first in publication order, under the control `owner`.
// False when there is none.
bool find_sub_surface_node(const std::vector<SemanticNode>& nodes, std::string_view inner, RuntimeId owner,
                           SubSurfaceNodeTarget& found);

} // namespace gui_forms::detail
