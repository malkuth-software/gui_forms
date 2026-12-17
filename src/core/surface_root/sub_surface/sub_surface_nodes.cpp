#include "sub_surface_nodes.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::detail {

namespace {

// `prefix` before a non-empty identity.
void prefix_identity(std::string& identity, const std::string& prefix) {
    if (!identity.empty()) {
        identity.insert(0U, prefix);
    }
}

void prefix_identities(std::vector<std::string>& identities, const std::string& prefix) {
    for (std::string& identity : identities) {
        prefix_identity(identity, prefix);
    }
}

} // namespace

// The other tree's nodes into the window (the class comment of
// SubSurfaceHost; HostedDocument's program trees are held to the same
// depth by their decoder, maximum_hosted_semantic_depth).
// Recurses once per semantic level: at most the control nesting limit
// (64) plus maximum_virtual_semantic_depth (16) levels, both enforced
// before a snapshot is published (semantic_types.hpp).
// recursion-bound: maximum_control_tree_depth + maximum_virtual_semantic_depth; stack 208 bytes per level
void translate_sub_surface_nodes(std::vector<SemanticNode>& nodes, const std::string& prefix, Point offset,
                                 double scale, bool keep_focus) {
    for (SemanticNode& node : nodes) {
        std::string identity = prefix;
        identity.back() = '#';
        identity += std::to_string(node.runtime_id);
        node.runtime_id = virtual_semantic_runtime_id(identity);
        node.stable_id.insert(0U, prefix);
        // Every relation names a node of the same sub-surface: its
        // identities move with them (gui-study items 5 to 7).
        prefix_identity(node.controlled_panel, prefix);
        prefix_identity(node.labelled_by, prefix);
        prefix_identity(node.label_for, prefix);
        prefix_identity(node.error_by, prefix);
        prefix_identities(node.described_by, prefix);
        prefix_identities(node.controlled_nodes, prefix);
        prefix_identities(node.controlled_by, prefix);
        node.bounds = Rect{offset.x + node.bounds.x * scale, offset.y + node.bounds.y * scale,
                           node.bounds.width * scale, node.bounds.height * scale};
        if (!keep_focus) {
            const std::uint32_t focused_bit = static_cast<std::uint32_t>(SemanticState::focused);
            node.states = static_cast<SemanticState>(static_cast<std::uint32_t>(node.states) & ~focused_bit);
        }
        translate_sub_surface_nodes(node.children, prefix, offset, scale, keep_focus);
    }
}

// Recurses once per semantic level: at most the control nesting limit
// (64) plus maximum_virtual_semantic_depth (16) levels, both enforced
// before a snapshot is published (semantic_types.hpp).
// recursion-bound: maximum_control_tree_depth + maximum_virtual_semantic_depth; stack 80 bytes per level
bool find_sub_surface_node(const std::vector<SemanticNode>& nodes, std::string_view inner, RuntimeId owner,
                           SubSurfaceNodeTarget& found) {
    for (const SemanticNode& node : nodes) {
        const bool virtual_node = is_virtual_semantic_runtime_id(node.runtime_id);
        const RuntimeId control = virtual_node ? owner : RuntimeId{node.runtime_id};
        if (node.stable_id == inner) {
            found.node = &node;
            found.control = control;
            found.virtual_child = virtual_node ? std::string_view(node.stable_id) : std::string_view{};
            return true;
        }
        if (find_sub_surface_node(node.children, inner, control, found)) {
            return true;
        }
    }
    return false;
}

} // namespace gui_forms::detail
