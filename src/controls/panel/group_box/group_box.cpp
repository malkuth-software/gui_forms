#include "../../../core/binding/property_table/local_entries.hpp"
#include "../../../core/collections/array.hpp"
#include "gui_forms/controls/group_box.hpp"
#include "../../basic/basic_control_rendering.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/window.hpp"
#include "group_box_anatomy.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <array>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <stdexcept>
#include <utility>
#include <vector>

namespace gui_forms {

GroupBox::GroupBox(StableId stable_id, std::string initial_text) : Panel(std::move(stable_id)) {
    border_style = BorderStyle::none;
    text = std::move(initial_text);
    paint_declared_parts(typeid(GroupBox));
}

void GroupBox::on_paint(Painter& painter, Rect) {
    const GroupBox::Parts declared = parts();
    const Rect bounds = local_bounds();
    const FontSpec caption_font = text_font(font.read());
    const std::string caption = caption_text();
    const double caption_height = std::max(16.0, caption_font.size + 4.0);
    const double rule_y = std::max(10.5, caption_height * 0.66);
    // The frame is keylines broken by the caption, and the caption a part,
    // drawn by the theme's engine; a background override supplies a ground
    // under them (T4-1), and without one the parent shows through. The
    // ground fills the frame only: above the rule the parent's ground
    // shows, as in Windows Forms (sweep defect D4).
    if (has_background_override() || has_style_override()) {
        PartPaint ground;
        ground.family = ControlVisualRole::panel;
        ground.role = PartRole::fill;
        ground.bounds = {0.0, rule_y, bounds.width, std::max(0.0, bounds.height - rule_y)};
        ground.corner_radius.set(0.0);
        ground.authored_background.set(background());
        // No anatomy part: keyed outside the anatomy.
        ground.key.set(PartKey{"ground", {}, {}});
        paint_part(painter, *this, ground);
    } else if (face_selected_by_rule()) {
        // A theme rule that selects the face (G3) draws it over the frame,
        // where the override's ground would be.
        PartPaint face;
        face.family = ControlVisualRole::panel;
        face.role = PartRole::face;
        face.key.set(PartKey{"face", {}, {}});
        face.bounds = declared.face.drawn_bounds();
        paint_part(painter, *this, face);
    }
    const Rect gap = caption_bounds();
    const double gap_right = gap.x + gap.width;
    // A panel whose edges differ (a sunken edge, dark over light) frames
    // the group etched: each rule in the dark top edge's colour with a line
    // of the light bottom edge's colour one pixel below or right of it, as
    // a Windows group box. Not in high contrast, where the rule is one line.
    const AnatomyStateSet states = anatomy_states();
    const ControlVisualContext context = part_visual_context(*this, states);
    const ControlVisualRecipe& panel = product::floor_recipe(*this, ControlVisualRole::panel, context);
    const MaterialBorderEdges& edges = panel.material.border_edges;
    const bool etched = edges.top.present() && edges.bottom.present() && !context.high_contrast;
    const double inset = etched ? 2.0 : 1.0;
    const double top = rule_y - 0.5;
    const double right = std::max(0.0, bounds.width - inset);
    const double bottom = std::max(top, bounds.height - inset);
    const double height = std::max(0.0, bottom + 1.0 - top);
    const stx::Array<Rect, 5> sides{{
        {0.0, top, std::max(0.0, gap.x), 1.0},
        {gap_right, top, std::max(0.0, right + 1.0 - gap_right), 1.0},
        {0.0, bottom, right + 1.0, 1.0},
        {0.0, top, 1.0, height},
        {right, top, 1.0, height},
    }};
    PartPaint rule;
    rule.family = ControlVisualRole::panel;
    rule.role = PartRole::keyline;
    if (etched) {
        rule.authored_foreground.set((*edges.top.value()).color);
    }
    // The rules are the edge part's pieces, keyed by their index (the
    // checked comparison compares no indexed key; the edge is published as
    // the whole frame).
    std::size_t next_sides_position = 0;
    for (const Rect& sides_item : sides.view()) {
        const std::size_t side = next_sides_position;
        ++next_sides_position;
        rule.bounds = sides_item;
        rule.key.set(PartKey{"edge", {}, stxlib::Optional<std::size_t>::of(side)});
        paint_part(painter, *this, rule);
    }
    if (etched) {
        // The light lines: each rule moved one pixel down (a horizontal
        // rule) or right (a vertical one).
        rule.authored_foreground.set((*edges.bottom.value()).color);
        const stx::Array<Rect, 5> lights{{
            {1.0, top + 1.0, std::max(0.0, gap.x - 1.0), 1.0},
            {gap_right, top + 1.0, std::max(0.0, right - gap_right), 1.0},
            {0.0, bottom + 1.0, right + 2.0, 1.0},
            {1.0, top + 1.0, 1.0, std::max(0.0, height - 2.0)},
            {right + 1.0, top, 1.0, height + 1.0},
        }};
        std::size_t next_lights_position = 0;
        for (const Rect& lights_item : lights.view()) {
            const std::size_t side = next_lights_position;
            ++next_lights_position;
            rule.bounds = lights_item;
            rule.key.set(PartKey{"edge", {}, stxlib::Optional<std::size_t>::of(sides.size() + side)});
            paint_part(painter, *this, rule);
        }
    }
    PartPaint label;
    label.family = ControlVisualRole::panel;
    label.role = PartRole::caption;
    // The `caption` part, so a theme's `::part(caption) { color }` colours it.
    label.key.set(PartKey{"caption", {}, {}});
    label.states = declared.caption.drawn_state_set();
    label.text = lend_paint_text(caption);
    label.font = caption_font;
    // Four units into the caption's gap, on the caption's baseline: the line
    // box the declaration gives.
    if (caption.empty()) {
        return;
    }
    label.bounds = declared.caption.drawn_bounds();
    label.alignment = PartTextAlignment::start;
    label.orientation = TextOrientation::horizontal;
    paint_part(painter, *this, label);
}

bool GroupBox::mnemonic_matches(char32_t character) const noexcept {
    return use_mnemonic.read() && is_mnemonic(character, text.read());
}

bool GroupBox::process_mnemonic_self(char32_t character) {
    if (!mnemonic_matches(character)) {
        return false;
    }
    static_cast<void>(focus_next_after_self());
    return true;
}

SemanticDescriptor GroupBox::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::group;
    descriptor.name = accessible_name.read().empty()
        ? (use_mnemonic.read() ? parse_mnemonic_text(text.read()).display_text : text.read())
        : accessible_name.read();
    descriptor.description = accessible_description.read();
    if (use_mnemonic.read()) {
        descriptor.access_key = mnemonic_access_key(text.read());
    }
    descriptor.exposed = true;
    return descriptor;
}

namespace {

constexpr ControlAnatomy group_box_anatomy{
    .control_id = "group_box",
    .parts = group_box_detail::parts,
    .states = scrollable_detail::states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

namespace {

// The caption's top in the box, as caption_bounds places it.
constexpr double caption_top = 1.0;

// The caption band's height for `caption_font`, as caption_bounds and the
// frame use it.
double caption_band(const FontSpec& caption_font) noexcept {
    return std::max(16.0, caption_font.size + 4.0);
}

// One axis of a query with `inset` taken off a definite or at-most extent;
// the content kinds pass through.
AvailableExtent deflated(const AvailableExtent extent, const double inset) noexcept {
    if (extent.kind != AvailableExtentKind::definite && extent.kind != AvailableExtentKind::at_most) {
        return extent;
    }
    const AvailableExtent smaller{extent.kind, LogicalLength{std::max(0.0, extent.extent.value() - inset)}};
    return smaller;
}

} // namespace

// A ScaledGroupBox places in its design space and keeps its own rules.
Insets GroupBox::dock_insets() const noexcept {
    if (scales_design_space()) {
        return Insets{};
    }
    // The caption sits one pixel down (caption_bounds), so the band ends
    // below it.
    const Insets band{0.0, caption_top + caption_band(text_font(font.read())), 0.0, 0.0};
    return band;
}

Control* GroupBox::fill_child() const noexcept {
    if (scales_design_space()) {
        return nullptr;
    }
    const ChildView shown = children();
    for (const Control::Ptr& child : shown) {
        if (child && (*child).visible.read() && (*child).dock.read() == DockStyle::fill) {
            return child.get();
        }
    }
    return nullptr;
}

// recursion-bound: maximum_control_tree_depth; stack 160 bytes per level
Size GroupBox::measure_through_fill(Control& content, const LayoutConstraint& constraint) {
    const Insets own = padding.read();
    const Insets band = dock_insets();
    const Insets margin = content.margin.read();
    const double horizontal = own.left + own.right + band.left + band.right + margin.left + margin.right;
    const double vertical = own.top + own.bottom + band.top + band.bottom + margin.top + margin.bottom;
    const LayoutConstraint inner{deflated(constraint.width, horizontal), deflated(constraint.height, vertical)};
    const Size measured = content.measure_for_layout(inner);
    Size result{measured.width + horizontal, measured.height + vertical};
    // The caption stays readable: the box is at least as wide as its caption.
    result.width = std::max(result.width, estimated_text_width(caption_text(), text_font(font.read())) + 30.0);
    const Rect requested = requested_bounds();
    if (!auto_size.read() && requested.width > 0.0) {
        result.width = requested.width;
    }
    if (!auto_size.read() && requested.height > 0.0) {
        result.height = requested.height;
    }
    result.width = std::max(result.width, minimum_size.read().width);
    result.height = std::max(result.height, minimum_size.read().height);
    if (maximum_size.read().width > 0.0) {
        result.width = std::min(result.width, maximum_size.read().width);
    }
    if (maximum_size.read().height > 0.0) {
        result.height = std::min(result.height, maximum_size.read().height);
    }
    return result;
}

// recursion-bound: maximum_control_tree_depth; stack 96 bytes per level
Size GroupBox::measure(const Size available) {
    Control* const content = fill_child();
    if (content == nullptr) {
        const Size base = Panel::measure(available);
        return base;
    }
    const Size finite{std::isfinite(available.width) ? std::clamp(available.width, 0.0, practical_unbounded_extent)
                                                     : practical_unbounded_extent,
                      std::isfinite(available.height) ? std::clamp(available.height, 0.0, practical_unbounded_extent)
                                                      : practical_unbounded_extent};
    const LayoutConstraint constraint{layout_constraint_at_most(finite)};
    const Size through = measure_through_fill(*content, constraint);
    return through;
}

// recursion-bound: maximum_control_tree_depth; stack 96 bytes per level
Size GroupBox::measure_intrinsic(const LayoutConstraint& constraint) {
    Control* const content = fill_child();
    if (content == nullptr) {
        const Size base = Panel::measure_intrinsic(constraint);
        return base;
    }
    Size measured = measure_through_fill(*content, constraint);
    if (constraint.width.kind == AvailableExtentKind::definite) {
        measured.width = constraint.width.extent.value();
    }
    if (constraint.height.kind == AvailableExtentKind::definite) {
        measured.height = constraint.height.extent.value();
    }
    return measured;
}

std::string GroupBox::caption_text() const {
    return use_mnemonic.read() ? parse_mnemonic_text(text.read()).display_text : text.read();
}

Rect GroupBox::caption_bounds() const {
    const Rect bounds = local_bounds();
    const FontSpec caption_font = text_font(font.read());
    const double caption_height = caption_band(caption_font);
    const double caption_width = std::min(
        std::max(0.0, bounds.width - 18.0),
        estimated_text_width(caption_text(), caption_font) + 12.0);
    const Rect caption{9.0, caption_top, caption_width, caption_height};
    // At the right under RightToLeft (Windows Forms): the frame's rules
    // break around wherever the caption is.
    if (effective_layout_direction() == LayoutDirection::right_to_left) {
        const Rect mirrored = horizontally_mirrored(caption, bounds);
        return mirrored;
    }
    return caption;
}

const ControlAnatomy& GroupBox::anatomy() const noexcept {
    return group_box_anatomy;
}

void GroupBox::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Rect bounds = local_bounds();
    const FontSpec caption_font = text_font(font.read());
    const double caption_height = caption_band(caption_font);
    const double rule_y = std::max(10.5, caption_height * 0.66);
    // The one-unit frame stroked half a unit inside the rule line.
    const Rect frame{0.0, rule_y - 0.5, bounds.width,
                     std::max(0.0, bounds.height - rule_y + 0.5)};
    Parts record;
    record.scrollable = scrollable_parts();
    record.face = PartGeometry::from_bounds(bounds);
    record.edge = PartGeometry::from_bounds(frame);
    record.caption = PartGeometry::from_bounds(caption_bounds());
    // Where and in which states on_paint draws them: a face a theme rule
    // selects below the rule line; the caption's line box four units into
    // its gap on the caption's baseline, in the control's states.
    record.face.drawn.set(Rect{0.0, rule_y, bounds.width, std::max(0.0, bounds.height - rule_y)});
    const Rect gap = caption_bounds();
    const std::string caption = caption_text();
    const Point caption_origin{gap.x + 4.0, std::max(caption_font.size, rule_y + caption_font.size * 0.36)};
    const double caption_width = std::max(0.0, gap.width - 4.0);
    const Size measured = resolve_text_layout_utf8(caption, caption_font).logical_size;
    const double line_height = std::max(measured.height, caption_font.size * 1.2);
    const double ascent = std::max(caption_font.size, line_height * 0.82);
    record.caption.drawn.set(Rect{caption_origin.x, caption_origin.y - ascent, std::max(caption_width, measured.width),
                                  line_height});
    record.caption.drawn_states.set(anatomy_states());
    write_parts(anatomy(), scrollable_detail::part_fields, record.scrollable, geometry);
    write_parts(anatomy(), group_box_detail::extra_fields, record, geometry);
}

GroupBox::Parts GroupBox::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), scrollable_detail::part_fields, published.parts(),
               record.scrollable);
    read_parts(anatomy(), group_box_detail::extra_fields, published.parts(), record);
    return record;
}

namespace {

// The events GroupBox adds to those of ScrollableControl, in declaration
// order.
constexpr stx::Array<InteractionDeclaration, 1> group_box_interactions{{
    {.name = "text_changed", .payload = "std::string", .mutable_payload = false},
}};

} // namespace

void GroupBox::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Panel::append_interactions(interactions);
    interactions.insert(interactions.end(), group_box_interactions.begin(), group_box_interactions.end());
}

// property_codemod begin GroupBox (tools/property_families/group_box.json; generated, do not edit)

namespace {

constexpr PropertySpec group_box_text_spec{
    .name = "text",
    .kind = BindingValueKind::text,
    .category = "Appearance",
    .description = "Caption shown in the group's frame.",
    .default_value = PropertyDefault::text(""),
    .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
    .operations = {true, true, false, true},
    .assignable_member = true,
};

// group_box_font's default, which has no literal form.
BindingValue group_box_font_default() {
    BindingValue value = BindingValue{FontSpec{FontRole::control, 12.0, 600, false, 0.24}};
    return value;
}

constexpr PropertySpec group_box_font_spec{
    .name = "font",
    .kind = BindingValueKind::font,
    .category = "Appearance",
    .description = "Font used for the caption.",
    .default_value = PropertyDefault::made(&group_box_font_default),
    .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

} // namespace

const std::array<PropertyEntry, GroupBox::group_box_property_count>& GroupBox::group_box_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 2U> own{{
        {"text", &describe_property<group_box_text_spec>,
         &read_cell_entry<GroupBox, decltype(&GroupBox::text), &GroupBox::text>,
         &write_cell_entry<GroupBox, decltype(&GroupBox::text), &GroupBox::text>,
         nullptr, nullptr, nullptr,
         &connect_event_entry<GroupBox, decltype(&GroupBox::text_changed_), &GroupBox::text_changed_>},
        {"font", &describe_property<group_box_font_spec>,
         &read_cell_entry<GroupBox, decltype(&GroupBox::font), &GroupBox::font>,
         &write_cell_entry<GroupBox, decltype(&GroupBox::font), &GroupBox::font>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "GroupBox's property table names a property twice");
    static const std::array<PropertyEntry, group_box_property_count> entries =
        join_property_tables(Panel::panel_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> GroupBox::property_table() const noexcept {
    const std::array<PropertyEntry, group_box_property_count>& entries = group_box_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void GroupBox::prepare_write(const decltype(text)&, std::string&) {
    require_mutable();
}

void GroupBox::written(const decltype(text)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    on_text_changed();
}

void GroupBox::on_text_changed() {
    publish_change(text_changed_, text.read());
}

void GroupBox::prepare_write(const decltype(font)&, FontSpec& incoming) {
    require_mutable();
    if (!valid_font_spec(incoming)) {
        throw std::invalid_argument("GroupBox font specification is invalid");
    }
    set_font_from_code(true);
}

void GroupBox::written(const decltype(font)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    on_font_changed();
}

void GroupBox::on_font_changed() {}

void GroupBox::prepare_write(const decltype(use_mnemonic)&, bool&) {
    require_mutable();
}

void GroupBox::written(const decltype(use_mnemonic)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

// property_codemod end GroupBox

} // namespace gui_forms
