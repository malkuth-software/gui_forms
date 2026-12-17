#include "../../../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/splitter_panel.hpp"
#include "../../../scrollable_anatomy.hpp"
#include "../../container_layout_utilities.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/layout/types/layout_types.hpp"

#include <array>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>

namespace gui_forms {

SplitterPanel::SplitterPanel(StableId stable_id)
    : ContainerControl(std::move(stable_id)) {
    // A Windows Forms panel contains what overflows it (stage VA, decision 4).
    viewport_fit = panel_viewport_fit;
    paint_declared_parts(typeid(SplitterPanel));
}

namespace {

// A child's answer, 0 where it is the unconstrained echo.
double bounded_extent(double extent) noexcept {
    const double bounded = unconstrained_extent(extent) ? 0.0 : extent;
    return bounded;
}

} // namespace

// The dock order's least: an edge child adds its extent across the dock
// and asks the rest for its own along it; the fill and the undocked
// children without bounds take the larger; children placed by bounds
// reach their authored far edge. A panel's own measure has no content
// (Windows Forms' panel is the size its splitter gives it), so a content
// axis answers the larger of the two.
Size SplitterPanel::measure_intrinsic(const LayoutConstraint& constraint) {
    const Size measured = ContainerControl::measure_intrinsic(constraint);
    const bool content_x = constraint.width.kind == AvailableExtentKind::min_content ||
                           constraint.width.kind == AvailableExtentKind::max_content;
    const bool content_y = constraint.height.kind == AvailableExtentKind::min_content ||
                           constraint.height.kind == AvailableExtentKind::max_content;
    if (!content_x && !content_y) {
        return measured;
    }
    double edges_x = 0.0;
    double edges_y = 0.0;
    double inner_x = 0.0;
    double inner_y = 0.0;
    Size authored{};
    for (const Control::Ptr& child : snapshot_layout_children()) {
        if (!is_current_layout_child(child) || !(*child).visible.read()) {
            continue;
        }
        const Insets margin = (*child).margin.read();
        const DockStyle dock = (*child).dock.read();
        const Rect requested = (*child).requested_bounds();
        if (dock == DockStyle::none && (requested.width > 0.0 || requested.height > 0.0)) {
            authored.width = std::max(authored.width, std::max(0.0, requested.x) + requested.width + margin.right);
            authored.height = std::max(authored.height, std::max(0.0, requested.y) + requested.height + margin.bottom);
            continue;
        }
        const Size wanted = (*child).measure_for_layout(constraint);
        if (!is_alive()) {
            return measured;
        }
        const double width = bounded_extent(wanted.width) + container_layout_detail::horizontal_extent(margin);
        const double height = bounded_extent(wanted.height) + container_layout_detail::vertical_extent(margin);
        if (dock == DockStyle::top || dock == DockStyle::bottom) {
            edges_y += height;
            inner_x = std::max(inner_x, width);
        } else if (dock == DockStyle::left || dock == DockStyle::right) {
            edges_x += width;
            inner_y = std::max(inner_y, height);
        } else {
            inner_x = std::max(inner_x, width);
            inner_y = std::max(inner_y, height);
        }
    }
    const Insets inset = padding.read();
    Size answer = measured;
    if (content_x) {
        const double docked = edges_x + inner_x + container_layout_detail::horizontal_extent(inset);
        answer.width = std::max({measured.width, docked, authored.width + inset.right});
    }
    if (content_y) {
        const double docked = edges_y + inner_y + container_layout_detail::vertical_extent(inset);
        answer.height = std::max({measured.height, docked, authored.height + inset.bottom});
    }
    return answer;
}

void SplitterPanel::on_paint(Painter& painter, Rect) {
    if (background.read().alpha == 0U) {
        return;
    }
    // The authored background is a flat ground on a fill (T4-1): the face
    // part.
    PartPaint ground;
    ground.family = ControlVisualRole::panel;
    ground.role = PartRole::fill;
    ground.bounds = parts().face.bounds;
    ground.key.set(PartKey{"face", {}, {}});
    ground.corner_radius.set(0.0);
    ground.authored_background.set(background.read());
    paint_part(painter, *this, ground);
}

namespace {

constexpr stx::Array<PartField<SplitterPanel::Parts>, 1> splitter_panel_extra_fields{{
    {.declaration = {.name = "face", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &SplitterPanel::Parts::face},
}};

constexpr stx::Array<PartDeclaration, scrollable_detail::part_count + 1>
    splitter_panel_parts = joined_declarations(
        scrollable_detail::parts, part_declarations(splitter_panel_extra_fields));

constexpr ControlAnatomy splitter_panel_anatomy{
    .control_id = "splitter_panel",
    .parts = splitter_panel_parts,
    .states = scrollable_detail::states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

const ControlAnatomy& SplitterPanel::anatomy() const noexcept {
    return splitter_panel_anatomy;
}

void SplitterPanel::publish_part_geometry(std::span<PartGeometry> geometry) const {
    Parts record;
    record.scrollable = scrollable_parts();
    // The face exists only while the panel has an opaque background.
    if (background.read().alpha != 0U) {
        record.face = PartGeometry::from_bounds(client_rectangle());
    }
    write_parts(anatomy(), scrollable_detail::part_fields, record.scrollable, geometry);
    write_parts(anatomy(), splitter_panel_extra_fields, record, geometry);
}

SplitterPanel::Parts SplitterPanel::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), scrollable_detail::part_fields, published.parts(),
               record.scrollable);
    read_parts(anatomy(), splitter_panel_extra_fields, published.parts(), record);
    return record;
}

// property_codemod begin SplitterPanel (tools/property_families/splitter_panel.json; generated, do not edit)

void SplitterPanel::prepare_write(const decltype(background)&, Color&) {
    require_mutable();
}

void SplitterPanel::written(const decltype(background)&) {
    invalidate(invalidation::style_only);
}

// property_codemod end SplitterPanel

} // namespace gui_forms
