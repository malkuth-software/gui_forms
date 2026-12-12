#include "../../../core/binding/property_table/local_entries.hpp"
#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/picture_box.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "../../basic/basic_control_rendering.hpp"
#include "gui_forms/detail/bound_member_function.hpp"
#include "gui_forms/detail/property_binding_adapters.hpp"
#include "gui_forms/resources/stock_icons/stock_icons.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/window.hpp"
#include "../panel_anatomy.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "picture_box_ic_checks.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <stxlib/optional.hpp>
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <stdexcept>
#include <utility>
#include <vector>

namespace gui_forms {
namespace ic = detail::ic::picture_box;

PictureBox::PictureBox(StableId stable_id) : Panel(std::move(stable_id)) {
    // A field's ground: the theme's editor role, resolved per colour scheme
    // (no colour written here, which would fix the light paper in every
    // scheme).
    visual_role = ControlVisualRole::editor;
    // Media: contained with no floor (stage VA, section 8).
    viewport_fit = media_viewport_fit;
    paint_declared_parts(typeid(PictureBox));
}

bool PictureBox::shows_media_content() const noexcept { return true; }

bool PictureBox::should_serialize_image() const noexcept {
    return image.read().value != 0U;
}

void PictureBox::clear_image() {
    image = ImageId{};
}

bool PictureBox::has_valid_image() const noexcept {
    // A stock icon (E10) is valid attached or not: it names no registry
    // entry.
    if (is_stock_icon_image(image.read())) {
        return true;
    }
    return window() != nullptr && image.read().value != 0U &&
           (*window()).image_resources().find(image.read()).present();
}

Size PictureBox::image_size() const noexcept {
    // A stock icon's natural size is its fixed size, else the largest grid
    // (24 units): the zoom and stretch modes then show the variant nearest
    // the drawn size.
    const stxlib::Optional<StockIconImage> icon = stock_icon_image_parts(image.read());
    if (icon.present()) {
        const double side = ((*icon.value())).size.present() ? static_cast<double>((*((*icon.value())).size.value())) : 24.0;
        return {side, side};
    }
    if (window() == nullptr || image.read().value == 0U) {
        return {};
    }
    const stxlib::Optional<ImageResourceView> resource = (*window()).image_resources().find(image.read());
    if (resource.absent()) {
        return {};
    }
    return {static_cast<double>(((*resource.value())).metadata.width),
            static_cast<double>(((*resource.value())).metadata.height)};
}

Rect PictureBox::content_bounds() const noexcept {
    const Rect bounds = local_bounds();
    const double inset = border_style.read() == BorderStyle::none ? 0.0 : 1.0;
    return {inset, inset, std::max(0.0, bounds.width - inset * 2.0),
            std::max(0.0, bounds.height - inset * 2.0)};
}

Rect PictureBox::image_bounds() const noexcept {
    const Rect content = content_bounds();
    const Size source = image_size();
    if (source.width <= 0.0 || source.height <= 0.0 || content.empty()) {
        return {};
    }
    switch (size_mode.read()) {
    case PictureBoxSizeMode::stretch_image:
        return content;
    case PictureBoxSizeMode::center_image:
        return {content.x + (content.width - source.width) * 0.5,
                content.y + (content.height - source.height) * 0.5,
                source.width, source.height};
    case PictureBoxSizeMode::zoom: {
        // The visible-area guarantee's one contain computation (stage VA,
        // section 8): the box's viewport_fit with its answer a contain, so
        // its alignment and scale bounds hold (centred, unbounded below and
        // up to maximum_viewport_scale by default, as Windows Forms' zoom).
        ViewportFit fit = viewport_fit.read();
        fit.answer = OverflowAnswer::contain;
        const ViewportPlacement placed = place_viewport_content(source, content, fit);
        return placed.destination;
    }
    case PictureBoxSizeMode::normal:
    case PictureBoxSizeMode::auto_size:
        return {content.x, content.y, source.width, source.height};
    }
    return {};
}

Size PictureBox::measure(Size available) {
    const Rect requested = requested_bounds();
    if (size_mode.read() == PictureBoxSizeMode::auto_size) {
        const Size source = image_size();
        const double border = border_style.read() == BorderStyle::none ? 0.0 : 2.0;
        if (source.width > 0.0 && source.height > 0.0) {
            return {std::min(available.width, source.width + border),
                    std::min(available.height, source.height + border)};
        }
    }
    return {std::min(available.width, std::max(0.0, requested.width)),
            std::min(available.height, std::max(0.0, requested.height))};
}

void PictureBox::on_paint(Painter& painter, Rect) {
    paint_panel(painter, local_bounds());
    if (!has_valid_image() || image_opacity.read() <= 0.0) {
        return;
    }
    const Rect destination = image_bounds();
    if (destination.empty()) {
        return;
    }
    if (is_stock_icon_image(image.read())) {
        // A stock icon in the theme's glyph colour for the box's role, so
        // dark schemes and high contrast follow.
        const Color colour = product::floor_recipe(*this, visual_role.read(), visual_context()).glyph;
        paint_stock_icon(painter, *this, image.read(), destination, colour, image_opacity.read());
        return;
    }
    painter.draw_image(image.read(), destination, image_opacity.read());
}

bool PictureBox::hit_test_local(Point) const {
    return false;
}

SemanticDescriptor PictureBox::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::image;
    descriptor.name = accessible_name.read();
    descriptor.description = accessible_description.read();
    const Size source = image_size();
    if (source.width > 0.0 && source.height > 0.0) {
        const std::uint32_t source_width_pixels = gui_forms::detail::saturating_cast<std::uint32_t>(source.width);
        const std::uint32_t source_height_pixels = gui_forms::detail::saturating_cast<std::uint32_t>(source.height);
        descriptor.value = std::to_string(source_width_pixels) +
                           " x " +
                           std::to_string(source_height_pixels);
    }
    descriptor.exposed = has_valid_image() || !descriptor.name.empty() ||
                         !descriptor.description.empty();
    return descriptor;
}

namespace {

constexpr stx::Array<PartField<PictureBox::Parts>, 3> picture_box_extra_fields{{
    {.declaration = {.name = "face", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &PictureBox::Parts::face},
    {.declaration = {.name = "edge", .role = PartRole::edge, .composed_from = {}, .states = {}},
     .member = &PictureBox::Parts::edge},
    {.declaration = {.name = "image", .role = PartRole::icon, .composed_from = {}, .states = {}},
     .member = &PictureBox::Parts::image},
}};

constexpr stx::Array<PartDeclaration, scrollable_detail::part_count + 3>
    picture_box_parts = joined_declarations(scrollable_detail::parts,
                                            part_declarations(picture_box_extra_fields));

constexpr ControlAnatomy picture_box_anatomy{
    .control_id = "picture_box",
    .parts = picture_box_parts,
    .states = scrollable_detail::states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

const ControlAnatomy& PictureBox::anatomy() const noexcept {
    return picture_box_anatomy;
}

void PictureBox::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Panel::Parts panel = panel_parts();
    Parts record;
    record.scrollable = panel.scrollable;
    record.face = panel.face;
    record.edge = panel.edge;
    if (has_valid_image() && image_opacity.read() > 0.0) {
        record.image = PartGeometry::from_bounds(image_bounds());
    }
    write_parts(anatomy(), scrollable_detail::part_fields, record.scrollable, geometry);
    write_parts(anatomy(), picture_box_extra_fields, record, geometry);
}

PictureBox::Parts PictureBox::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), scrollable_detail::part_fields, published.parts(),
               record.scrollable);
    read_parts(anatomy(), picture_box_extra_fields, published.parts(), record);
    return record;
}

namespace {

// The events PictureBox adds to those of Panel, in declaration order.
constexpr stx::Array<InteractionDeclaration, 1> picture_box_interactions{{
    {.name = "image_changed", .payload = "ImageId", .mutable_payload = false},
}};

} // namespace

void PictureBox::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Panel::append_interactions(interactions);
    interactions.insert(interactions.end(), picture_box_interactions.begin(), picture_box_interactions.end());
}

// property_codemod begin PictureBox (tools/property_families/picture_box.json; generated, do not edit)

namespace {

constexpr PropertySpec picture_box_image_spec{
    .name = "image",
    .kind = BindingValueKind::image,
    .category = "Appearance",
    .description = "Generational image resource displayed by this control.",
    .default_value = PropertyDefault::image(ImageId{}),
    .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
    .operations = {true, true, true, true},
    .assignable_member = true,
};

constexpr PropertySpec picture_box_size_mode_spec{
    .name = "size_mode",
    .kind = BindingValueKind::enumeration,
    .category = "Appearance",
    .description = "Image placement and scaling policy.",
    .default_value = PropertyDefault::enumerator("picture_box_size_mode", "normal", 0),
    .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
    .enumeration = picture_box_size_mode_enum,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec picture_box_image_opacity_spec{
    .name = "image_opacity",
    .kind = BindingValueKind::number,
    .category = "Appearance",
    .description = "Image opacity from zero through one.",
    .default_value = PropertyDefault::number(1.0),
    .effects = Dirty::paint | Dirty::semantics,
    .range = PropertyRange::between(0.0, 1.0),
    .bindable = false,
    .assignable_member = true,
};

} // namespace

PropertyType PropertyValueTraits<PictureBoxSizeMode>::type() {
    return PropertyType{BindingValueKind::enumeration, false, picture_box_size_mode_enum()};
}

BindingValue PropertyValueTraits<PictureBoxSizeMode>::to_binding(PictureBoxSizeMode value) {
    BindingValue general = enumeration_value_to_binding(value, picture_box_size_mode_enum());
    return general;
}

PictureBoxSizeMode PropertyValueTraits<PictureBoxSizeMode>::from_binding(const BindingValue& value) {
    const PictureBoxSizeMode typed = enumeration_value_from_binding<PictureBoxSizeMode>(value);
    return typed;
}

const std::array<PropertyEntry, PictureBox::picture_box_property_count>& PictureBox::picture_box_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 3U> own{{
        {"image", &describe_property<picture_box_image_spec>,
         &read_cell_entry<PictureBox, decltype(&PictureBox::image), &PictureBox::image>,
         &write_cell_entry<PictureBox, decltype(&PictureBox::image), &PictureBox::image>,
         &reset_member_entry<PictureBox, decltype(&PictureBox::clear_image), &PictureBox::clear_image>, &should_serialize_member_entry<PictureBox, decltype(&PictureBox::should_serialize_image), &PictureBox::should_serialize_image>, nullptr,
         &connect_event_entry<PictureBox, decltype(&PictureBox::image_changed_), &PictureBox::image_changed_>},
        {"size_mode", &describe_property<picture_box_size_mode_spec>,
         &read_cell_entry<PictureBox, decltype(&PictureBox::size_mode), &PictureBox::size_mode>,
         &write_cell_entry<PictureBox, decltype(&PictureBox::size_mode), &PictureBox::size_mode>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"image_opacity", &describe_property<picture_box_image_opacity_spec>,
         &read_cell_entry<PictureBox, decltype(&PictureBox::image_opacity), &PictureBox::image_opacity>,
         &write_cell_entry<PictureBox, decltype(&PictureBox::image_opacity), &PictureBox::image_opacity>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "PictureBox's property table names a property twice");
    static const std::array<PropertyEntry, picture_box_property_count> entries =
        join_property_tables(Panel::panel_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> PictureBox::property_table() const noexcept {
    const std::array<PropertyEntry, picture_box_property_count>& entries = picture_box_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void PictureBox::prepare_write(const decltype(image)&, ImageId&) {
    require_mutable();
}

void PictureBox::written(const decltype(image)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    publish_change(image_changed_, image.read());
}

void PictureBox::prepare_write(const decltype(size_mode)&, PictureBoxSizeMode&) {
    require_mutable();
}

void PictureBox::written(const decltype(size_mode)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    on_size_mode_changed();
}

void PictureBox::on_size_mode_changed() {}

void PictureBox::prepare_write(const decltype(image_opacity)&, double& incoming) {
    require_mutable();
    if (!ic::admits_image_opacity(incoming)) {
        throw std::invalid_argument("PictureBox image opacity must be finite and between zero and one");
    }
}

void PictureBox::written(const decltype(image_opacity)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

// property_codemod end PictureBox

} // namespace gui_forms
