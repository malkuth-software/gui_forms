#include "gui_forms/semantics/contracts/semantic_contracts.hpp"

#include "../../json/json_text/json_text.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace gui_forms {
namespace {

bool has_action(const SemanticNode& node, SemanticAction action) noexcept {
    for (const SemanticAction published : node.actions) {
        if (published == action) {
            return true;
        }
    }
    return false;
}

// The nearest of `ancestors` (root first) whose role is one of `roles`, or
// null.
const SemanticNode* nearest_ancestor(std::span<const SemanticNode* const> ancestors,
                                     std::span<const SemanticRole> roles) noexcept {
    for (std::size_t index = ancestors.size(); index > 0U; --index) {
        // index: index runs from ancestors.size() down to 1.
        const SemanticNode* const ancestor = ancestors[index - 1U];
        for (const SemanticRole role : roles) {
            if ((*ancestor).role == role) {
                return ancestor;
            }
        }
    }
    return nullptr;
}

// The first control-backed node of `nodes` and below whose stable ID is
// `stable_id`, or null. Recurses once per snapshot level.
const SemanticNode* find_control_node(const std::vector<SemanticNode>& nodes, std::string_view stable_id) noexcept {
    for (const SemanticNode& node : nodes) {
        if (!is_virtual_semantic_runtime_id(node.runtime_id) && node.stable_id == stable_id) {
            return &node;
        }
        const SemanticNode* const below = find_control_node(node.children, stable_id);
        if (below != nullptr) {
            return below;
        }
    }
    return nullptr;
}
const SemanticNode* find_control_node(std::vector<SemanticNode>&& nodes, std::string_view stable_id) = delete;

std::string count_text(std::size_t count) {
    std::string text = std::to_string(count);
    return text;
}

std::string number_text(double number) {
    std::string text{};
    detail::append_json_number(text, detail::JsonNumber{number});
    return text;
}

// ---- the checks ------------------------------------------------------------

// A role with no structural rule.
void no_structure(const SemanticContractSite& site, std::vector<SemanticContractFinding>& findings) {
    static_cast<void>(site);
    static_cast<void>(findings);
}

constexpr std::array<SemanticRole, 1> tab_lists{SemanticRole::tab_group};

// A tab can be selected (it publishes select, which gives it its selected
// state), sits in a tab list, and controls a tab panel when the panel it
// names is in the snapshot (a hidden page's panel is not).
void check_tab(const SemanticContractSite& site, std::vector<SemanticContractFinding>& findings) {
    const SemanticNode& node = site.node;
    if (!has_action(node, SemanticAction::select)) {
        add_semantic_contract_finding(site, "tab.selectable", "publishes no select action, so has no selected state",
                                      findings);
    }
    if (nearest_ancestor(site.ancestors, tab_lists) == nullptr) {
        add_semantic_contract_finding(site, "tab.in_tab_list", "has no tab_group above it", findings);
    }
    if (node.controlled_panel.empty()) {
        return;
    }
    const SemanticNode* const panel = find_control_node(site.snapshot.roots, node.controlled_panel);
    if (panel != nullptr && (*panel).role != SemanticRole::tab_panel) {
        add_semantic_contract_finding(site, "tab.controls_tab_panel",
                                      "controls " + node.controlled_panel + ", a " +
                                          std::string(semantic_role_name((*panel).role)),
                                      findings);
    }
}

constexpr std::array<SemanticRole, 2> tables{SemanticRole::table, SemanticRole::tree_grid};

// An index counts from one and lies within the table's count when the
// table publishes one.
void check_index(const SemanticContractSite& site, const std::string_view axis,
                 const stxlib::Optional<std::size_t>& index,
                 const stxlib::Optional<std::size_t>& count, std::vector<SemanticContractFinding>& findings) {
    const std::size_t* const at = index.value();
    if (at == nullptr) {
        return;
    }
    const std::size_t* const total = count.value();
    if (*at == 0U) {
        add_semantic_contract_finding(site, "table_part.index_in_count",
                                      std::string(axis) + " index 0; indices count from 1", findings);
    } else if (total != nullptr && *at > *total) {
        add_semantic_contract_finding(site, "table_part.index_in_count",
                                      std::string(axis) + " index " + count_text(*at) + " beyond the table's " +
                                          count_text(*total),
                                      findings);
    }
}

// Rows, cells and headers sit in a table or tree grid, at indices within
// its published counts.
void check_table_part(const SemanticContractSite& site, std::vector<SemanticContractFinding>& findings) {
    const SemanticNode* const table = nearest_ancestor(site.ancestors, tables);
    if (table == nullptr) {
        add_semantic_contract_finding(site, "table_part.in_table", "has no table or tree_grid above it", findings);
        return;
    }
    check_index(site, "row", site.node.row_index, (*table).row_count, findings);
    check_index(site, "column", site.node.column_index, (*table).column_count, findings);
}

constexpr std::array<SemanticRole, 2> menus{SemanticRole::menu, SemanticRole::menu_bar};

void check_menu_item(const SemanticContractSite& site, std::vector<SemanticContractFinding>& findings) {
    if (nearest_ancestor(site.ancestors, menus) == nullptr) {
        add_semantic_contract_finding(site, "menu_item.in_menu", "has no menu or menu_bar above it", findings);
    }
}

constexpr std::array<SemanticRole, 1> menu_bars{SemanticRole::menu_bar};

void check_menu_bar_item(const SemanticContractSite& site, std::vector<SemanticContractFinding>& findings) {
    if (nearest_ancestor(site.ancestors, menu_bars) == nullptr) {
        add_semantic_contract_finding(site, "menu_bar_item.in_menu_bar", "has no menu_bar above it", findings);
    }
}

constexpr std::array<SemanticRole, 1> radio_groups{SemanticRole::radio_group};

void check_radio_button(const SemanticContractSite& site, std::vector<SemanticContractFinding>& findings) {
    if (nearest_ancestor(site.ancestors, radio_groups) == nullptr) {
        add_semantic_contract_finding(site, "radio_button.in_radio_group", "has no radio_group above it", findings);
    }
}

// A slider, progress bar or meter has a value, a minimum and a maximum,
// the minimum below the maximum and the value between them. A busy
// progress bar (one whose task's length is unknown) has no value to show.
void check_range(const SemanticContractSite& site, std::vector<SemanticContractFinding>& findings) {
    const SemanticNode& node = site.node;
    const bool indeterminate =
        node.role == SemanticRole::progress_bar && has_semantic_state(node.states, SemanticState::busy);
    if (indeterminate) {
        return;
    }
    const double* const value = node.numeric_value.value();
    const double* const minimum = node.minimum_value.value();
    const double* const maximum = node.maximum_value.value();
    if (value == nullptr || minimum == nullptr || maximum == nullptr) {
        add_semantic_contract_finding(site, "range.value_bounds",
                                      std::string("missing") + (value == nullptr ? " value" : "") +
                                          (minimum == nullptr ? " minimum" : "") +
                                          (maximum == nullptr ? " maximum" : ""),
                                      findings);
        return;
    }
    if (!(*minimum < *maximum)) {
        add_semantic_contract_finding(site, "range.value_bounds",
                                      "minimum " + number_text(*minimum) + " not below maximum " +
                                          number_text(*maximum),
                                      findings);
        return;
    }
    if (!(*minimum <= *value && *value <= *maximum)) {
        add_semantic_contract_finding(site, "range.value_bounds",
                                      "value " + number_text(*value) + " outside " + number_text(*minimum) + " to " +
                                          number_text(*maximum),
                                      findings);
    }
}

constexpr std::string_view free_rules = "no structural rule";
constexpr std::string_view tab_rules =
    "selectable, inside a tab_group; a controlled panel in the snapshot is a tab_panel";
constexpr std::string_view table_part_rules =
    "inside a table or tree_grid, its row and column indices from 1 within the table's counts";
constexpr std::string_view range_rules =
    "a value, minimum and maximum, the minimum below the maximum and the value between (a busy progress bar has "
    "none)";

// Every role's contract, in role order (checked below).
constexpr std::array<SemanticRoleContract, semantic_role_count> role_contracts{{
    {SemanticRole::generic, free_rules, &no_structure},
    {SemanticRole::group, free_rules, &no_structure},
    {SemanticRole::static_text, free_rules, &no_structure},
    {SemanticRole::button, free_rules, &no_structure},
    {SemanticRole::check_box, free_rules, &no_structure},
    {SemanticRole::radio_button, "inside a radio_group", &check_radio_button},
    {SemanticRole::link, free_rules, &no_structure},
    {SemanticRole::text_box, free_rules, &no_structure},
    {SemanticRole::list, free_rules, &no_structure},
    {SemanticRole::list_item, free_rules, &no_structure},
    {SemanticRole::check_list_item, free_rules, &no_structure},
    {SemanticRole::combo_box, free_rules, &no_structure},
    {SemanticRole::slider, range_rules, &check_range},
    {SemanticRole::scroll_bar, free_rules, &no_structure},
    {SemanticRole::progress_bar, range_rules, &check_range},
    {SemanticRole::image, free_rules, &no_structure},
    {SemanticRole::tab_group, free_rules, &no_structure},
    {SemanticRole::tab, tab_rules, &check_tab},
    {SemanticRole::split_pane, free_rules, &no_structure},
    {SemanticRole::numeric_field, free_rules, &no_structure},
    {SemanticRole::tool_tip, free_rules, &no_structure},
    {SemanticRole::date_picker, free_rules, &no_structure},
    {SemanticRole::calendar, free_rules, &no_structure},
    {SemanticRole::date_cell, free_rules, &no_structure},
    {SemanticRole::property_grid, free_rules, &no_structure},
    {SemanticRole::property_group, free_rules, &no_structure},
    {SemanticRole::property_row, free_rules, &no_structure},
    {SemanticRole::menu_bar, free_rules, &no_structure},
    {SemanticRole::menu_bar_item, "inside a menu_bar", &check_menu_bar_item},
    {SemanticRole::menu, free_rules, &no_structure},
    {SemanticRole::menu_item, "inside a menu or menu_bar", &check_menu_item},
    {SemanticRole::separator, free_rules, &no_structure},
    {SemanticRole::toolbar, free_rules, &no_structure},
    {SemanticRole::radio_group, free_rules, &no_structure},
    {SemanticRole::split_button, free_rules, &no_structure},
    {SemanticRole::menu_button, free_rules, &no_structure},
    {SemanticRole::pane, free_rules, &no_structure},
    {SemanticRole::tab_panel, free_rules, &no_structure},
    {SemanticRole::tree, free_rules, &no_structure},
    {SemanticRole::tree_item, free_rules, &no_structure},
    {SemanticRole::table, free_rules, &no_structure},
    {SemanticRole::row, table_part_rules, &check_table_part},
    {SemanticRole::cell, table_part_rules, &check_table_part},
    {SemanticRole::column_header, table_part_rules, &check_table_part},
    {SemanticRole::row_header, table_part_rules, &check_table_part},
    {SemanticRole::tree_grid, free_rules, &no_structure},
    {SemanticRole::dialog, free_rules, &no_structure},
    {SemanticRole::status_bar, free_rules, &no_structure},
    {SemanticRole::live_region, free_rules, &no_structure},
    {SemanticRole::meter, range_rules, &check_range},
    {SemanticRole::toggle_switch, free_rules, &no_structure},
    {SemanticRole::search_box, free_rules, &no_structure},
    {SemanticRole::figure, free_rules, &no_structure},
    {SemanticRole::document, free_rules, &no_structure},
    {SemanticRole::heading, free_rules, &no_structure},
}};

constexpr bool contracts_in_role_order() noexcept {
    for (std::size_t index = 0U; index < role_contracts.size(); ++index) {
        if (static_cast<std::size_t>(role_contracts[index].role) != index || role_contracts[index].check == nullptr) {
            return false;
        }
    }
    return true;
}
static_assert(contracts_in_role_order(), "every role has its contract, in role order");

// ---- the audit -------------------------------------------------------------

struct AuditWalk final {
    const SemanticSnapshot& snapshot;
    std::span<const SemanticRoleContract> contracts;
    std::vector<SemanticContractFinding>& findings;
    std::vector<const SemanticNode*> ancestors{};
    // The identities seen: a control-backed node's stable ID, or a virtual
    // child's scope runtime ID and stable ID.
    std::unordered_set<std::string> identities{};
};

const SemanticRoleContract* find_contract(std::span<const SemanticRoleContract> contracts, SemanticRole role) noexcept {
    const std::size_t index = static_cast<std::size_t>(role);
    if (index < contracts.size() && contracts[index].role == role) {
        return &contracts[index];
    }
    for (const SemanticRoleContract& contract : contracts) {
        if (contract.role == role) {
            return &contract;
        }
    }
    return nullptr;
}

// The rules for every node: a position with its set's size and within it;
// a unique identity.
void check_every_node(AuditWalk& walk, const SemanticContractSite& site, std::uint64_t scope_runtime) {
    const SemanticNode& node = site.node;
    const std::size_t* const position = node.position_in_set.value();
    const std::size_t* const size = node.set_size.value();
    if ((position == nullptr) != (size == nullptr)) {
        add_semantic_contract_finding(site, "set.position", "a position in set without a set size, or the reverse",
                                      walk.findings);
    } else if (position != nullptr && (*position < 1U || *position > *size)) {
        add_semantic_contract_finding(site, "set.position",
                                      "position " + count_text(*position) + " outside a set of " + count_text(*size),
                                      walk.findings);
    }
    if (node.stable_id.empty()) {
        return;
    }
    std::string identity{};
    if (is_virtual_semantic_runtime_id(node.runtime_id)) {
        identity = std::to_string(scope_runtime) + "/" + node.stable_id;
    } else {
        identity = node.stable_id;
    }
    const bool fresh = walk.identities.insert(std::move(identity)).second;
    if (!fresh) {
        add_semantic_contract_finding(site, "stable_id.unique", "another node on this surface has this identity",
                                      walk.findings);
    }
}

// `scope_runtime` is the runtime ID of the nearest control-backed node
// above `node`, or zero. Recurses once per snapshot level.
void audit_node(AuditWalk& walk, const SemanticNode& node, std::uint64_t scope_runtime) {
    const SemanticContractSite site{node, std::span<const SemanticNode* const>(walk.ancestors), walk.snapshot};
    const SemanticRoleContract* const contract = find_contract(walk.contracts, node.role);
    if (contract == nullptr || (*contract).check == nullptr) {
        add_semantic_contract_finding(site, "no_contract",
                                      "role " + std::string(semantic_role_name(node.role)) + " has no contract",
                                      walk.findings);
    } else {
        (*(*contract).check)(site, walk.findings);
    }
    check_every_node(walk, site, scope_runtime);
    const std::uint64_t child_scope = is_virtual_semantic_runtime_id(node.runtime_id) ? scope_runtime : node.runtime_id;
    walk.ancestors.push_back(&node);
    for (const SemanticNode& child : node.children) {
        audit_node(walk, child, child_scope);
    }
    walk.ancestors.pop_back();
}

} // namespace

std::span<const SemanticRoleContract> semantic_role_contracts() noexcept {
    const std::span<const SemanticRoleContract> table(role_contracts);
    return table;
}

void add_semantic_contract_finding(const SemanticContractSite& site, std::string_view rule, std::string detail,
                                   std::vector<SemanticContractFinding>& findings) {
    SemanticContractFinding finding{};
    finding.rule = rule;
    finding.detail = std::move(detail);
    finding.runtime_id = site.node.runtime_id;
    finding.stable_id = site.node.stable_id;
    finding.role = site.node.role;
    finding.bounds = site.node.bounds;
    findings.push_back(std::move(finding));
}

void audit_semantic_contracts(const SemanticSnapshot& snapshot, std::span<const SemanticRoleContract> contracts,
                              std::vector<SemanticContractFinding>& findings) {
    findings.clear();
    AuditWalk walk{snapshot, contracts, findings};
    walk.ancestors.reserve(maximum_virtual_semantic_depth);
    walk.identities.reserve(snapshot.node_count);
    for (const SemanticNode& root : snapshot.roots) {
        audit_node(walk, root, 0U);
    }
}

void audit_semantic_contracts(const SemanticSnapshot& snapshot, std::vector<SemanticContractFinding>& findings) {
    audit_semantic_contracts(snapshot, semantic_role_contracts(), findings);
}

std::string semantic_contract_finding_text(const SemanticContractFinding& finding) {
    std::string text(finding.rule);
    text += ' ';
    text += semantic_role_name(finding.role);
    text += finding.stable_id.empty() ? " #r" + std::to_string(finding.runtime_id)
                                      : " [" + finding.stable_id + "]";
    text += " at " + number_text(finding.bounds.x) + "," + number_text(finding.bounds.y) + " " +
            number_text(finding.bounds.width) + "x" + number_text(finding.bounds.height);
    text += ": " + finding.detail;
    return text;
}

} // namespace gui_forms
