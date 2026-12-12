#include "../../../core/collections/array.hpp"
#include "../../../core/collections/vector.hpp"
#include "gui_forms/controls/material_panel.hpp"
#include "gui_forms/window.hpp"
#include "../panel_anatomy.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"

#include <stxlib/optional.hpp>
#include <array>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>
#include <vector>

namespace gui_forms {

MaterialPanel::MaterialPanel(StableId stable_id)
    : Panel(std::move(stable_id)) {
    set_background(Color::rgba(0, 0, 0, 0));
    paint_declared_parts(typeid(MaterialPanel));
}

void MaterialPanel::on_attached_to_window() {
    Panel::on_attached_to_window();
    validate_window_images(material.read());
}

void MaterialPanel::validate_window_images(
    const SurfaceMaterial& recipe) const {
    if (window() == nullptr) {
        return;
    }
    // The fills, then the mask's layers (E9.6).
    if (recipe.masks.size() > std::numeric_limits<std::size_t>::max() - recipe.fills.size()) {
        throw std::bad_array_new_length();
    }
    const std::size_t layer_count = recipe.fills.size() + recipe.masks.size();
    stx::Vector<const MaterialFillLayer*> layers(layer_count);
    stx::Vector<const MaterialFillLayer*>::Write::Iterator layer_slot = layers.mutable_view().begin();
    for (const MaterialFillLayer& fill : recipe.fills) {
        *layer_slot = &fill;
        ++layer_slot;
    }
    for (const MaterialMaskLayer& mask : recipe.masks) {
        *layer_slot = &mask.source;
        ++layer_slot;
    }
    for (const MaterialFillLayer* layer : layers.view()) {
        const MaterialFillLayer& fill = *layer;
        if (fill.kind != MaterialFillKind::image) {
            continue;
        }
        const stxlib::Optional<ImageResourceView> resource = (*window()).image_resources().find(fill.image);
        if (resource.absent() ||
            static_cast<double>(((*resource.value())).metadata.width) !=
                fill.image_pixel_size.width ||
            static_cast<double>(((*resource.value())).metadata.height) !=
                fill.image_pixel_size.height) {
            throw std::invalid_argument(
                "material image is missing from the attached Window or its declared pixel size is stale");
        }
    }
}

void MaterialPanel::on_paint(Painter& painter, Rect) {
    const Rect arranged = committed_arranged_bounds();
    const Rect bounds{0.0, 0.0, arranged.width, arranged.height};
    if (bounds.empty()) {
        return;
    }

    paint_surface_material(painter, bounds, material.read());
}

Insets MaterialPanel::visual_outsets() const noexcept {
    const Rect arranged = committed_arranged_bounds();
    const Insets outsets = surface_material_visual_outsets(material.read(), Size{arranged.width, arranged.height});
    return outsets;
}

namespace {

constexpr ControlAnatomy material_panel_anatomy{
    .control_id = "material_panel",
    .parts = panel_detail::parts,
    .states = scrollable_detail::states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

const ControlAnatomy& MaterialPanel::anatomy() const noexcept {
    return material_panel_anatomy;
}

void MaterialPanel::publish_part_geometry(std::span<PartGeometry> geometry) const {
    // The material is the whole face; Panel's border style is not painted.
    Parts record;
    record.scrollable = scrollable_parts();
    record.face = PartGeometry::from_bounds(client_rectangle());
    write_parts(anatomy(), scrollable_detail::part_fields, record.scrollable, geometry);
    write_parts(anatomy(), panel_detail::extra_fields, record, geometry);
}

namespace {

// The events MaterialPanel adds to those of Panel, in declaration order.
constexpr stx::Array<InteractionDeclaration, 1> material_panel_interactions{{
    {.name = "material_changed", .payload = "SurfaceMaterial", .mutable_payload = false},
}};

} // namespace

void MaterialPanel::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Panel::append_interactions(interactions);
    interactions.insert(interactions.end(), material_panel_interactions.begin(), material_panel_interactions.end());
}

// property_codemod begin MaterialPanel (tools/property_families/material_panel.json; generated, do not edit)

void MaterialPanel::prepare_write(const decltype(material)&, SurfaceMaterial& incoming) {
    require_mutable();
    if (!valid_surface_material(incoming)) {
        throw std::invalid_argument("material recipe is invalid or unbounded");
    }
    validate_window_images(incoming);
}

void MaterialPanel::written(const decltype(material)&) {
    invalidate(invalidation::paint_only);
    publish_change(material_changed_, material.read());
}

// property_codemod end MaterialPanel

} // namespace gui_forms
