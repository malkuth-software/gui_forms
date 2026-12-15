#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/link_label.hpp"
#include "../../basic/basic_control_rendering.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include <typeinfo>

namespace gui_forms {

LinkLabel::LinkLabel(StableId stable_id, std::string text)
    : ButtonBase(std::move(stable_id), std::move(text)) {
    follow_framework_states(typeid(LinkLabel));
    // Its routine draws the parts its declaration gives (stage C, 2.10).
    paint_declared_parts(typeid(LinkLabel));
}

namespace {

constexpr stx::Array<PartField<LinkLabel::Parts>, 4> link_label_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &LinkLabel::Parts::region},
    {.declaration = {.name = "label", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &LinkLabel::Parts::label},
    {.declaration = {.name = "underline", .role = PartRole::glyph, .composed_from = {}, .states = {}},
     .member = &LinkLabel::Parts::underline},
    {.declaration = {.name = "focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &LinkLabel::Parts::focus},
}};

constexpr stx::Array<StateField<LinkLabel::States>, 9> link_label_state_fields{{
    {.state = AnatomyState::normal, .member = &LinkLabel::States::normal},
    {.state = AnatomyState::hot, .member = &LinkLabel::States::hot},
    {.state = AnatomyState::pressed, .member = &LinkLabel::States::pressed},
    {.state = AnatomyState::enabled, .member = &LinkLabel::States::enabled},
    {.state = AnatomyState::disabled, .member = &LinkLabel::States::disabled},
    {.state = AnatomyState::focused, .member = &LinkLabel::States::focused},
    {.state = AnatomyState::focus_visible, .member = &LinkLabel::States::focus_visible},
    {.state = AnatomyState::open, .member = &LinkLabel::States::open},
    {.state = AnatomyState::closed, .member = &LinkLabel::States::closed},
}};

constexpr stx::Array<PartDeclaration, 4> link_label_parts =
    part_declarations(link_label_part_fields);
constexpr stx::Array<AnatomyState, 9> link_label_states =
    state_declarations(link_label_state_fields);

// "visited" has no counterpart in the design language's state set, so the
// link declares it as its own finite state.
constexpr stx::Array<CustomStateDeclaration, 1> link_label_custom_states{{
    {.name = "visited"},
}};

constexpr CustomStateIndex visited_state{0U};

constexpr ControlAnatomy link_label_anatomy{
    .control_id = "link_label",
    .parts = link_label_parts,
    .states = link_label_states,
    .custom_states = link_label_custom_states,
    .item_systems = {},
};

} // namespace

const ControlAnatomy& LinkLabel::anatomy() const noexcept {
    return link_label_anatomy;
}

double LinkLabel::text_baseline() const noexcept {
    const Rect bounds = local_bounds();
    const double baseline = field_text_baseline(bounds.height, text_font(font.read()));
    return baseline;
}

stxlib::Optional<double> LinkLabel::first_baseline(const double width) {
    if (display_text().empty()) {
        return stxlib::Optional<double>::none();
    }
    const double height = measure_for_layout(width_given_query(width)).height;
    return stxlib::Optional<double>::of(field_text_baseline(height, text_font(font.read())));
}

stxlib::Optional<double> LinkLabel::last_baseline(const double width) {
    const stxlib::Optional<double> single = first_baseline(width);
    return single;
}

// The text's measured advance: the window's text metrics, which the host
// sets to its raster painter's, so the underline ends where the drawn text
// does (sweep defect D5: the width estimate ran past the text). A detached
// label estimates.
double LinkLabel::underline_width() const {
    const Rect bounds = local_bounds();
    const std::string text = display_text();
    const FontSpec resolved = text_font(font.read());
    const ResolvedTextLayout measured = window() != nullptr
        ? (*window()).resolve_text_layout_utf8(text, resolved)
        : estimate_text_layout_utf8(text, resolved);
    const double width = std::min(bounds.width - 4.0, measured.logical_size.width);
    return std::max(0.0, width);
}

void LinkLabel::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Rect bounds = local_bounds();
    const double baseline = text_baseline();
    const double width = underline_width();
    // The label spans one font size above the baseline; the underline is the
    // one-unit stroke two units below it.
    const double size = text_font(font.read()).size;
    const Rect label{2.0, baseline - size, width, size};
    const Rect underline{2.0, baseline + 1.5, width, 1.0};
    Parts record;
    record.region = PartGeometry::from_bounds(bounds);
    record.label = PartGeometry::from_bounds(label);
    record.underline = PartGeometry::from_bounds(underline);
    record.focus = PartGeometry::from_bounds(bounds);
    // Drawn: the label as the line box of the measured text on the
    // baseline (the window's text layout is the painter's measure, as
    // underline_width relies on), every part in the control's states, the
    // ring with focus_visible.
    const std::string display = display_text();
    const FontSpec resolved = text_font(font.read());
    const Size measured = window() != nullptr ? (*window()).resolve_text_layout_utf8(display, resolved).logical_size
                                              : estimate_text_layout_utf8(display, resolved).logical_size;
    const double box_height = std::max(measured.height, resolved.size * 1.2);
    const double box_ascent = std::max(resolved.size, box_height * 0.82);
    record.label.drawn.set(Rect{2.0, baseline - box_ascent, std::max(measured.width, bounds.width - 2.0), box_height});
    const AnatomyStateSet drawn_states = anatomy_states();
    record.label.drawn_states.set(drawn_states);
    record.underline.drawn_states.set(drawn_states);
    AnatomyStateSet ring = drawn_states;
    ring.insert(AnatomyState::focus_visible);
    record.focus.drawn_states.set(ring);
    write_parts(anatomy(), link_label_part_fields, record, geometry);
}

AnatomyStateSet LinkLabel::anatomy_states() const {
    AnatomyStateSet states = button_anatomy_states();
    if (visited.read()) {
        states.insert(visited_state);
    }
    return states;
}

LinkLabel::Parts LinkLabel::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), link_label_part_fields, published.parts(), record);
    return record;
}

LinkLabel::States LinkLabel::states() const {
    States record;
    const AnatomyStateSet active = anatomy_states();
    read_states(link_label_state_fields, active, record);
    record.visited = active.contains(visited_state);
    return record;
}

// The text and underline take the link family's text colour (owner
// decision W-Q5): `visited_link` once visited, else `link`, in the state
// the control's anatomy states select. A compatibility style set on the
// control (set_style) keeps its own link colours outside high contrast, as
// a Button's recipe override does. The underline part is the glyph role's
// underline mark (owner decision, 2026-10-28), drawn in the text's colour.
void LinkLabel::on_paint(Painter& painter, Rect) {
    const LinkLabel::Parts declared = parts();
    const AnatomyStateSet states = anatomy_states();
    const ControlVisualContext context = part_visual_context(*this, states);
    const ControlVisualRole family = visited.read() ? ControlVisualRole::visited_link : ControlVisualRole::link;
    ControlVisualRecipe recipe = product::floor_recipe(*this, family, context);
    if (has_style_override() && !context.high_contrast) {
        const BasicControlStyle& colors = style();
        // A disabled link keeps the theme's disabled text (T4-1).
        if (enabled.read()) {
            recipe.text = visited.read() ? colors.visited_link : colors.link;
        }
    }
    const Color foreground = recipe.text;
    // The label part centres its line box on its bounds, so the bounds are
    // that box, placed on the baseline (the declaration's). The text and the underline are
    // drawn in the link's colour as authored colour (T4-1): a disabled link
    // takes the theme's disabled ink.
    const std::string display = display_text();
    // The font measure sized the control with: resolved at the effective
    // text scale (A-gf-controls-01-F3).
    const FontSpec resolved = text_font(font.read());
    PartPaint label;
    label.role = PartRole::label;
    label.family = family;
    label.states = declared.label.drawn_state_set();
    label.text = lend_paint_text(display);
    label.font = resolved;
    label.bounds = declared.label.drawn_bounds();
    label.authored_foreground.set(foreground);
    label.key.set(PartKey{"label", {}, {}});
    paint_part(painter, *this, label);
    PartPaint underline;
    underline.role = PartRole::glyph;
    underline.family = family;
    underline.mark = PartMark::underline;
    underline.states = declared.underline.drawn_state_set();
    underline.bounds = declared.underline.bounds;
    underline.authored_foreground.set(foreground);
    underline.key.set(PartKey{"underline", {}, {}});
    paint_part(painter, *this, underline);
    if (focus_cue_visible()) {
        PartPaint ring;
        ring.role = PartRole::focus;
        ring.family = family;
        ring.states = declared.focus.drawn_state_set();
        ring.bounds = declared.focus.bounds;
        ring.key.set(PartKey{"focus", {}, {}});
        paint_part(painter, *this, ring);
    }
}

void LinkLabel::on_activate() {
    visited = true;
    if (is_alive()) {
        ButtonBase::on_activate();
    }
}

SemanticDescriptor LinkLabel::semantic_descriptor() const {
    SemanticDescriptor descriptor = ButtonBase::semantic_descriptor();
    descriptor.role = SemanticRole::link;
    descriptor.value = visited.read() ? "visited" : "unvisited";
    return descriptor;
}

// property_codemod begin LinkLabel (tools/property_families/link_label.json; generated, do not edit)

void LinkLabel::prepare_write(const decltype(visited)&, bool&) {
    require_mutable();
}

void LinkLabel::written(const decltype(visited)&) {
    // A state-only change (stage C, 2.6): the routines read it in step with
    // the published states.
    invalidate(Dirty::semantics);
    invalidate_states();
}

// property_codemod end LinkLabel

} // namespace gui_forms
