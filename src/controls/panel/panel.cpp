#include "../../core/binding/property_table/local_entries.hpp"
#include "../../core/collections/array.hpp"
#include "gui_forms/controls/panel.hpp"
#include "gui_forms/controls/layout_audit.hpp"
#include "gui_forms/detail/property_binding_adapters.hpp"
#include "../basic/basic_control_rendering.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/window.hpp"
#include "panel_anatomy.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../core/failure/fail_fast.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace gui_forms {

namespace {

constexpr stx::Array<PropertyEnumChoiceSpec, 4U> border_style_enum_choices{{{"none", 0}, {"line", 1}, {"sunken", 2}, {"raised", 3}}};
constexpr PropertyEnumerationSpec border_style_enum_spec{"border_style", border_style_enum_choices, false};
constexpr PropertyEnumerationSource border_style_enum = &property_enumeration<border_style_enum_spec>;

} // namespace

Panel::Panel(StableId stable_id) : ScrollableControl(std::move(stable_id)) {
    set_paint_plane(PaintPlane::backplane);
    // A Windows Forms panel contains what overflows it (stage VA, decision 4).
    viewport_fit = panel_viewport_fit;
    paint_declared_parts(typeid(Panel));
}

void Panel::on_attached_to_window() {
    ScrollableControl::on_attached_to_window();
    // The constructor chose the backplane; a subclass that moved itself to
    // the control plane keeps it.
    const bool chosen_by_subclass = !plane_derived_ && paint_plane() != PaintPlane::backplane;
    if (chosen_by_subclass) {
        return;
    }
    PaintPlane plane = PaintPlane::backplane;
    for (Control::Ptr ancestor = parent(); ancestor; ancestor = (*ancestor).parent()) {
        const bool root = !(*ancestor).parent();
        if (!root && (*ancestor).paint_plane() != PaintPlane::backplane) {
            plane = PaintPlane::control;
            break;
        }
    }
    set_paint_plane(plane);
    plane_derived_ = true;
}

stxlib::Optional<Color> Panel::face_colour() const noexcept {
    if (background_override_.present()) {
        return background_override_;
    }
    const stxlib::Optional<Color> own = back_color.read();
    if (own.absent()) {
        return own;
    }
    const bool high_contrast = surface_presentation().high_contrast;
    if (high_contrast) {
        return stxlib::Optional<Color>::none();
    }
    return own;
}

void Panel::set_background(Color color) {
    require_mutable();
    if (background_override_ == stxlib::Optional<Color>::of(color)) {
        return;
    }
    background_override_.set(color);
    invalidate(Dirty::paint);
}

namespace {

// The one colour a material shows: a solid fill's colour, a gradient's first
// stop, a procedural fill's ground, else the layer's colour.
Color material_ground(const SurfaceMaterial& material) noexcept {
    if (material.fills.empty()) {
        return Color{};
    }
    const MaterialFillLayer& fill = material.fills.front();
    switch (fill.kind) {
    case MaterialFillKind::solid:
        return fill.color;
    case MaterialFillKind::linear_gradient:
    case MaterialFillKind::radial_gradient:
    case MaterialFillKind::conic_gradient:
        if (fill.stops.empty()) {
            return fill.color;
        }
        return fill.stops.front().color;
    case MaterialFillKind::image:
        // An image has no one colour: the layer's colour, as before any
        // image is drawn. (Reading stops.front() here was undefined: an
        // image fill has no stops.)
        return fill.color;
    case MaterialFillKind::procedural:
        return fill.procedural.ground;
    case MaterialFillKind::finish:
        return fill.finish.paint;
    }
    // A kind outside the enumeration: the layer's colour.
    return fill.color;
}

} // namespace

Color Panel::background() const {
    const stxlib::Optional<Color> face = face_colour();
    if (face.present()) {
        return *face.value();
    }
    SurfaceMaterial assembled{};
    if (rule_face_material(assembled)) {
        return material_ground(assembled);
    }
    const ControlVisualRecipe& recipe = product::floor_recipe(*this, visual_role.read(), visual_context());
    return material_ground(recipe.material);
}

PartPaint Panel::face_part(Rect bounds) const noexcept {
    PartPaint face;
    face.family = visual_role.read();
    face.role = PartRole::face;
    face.bounds = bounds;
    face.key.set(PartKey{"face", {}, {}});
    if (border_style.read() == BorderStyle::sunken) {
        face.family = ControlVisualRole::editor;
        face.role = PartRole::well;
    } else if (border_style.read() == BorderStyle::raised) {
        face.family = ControlVisualRole::button;
    }
    return face;
}

bool Panel::face_selected_by_rule() const {
    const PartPaint face = face_part(local_bounds());
    const ThemeEngine::PartPlan decided = product::part_plan(*this, face);
    const bool selected = decided.drawing == ThemeEngine::PartDrawing::primitive;
    face_rule_selected_ = selected;
    return selected;
}

bool Panel::rule_face_material(SurfaceMaterial& material) const {
    const PartPaint face = face_part(local_bounds());
    const ThemeEngine::PartPlan decided = product::part_plan(*this, face);
    if (decided.drawing != ThemeEngine::PartDrawing::primitive) {
        return false;
    }
    if (!decided.resolution.materials_authored) {
        return false;
    }
    const ControlVisualRecipe& floor = product::floor_recipe(*this, face.family, visual_context());
    assemble_material(floor.material, decided.resolution.materials, Size{face.bounds.width, face.bounds.height},
                      material);
    return true;
}

void Panel::clear_background() {
    require_mutable();
    if (background_override_.absent()) {
        return;
    }
    background_override_.reset();
    invalidate(Dirty::paint);
}

void Panel::set_style(BasicControlStyle style) {
    require_mutable();
    if (style_override_.present() && (*style_override_.value()) == style) {
        return;
    }
    style_override_.set(std::move(style));
    invalidate(Dirty::paint | Dirty::semantics);
}

const BasicControlStyle& Panel::style() const noexcept {
    return style_override_.present() ? (*style_override_.value()) : product::basic_style(*this);
}

void Panel::clear_style() {
    require_mutable();
    if (style_override_.absent()) {
        return;
    }
    style_override_.reset();
    invalidate(Dirty::paint | Dirty::semantics);
}

Rect Panel::local_bounds() const noexcept {
    const Rect arranged = committed_arranged_bounds();
    return {0.0, 0.0, arranged.width, arranged.height};
}

// The panel's face is a part the theme's engine draws in the panel's
// visual role. A sunken border makes the face the editor's well and a raised
// one the button's face; a line border is four keylines around the face. A
// background or style override supplies the face's ground (T4-1).
void Panel::paint_panel(Painter& painter, Rect bounds) const {
    // Records whether a rule selects the face, for paint_depends_on_size.
    static_cast<void>(face_selected_by_rule());
    PartPaint face = face_part(bounds);
    // The panel's own colour (face_colour) or a style override supplies the
    // face's ground.
    const stxlib::Optional<Color> face_ground = face_colour();
    if (face_ground.present()) {
        face.authored_background = face_ground;
    }
    if (face_ground.absent() && style_override_.present()) {
        face.authored_background.set(background());
    }
    paint_part(painter, *this, face);
    if (border_style.read() != BorderStyle::line) {
        return;
    }
    PartPaint rule;
    rule.family = visual_role.read();
    rule.role = PartRole::keyline;
    const double right = std::max(0.0, bounds.width - 1.0);
    const double bottom = std::max(0.0, bounds.height - 1.0);
    const stx::Array<Rect, 4> sides{{
        {0.0, 0.0, bounds.width, 1.0},
        {0.0, bottom, bounds.width, 1.0},
        {0.0, 0.0, 1.0, bounds.height},
        {right, 0.0, 1.0, bounds.height},
    }};
    // The keylines are the edge part's four pieces, keyed by side (top,
    // bottom, left, right): the checked comparison compares no indexed key,
    // and the edge is published as the whole box. A side whose edge
    // another region owns is not drawn (gui-study item 24).
    constexpr stx::Array<BoundarySide, 4> boundary{
        {BoundarySide::top, BoundarySide::bottom, BoundarySide::left, BoundarySide::right}};
    for (const stx::Index<4> side : stx::indices<4>()) {
        if (!draws_boundary_line(boundary[side])) {
            continue;
        }
        rule.bounds = sides[side];
        rule.key.set(PartKey{"edge", {}, stxlib::Optional<std::size_t>::of(side.value())});
        paint_part(painter, *this, rule);
    }
}

bool Panel::paint_depends_on_size() const noexcept {
    if (border_style.read() != BorderStyle::none || hscroll() || vscroll()) {
        return true;
    }
    if (background_override_.present() || style_override_.present()) {
        return false;
    }
    // A rule's material may read the face's box (relative corners), as the
    // last paint found it.
    if (face_rule_selected_) {
        return true;
    }
    const bool invariant = surface_material_size_invariant(
        product::floor_recipe(*this, visual_role.read(), visual_context()).material);
    return !invariant;
}

// An authored background keeps the material's border and shadows (T4-1),
// so the outsets are the material's either way: the rule's material where
// a rule's fields select the face (G3). Assembling it allocates; a failure
// to allocate here is reported and ends the program (fail_fast; STXC A5:
// the outsets are read from noexcept layout and paint paths, and the owner
// accepts a fail-fast stop on exhaustion, MEM52 deviation).
Insets Panel::visual_outsets() const noexcept {
    const Rect arranged = committed_arranged_bounds();
    const Size box{arranged.width, arranged.height};
    try {
        SurfaceMaterial assembled{};
        if (rule_face_material(assembled)) {
            return surface_material_visual_outsets(assembled, box);
        }
        // A sunken panel paints the editor well, and a raised panel
        // paints a button. Their contact light can extend beyond a
        // panel floor that has no outsets of its own.
        const ControlVisualRole role = face_part(arranged).family;
        const SurfaceMaterial& material = product::floor_recipe(*this, role, visual_context()).material;
        return surface_material_visual_outsets(material, box);
    } catch (const std::exception& error) {
        detail::fail_fast("panel.visual_outsets", error.what());
    }
}

void Panel::on_paint(Painter& painter, Rect) {
    const Rect bounds = local_bounds();
    paint_panel(painter, bounds);
    // The face paint_panel drew first: an opaque background colour, or an
    // opaque material without outsets. The border draws over it.
    // A face a rule selects is opaque only as the rule's own material is;
    // a rule's other primitive reports nothing (G3).
    const bool overridden = face_colour().present() || style_override_.present();
    bool opaque = false;
    SurfaceMaterial assembled{};
    if (overridden) {
        opaque = background().alpha == 255U;
    } else if (rule_face_material(assembled)) {
        opaque = surface_material_opaque(assembled);
    } else if (!face_selected_by_rule()) {
        // The material of the face paint_panel drew: a sunken border draws
        // the editor's well and a raised one the button's face (face_part),
        // not the panel's own role, and a rounded well leaves its corners
        // to what lies beneath (a FlagsValueEditor reported a cover its
        // rounded well did not give).
        const ControlVisualRole drawn = face_part(bounds).family;
        opaque = surface_material_opaque(product::floor_recipe(*this, drawn, visual_context()).material);
    }
    // A panel its theme declares clear draws its face from the theme's
    // transparent background and covers nothing; an overridden face is the
    // panel's own fill, reported (report_opaque_cover warns of it).
    const bool themed_clear = !overridden && declares_clarity();
    if (opaque && !themed_clear) {
        report_opaque_cover(painter, bounds);
    }
}

SemanticDescriptor Panel::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::group;
    descriptor.name = accessible_name.read();
    descriptor.description = accessible_description.read();
    descriptor.exposed = !descriptor.name.empty() ||
                         !descriptor.description.empty();
    return descriptor;
}

namespace {

constexpr ControlAnatomy panel_anatomy{
    .control_id = "panel",
    .parts = panel_detail::parts,
    .states = scrollable_detail::states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

const ControlAnatomy& Panel::anatomy() const noexcept {
    return panel_anatomy;
}

Panel::Parts Panel::panel_parts() const {
    const Rect bounds = local_bounds();
    Parts record;
    record.scrollable = scrollable_parts();
    record.face = PartGeometry::from_bounds(bounds);
    if (border_style.read() != BorderStyle::none) {
        record.edge = PartGeometry::from_bounds(bounds);
    }
    return record;
}

void Panel::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Parts record = panel_parts();
    write_parts(anatomy(), scrollable_detail::part_fields, record.scrollable, geometry);
    write_parts(anatomy(), panel_detail::extra_fields, record, geometry);
}

Panel::Parts Panel::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), scrollable_detail::part_fields, published.parts(),
               record.scrollable);
    read_parts(anatomy(), panel_detail::extra_fields, published.parts(), record);
    return record;
}

// property_codemod begin Panel (tools/property_families/panel.json; generated, do not edit)

namespace {

constexpr PropertySpec panel_border_style_spec{
    .name = "border_style",
    .kind = BindingValueKind::enumeration,
    .category = "Appearance",
    .description = "The panel's border: none, a line, sunken or raised.",
    .effects = Dirty::paint,
    .enumeration = border_style_enum,
    .bindable = false,
    .assignable_member = true,
};

} // namespace

PropertyType PropertyValueTraits<BorderStyle>::type() {
    return PropertyType{BindingValueKind::enumeration, false, border_style_enum()};
}

BindingValue PropertyValueTraits<BorderStyle>::to_binding(BorderStyle value) {
    BindingValue general = enumeration_value_to_binding(value, border_style_enum());
    return general;
}

BorderStyle PropertyValueTraits<BorderStyle>::from_binding(const BindingValue& value) {
    const BorderStyle typed = enumeration_value_from_binding<BorderStyle>(value);
    return typed;
}

const std::array<PropertyEntry, Panel::panel_property_count>& Panel::panel_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 1U> own{{
        {"border_style", &describe_property<panel_border_style_spec>,
         &read_cell_entry<Panel, decltype(&Panel::border_style), &Panel::border_style>,
         &write_cell_entry<Panel, decltype(&Panel::border_style), &Panel::border_style>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "Panel's property table names a property twice");
    static const std::array<PropertyEntry, panel_property_count> entries =
        join_property_tables(ScrollableControl::scrollable_control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> Panel::property_table() const noexcept {
    const std::array<PropertyEntry, panel_property_count>& entries = panel_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void Panel::prepare_write(const decltype(border_style)&, BorderStyle& incoming) {
    require_mutable();
    if (incoming != BorderStyle::none && incoming != BorderStyle::line && incoming != BorderStyle::sunken && incoming != BorderStyle::raised) {
        throw std::invalid_argument("Panel border style is invalid");
    }
}

void Panel::written(const decltype(border_style)&) {
    invalidate(Dirty::paint | Dirty::semantics);
    repaint_boundary_neighbours();
}

bool Panel::claims_boundary_line(BoundarySide) const noexcept {
    const bool claims = border_style.read() == BorderStyle::line;
    return claims;
}

bool Panel::draws_boundary_line(BoundarySide side) const noexcept {
    if (!claims_boundary_line(side)) {
        return false;
    }
    const Control* const owner = shared_boundary_owner(*this, side);
    const bool draws = owner == nullptr || owner == this;
    return draws;
}

void Panel::arrange(Rect final_bounds) {
    const Rect previous = committed_arranged_bounds();
    ScrollableControl::arrange(final_bounds);
    if (!is_alive() || border_style.read() != BorderStyle::line || committed_arranged_bounds() == previous) {
        return;
    }
    repaint_boundary_neighbours();
}

void Panel::repaint_boundary_neighbours() {
    const Control::Ptr held_parent = parent();
    std::vector<Control::Ptr> neighbours{};
    if (held_parent) {
        for (std::size_t index = 0U; index < (*held_parent).child_count(); ++index) {
            neighbours.push_back((*held_parent).child_at(index));
        }
    }
    for (std::size_t index = 0U; index < child_count(); ++index) {
        neighbours.push_back(child_at(index));
    }
    for (const Control::Ptr& neighbour : neighbours) {
        if (!neighbour || neighbour.get() == this || !(*neighbour).is_alive()) {
            continue;
        }
        if ((*neighbour).claims_boundary_line(BoundarySide::top)) {
            (*neighbour).invalidate(Dirty::paint);
        }
    }
}

void Panel::prepare_write(const decltype(visual_role)&, ControlVisualRole& incoming) {
    require_mutable();
    if (incoming != ControlVisualRole::window && incoming != ControlVisualRole::panel && incoming != ControlVisualRole::card && incoming != ControlVisualRole::editor && incoming != ControlVisualRole::notice && incoming != ControlVisualRole::popup) {
        throw std::invalid_argument("panel visual role must be window, panel, card, editor, notice, or popup");
    }
}

void Panel::written(const decltype(visual_role)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

// property_codemod end Panel

} // namespace gui_forms
