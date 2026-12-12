#include "../../core/binding/property_table/local_entries.hpp"
#include "../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/empty_state.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/text/types/text_types.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <typeinfo>

namespace gui_forms {
namespace {

// The column's metrics, in logical units: the picture's side, the gap after
// the picture and after the text, and the space between the title's line
// and the description's.
constexpr double image_side = 48.0;
constexpr double gap = 12.0;
constexpr double line_gap = 4.0;

constexpr stx::Array<PartField<EmptyState::Parts>, 5> empty_state_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &EmptyState::Parts::region},
    {.declaration = {.name = "icon", .role = PartRole::icon, .composed_from = {}, .states = {}},
     .member = &EmptyState::Parts::icon},
    {.declaration = {.name = "caption", .role = PartRole::caption, .composed_from = {}, .states = {}},
     .member = &EmptyState::Parts::caption},
    {.declaration = {.name = "label", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &EmptyState::Parts::label},
    {.declaration = {.name = "content", .role = PartRole::content, .composed_from = {}, .states = {}},
     .member = &EmptyState::Parts::content},
}};

constexpr stx::Array<PartDeclaration, 5> empty_state_parts = part_declarations(empty_state_part_fields);

constexpr stx::Array<AnatomyState, 3> empty_state_states{
    AnatomyState::normal, AnatomyState::enabled, AnatomyState::disabled,
};

constexpr ControlAnatomy empty_state_anatomy{
    .control_id = "empty_state",
    .parts = empty_state_parts,
    .states = empty_state_states,
    .custom_states = {},
    .item_systems = {},
};

// A rectangle of `size` centred across a column `width` wide, at `top`.
Rect centred(double width, double top, Size size) noexcept {
    const double shown = std::min(size.width, width);
    const Rect placed{std::floor((width - shown) * 0.5), top, shown, size.height};
    return placed;
}

} // namespace

EmptyState::EmptyState(StableId stable_id) : Control(std::move(stable_id)) {
    follow_framework_states(typeid(EmptyState));
    paint_declared_parts(typeid(EmptyState));
}

Control::Ptr EmptyState::set_action(Control::Ptr control) {
    require_mutable();
    if (control && control == action_) {
        return {};
    }
    if (control && (*control).parent()) {
        throw std::logic_error("EmptyState action control already has a parent");
    }
    Control::Ptr previous = action_;
    if (control) {
        add_child(control);
    }
    // A refused removal takes the new action out again, so it is never a
    // child that action_ does not name (Card::replace_section's rule).
    if (action_) {
        try {
            previous = remove_child((*action_).runtime_id());
        } catch (...) {
            if (control) {
                static_cast<void>(remove_child((*control).runtime_id()));
            }
            throw;
        }
    }
    action_ = std::move(control);
    action_size_ = Size{};
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
    return previous;
}

FontSpec EmptyState::title_font() const noexcept {
    const FontSpec font = text_font(product::typography(*this).heading);
    return font;
}

FontSpec EmptyState::description_font() const noexcept {
    const FontSpec font = text_font(product::typography(*this).control);
    return font;
}

// The column's pieces stacked in order, each present only when it has
// something to show, with a gap after the picture and before the action;
// the whole column is centred in `size` on both axes.
EmptyState::Placement EmptyState::placement(Size size) const {
    Placement placed;
    const bool pictured = image.read().value != 0U;
    const std::string& heading = title.read();
    const std::string& body = description.read();
    Size heading_size{};
    if (!heading.empty()) {
        heading_size = measure_text_extent_utf8(heading, title_font()).logical_size;
    }
    Size body_size{};
    if (!body.empty()) {
        body_size = measure_text_extent_utf8(body, description_font()).logical_size;
    }
    heading_size = Size{std::ceil(heading_size.width), std::ceil(heading_size.height)};
    body_size = Size{std::ceil(body_size.width), std::ceil(body_size.height)};
    const bool texted = !heading.empty() || !body.empty();
    const bool acting = action_ && action_size_.width > 0.0 && action_size_.height > 0.0;

    double height{};
    if (pictured) {
        height += image_side;
    }
    if (pictured && (texted || acting)) {
        height += gap;
    }
    height += heading_size.height + body_size.height;
    if (!heading.empty() && !body.empty()) {
        height += line_gap;
    }
    if (texted && acting) {
        height += gap;
    }
    if (acting) {
        height += action_size_.height;
    }
    double width = std::max(heading_size.width, body_size.width);
    if (pictured) {
        width = std::max(width, image_side);
    }
    if (acting) {
        width = std::max(width, action_size_.width);
    }
    placed.natural = Size{width, height};

    double top = std::floor(std::max(0.0, (size.height - height) * 0.5));
    if (pictured) {
        placed.icon = centred(size.width, top, Size{image_side, image_side});
        top += image_side;
        if (texted || acting) {
            top += gap;
        }
    }
    if (!heading.empty()) {
        placed.caption = Rect{0.0, top, size.width, heading_size.height};
        top += heading_size.height;
        if (!body.empty()) {
            top += line_gap;
        }
    }
    if (!body.empty()) {
        placed.label = Rect{0.0, top, size.width, body_size.height};
        top += body_size.height;
    }
    if (acting) {
        if (texted) {
            top += gap;
        }
        placed.content = centred(size.width, top, action_size_);
    }
    return placed;
}

// The column's natural size, within the space offered; a requested size
// wins on either axis. An unbounded axis takes the natural size.
Size EmptyState::measure(Size available) {
    const Rect requested = requested_bounds();
    action_size_ = Size{};
    const Control::Ptr retained = action_;
    if (retained && is_current_layout_child(retained)) {
        Size desired{};
        if (!detail::call_out_for(detail::CallOutCaller::of(*this), desired, &Control::measure, *retained, available) || !is_alive()) {
            return Size{};
        }
        if (action_ != retained || !is_current_layout_child(retained)) {
            invalidate(Dirty::measure | Dirty::arrange);
        } else {
            action_size_ = desired;
        }
    }
    const Placement placed = placement(Size{});
    double width = placed.natural.width;
    double height = placed.natural.height;
    if (requested.width > 0.0) {
        width = requested.width;
    }
    if (requested.height > 0.0) {
        height = requested.height;
    }
    const Size measured{std::min(available.width, width), std::min(available.height, height)};
    return measured;
}

// The action is measured again against the arranged size, since a parent
// that places the control by its requested bounds never measures it.
void EmptyState::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    const Control::Ptr retained = action_;
    if (!retained || !is_current_layout_child(retained)) {
        return;
    }
    const Rect client = client_rectangle();
    Size desired{};
    if (!detail::call_out_for(detail::CallOutCaller::of(*this), desired, &Control::measure, *retained, Size{client.width, client.height}) ||
        !is_alive()) {
        return;
    }
    if (action_ != retained || !is_current_layout_child(retained)) {
        invalidate(Dirty::measure | Dirty::arrange);
        return;
    }
    action_size_ = desired;
    const Placement placed = placement(Size{client.width, client.height});
    set_child_layout(retained, placed.content);
}

void EmptyState::on_paint(Painter& painter, Rect) {
    const EmptyState::Parts declared = parts();
    const ImageId picture = image.read();
    if (picture.value != 0U) {
        PartPaint icon{.role = PartRole::icon,
                       .bounds = declared.icon.bounds,
                       .states = declared.icon.drawn_state_set(),
                       .family = ControlVisualRole::panel};
        icon.image = picture;
        icon.key.set(PartKey{"icon", {}, {}});
        paint_part(painter, *this, icon);
    }
    const std::string& heading = title.read();
    if (!heading.empty()) {
        PartPaint caption{.role = PartRole::caption,
                          .bounds = declared.caption.bounds,
                          .states = declared.caption.drawn_state_set(),
                          .family = ControlVisualRole::panel};
        caption.text = lend_paint_text(heading);
        caption.font = title_font();
        caption.alignment = PartTextAlignment::center;
        caption.key.set(PartKey{"caption", {}, {}});
        paint_part(painter, *this, caption);
    }
    const std::string& body = description.read();
    if (!body.empty()) {
        PartPaint label{.role = PartRole::label,
                        .bounds = declared.label.bounds,
                        .states = declared.label.drawn_state_set(),
                        .family = ControlVisualRole::panel};
        label.text = lend_paint_text(body);
        label.font = description_font();
        label.alignment = PartTextAlignment::center;
        label.tone = PartTextTone::secondary;
        label.key.set(PartKey{"label", {}, {}});
        paint_part(painter, *this, label);
    }
}

// The control itself takes no pointer input; its action does.
bool EmptyState::hit_test_local(Point) const {
    return false;
}

SemanticDescriptor EmptyState::semantic_descriptor() const {
    SemanticDescriptor semantics;
    semantics.role = SemanticRole::group;
    semantics.name = accessible_name.read().empty() ? title.read() : accessible_name.read();
    semantics.description = accessible_description.read().empty() ? description.read() : accessible_description.read();
    semantics.exposed = true;
    return semantics;
}

const ControlAnatomy& EmptyState::anatomy() const noexcept {
    return empty_state_anatomy;
}

void EmptyState::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Rect client = client_rectangle();
    const Placement placed = placement(Size{client.width, client.height});
    Parts record;
    record.region = PartGeometry::from_bounds(client);
    record.icon = PartGeometry::from_bounds(placed.icon);
    record.caption = PartGeometry::from_bounds(placed.caption);
    record.label = PartGeometry::from_bounds(placed.label);
    record.content = PartGeometry::from_bounds(placed.content);
    const AnatomyStateSet drawn_states = anatomy_states();
    record.icon.drawn_states.set(drawn_states);
    record.caption.drawn_states.set(drawn_states);
    record.label.drawn_states.set(drawn_states);
    write_parts(anatomy(), empty_state_part_fields, record, geometry);
}

EmptyState::Parts EmptyState::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), empty_state_part_fields, published.parts(), record);
    return record;
}

// property_codemod begin EmptyState (tools/property_families/empty_state.json; generated, do not edit)

namespace {

constexpr PropertySpec empty_state_image_spec{
    .name = "image",
    .kind = BindingValueKind::image,
    .category = "Appearance",
    .description = "The picture above the title.",
    .default_value = PropertyDefault::image(ImageId{}),
    .effects = Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::semantics,
    .assignable_member = true,
};

constexpr PropertySpec empty_state_title_spec{
    .name = "title",
    .kind = BindingValueKind::text,
    .category = "Appearance",
    .description = "The heading that says what is empty.",
    .default_value = PropertyDefault::text(""),
    .effects = Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::semantics,
    .assignable_member = true,
};

constexpr PropertySpec empty_state_description_spec{
    .name = "description",
    .kind = BindingValueKind::text,
    .category = "Appearance",
    .description = "The line that says why it is empty or what to do next.",
    .default_value = PropertyDefault::text(""),
    .effects = Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::semantics,
    .assignable_member = true,
};

} // namespace

const std::array<PropertyEntry, EmptyState::empty_state_property_count>& EmptyState::empty_state_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 3U> own{{
        {"image", &describe_property<empty_state_image_spec>,
         &read_cell_entry<EmptyState, decltype(&EmptyState::image), &EmptyState::image>,
         &write_cell_entry<EmptyState, decltype(&EmptyState::image), &EmptyState::image>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"title", &describe_property<empty_state_title_spec>,
         &read_cell_entry<EmptyState, decltype(&EmptyState::title), &EmptyState::title>,
         &write_cell_entry<EmptyState, decltype(&EmptyState::title), &EmptyState::title>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"description", &describe_property<empty_state_description_spec>,
         &read_cell_entry<EmptyState, decltype(&EmptyState::description), &EmptyState::description>,
         &write_cell_entry<EmptyState, decltype(&EmptyState::description), &EmptyState::description>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "EmptyState's property table names a property twice");
    static const std::array<PropertyEntry, empty_state_property_count> entries =
        join_property_tables(Control::control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> EmptyState::property_table() const noexcept {
    const std::array<PropertyEntry, empty_state_property_count>& entries = empty_state_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void EmptyState::prepare_write(const decltype(image)&, ImageId&) {
    require_mutable();
}

void EmptyState::written(const decltype(image)&) {
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::semantics);
}

void EmptyState::prepare_write(const decltype(title)&, std::string& incoming) {
    require_mutable();
    if (!validate_utf8(incoming).valid()) {
        throw std::invalid_argument("EmptyState title must be valid UTF-8");
    }
}

void EmptyState::written(const decltype(title)&) {
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::semantics);
}

void EmptyState::prepare_write(const decltype(description)&, std::string& incoming) {
    require_mutable();
    if (!validate_utf8(incoming).valid()) {
        throw std::invalid_argument("EmptyState description must be valid UTF-8");
    }
}

void EmptyState::written(const decltype(description)&) {
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::semantics);
}

// property_codemod end EmptyState

} // namespace gui_forms
