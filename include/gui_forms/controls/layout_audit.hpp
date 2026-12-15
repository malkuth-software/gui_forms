#pragma once

// The layout audit (gui-study items 23 and 24): a check over a window's
// resolved layout, run as the automation's `inspect` section "alignment"
// and from tests. Every finding names the two controls and the owner that
// sets the value; the fix is at that owner, never an offset.
//
// - edge_misaligned: siblings meant to share an edge whose edges differ
//   by one rendered pixel or more. Meant to share an edge: the leads of one
//   container's pairs (their inline-start edges), its pairs' subjects, and
//   the items of a FlexPanel column aligned to its cross start. A missing
//   icon or badge must not move the label after it.
// - gap_mismatched: one gap declaration that resolves to different spacing:
//   consecutive items of a FlexPanel line whose border-box gaps differ by
//   one rendered pixel or more while the panel declares one gap and packs
//   its items (a run, auto margins and space distributions excepted). The
//   panel's gap, a spacing name or a length, is one relationship; an item's
//   margin that widens one gap is the owner.
// - inset_doubled: a padded container placed against a padded container's
//   content edge on the same side: inside before outside, the inner
//   container adds no second inset.
// - line_doubled: two regions that both draw the line of an edge they
//   share (Control::draws_boundary_line); the owner is the region
//   shared_boundary_owner names.
//
// Read-only, at the committed layout (call it after a layout pass); linear
// in the controls, except that the edges between siblings compare every
// pair up to 256 siblings and neighbours in child order beyond.

#include "gui_forms/control/control/control.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/layout/types/layout_types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

// Who draws the line on `control`'s `side` where it meets another region
// (item 24): its parent when the parent claims a line on the same side
// and `control`'s edge lies on that line; else the earlier sibling in
// child order that claims a line on the facing side and touches the edge
// (within one logical pixel, the keyline's width, and overlapping along the
// edge by more than that); else `control` itself when a later sibling
// does; null when the edge meets no claimed line. One owner per side: a
// side shared with an earlier and a later sibling is the earlier's along
// its whole length. Read at the committed layout.
[[nodiscard]] GUI_FORMS_API const Control* shared_boundary_owner(const Control& control, BoundarySide side) noexcept;

enum class LayoutFindingKind : std::uint8_t { edge_misaligned, gap_mismatched, inset_doubled, line_doubled };

[[nodiscard]] GUI_FORMS_API std::string_view layout_finding_kind_name(LayoutFindingKind kind) noexcept;

struct GUI_FORMS_API LayoutFinding final {
    LayoutFindingKind kind{};
    // The stable IDs of the two controls, and of the owner that sets the
    // value at fault.
    std::string first{};
    std::string second{};
    std::string owner{};
    // What differs, in a short phrase ("start edges", "gap after", "left
    // inset", "right line").
    std::string detail{};
    // The difference in logical pixels (zero for a doubled inset or line).
    double difference{};
};

struct GUI_FORMS_API LayoutAuditOptions final {
    // The window's display scale: an edge or gap differs when it differs by
    // one device pixel or more.
    double scale{1.0};
    std::size_t maximum_findings{256U};
};

// The findings over `root` and its descendants, in tree order.
[[nodiscard]] GUI_FORMS_API std::vector<LayoutFinding> audit_layout(const Control& root,
                                                                    const LayoutAuditOptions& options = {});

// One line: kind, the two controls, the detail, the owner.
[[nodiscard]] GUI_FORMS_API std::string describe_layout_finding(const LayoutFinding& finding);

} // namespace gui_forms
