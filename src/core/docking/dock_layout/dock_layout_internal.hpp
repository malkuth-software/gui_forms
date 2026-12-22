#pragma once

#include "gui_forms/docking/dock_layout/dock_layout.hpp"
#include "gui_forms/docking/types/dock_types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace gui_forms::detail {

// The registry and restrictions an edit is checked against, borrowed from a
// DockLayout for the duration of one transaction or restore.
struct DockRules final {
    const std::vector<DockPanelDescriptor>& descriptors;
    const std::vector<DockGroupDescriptor>& groups;
    const DockSiteRestrictions& main_site;
    const DockSiteRestrictions& floating_site;
    bool user_docking_locked;
};

// Where a node stands. A node's region is document_area when one of its
// strict ancestors is the document area (so the document area itself is in
// main_tools); detached means it is in no site.
enum class DockRegion : std::uint8_t { main_tools, document_area, floating, auto_hidden, detached };

struct DockNodePlace final {
    DockRegion region{DockRegion::detached};
    DockSiteId site{};
    // main_tools: the side of the document area the node stands on (none
    // without a document area beside it); auto_hidden: the window edge.
    std::optional<DockSide> side{};
};

// Lookups. Pointers borrow from the state and are invalidated by any change
// to the vector they point into (adding a node can reallocate nodes). A
// temporary state is refused (house style section 1).
[[nodiscard]] DockNode* find_dock_node(DockLayoutState& state, DockNodeId id) noexcept;
// Whether the subtree under `node` holds the document area.
[[nodiscard]] bool dock_subtree_holds_document_area(const DockLayoutState& state, DockNodeId node) noexcept;
[[nodiscard]] const DockNode* find_dock_node(const DockLayoutState& state, DockNodeId id) noexcept;
const DockNode* find_dock_node(DockLayoutState&& state, DockNodeId id) = delete;
[[nodiscard]] DockPanelRecord* find_dock_record(DockLayoutState& state, const DockPanelId& id) noexcept;
[[nodiscard]] const DockPanelRecord* find_dock_record(const DockLayoutState& state,
                                                     const DockPanelId& id) noexcept;
const DockPanelRecord* find_dock_record(DockLayoutState&& state, const DockPanelId& id) = delete;
[[nodiscard]] DockFloatingSite* find_dock_site(DockLayoutState& state, DockSiteId id) noexcept;
[[nodiscard]] const DockFloatingSite* find_dock_site(const DockLayoutState& state,
                                                     DockSiteId id) noexcept;
const DockFloatingSite* find_dock_site(DockLayoutState&& state, DockSiteId id) = delete;
[[nodiscard]] const DockAutoHideEntry* find_dock_auto_hidden(const DockLayoutState& state,
                                                             DockNodeId stack) noexcept;
const DockAutoHideEntry* find_dock_auto_hidden(DockLayoutState&& state, DockNodeId stack) = delete;
// The result borrows from `descriptors`; a temporary list is refused (house
// style section 1).
[[nodiscard]] const DockPanelDescriptor* find_dock_descriptor(
    const std::vector<DockPanelDescriptor>& descriptors, const DockPanelId& id) noexcept;
const DockPanelDescriptor* find_dock_descriptor(std::vector<DockPanelDescriptor>&& descriptors,
                                                const DockPanelId& id) = delete;

[[nodiscard]] DockNodePlace dock_place_of(const DockLayoutState& state, DockNodeId node) noexcept;
[[nodiscard]] DockPanelLocation locate_dock_panel(const DockLayoutState& state,
                                                  const DockPanelId& panel) noexcept;
[[nodiscard]] bool is_dock_stack(DockNodeKind kind) noexcept;

// Appends a subtree's node IDs in tree order (a node, then its first child's
// subtree, then its second's).
void collect_dock_subtree(const DockLayoutState& state, DockNodeId root,
                          std::vector<DockNodeId>& out);

// Inserts a node keeping nodes sorted by ID; records likewise by panel ID.
void insert_dock_node(DockLayoutState& state, DockNode&& node);
void insert_dock_record(DockLayoutState& state, DockPanelRecord&& record);
void erase_dock_record(DockLayoutState& state, const DockPanelId& id);

// Applies one edit to state, which the caller owns as a scratch copy. A
// refusal (reason other than none) may leave state partly edited: the
// caller discards the copy.
[[nodiscard]] DockRefusal apply_dock_edit(DockLayoutState& state, const DockEdit& edit,
                                          const DockRules& rules, DockEditOrigin origin);

// Removes a panel from the stack holding it, remembering where it was, and
// prunes what that leaves empty. Restore uses it to turn panels into
// placeholders. Does nothing when the panel is in no stack.
void detach_dock_panel(DockLayoutState& state, const DockPanelId& panel);
// Detaches the panels of one stack that `leaving` marks (one byte a panel,
// by index, nonzero to leave) in one pass, remembering their place once:
// the restore's placeholders, which a detach per panel made quadratic in a
// stack's size (audit R-041). Prunes the stack when it empties.
void detach_dock_stack_panels(DockLayoutState& state, DockNodeId stack, std::span<const std::uint8_t> leaving);

[[nodiscard]] DockInvariantResult check_dock_invariants(const DockLayoutState& state);

// The frames presentation (DK decisions 60 to 63; dock_layout_frames.cpp).
// A frame the layout places itself is cascaded down and right by this step
// from the area's corner, wrapping after this many steps, at this size.
inline constexpr double dock_frame_cascade_step = 24.0;
inline constexpr std::uint32_t dock_frame_cascade_wrap = 8U;
inline constexpr double dock_frame_default_width = 480.0;
inline constexpr double dock_frame_default_height = 320.0;

// Appends the documents docked in the main site's document area, in tree
// and tab order.
void collect_area_documents(const DockLayoutState& state, std::vector<DockPanelId>& out);
// The highest frame order among the records; 0 when none has a frame.
[[nodiscard]] std::uint32_t top_frame_order(const DockLayoutState& state) noexcept;
// The frame of a document new to the frames presentation: cascaded one step
// past the area's frames, and in front of them.
[[nodiscard]] DockFrameMemory default_frame_memory(const DockLayoutState& state);
// The first icon slot no minimized frame of the area's documents holds.
[[nodiscard]] std::uint32_t first_free_icon_slot(const DockLayoutState& state);
// In the frames presentation: gives each document of the area that has no
// frame a default one, moves a minimized frame whose icon slot another
// minimized frame holds to the first free slot, and numbers the area's
// frames' orders from 1, back to front, keeping their stacking. Nothing in
// the tabs presentation. Run after a transaction's edits and by restore.
void sync_document_frames(DockLayoutState& state);

// Kept unknown fields (DK decision 48). The entry for an owner, or null;
// whether the owner's element is still in the layout; and dropping every
// entry whose element is gone, appending their owners to `dropped`.
[[nodiscard]] const DockUnknownFields* find_unknown_fields(const DockLayoutState& state,
                                                          const DockUnknownOwner& owner) noexcept;
const DockUnknownFields* find_unknown_fields(DockLayoutState&& state, const DockUnknownOwner& owner) = delete;
[[nodiscard]] bool unknown_owner_exists(const DockLayoutState& state, const DockUnknownOwner& owner) noexcept;
void prune_unknown_fields(DockLayoutState& state, std::vector<DockUnknownOwner>& dropped);

} // namespace gui_forms::detail
