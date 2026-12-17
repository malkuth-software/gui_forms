#pragma once
// Registered geometry (layout study, section 9): visual objects a form
// declares inside a container, which are not controls. Layout places them
// from the container's kept layout, the theme gives them appearance only,
// and the container describes them behind its children as its own parts.
// The kinds are a closed set; every length is the form's.
//
// A geometry object takes no input, holds no focus and no children, and is
// no member of a generated form class. Its name is in its container's
// geometry namespace, as a span's name is in its grid's.

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/layout/style/layout_style.hpp"
#include "gui_forms/types/geometry/geometry.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace gui_forms {

class Control;

// The kinds. The set is closed (owner ruling, decision 7): the theme
// compiler and the relation facts stay finite, and no application
// registers a kind.
enum class GeometryKind : std::uint8_t {
    // A shallow recessed region: a grid area, the hull of named children or
    // the content box.
    well,
    // A joint or rule: across a gap between two items, along a container
    // edge, or in every gap between rows or columns.
    seam,
    // A crease between two points of the container, its items or its wells.
    fold,
    // A ledge items sit on: under a flex or grid line, or under named items.
    shelf,
    // A solid under one control, anchored to its border box.
    relief,
};

inline constexpr std::size_t geometry_kind_count = 5U;

// The kind's form element name and theme subject: `well`, `seam`, `fold`,
// `shelf`, `relief`.
[[nodiscard]] GUI_FORMS_API std::string_view geometry_kind_name(GeometryKind kind) noexcept;
// The kind a name writes, or none.
[[nodiscard]] GUI_FORMS_API std::optional<GeometryKind> geometry_kind_named(std::string_view name) noexcept;

// How an object is placed. Every form is relative to the container's
// layout: no object has authored coordinates.
enum class GeometryPlacement : std::uint8_t {
    // The content box (a well's `fill="content"`).
    fill,
    // A named grid area or span (GridPanel only).
    area,
    // The hull of named children's border boxes, or of named wells.
    around,
    // The gap between two named children's margin boxes.
    between,
    // One edge of the content box.
    edge,
    // Every gap between rows, between columns, or both (flex and grid).
    gaps,
    // Under one line: a flex line, a grid row or a block line box.
    line,
    // Under named children: the base of the group.
    under,
    // One named child's border box (a relief's `for`).
    control,
    // From one point to another (a fold's `from` and `to`).
    points,
};

// A set of placements, one bit per GeometryPlacement.
using GeometryPlacements = std::uint16_t;

[[nodiscard]] constexpr GeometryPlacements geometry_placement_bit(GeometryPlacement placement) noexcept {
    return static_cast<GeometryPlacements>(1U << static_cast<std::uint32_t>(placement));
}

// The placements a kind admits:
// - well: fill, area, around;
// - seam: between, edge, gaps;
// - fold: points;
// - shelf: line, under;
// - relief: control.
[[nodiscard]] GUI_FORMS_API GeometryPlacements geometry_kind_placements(GeometryKind kind) noexcept;

// A side, flow-relative on the inline axis: `start` is the left in a
// left-to-right layout and the right in a right-to-left one.
enum class GeometrySide : std::uint8_t { top, end, bottom, start };

// Which gaps a `gaps` seam runs in: between rows (horizontal seams),
// between columns (vertical seams), or both.
enum class GeometryGaps : std::uint8_t { rows, columns, both };

// A point of a box: a corner, the middle of a side, or its center. Sides
// and corners are flow-relative as GeometrySide is.
enum class GeometryCorner : std::uint8_t {
    top_start,
    top,
    top_end,
    end,
    bottom_end,
    bottom,
    bottom_start,
    start,
    center,
};

// One end of a fold: a point of a named child's border box, of a named well
// of the container, or, with no target, of the content box. On a side
// (top, end, bottom, start) `along` places it that percentage of the way
// along the side from its start or top; corners and the center ignore it.
struct GUI_FORMS_API GeometryPoint final {
    std::string target{};
    GeometryCorner corner{GeometryCorner::top_start};
    double along{50.0};

    friend bool operator==(const GeometryPoint& left, const GeometryPoint& right) {
        return left.target == right.target && left.corner == right.corner && left.along == right.along;
    }
};

// One object as the form declares it. Only the members its placement reads
// are read. Lengths are the form's, in px, em, rem, dpx (whole device
// pixels, gui-study item 25) or a percentage (of the content box's width
// for a width or an outset); a depth admits no percentage. The theme sets
// none of them.
struct GUI_FORMS_API GeometryDeclaration final {
    GeometryKind kind{GeometryKind::well};
    // In the container's geometry namespace: lowercase letters, digits and
    // single '-'; empty for an anonymous object.
    std::string name{};
    // Style classes the theme selects it by (`well.deep`).
    std::vector<std::string> classes{};
    GeometryPlacement placement{GeometryPlacement::fill};
    // The named area or span, for `area`.
    std::string area{};
    // The stable IDs of direct children (or, for `around`, names of the
    // container's wells): any number for `around` and `under`, two for
    // `between`, one for `control`.
    std::vector<std::string> references{};
    // For `edge`.
    GeometrySide side{GeometrySide::top};
    // For `gaps`.
    GeometryGaps gaps{GeometryGaps::both};
    // For `line`: the line's number, from 1.
    std::uint32_t line{1U};
    // For `points`.
    GeometryPoint from{};
    GeometryPoint to{};
    // A seam's or fold's line width (at most the gap it runs in); a shelf's
    // thickness. One logical unit unless given.
    LengthPercentage width{LogicalLength{1.0}};
    // A relief's or well's depth: positive stands proud of the panel,
    // negative sinks into it. Painted as a seat up to maximum_seat_height.
    LengthPercentage depth{};
    // How far a well, shelf or relief reaches past what it is placed on;
    // negative insets it.
    LengthPercentage outset{};

    friend bool operator==(const GeometryDeclaration& left, const GeometryDeclaration& right) {
        return left.kind == right.kind && left.name == right.name && left.classes == right.classes &&
               left.placement == right.placement && left.area == right.area &&
               left.references == right.references && left.side == right.side && left.gaps == right.gaps &&
               left.line == right.line && left.from == right.from && left.to == right.to &&
               left.width == right.width && left.depth == right.depth && left.outset == right.outset;
    }
};

// How a geometry edit ended. Every refusal leaves the container's geometry
// unchanged.
enum class GeometryOutcome : std::uint8_t {
    applied,
    // The kind does not admit the placement.
    placement_not_admitted,
    // The container does not admit the placement (`area` outside a grid,
    // `gaps` or `line` where there are none).
    container_refuses,
    // The placement names the wrong number of references, an empty one, a
    // line 0 or a well that is not declared earlier in the container.
    references_invalid,
    // A name that is not lowercase letters, digits and single '-', or a
    // class that is not a style class name.
    name_invalid,
    // Two objects of the container have the same name.
    name_repeated,
    // A length that is not finite, or a depth with a percentage.
    length_invalid,
    // No object has that name.
    not_found,
};

// Whether a declaration is valid on its own and its placement is among
// `admitted`; references to children are checked when they are resolved
// (a reference to a child that is not there places nothing).
[[nodiscard]] GUI_FORMS_API GeometryOutcome check_geometry_declaration(const GeometryDeclaration& declaration,
                                                                       GeometryPlacements admitted);

// One object as the container's last layout placed it, in the container's
// client coordinates (where its children's bounds are). `placed` is false
// while a reference names no laid-out child; nothing is drawn then.
// `segments` holds a `gaps` seam's pieces (one rectangle per gap) and is
// `bounds` alone for every other area kind; a fold runs from `from` to `to`.
struct GUI_FORMS_API GeometryReading final {
    GeometryKind kind{GeometryKind::well};
    std::string name{};
    std::vector<std::string> classes{};
    // Its position in the container's declarations.
    std::size_t index{};
    bool placed{};
    Rect bounds{};
    std::vector<Rect> segments{};
    Point from{};
    Point to{};
    // The resolved width and depth, in logical units.
    double width{};
    double depth{};
};

// The geometry of a container that holds it (FlexPanel, GridPanel,
// BlockPanel), in declaration order; empty for any other control. A read
// for inspection: it allocates.
[[nodiscard]] GUI_FORMS_API std::vector<GeometryReading> read_geometry(const Control& container);
// One object of it by name, or none.
[[nodiscard]] GUI_FORMS_API std::optional<GeometryReading> read_geometry(const Control& container,
                                                                         std::string_view name);
// How many times the container has resolved its geometry: a resolve runs
// only when its layout or its declarations changed (study 9.5, settle
// step 2), never per event. Zero for a control that holds none.
[[nodiscard]] GUI_FORMS_API std::uint64_t geometry_resolutions(const Control& container) noexcept;

// A container type that holds geometry opts in by specializing this beside
// its declaration, with `placements`, the placements its layout gives. Such
// a type has `GeometryOutcome define_geometry(GeometryDeclaration)`; the
// form schema and the loader reach it through this declaration only.
template <typename ControlType>
struct HoldsGeometry : std::false_type {};

} // namespace gui_forms
