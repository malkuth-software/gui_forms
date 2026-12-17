#pragma once
// Relation facts (layout study 9.5): what a geometry container's layout
// says about where each child sits among its geometry. A fixed record per
// child, written by the container after its geometry resolves and read by
// the theme as states (AnatomyState's relation facts), never by layout.

#include "gui_forms/anatomy/types/anatomy_types.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/layout/geometry/geometry.hpp"

#include <cstdint>
#include <memory>

namespace gui_forms {

class Control;

// What lies at one edge of a child, the first that holds of: another
// child's margin box in contact (joined), a seam in the gap beyond the
// edge, a well's boundary there, nothing (free).
enum class GeometryEdge : std::uint8_t { free, seam, well, joined };

// Five bytes. Declaration indices are the container's (from 1; 0 is
// none), so the record does not depend on the order children were added.
struct GUI_FORMS_API GeometryFacts final {
    // The innermost well whose shape holds the child's border box.
    std::uint8_t within{};
    // How many wells hold it, saturating at 4.
    std::uint8_t depth{};
    // Four GeometryEdge codes, two bits each: top, end, bottom, start from
    // the low bits (start and end follow the container's direction).
    std::uint8_t edges{};
    // The first shelf the child sits on: its line's, or one naming it.
    std::uint8_t on{};
    // The first fold whose path crosses or touches the border box.
    std::uint8_t near{};

    friend constexpr bool operator==(const GeometryFacts& left, const GeometryFacts& right) noexcept {
        return left.within == right.within && left.depth == right.depth && left.edges == right.edges &&
               left.on == right.on && left.near == right.near;
    }
};

inline constexpr std::uint8_t maximum_geometry_depth = 4U;

[[nodiscard]] constexpr GeometryEdge geometry_edge(const GeometryFacts& facts, GeometrySide side) noexcept {
    const std::uint32_t shift = 2U * static_cast<std::uint32_t>(side);
    return static_cast<GeometryEdge>((static_cast<std::uint32_t>(facts.edges) >> shift) & 3U);
}

constexpr void set_geometry_edge(GeometryFacts& facts, GeometrySide side, GeometryEdge edge) noexcept {
    const std::uint32_t shift = 2U * static_cast<std::uint32_t>(side);
    const std::uint32_t cleared = static_cast<std::uint32_t>(facts.edges) & ~(3U << shift);
    facts.edges = static_cast<std::uint8_t>(cleared | (static_cast<std::uint32_t>(edge) << shift));
}

// The states a theme reads for the record: within_well and depth_n
// inside a well, one edge state per side, on_shelf and near_fold.
[[nodiscard]] GUI_FORMS_API AnatomyStateSet geometry_fact_states(const GeometryFacts& facts) noexcept;

// The child's record as its current container last wrote it; none (all
// zero) for a control whose parent holds no geometry.
[[nodiscard]] GUI_FORMS_API GeometryFacts read_geometry_facts(const Control& child) noexcept;

// A member's place in its container's form operators (gui-study items 18
// and 19): the role it has in a pair, and its position in a run. Written
// by the container (ContainerControl::pair_children, run_children, FormLayout
// rows), read by the theme as :lead and :subject (paint only) and by the
// semantic tree as the node's position in its set and the set's size.
enum class PairRole : std::uint8_t { none, lead, subject };

// The axis a run lays its members along: its container's main axis.
enum class RunAxis : std::uint8_t { row, column };

// How a run's members share the space its container gives them, as CSS
// justify-content names it: left is start, center is center, right is
// end, justify is space-between and equispaced is space-evenly. Left and
// right are the leading and trailing edges: mirrored right to left.
enum class RunDistribution : std::uint8_t { left, center, right, justify, equispaced };

// One member of a run: a control (first and last the same), or a pair
// (its lead first, its subject last).
struct GUI_FORMS_API RunMember final {
    std::shared_ptr<Control> first{};
    std::shared_ptr<Control> last{};
};

struct GUI_FORMS_API OperatorFacts final {
    PairRole pair{PairRole::none};
    // One-based position in its run, and the run's member count; zero
    // outside a run. A pair in a run is one member: its lead and its
    // subject both carry the pair's position.
    std::uint16_t run_position{};
    std::uint16_t run_size{};

    friend constexpr bool operator==(const OperatorFacts& left, const OperatorFacts& right) noexcept {
        return left.pair == right.pair && left.run_position == right.run_position &&
               left.run_size == right.run_size;
    }
};

// The child's operator facts while the container that wrote them is still
// its parent; none otherwise.
[[nodiscard]] GUI_FORMS_API OperatorFacts read_operator_facts(const Control& child) noexcept;

} // namespace gui_forms
