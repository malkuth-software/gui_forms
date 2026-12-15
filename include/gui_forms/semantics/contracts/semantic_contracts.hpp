#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/semantics/types/semantic_types.hpp"
#include "gui_forms/types.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

// Semantic role contracts (gui-study item 15): the structural rules each
// role keeps, checked over any window's SemanticSnapshot. A screen reader
// that meets a tab outside a tab list, a slider without a range or two
// nodes with one identity reads the wrong thing or nothing; UI Automation
// and AT-SPI state the same rules for their control types. One table holds
// every role's contract (semantic_role_contracts); a node whose role has no
// entry is a finding of its own ("no_contract"), so nothing passes
// unchecked.
//
// Beside the per-role rules, two hold for every node: a position in a set
// comes with the set's size and lies within it ("set.position"), and every
// stable identity is unique on its surface ("stable_id.unique"; a virtual
// child's identity is its stable ID within the control-backed node above
// it, which names it to the hosts).
//
// The audit runs on any window as the MCP inspect section `contracts`, and
// in builds without NDEBUG after every semantic snapshot, which the hosts
// take after each settle, reporting each defect once per window on
// standard error with the node's stable ID.

// One broken rule. `rule` names it (static text, such as "tab.in_tab_list");
// `detail` says what was found. The node is named by its runtime and stable
// IDs, its role and its bounds in window coordinates.
struct GUI_FORMS_API SemanticContractFinding final {
    std::string_view rule;
    std::string detail;
    std::uint64_t runtime_id{};
    std::string stable_id;
    SemanticRole role{SemanticRole::generic};
    Rect bounds{};
};

// What a contract's check sees of one node: the node, its ancestors (the
// root first, the parent last) and the snapshot it is in. Borrowed for the
// check's call only.
struct GUI_FORMS_API SemanticContractSite final {
    const SemanticNode& node;
    std::span<const SemanticNode* const> ancestors;
    const SemanticSnapshot& snapshot;
};

// A role's check: appends a finding to `findings` for each rule `site`'s
// node breaks (add_semantic_contract_finding), nothing when it keeps them.
using SemanticContractCheck = void (*)(const SemanticContractSite& site,
                                       std::vector<SemanticContractFinding>& findings);

// One role's contract: its rules in a sentence and its check. A role with
// no structural rule still has an entry, whose check finds nothing.
struct GUI_FORMS_API SemanticRoleContract final {
    SemanticRole role{SemanticRole::generic};
    std::string_view rules;
    SemanticContractCheck check{};
};

// The library's table: one entry per role, in role order.
[[nodiscard]] GUI_FORMS_API std::span<const SemanticRoleContract> semantic_role_contracts() noexcept;

// Appends a finding of `rule` (static text) on `site`'s node.
GUI_FORMS_API void add_semantic_contract_finding(const SemanticContractSite& site, std::string_view rule,
                                                 std::string detail, std::vector<SemanticContractFinding>& findings);

// Fills `findings` with every rule `snapshot` breaks, in tree order (a
// node's role contract, then the rules for every node), against
// `contracts` (the library's table, or a test's), replacing what it held
// and reusing its storage. Calls no application code. Throws
// std::bad_alloc when memory runs out, leaving `findings` partly filled.
// Recurses once per snapshot level, at most maximum_control_tree_depth +
// maximum_virtual_semantic_depth.
GUI_FORMS_API void audit_semantic_contracts(const SemanticSnapshot& snapshot,
                                            std::span<const SemanticRoleContract> contracts,
                                            std::vector<SemanticContractFinding>& findings);
// As above, against semantic_role_contracts().
GUI_FORMS_API void audit_semantic_contracts(const SemanticSnapshot& snapshot,
                                            std::vector<SemanticContractFinding>& findings);

// One line per finding: the rule, the role, the node's stable ID (or
// "#r<runtime>" without one), its bounds and the detail.
[[nodiscard]] GUI_FORMS_API std::string semantic_contract_finding_text(const SemanticContractFinding& finding);

} // namespace gui_forms
