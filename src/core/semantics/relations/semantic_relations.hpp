#pragma once

#include "gui_forms/semantics/types/semantic_types.hpp"

#include <string_view>
#include <vector>

namespace gui_forms::detail {

// Completes an assembled snapshot's names and relations, after every node is
// in place and before any host reads it (SurfaceRoot::semantic_snapshot):
//
// 1. Labels. A node with a `label_for` (a Label) labels the node whose
//    stable ID that is, the first such label in tree order winning. The
//    target gets the label's stable ID as `labelled_by` unless it already
//    names one, and the label's name when its own is empty. A target that
//    has a name of its own and is not a field (semantic_role_is_field)
//    keeps it and is left unrelated: a button with text after a label is
//    not that label's.
// 2. General relations (gui-study items 6 and 7). A `labelled_by` that names
//    another node of the snapshot stands, and a node with an empty name
//    takes that node's name (a pair's lead names its subject); one that
//    names no node of the snapshot is cleared. `described_by`,
//    `controlled_nodes` and `error_by` lose the identities that name no
//    node of the snapshot (a hidden page's) and repeats; a standing
//    `error_by` is also among `described_by`. Every node's `controlled_by`
//    lists, in tree order, the nodes whose `controlled_nodes` or
//    `controlled_panel` name it. A tab's panel (a `controlled_panel` named
//    by a tab node) with no `labelled_by` is labelled by its tab, the
//    selected one where several share it, and takes the tab's name when
//    its own is empty.
// 3. Language. A node with no language takes its parent's; a root takes
//    `window_language`, the window's locale, unless that is "und".
// 4. Tooltips. A node whose name is still empty takes its tooltip text as
//    its name; a named node whose description is empty takes a tooltip
//    that differs from its name as its description.
//
// Mutates those fields only; the tree's shape and every other field stay.
// Throws std::bad_alloc when memory runs out, leaving the fields partly
// completed. Recurses once per snapshot level, at most
// maximum_control_tree_depth + maximum_virtual_semantic_depth.
void complete_semantic_relations(std::vector<SemanticNode>& roots, std::string_view window_language);

// Whether a node of `role` is a field a label names: an editor, a chooser or
// a reading with no visible text of its own (text boxes, combo boxes,
// lists, trees, tables, numeric fields, sliders, date pickers, calendars,
// progress bars and meters).
[[nodiscard]] bool semantic_role_is_field(SemanticRole role) noexcept;

} // namespace gui_forms::detail
