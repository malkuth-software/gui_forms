#pragma once
// Relation facts (layout study 9.5): what a geometry container's layout
// says about where each child sits among its geometry. A fixed record per
// child, written by the container after its geometry resolves and read by
// the theme as states (AnatomyState's relation facts), never by layout.

#include "gui_forms/anatomy/types/anatomy_types.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/layout/geometry/geometry.hpp"

#include <cstdint>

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
    const unsigned shift = 2U * static_cast<unsigned>(side);
    return static_cast<GeometryEdge>((static_cast<unsigned>(facts.edges) >> shift) & 3U);
}

constexpr void set_geometry_edge(GeometryFacts& facts, GeometrySide side, GeometryEdge edge) noexcept {
    const unsigned shift = 2U * static_cast<unsigned>(side);
    const unsigned cleared = static_cast<unsigned>(facts.edges) & ~(3U << shift);
    facts.edges = static_cast<std::uint8_t>(cleared | (static_cast<unsigned>(edge) << shift));
}

// The states a theme reads for the record: within_well and depth_n
// inside a well, one edge state per side, on_shelf and near_fold.
[[nodiscard]] GUI_FORMS_API AnatomyStateSet geometry_fact_states(const GeometryFacts& facts) noexcept;

// The child's record as its current container last wrote it; none (all
// zero) for a control whose parent holds no geometry.
[[nodiscard]] GUI_FORMS_API GeometryFacts read_geometry_facts(const Control& child) noexcept;

} // namespace gui_forms
