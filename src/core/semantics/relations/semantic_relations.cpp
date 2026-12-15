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

// One node of the snapshot by stable identity: its name as the first walk
// found it, and its place in tree order (the first of a repeated identity
// wins, as a relation names the first such node).
struct NamedNode final {
    std::string id{};
    std::string name{};
    std::size_t order{};
};

bool named_less(const NamedNode& left, const NamedNode& right) noexcept {
    if (left.id != right.id) {
        return left.id < right.id;
    }
    return left.order < right.order;
}

bool named_before_id(const NamedNode& node, std::string_view id) noexcept {
    const bool before = std::string_view(node.id) < id;
    return before;
}

// One controller relation (a node whose controlled_nodes or
// controlled_panel names `target`), for the controlled_by pass.
struct ControlledPair final {
    std::string target{};
    std::string controller{};
    std::size_t order{};
    // A tab naming its panel (controlled_panel on a tab node), and whether
    // that tab is selected: the panel is labelled by its tab.
    bool tab_panel{};
    bool selected{};
};

bool controlled_less(const ControlledPair& left, const ControlledPair& right) noexcept {
    if (left.target != right.target) {
        return left.target < right.target;
    }
    return left.order < right.order;
}

bool controlled_before_target(const ControlledPair& pair, std::string_view target) noexcept {
    const bool before = std::string_view(pair.target) < target;
    return before;
}

// What the walks share: the label relations, every node by identity, and
// the controller pairs the second walk gathers.
struct RelationTables final {
    stx::Vector<LabelRelation> labels{};
    stx::Vector<NamedNode> nodes{};
    stx::Vector<ControlledPair> controlled{};
};

// Appends the relation every label in `nodes` publishes, and every node with
// a stable identity, in tree order.
// recursion-bound: maximum_control_tree_depth + maximum_virtual_semantic_depth; stack 96 bytes per level
void collect_label_relations(const std::vector<SemanticNode>& nodes, RelationTables& tables) {
    for (const SemanticNode& node : nodes) {
        if (!node.label_for.empty() && node.label_for != node.stable_id && !node.name.empty()) {
            LabelRelation relation{};
            relation.target = node.label_for;
            relation.label = node.stable_id;
            relation.name = node.name;
            relation.order = tables.labels.size();
            tables.labels.append_or_throw(std::move(relation));
        }
        if (!node.stable_id.empty()) {
            NamedNode named{};
            named.id = node.stable_id;
            named.name = node.name;
            named.order = tables.nodes.size();
            tables.nodes.append_or_throw(std::move(named));
        }
        collect_label_relations(node.children, tables);
    }
}

// The first node with identity `id`, or null.
const NamedNode* find_named(const stx::Vector<NamedNode>& nodes, std::string_view id) noexcept {
    if (id.empty()) {
        return nullptr;
    }
    const stx::Vector<NamedNode>::Read sorted = nodes.view();
    const stx::Vector<NamedNode>::Read::Iterator found =
        std::lower_bound(sorted.begin(), sorted.end(), id, named_before_id);
    if (found == sorted.end() || std::string_view((*found).id) != id) {
        return nullptr;
    }
    const NamedNode* const named = &(*found);
    return named;
}

// Whether a published identity names no node of this snapshot, or the node
// itself: a relation to it is dropped (gui-study item 6: a hidden page's
// node is no target; a node never relates to itself).
struct DanglingIdentity final {
    const stx::Vector<NamedNode>* nodes{};
    std::string_view self;
    bool operator()(const std::string& id) const noexcept {
        const bool dangling = id == self || find_named(*nodes, id) == nullptr;
        return dangling;
    }
};

// Drops the identities of `ids` that name no node of the snapshot or name
// `self`, and repeats of one identity, keeping the order of the rest.
void drop_dangling(std::vector<std::string>& ids, const stx::Vector<NamedNode>& nodes, std::string_view self) {
    const std::vector<std::string>::iterator kept =
        std::remove_if(ids.begin(), ids.end(), DanglingIdentity{&nodes, self});
    ids.erase(kept, ids.end());
    std::size_t write = 0U;
    for (std::size_t read = 0U; read < ids.size(); ++read) {
        // index: write <= read < ids.size(), the compaction's invariant.
        const std::vector<std::string>::iterator earlier = ids.begin() + static_cast<std::ptrdiff_t>(write);
        if (std::find(ids.begin(), earlier, ids[read]) != earlier) {
            continue;
        }
        if (write != read) {
            ids[write] = std::move(ids[read]);
        }
        ++write;
    }
    ids.resize(write);
}

// Records each node `node` drives, for the controlled_by pass.
void note_controlled(const SemanticNode& node, RelationTables& tables) {
    if (node.stable_id.empty()) {
        return;
    }
    if (!node.controlled_panel.empty() && node.controlled_panel != node.stable_id &&
        find_named(tables.nodes, node.controlled_panel) != nullptr) {
        ControlledPair pair{};
        pair.target = node.controlled_panel;
        pair.controller = node.stable_id;
        pair.order = tables.controlled.size();
        pair.tab_panel = node.role == SemanticRole::tab;
        pair.selected = has_semantic_state(node.states, SemanticState::selected);
        tables.controlled.append_or_throw(std::move(pair));
    }
    for (const std::string& target : node.controlled_nodes) {
        if (target == node.controlled_panel) {
            continue;
        }
        ControlledPair pair{};
        pair.target = target;
        pair.controller = node.stable_id;
        pair.order = tables.controlled.size();
        tables.controlled.append_or_throw(std::move(pair));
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

// Applies the label relations, the general relations, the language and the
// tooltip fallback to every node, and gathers the controller pairs.
// `language` is the parent's (the window's for a root).
// recursion-bound: maximum_control_tree_depth + maximum_virtual_semantic_depth; stack 160 bytes per level
void apply_relations(std::vector<SemanticNode>& nodes, RelationTables& tables, std::string_view language) {
    for (SemanticNode& node : nodes) {
        const LabelRelation* const relation =
            node.stable_id.empty() ? nullptr : find_relation(tables.labels, node.stable_id);
        const bool relates = relation != nullptr && (node.name.empty() || semantic_role_is_field(node.role));
        if (relates) {
            if (node.labelled_by.empty()) {
                node.labelled_by = (*relation).label;
            }
            if (node.name.empty()) {
                node.name = (*relation).name;
            }
        }
        // Any node may label any other by identity (a pair's lead its
        // subject, gui-study item 6): a node without a name takes its
        // labeller's. A labeller outside the snapshot is dropped.
        if (!node.labelled_by.empty()) {
            const NamedNode* const labeller =
                node.labelled_by == node.stable_id ? nullptr : find_named(tables.nodes, node.labelled_by);
            if (labeller == nullptr) {
                node.labelled_by.clear();
            } else if (node.name.empty()) {
                node.name = (*labeller).name;
            }
        }
        drop_dangling(node.described_by, tables.nodes, node.stable_id);
        if (!node.error_by.empty() &&
            (node.error_by == node.stable_id || find_named(tables.nodes, node.error_by) == nullptr)) {
            node.error_by.clear();
        }
        // The node naming why this one is invalid describes it too.
        if (!node.error_by.empty() &&
            std::find(node.described_by.begin(), node.described_by.end(), node.error_by) == node.described_by.end()) {
            node.described_by.push_back(node.error_by);
        }
        drop_dangling(node.controlled_nodes, tables.nodes, node.stable_id);
        note_controlled(node, tables);
        if (node.language.empty()) {
            node.language = std::string(language);
        }
        if (tool_tip_text_shows(node.tool_tip)) {
            if (node.name.empty()) {
                node.name = node.tool_tip;
            } else if (node.description.empty() && node.tool_tip != node.name) {
                node.description = node.tool_tip;
            }
        }
        apply_relations(node.children, tables, node.language);
    }
}

// Gives every node the controllers that name it, in tree order. A tab's
// panel without a labeller of its own is labelled by its tab: the selected
// one where several tabs share one panel (a ribbon's command plane), else
// the first; a panel without a name takes that tab's.
// recursion-bound: maximum_control_tree_depth + maximum_virtual_semantic_depth; stack 112 bytes per level
void apply_controlled_by(std::vector<SemanticNode>& nodes, const RelationTables& tables) {
    for (SemanticNode& node : nodes) {
        node.controlled_by.clear();
        if (!node.stable_id.empty()) {
            const stx::Vector<ControlledPair>::Read sorted = tables.controlled.view();
            stx::Vector<ControlledPair>::Read::Iterator found =
                std::lower_bound(sorted.begin(), sorted.end(), std::string_view(node.stable_id),
                                 controlled_before_target);
            const ControlledPair* tab = nullptr;
            while (found != sorted.end() && (*found).target == node.stable_id) {
                node.controlled_by.push_back((*found).controller);
                if ((*found).tab_panel && (tab == nullptr || (!(*tab).selected && (*found).selected))) {
                    tab = &(*found);
                }
                ++found;
            }
            if (tab != nullptr && node.labelled_by.empty()) {
                node.labelled_by = (*tab).controller;
                const NamedNode* const labeller = find_named(tables.nodes, node.labelled_by);
                if (labeller != nullptr && node.name.empty()) {
                    node.name = (*labeller).name;
                }
            }
        }
        apply_controlled_by(node.children, tables);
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
    case SemanticRole::generic:
    case SemanticRole::group:
    case SemanticRole::static_text:
    case SemanticRole::button:
    case SemanticRole::check_box:
    case SemanticRole::radio_button:
    case SemanticRole::link:
    case SemanticRole::list_item:
    case SemanticRole::check_list_item:
    case SemanticRole::scroll_bar:
    case SemanticRole::image:
    case SemanticRole::tab_group:
    case SemanticRole::tab:
    case SemanticRole::split_pane:
    case SemanticRole::tool_tip:
    case SemanticRole::date_cell:
    case SemanticRole::property_group:
    case SemanticRole::property_row:
    case SemanticRole::menu_bar:
    case SemanticRole::menu_bar_item:
    case SemanticRole::menu:
    case SemanticRole::menu_item:
    case SemanticRole::separator:
    case SemanticRole::toolbar:
    case SemanticRole::radio_group:
    case SemanticRole::split_button:
    case SemanticRole::menu_button:
    case SemanticRole::pane:
    case SemanticRole::tab_panel:
    case SemanticRole::tree_item:
    case SemanticRole::row:
    case SemanticRole::cell:
    case SemanticRole::column_header:
    case SemanticRole::row_header:
    case SemanticRole::dialog:
    case SemanticRole::status_bar:
    case SemanticRole::live_region:
    case SemanticRole::toggle_switch:
    case SemanticRole::search_box:
    case SemanticRole::figure:
    case SemanticRole::document:
    case SemanticRole::heading:
    case SemanticRole::count:
        // Every other role shows its own text, or is structure.
        return false;
    default:
        // A role outside the enumeration is no field.
        return false;
    }
}

void complete_semantic_relations(std::vector<SemanticNode>& roots, std::string_view window_language) {
    RelationTables tables{};
    collect_label_relations(roots, tables);
    {
        const stx::Vector<LabelRelation>::Write order = tables.labels.mutable_view();
        std::stable_sort(order.begin(), order.end(), relation_less);
    }
    {
        const stx::Vector<NamedNode>::Write order = tables.nodes.mutable_view();
        std::sort(order.begin(), order.end(), named_less);
    }
    // "und" (the portable default) names no language: a host is told none.
    const std::string_view language = window_language == "und" ? std::string_view{} : window_language;
    apply_relations(roots, tables, language);
    {
        const stx::Vector<ControlledPair>::Write order = tables.controlled.mutable_view();
        std::sort(order.begin(), order.end(), controlled_less);
    }
    apply_controlled_by(roots, tables);
}

} // namespace gui_forms::detail
