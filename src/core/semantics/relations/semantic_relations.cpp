#include "semantic_relations.hpp"

#include "gui_forms/surface_root/tool_tips/tool_tips.hpp"
#include "../../collections/vector.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>

namespace gui_forms::detail {
namespace {

// One label relation as the first walk found it: the stable ID of the
// labelled node, the label's stable ID and its name, copied so the second
// walk may rename the label's own node.
struct LabelRelation final {
    std::string target{};
    std::string label{};
    std::string name{};
    // The label's place in tree order, which breaks ties between two labels
    // of one target (the first wins).
    std::size_t order{};
};

// Orders relations by target, then tree order.
bool relation_less(const LabelRelation& left, const LabelRelation& right) noexcept {
    if (left.target != right.target) {
        return left.target < right.target;
    }
    return left.order < right.order;
}

// Orders a relation before a target ID it sorts below.
bool relation_before_target(const LabelRelation& relation, std::string_view target) noexcept {
    const bool before = std::string_view(relation.target) < target;
    return before;
}

// Appends the relation every label in `nodes` publishes, in tree order.
// recursion-bound: maximum_control_tree_depth + maximum_virtual_semantic_depth; stack 96 bytes per level
void collect_label_relations(const std::vector<SemanticNode>& nodes, stx::Vector<LabelRelation>& relations) {
    for (const SemanticNode& node : nodes) {
        if (!node.label_for.empty() && node.label_for != node.stable_id && !node.name.empty()) {
            LabelRelation relation{};
            relation.target = node.label_for;
            relation.label = node.stable_id;
            relation.name = node.name;
            relation.order = relations.size();
            relations.append_or_throw(std::move(relation));
        }
        collect_label_relations(node.children, relations);
    }
}

// The first relation naming `target`, or null.
const LabelRelation* find_relation(const stx::Vector<LabelRelation>& relations, std::string_view target) noexcept {
    const stx::Vector<LabelRelation>::Read sorted = relations.view();
    const stx::Vector<LabelRelation>::Read::Iterator found =
        std::lower_bound(sorted.begin(), sorted.end(), target, relation_before_target);
    if (found == sorted.end() || std::string_view((*found).target) != target) {
        return nullptr;
    }
    const LabelRelation* const relation = &(*found);
    return relation;
}

// Applies the label relations, then the tooltip fallback, to every node.
// recursion-bound: maximum_control_tree_depth + maximum_virtual_semantic_depth; stack 112 bytes per level
void apply_relations(std::vector<SemanticNode>& nodes, const stx::Vector<LabelRelation>& relations) {
    for (SemanticNode& node : nodes) {
        const LabelRelation* const relation =
            node.stable_id.empty() ? nullptr : find_relation(relations, node.stable_id);
        const bool relates = relation != nullptr && (node.name.empty() || semantic_role_is_field(node.role));
        if (relates) {
            if (node.labelled_by.empty()) {
                node.labelled_by = (*relation).label;
            }
            if (node.name.empty()) {
                node.name = (*relation).name;
            }
        }
        if (tool_tip_text_shows(node.tool_tip)) {
            if (node.name.empty()) {
                node.name = node.tool_tip;
            } else if (node.description.empty() && node.tool_tip != node.name) {
                node.description = node.tool_tip;
            }
        }
        apply_relations(node.children, relations);
    }
}

} // namespace

bool semantic_role_is_field(SemanticRole role) noexcept {
    switch (semantic_role_fallback(role)) {
    case SemanticRole::text_box:
    case SemanticRole::combo_box:
    case SemanticRole::list:
    case SemanticRole::tree:
    case SemanticRole::tree_grid:
    case SemanticRole::table:
    case SemanticRole::numeric_field:
    case SemanticRole::slider:
    case SemanticRole::date_picker:
    case SemanticRole::calendar:
    case SemanticRole::progress_bar:
    case SemanticRole::meter:
    case SemanticRole::property_grid:
        return true;
    default:
        // Every other role shows its own text, or is structure.
        return false;
    }
}

void complete_semantic_relations(std::vector<SemanticNode>& roots) {
    stx::Vector<LabelRelation> relations;
    collect_label_relations(roots, relations);
    {
        const stx::Vector<LabelRelation>::Write order = relations.mutable_view();
        std::stable_sort(order.begin(), order.end(), relation_less);
    }
    apply_relations(roots, relations);
}

} // namespace gui_forms::detail
