// FlexPanel (stage L, phase L3): the core flex solver over child
// controls. One layout gathers the visible children once into a reused
// list, resolves each child's record and measurements into solver inputs,
// runs the solver's two calls with the cross measurement between them, and
// publishes the slots. Measurements go through measure_for_layout, so a
// child whose constraint is unchanged answers from its cache.

#include "../../../../core/binding/property_table/local_entries.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/controls/flex_panel.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/binding/property_spec/property_spec.hpp"

#include "../../scrollable_anatomy.hpp"
#include "../layout_style_property.hpp"
#include "../form_style_check.hpp"
#include "../out_of_flow.hpp"
#include "flex_gutters.hpp"
#include "gui_forms/layout/geometry/geometry_access.hpp"
#include "gui_forms/types/painter/painter.hpp"

#include "gui_forms/binding/property_table/property_table.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace gui_forms {

namespace {

constexpr double unbounded = std::numeric_limits<double>::infinity();

bool horizontal_main(FlexDirection direction) noexcept {
    return direction == FlexDirection::row || direction == FlexDirection::row_reverse;
}

// The physical margin at the main axis's start (CSS Flexbox's main-start)
// and its end: a row's start is the inline start, mirrored right to left,
// and a reversed axis swaps the two.
FlexMargin& main_start_margin(BoxSides<FlexMargin>& margin, FlexDirection direction, bool right_to_left) noexcept {
    switch (direction) {
    case FlexDirection::row:
        return right_to_left ? margin.right : margin.left;
    case FlexDirection::row_reverse:
        return right_to_left ? margin.left : margin.right;
    case FlexDirection::column:
        return margin.top;
    case FlexDirection::column_reverse:
        return margin.bottom;
    }
    return margin.left;
}

FlexMargin& main_end_margin(BoxSides<FlexMargin>& margin, FlexDirection direction, bool right_to_left) noexcept {
    switch (direction) {
    case FlexDirection::row:
        return right_to_left ? margin.left : margin.right;
    case FlexDirection::row_reverse:
        return right_to_left ? margin.right : margin.left;
    case FlexDirection::column:
        return margin.bottom;
    case FlexDirection::column_reverse:
        return margin.top;
    }
    return margin.right;
}

// Whether a run along `axis` lies on the main axis of `direction`.
bool run_on_main_axis(RunAxis axis, FlexDirection direction) noexcept {
    return (axis == RunAxis::row) == horizontal_main(direction);
}

// A definite extent for a measure query, within what a constraint admits.
AvailableExtent query_extent(double extent) noexcept {
    const double bounded = std::clamp(extent, 0.0, practical_unbounded_extent);
    return definite_extent(LogicalLength{bounded});
}

// A length against `basis` (its percentage counts only when the basis is
// definite) and the element's font basis.
double resolve_length_percentage(const LengthPercentage& value, const FlexAvailableExtent& basis,
                                 const FontRelativeBasis& font) noexcept {
    const double extent = basis.definite ? basis.extent : 0.0;
    return resolve_length(value, extent, font);
}

// Whether a size property is definite against `basis`: a length, or a
// percentage of a definite extent (CSS treats a percentage of an
// indefinite one as `auto`).
bool definite_size(const SizeValue& value, const FlexAvailableExtent& basis) noexcept {
    if (value.kind != SizeKind::length_percentage) {
        return false;
    }
    return !depends_on_percent(value.value) || basis.definite;
}

double definite_size_value(const SizeValue& value, const FlexAvailableExtent& basis,
                           const FontRelativeBasis& font) noexcept {
    return std::max(0.0, resolve_length_percentage(value.value, basis, font));
}

// A min-width or min-height other than `auto`: a definite length, a
// content keyword, or zero.
double resolve_minimum(const SizeValue& value, const FlexAvailableExtent& basis, double min_content,
                       double max_content, const FontRelativeBasis& font) noexcept {
    switch (value.kind) {
    case SizeKind::length_percentage:
        return definite_size(value, basis) ? definite_size_value(value, basis, font) : 0.0;
    case SizeKind::min_content:
        return min_content;
    case SizeKind::max_content:
        return max_content;
    case SizeKind::fit_content:
    case SizeKind::automatic:
    case SizeKind::none:
    case SizeKind::content:
        return 0.0;
    }
    return 0.0;
}

double resolve_maximum(const SizeValue& value, const FlexAvailableExtent& basis, double min_content,
                       double max_content, const FontRelativeBasis& font) noexcept {
    switch (value.kind) {
    case SizeKind::length_percentage:
        return definite_size(value, basis) ? definite_size_value(value, basis, font) : unbounded;
    case SizeKind::min_content:
        return min_content;
    case SizeKind::max_content:
        return max_content;
    case SizeKind::fit_content:
    case SizeKind::automatic:
    case SizeKind::none:
    case SizeKind::content:
        return unbounded;
    }
    return unbounded;
}

// A control's own maximum: zero means none.
double maximum_or_unbounded(double maximum) noexcept {
    return maximum > 0.0 ? maximum : unbounded;
}

bool admitted_content_alignment(LayoutAlignment alignment) noexcept {
    return alignment != LayoutAlignment::automatic && alignment != LayoutAlignment::baseline;
}

bool admitted_items_alignment(LayoutAlignment alignment) noexcept {
    switch (alignment) {
    case LayoutAlignment::normal:
    case LayoutAlignment::stretch:
    case LayoutAlignment::start:
    case LayoutAlignment::end:
    case LayoutAlignment::flex_start:
    case LayoutAlignment::flex_end:
    case LayoutAlignment::center:
    case LayoutAlignment::baseline:
        return true;
    case LayoutAlignment::automatic:
    case LayoutAlignment::space_between:
    case LayoutAlignment::space_around:
    case LayoutAlignment::space_evenly:
        return false;
    }
    return false;
}

bool admitted_gap(const LengthPercentage& gap) noexcept {
    return finite_length(gap) && nonnegative_length(gap);
}

bool admitted_size(const SizeValue& value, bool maximum) noexcept {
    if (!finite_length(value.value)) {
        return false;
    }
    if (value.kind == SizeKind::content) {
        return false;
    }
    if (value.kind == SizeKind::none) {
        return maximum;
    }
    if (value.kind == SizeKind::automatic) {
        return !maximum;
    }
    return true;
}

bool admitted_item_layout(const FlexItemLayout& layout) noexcept {
    const double grow = layout.flex.grow.value();
    const double shrink = layout.flex.shrink.value();
    if (!std::isfinite(grow) || !std::isfinite(shrink) || grow < 0.0 || shrink < 0.0) {
        return false;
    }
    const SizeKind basis = layout.flex.basis.kind;
    const bool basis_admitted = basis == SizeKind::automatic || basis == SizeKind::content ||
                                basis == SizeKind::length_percentage;
    if (!basis_admitted || !finite_length(layout.flex.basis.value)) {
        return false;
    }
    if (!std::isfinite(layout.aspect_ratio) || layout.aspect_ratio < 0.0) {
        return false;
    }
    if (layout.align_self != LayoutAlignment::automatic && !admitted_items_alignment(layout.align_self)) {
        return false;
    }
    return admitted_size(layout.width, false) && admitted_size(layout.height, false) &&
           admitted_size(layout.min_width, false) && admitted_size(layout.min_height, false) &&
           admitted_size(layout.max_width, true) && admitted_size(layout.max_height, true) &&
           out_of_flow::admitted_positioning(layout.positioning);
}

// The record of a child with none of its own: built once, never destroyed
// (process_static.hpp; rule 1).
const FlexItemLayout& default_item_layout() noexcept {
    static const detail::ProcessStatic<const FlexItemLayout> held{};
    return held.get();
}

// The record of a child that fills its slot (Control::fills_layout_slot)
// and has none of its own: it grows on the main axis and stretches on the
// cross axis, whatever the panel's align-items.
FlexItemLayout make_filling_item_layout() noexcept {
    FlexItemLayout layout{};
    layout.flex.grow = FlexFactor{1.0};
    layout.align_self = LayoutAlignment::stretch;
    return layout;
}

const FlexItemLayout& filling_item_layout() noexcept {
    static const detail::ProcessStatic<const FlexItemLayout> held{make_filling_item_layout};
    return held.get();
}

constexpr ControlAnatomy flex_panel_anatomy{
    .control_id = "flex_panel",
    .parts = scrollable_detail::grounded_parts,
    .states = scrollable_detail::states,
    .custom_states = {},
    .item_systems = {},
};

// The item_style child property: a child's flex item settings as one CSS
// inline style. Margin lengths stay the child's own margin, so only `auto`
// margins are admitted.
constexpr std::string_view item_style_name = "FlexPanel.item_style";

constexpr PropertySpec item_style_spec{
    .name = "item_style",
    .kind = BindingValueKind::text,
    .category = "Layout",
    .description = "The child's flex item settings as a CSS inline style: flex-grow, flex-shrink, "
                   "flex-basis, order, align-self, width, height, their minimums and maximums, "
                   "aspect-ratio, auto margins, position and insets, and display: contents.",
    .default_value = PropertyDefault::text(""),
    .effects = invalidation::bounds,
    .operations = {true, true, true, false},
};

std::string item_style_text(const FlexItemLayout& layout) {
    const LayoutStyle base{};
    LayoutStyle style = base;
    style.flex_item = layout.flex;
    style.alignment.align_self = layout.align_self;
    style.display = layout.contents ? DisplayKind::contents : base.display;
    layout_style_property::describe_item_box(layout, style);
    std::string text = layout_style_property::describe(style, base);
    return text;
}

BindingValue read_item_style(const Component& container, const Control& child) {
    const FlexPanel& flex = static_cast<const FlexPanel&>(container);
    std::string text = item_style_text(flex.item_layout(child));
    return BindingValue{std::move(text)};
}

// The item layout an item style gives, or a throw naming what a flex item
// does not admit: the one rule the run-time write and the form's checker
// (flex_panel_style_check) apply.
FlexItemLayout item_layout_from(const LayoutStyle& read) {
    const LayoutStyle base{};
    LayoutStyle kept = base;
    FlexItemLayout layout{};
    layout.flex = read.flex_item;
    layout.align_self = read.alignment.align_self;
    kept.flex_item = read.flex_item;
    kept.alignment.align_self = read.alignment.align_self;
    if (read.display == DisplayKind::contents) {
        layout.contents = true;
        kept.display = read.display;
    }
    layout_style_property::keep_item_box(read, kept, layout);
    layout_style_property::require_admitted(read, kept, item_style_name,
                                            "the child's margin lengths are its own margin");
    return layout;
}

void write_item_style(Component& container, const Control& child, const BindingValue& value) {
    FlexPanel& flex = static_cast<FlexPanel&>(container);
    const LayoutStyle read = layout_style_property::read(std::get<std::string>(value), LayoutStyle{}, item_style_name);
    const FlexItemLayout layout = item_layout_from(read);
    flex.set_item_layout(child, layout);
}

void reset_item_style(Component& container, const Control& child) {
    FlexPanel& flex = static_cast<FlexPanel&>(container);
    flex.set_item_layout(child, flex.default_item_layout_for(child));
}

bool item_style_serialized(const Component& container, const Control& child) {
    const FlexPanel& flex = static_cast<const FlexPanel&>(container);
    const bool serialized = !(flex.item_layout(child) == flex.default_item_layout_for(child));
    return serialized;
}

} // namespace

FlexPanel::FlexPanel(StableId stable_id)
    : ContainerControl(std::move(stable_id)), geometry_(HoldsGeometry<FlexPanel>::placements) {
    // A CSS panel reflows, then scrolls (stage VA, section 8).
    viewport_fit = reflowing_viewport_fit;
    detail::ControlGeometryAccess::hold(*this, geometry_, &FlexPanel::geometry_client_offset);
}

Point FlexPanel::geometry_client_offset(const Control& panel) noexcept {
    const FlexPanel& flex = static_cast<const FlexPanel&>(panel);
    const Insets inset = flex.padding.read();
    const Point scroll = flex.scroll_position();
    const Point offset{inset.left + flex.overflow_shift_.x - scroll.x, inset.top + flex.overflow_shift_.y - scroll.y};
    return offset;
}

GeometryOutcome FlexPanel::define_geometry(GeometryDeclaration declaration) {
    require_mutable();
    const GeometryOutcome outcome = geometry_.define(std::move(declaration));
    if (outcome == GeometryOutcome::applied) {
        invalidate(Dirty::arrange | Dirty::paint);
    }
    return outcome;
}

GeometryOutcome FlexPanel::remove_geometry(std::string_view geometry_name) {
    require_mutable();
    const GeometryOutcome outcome = geometry_.remove(geometry_name);
    if (outcome == GeometryOutcome::applied) {
        invalidate(Dirty::arrange | Dirty::paint);
    }
    return outcome;
}

void FlexPanel::resolve_geometry(const FlexContainerInput& container, const FlexLayoutWorkspace& workspace,
                                 Size content) {
    // A panel without geometry still resolves: the relation facts (joined
    // and free edges) are its children's whether or not it declares any
    // object, and the theme's :edge() rules read them.
    const BorrowedSpan<FlexItemResult> results = workspace.items();
    geometry_items_.clear();
    for (std::size_t index = 0U; index < children_.size() && index < results.size(); ++index) {
        const Rect border = results[index].bounds;
        const BoxSides<FlexMargin>& margin = inputs_[index].margin;
        const Rect outer{border.x - margin.left.length, border.y - margin.top.length,
                         border.width + margin.left.length + margin.right.length,
                         border.height + margin.top.length + margin.bottom.length};
        Control& child = *children_[index];
        geometry_items_.push_back(
            detail::GeometryItemView{child.stable_id().value(), border, outer, results[index].line, &child});
    }
    flex_gutters::lines(container, workspace, geometry_lines_);
    flex_gutters::gutters(container, workspace, inputs_, geometry_gutters_);
    detail::GeometryLayoutView view{};
    view.content = content;
    view.right_to_left = container.layout_direction == LayoutDirection::right_to_left;
    view.font = layout_style_property::font_relative_basis(*this, geometry_.font_units(), surface_scale());
    view.items = geometry_items_;
    view.lines = geometry_lines_;
    view.gutters = geometry_gutters_;
    if (geometry_.resolve(view)) {
        invalidate(Dirty::paint);
    }
    // The view borrowed the children: nothing of it is kept.
    geometry_items_.clear();
}

std::span<const ChildPropertyEntry> FlexPanel::child_property_table() const noexcept {
    static constexpr std::array<ChildPropertyEntry, 1U> entries{{
        {"item_style", &describe_property<item_style_spec>, &read_item_style, &write_item_style, &reset_item_style,
         &item_style_serialized},
    }};
    return std::span<const ChildPropertyEntry>(entries);
}

BindingValue FlexPanel::style_property() const {
    const LayoutStyle base{};
    LayoutStyle style = base;
    style.flex.direction = flex_direction.read();
    style.flex.wrap = flex_wrap.read();
    style.alignment.justify_content = justify_content.read();
    style.alignment.align_content = align_content.read();
    style.alignment.align_items = align_items.read();
    style.row_gap = row_gap.read();
    style.column_gap = column_gap.read();
    style.expressions = style_expressions_;
    std::string text = layout_style_property::describe(style, base);
    return BindingValue{std::move(text)};
}

namespace {

constexpr std::string_view flex_style_name = "FlexPanel.style";

// Throws naming what a flex container's style does not admit: the one rule
// the run-time write and the form's checker apply.
void require_flex_style(const LayoutStyle& read) {
    constexpr std::string_view name = flex_style_name;
    const LayoutStyle base{};
    LayoutStyle kept = base;
    kept.flex = read.flex;
    kept.alignment.justify_content = read.alignment.justify_content;
    kept.alignment.align_content = read.alignment.align_content;
    kept.alignment.align_items = read.alignment.align_items;
    kept.row_gap = read.row_gap;
    kept.column_gap = read.column_gap;
    kept.expressions = read.expressions;
    layout_style_property::require_admitted(read, kept, name, "");
    const bool admitted = read.flex.direction <= FlexDirection::column_reverse &&
                          read.flex.wrap <= FlexWrap::balance_reverse &&
                          admitted_content_alignment(read.alignment.justify_content) &&
                          read.alignment.justify_content <= LayoutAlignment::space_evenly &&
                          admitted_content_alignment(read.alignment.align_content) &&
                          read.alignment.align_content <= LayoutAlignment::space_evenly &&
                          admitted_items_alignment(read.alignment.align_items) && admitted_gap(read.row_gap) &&
                          admitted_gap(read.column_gap);
    if (!admitted) {
        throw std::invalid_argument("FlexPanel.style holds a value flex containers do not admit");
    }
}

} // namespace

std::string layout_style_property::flex_panel_style_check(std::string_view property, std::string_view text,
                                                          std::string_view,
                                                          theme_language::ThemeDiagnosticList& diagnostics) {
    const bool item = property == "item_style";
    const std::optional<LayoutStyle> read =
        read_reporting(text, LayoutStyle{}, item ? item_style_name : flex_style_name, diagnostics);
    if (!read.has_value()) {
        return {};
    }
    try {
        if (item) {
            static_cast<void>(item_layout_from(*read));
        } else {
            require_flex_style(*read);
        }
    } catch (const std::invalid_argument& refusal) {
        std::string refused = refusal_text(refusal);
        return refused;
    }
    return {};
}

// Every value is checked before the first setter runs, so a refused style
// leaves the panel as it was.
void FlexPanel::set_style_property(const BindingValue& value) {
    require_mutable();
    const LayoutStyle read = layout_style_property::read(std::get<std::string>(value), LayoutStyle{}, flex_style_name);
    require_flex_style(read);
    // The panel's style takes the read's expressions whole; values equal by
    // handle under another set are a change, so it invalidates itself.
    if (!(style_expressions_ == read.expressions)) {
        style_expressions_ = read.expressions;
        invalidate(invalidation::bounds);
    }
    flex_direction = read.flex.direction;
    flex_wrap = read.flex.wrap;
    justify_content = read.alignment.justify_content;
    align_content = read.alignment.align_content;
    align_items = read.alignment.align_items;
    row_gap = read.row_gap;
    column_gap = read.column_gap;
}

void FlexPanel::set_item_layout(const Control& child, const FlexItemLayout& layout) {
    require_mutable();
    if (child.parent().get() != this || !child.is_alive()) {
        throw std::invalid_argument("FlexPanel item layout requires a live direct child");
    }
    if (!admitted_item_layout(layout)) {
        throw std::invalid_argument("FlexPanel item layout holds a value flex items do not admit");
    }
    layout_style_property::require_item_held(layout, "FlexPanel item layout");
    if (layout.contents && !out_of_flow::contents_capable(child)) {
        throw std::invalid_argument("FlexPanel display: contents is for a FlexPanel, GridPanel or BlockPanel child");
    }
    const std::uint64_t id = child.runtime_id().value;
    const ItemMap::iterator found = items_.find(id);
    if (found != items_.end() && (*found).second.layout == layout) {
        return;
    }
    if (found == items_.end() && layout == default_item_layout_for(child)) {
        return;
    }
    const bool was_positioned = record_for(child).positioning.position != PositionKind::static_position;
    items_[id].layout = layout;
    invalidate(invalidation::bounds);
    // A child that becomes, or stops being, a positioned box changes the
    // containing block of absolute children below it.
    const bool positioned = layout.positioning.position != PositionKind::static_position;
    if (positioned != was_positioned) {
        notify_positioning_changed(child);
    }
}

FlexItemLayout FlexPanel::item_layout(const Control& child) const {
    if (child.parent().get() != this || !child.is_alive()) {
        return default_item_layout();
    }
    const FlexItemLayout layout = record_for(child);
    return layout;
}

FlexItemLayout FlexPanel::default_item_layout_for(const Control& child) const noexcept {
    const FlexItemLayout layout = child.fills_layout_slot() ? filling_item_layout() : default_item_layout();
    return layout;
}

// recursion-bound: 1 (the inner call finds the child its own); stack 64 bytes per level
const FlexItemLayout& FlexPanel::record_for(const Control& child) const noexcept {
    const Control* const parent = child.parent().get();
    if (parent != this && parent != nullptr && (*parent).laid_out_as_contents()) {
        // An item reached through contents: its own parent's record.
        const FlexPanel* const flex = dynamic_cast<const FlexPanel*>(parent);
        if (flex != nullptr) {
            return (*flex).record_for(child);
        }
        if (child.fills_layout_slot()) {
            return filling_item_layout();
        }
        return default_item_layout();
    }
    const ItemMap::const_iterator found = items_.find(child.runtime_id().value);
    if (found == items_.end()) {
        if (child.fills_layout_slot()) {
            return filling_item_layout();
        }
        return default_item_layout();
    }
    return (*found).second.layout;
}

void FlexPanel::forget_departed_children() {
    ++pass_;
    for (const Control::Ptr& child : children()) {
        if (!child) {
            continue;
        }
        const ItemMap::iterator found = items_.find((*child).runtime_id().value);
        if (found != items_.end()) {
            (*found).second.seen_pass = pass_;
        }
    }
    ItemMap::iterator entry = items_.begin();
    while (entry != items_.end()) {
        if ((*entry).second.seen_pass != pass_) {
            entry = items_.erase(entry);
        } else {
            ++entry;
        }
    }
}

bool FlexPanel::current_item(const Control::Ptr& item) const noexcept {
    if (!item || !(*item).is_alive()) {
        return false;
    }
    const Control::Ptr parent = (*item).parent();
    if (parent.get() == this) {
        return is_current_layout_child(item);
    }
    return parent && (*parent).is_alive() && (*parent).laid_out_as_contents();
}

void FlexPanel::publish_item_slot(const Control::Ptr& item, Rect slot) {
    if ((*item).parent().get() == this) {
        set_child_layout(item, slot);
        return;
    }
    const Rect within{slot.x - contents_origin_.x, slot.y - contents_origin_.y, slot.width, slot.height};
    set_contents_item_layout(item, within);
}

// The items: the visible children, with each child laid out as contents
// replaced by its own visible children (display: contents, layout study,
// stage B), walked on an explicit stack, last pushed first, so the items
// keep the tree's order. The walk also counts the font units the records
// use, for the font bases and the root font marks.
void FlexPanel::gather_children() {
    const Control::ChildView all = children();
    // A row's pairs are two items each; a column's lead stands beside its
    // subject instead (resolve_pairs, publish_lead).
    const bool horizontal = horizontal_main(flex_direction.read());
    index_operators(horizontal);
    item_leads_.clear();
    children_.clear();
    children_.reserve(all.size());
    absolute_children_.clear();
    contents_children_.clear();
    effective_.clear();
    item_fonts_.clear();
    FontUnitUse rem_use = font_units(row_gap.read());
    add_font_units(rem_use, column_gap.read());
    // The children in order; a child laid out as contents puts its own
    // children first, on `pending`, which allocates only then (a pass over
    // plain children allocates nothing).
    std::vector<Control::Ptr> pending{};
    std::size_t next_child = 0U;
    while (next_child < all.size() || !pending.empty()) {
        Control::Ptr item{};
        if (!pending.empty()) {
            item = std::move(pending.back());
            pending.pop_back();
        } else {
            item = all[next_child];
            ++next_child;
        }
        if (!current_item(item)) {
            continue;
        }
        const FlexItemLayout& record = record_for(*item);
        const bool contents = record.contents && out_of_flow::contents_capable(*item);
        if ((*item).laid_out_as_contents() != contents) {
            mark_laid_out_as_contents(item, contents);
        }
        if (!(*item).visible.read()) {
            continue;
        }
        if (contents) {
            contents_children_.push_back(item);
            const Control::ChildView inner = (*item).children();
            for (std::size_t index = inner.size(); index > 0U; --index) {
                if (inner[index - 1U]) {
                    pending.push_back(inner[index - 1U]);
                }
            }
            continue;
        }
        const FontUnitUse use = layout_style_property::item_box_units(record);
        rem_use.rem = rem_use.rem || use.rem;
        rem_use.dpx = rem_use.dpx || use.dpx;
        if (record.positioning.position == PositionKind::absolute) {
            absolute_children_.push_back(item);
            continue;
        }
        const OperatorItem* const operated = has_operators() ? operator_item(*item) : nullptr;
        const PairRole role = operated == nullptr ? PairRole::none : (*operated).role;
        if (!horizontal && role == PairRole::lead) {
            continue;
        }
        children_.push_back(item);
        effective_.push_back(record);
        item_fonts_.push_back(layout_style_property::font_relative_basis(*item, use, surface_scale()));
        item_leads_.push_back(!horizontal && role == PairRole::subject ? (*operated).partner : Control::Ptr{});
    }
    // Each item resolves its bounded lengths against its record's
    // expressions, the copy in effective_, which no longer grows this pass.
    for (std::size_t index = 0U; index < item_fonts_.size() && index < effective_.size(); ++index) {
        item_fonts_[index].expressions = &effective_[index].expressions;
    }
    uses_rem_ = rem_use.rem;
    uses_dpx_ = rem_use.dpx || geometry_.font_units().dpx;
    FontUnitUse gap_use = font_units(row_gap.read());
    add_font_units(gap_use, column_gap.read());
    container_font_ = layout_style_property::font_relative_basis(*this, gap_use, surface_scale());
    container_font_.expressions = &style_expressions_;
}

void FlexPanel::resolve_pairs(const FlexAvailableExtent& width) {
    lead_width_ = 0.0;
    lead_inset_ = 0.0;
    if (!has_operators()) {
        return;
    }
    lead_width_ = settle_lead_column();
    if (!is_alive()) {
        return;
    }
    bool beside = false;
    for (const Control::Ptr& lead : item_leads_) {
        beside = beside || static_cast<bool>(lead);
    }
    if (beside) {
        const double gap = std::max(0.0, resolve_length_percentage(column_gap.read(), width, container_font_));
        lead_inset_ = lead_width_ + gap;
    }
}

double FlexPanel::lead_inset_of(std::size_t index) const noexcept {
    if (index >= item_leads_.size() || !item_leads_[index]) {
        return 0.0;
    }
    return lead_inset_;
}

void FlexPanel::publish_lead(const Control::Ptr& lead, Control& subject, Rect slot) {
    if (!lead || !(*lead).is_alive() || (*lead).parent().get() != this) {
        return;
    }
    const bool right_to_left = effective_layout_direction() == LayoutDirection::right_to_left;
    const Insets lead_margin = (*lead).margin.read();
    const Insets subject_margin = subject.margin.read();
    const double width = std::max(0.0, lead_width_ - lead_margin.left - lead_margin.right);
    const Size measured = (*lead).measure_for_layout(LayoutConstraint{query_extent(width), max_content_extent()});
    if (!is_alive()) {
        return;
    }
    // The lead's margin box fills the column, which ends the gap before the
    // subject's margin box.
    double x = slot.x - subject_margin.left - lead_inset_ + lead_margin.left;
    if (right_to_left) {
        const double column_end = slot.x + slot.width + subject_margin.right + lead_inset_;
        x = column_end - lead_margin.right - width;
    }
    double y = slot.y + lead_margin.top;
    const stxlib::Optional<double> subject_line = subject.first_baseline(slot.width);
    const stxlib::Optional<double> lead_line = (*lead).first_baseline(width);
    if (!is_alive()) {
        return;
    }
    if (subject_line.present() && lead_line.present()) {
        y = slot.y + *subject_line.value() - *lead_line.value();
    }
    publish_item_slot(lead, Rect{x, y, width, measured.height});
}

FlexContainerInput FlexPanel::container_input(const SolveRequest& request) const {
    FlexContainerInput container{};
    container.direction = flex_direction.read();
    container.wrap = flex_wrap.read();
    container.justify_content = justify_content.read();
    container.align_content = align_content.read();
    container.align_items = align_items.read();
    container.row_gap = std::max(0.0, resolve_length_percentage(row_gap.read(), request.height, container_font_));
    container.column_gap =
        std::max(0.0, resolve_length_percentage(column_gap.read(), request.width, container_font_));
    container.width = request.width;
    container.height = request.height;
    const LayoutDirection direction = effective_layout_direction();
    container.layout_direction = direction == LayoutDirection::right_to_left ? LayoutDirection::right_to_left
                                                                             : LayoutDirection::left_to_right;
    return container;
}

void FlexPanel::resolve_item_inputs(const SolveRequest& request) {
    const std::size_t count = children_.size();
    inputs_.resize(count);
    contents_.resize(count);
    const bool horizontal = horizontal_main(flex_direction.read());
    const FlexAvailableExtent& main_basis = horizontal ? request.width : request.height;
    const FlexAvailableExtent& cross_basis = horizontal ? request.height : request.width;
    for (std::size_t index = 0U; index < count; ++index) {
        Control& child = *children_[index];
        // The record with its aspect ratio transferred against this
        // request's bases (kept for the cross measure).
        const FontRelativeBasis& font = item_fonts_[index];
        effective_[index] = record_for(child);
        const OperatorItem* const operated = has_operators() ? operator_item(child) : nullptr;
        const PairRole role = operated == nullptr ? PairRole::none : (*operated).role;
        // A row's pair members align by their first baselines unless their
        // records align them.
        if (horizontal && role != PairRole::none && effective_[index].align_self == LayoutAlignment::automatic) {
            effective_[index].align_self = LayoutAlignment::baseline;
        }
        FlexItemLayout& transferred = effective_[index];
        layout_style_property::transfer_aspect_ratio(transferred.aspect_ratio, transferred.width, transferred.height,
                                                     request.width.extent, request.width.definite,
                                                     request.height.extent, request.height.definite, font);
        const FlexItemLayout& layout = transferred;
        FlexItemInput& input = inputs_[index];
        input = FlexItemInput{};
        input.grow = layout.flex.grow;
        input.shrink = layout.flex.shrink;
        input.order = layout.flex.order;
        input.align_self = layout.align_self;
        const Insets margin = child.margin.read();
        input.margin.top = FlexMargin{margin.top, layout.auto_margin.top};
        input.margin.right = FlexMargin{margin.right, layout.auto_margin.right};
        input.margin.bottom = FlexMargin{margin.bottom, layout.auto_margin.bottom};
        input.margin.left = FlexMargin{margin.left, layout.auto_margin.left};
        // A run distributes its members by their main-axis auto margins.
        const FlexDirection direction = flex_direction.read();
        const bool right_to_left = effective_layout_direction() == LayoutDirection::right_to_left;
        if (operated != nullptr && (*operated).in_run && run_on_main_axis((*operated).run_axis, direction)) {
            if ((*operated).run_start_auto) {
                main_start_margin(input.margin, direction, right_to_left).automatic = true;
            }
            if ((*operated).run_end_auto) {
                main_end_margin(input.margin, direction, right_to_left).automatic = true;
            }
        }
        // A subject whose lead stands beside it starts after the lead
        // column and its gap.
        const double lead_inset = lead_inset_of(index);
        if (lead_inset > 0.0) {
            FlexMargin& inline_start = right_to_left ? input.margin.right : input.margin.left;
            inline_start.length += lead_inset;
        }

        const SizeValue& main_size = horizontal ? layout.width : layout.height;
        const SizeValue& cross_size = horizontal ? layout.height : layout.width;
        const SizeValue& minimum_main = horizontal ? layout.min_width : layout.min_height;
        const SizeValue& maximum_main = horizontal ? layout.max_width : layout.max_height;
        const SizeValue& minimum_cross = horizontal ? layout.min_height : layout.min_width;
        const SizeValue& maximum_cross = horizontal ? layout.max_height : layout.max_width;
        const double cross_margins =
            horizontal ? margin.top + margin.bottom : margin.left + margin.right + lead_inset;
        const Size control_minimum = child.minimum_size.read();
        const Size control_maximum = child.maximum_size.read();
        const double control_minimum_main = horizontal ? control_minimum.width : control_minimum.height;
        const double control_minimum_cross = horizontal ? control_minimum.height : control_minimum.width;
        const double control_maximum_main =
            maximum_or_unbounded(horizontal ? control_maximum.width : control_maximum.height);
        const double control_maximum_cross =
            maximum_or_unbounded(horizontal ? control_maximum.height : control_maximum.width);

        input.definite_cross = definite_size(cross_size, cross_basis);
        const double definite_cross =
            input.definite_cross ? definite_size_value(cross_size, cross_basis, font) : 0.0;
        const LayoutAlignment self = layout.align_self == LayoutAlignment::automatic ? align_items.read() : layout.align_self;
        const bool stretched = (self == LayoutAlignment::normal || self == LayoutAlignment::stretch) &&
                               !layout.auto_margin.top && !layout.auto_margin.bottom &&
                               !layout.auto_margin.left && !layout.auto_margin.right;

        // The content query: max-content on the main axis, and on the cross
        // axis the item's definite or stretched cross size when known. Only
        // a single-line container stretches an item to its own cross size
        // (CSS Flexbox 9.4, step 8); a wrapping container's lines take their
        // cross size from their items, which stretch to the line afterwards.
        AvailableExtent cross_query = max_content_extent();
        const bool single_line = flex_wrap.read() == FlexWrap::nowrap;
        if (input.definite_cross) {
            cross_query = query_extent(definite_cross);
        } else if (!horizontal && stretched && single_line && cross_basis.definite) {
            cross_query = query_extent(cross_basis.extent - cross_margins);
        }
        const LayoutConstraint content_constraint = horizontal ? LayoutConstraint{max_content_extent(), cross_query}
                                                               : LayoutConstraint{cross_query, max_content_extent()};
        Size max_content = child.measure_for_layout(content_constraint);
        if (!is_alive()) {
            return;
        }
        // A column's item wider than the container's definite width gets a
        // fit-content width (measure_item_crosses); its hypothetical main
        // size is the height at that width (CSS Flexbox 9.2.3 E uses the
        // available space), so an item that wraps when narrowed is as tall
        // as its wrapped content, not its one-line max-content height.
        if (!horizontal && cross_query.kind == AvailableExtentKind::max_content && cross_basis.definite) {
            const double available = cross_basis.extent - cross_margins;
            if (max_content.width > available) {
                const LayoutConstraint minimum_constraint{min_content_extent(), max_content_extent()};
                const double minimum = child.measure_for_layout(minimum_constraint).width;
                if (!is_alive()) {
                    return;
                }
                const double fitted = std::max(std::max(0.0, available), minimum);
                const Size narrowed =
                    child.measure_for_layout(LayoutConstraint{query_extent(fitted), max_content_extent()});
                if (!is_alive()) {
                    return;
                }
                max_content = Size{fitted, narrowed.height};
            }
        }
        contents_[index].max_content = max_content;
        const double content_main = horizontal ? max_content.width : max_content.height;

        // The flex base size (CSS Flexbox 9.2.3).
        const SizeValue& basis = layout.flex.basis;
        bool base_from_content = true;
        double base = content_main;
        if (basis.kind == SizeKind::length_percentage && (!depends_on_percent(basis.value) || main_basis.definite)) {
            base = std::max(0.0, resolve_length_percentage(basis.value, main_basis, font));
            base_from_content = false;
        } else if (basis.kind == SizeKind::automatic && definite_size(main_size, main_basis)) {
            base = definite_size_value(main_size, main_basis, font);
            base_from_content = false;
        }
        input.flex_base_size = base;

        // The main size's maximum, then its minimum: the automatic minimum
        // (CSS Flexbox 4.5) is the smaller of the content's minimum and a
        // definite main size, never above the maximum. It is measured only
        // when it can matter: when the item may shrink, or its base did not
        // come from its content (which is never below its minimum).
        double minimum_content_main = content_main;
        const bool automatic_minimum = minimum_main.kind == SizeKind::automatic;
        const bool minimum_needed = automatic_minimum && (input.shrink.value() > 0.0 || !base_from_content);
        if (minimum_needed && horizontal) {
            const LayoutConstraint minimum_constraint{min_content_extent(), cross_query};
            minimum_content_main = child.measure_for_layout(minimum_constraint).width;
            if (!is_alive()) {
                return;
            }
        }
        contents_[index].min_content_main = minimum_content_main;
        const double maximum =
            std::min(resolve_maximum(maximum_main, main_basis, minimum_content_main, content_main, font),
                     control_maximum_main);
        double minimum = 0.0;
        if (minimum_needed) {
            double suggestion = minimum_content_main;
            if (definite_size(main_size, main_basis)) {
                suggestion = std::min(suggestion, definite_size_value(main_size, main_basis, font));
            }
            minimum = std::min(suggestion, maximum);
        } else if (!automatic_minimum) {
            minimum = resolve_minimum(minimum_main, main_basis, minimum_content_main, content_main, font);
        }
        input.minimum_main = std::max(minimum, control_minimum_main);
        // A row's lead is as wide as the lead column; a column's subject at
        // least as tall as the lead beside it.
        if (horizontal && role == PairRole::lead) {
            input.minimum_main = std::max(input.minimum_main, lead_width_ - margin.left - margin.right);
        }
        if (lead_inset > 0.0) {
            const Control::Ptr& lead = item_leads_[index];
            const Insets lead_margin = (*lead).margin.read();
            const double lead_box = std::max(0.0, lead_width_ - lead_margin.left - lead_margin.right);
            const double lead_height =
                (*lead).measure_for_layout(LayoutConstraint{query_extent(lead_box), max_content_extent()}).height;
            if (!is_alive()) {
                return;
            }
            input.minimum_main = std::max(input.minimum_main, lead_height + lead_margin.top + lead_margin.bottom);
        }
        input.maximum_main = maximum;
        const double cross_content = horizontal ? max_content.height : max_content.width;
        input.minimum_cross = std::max(resolve_minimum(minimum_cross, cross_basis, cross_content, cross_content, font),
                                       control_minimum_cross);
        input.maximum_cross = std::min(resolve_maximum(maximum_cross, cross_basis, cross_content, cross_content, font),
                                       control_maximum_cross);
    }
}

void FlexPanel::measure_item_crosses(const SolveRequest& request, const FlexLayoutWorkspace& workspace) {
    const std::size_t count = children_.size();
    crosses_.resize(count);
    const bool horizontal = horizontal_main(flex_direction.read());
    const FlexAvailableExtent& cross_basis = horizontal ? request.height : request.width;
    const BorrowedSpan<FlexItemResult> results = workspace.items();
    for (std::size_t index = 0U; index < count; ++index) {
        Control& child = *children_[index];
        const FlexItemLayout& layout = effective_[index];
        const SizeValue& cross_size = horizontal ? layout.height : layout.width;
        FlexItemCross& cross = crosses_[index];
        cross = FlexItemCross{};
        const LayoutAlignment self =
            layout.align_self == LayoutAlignment::automatic ? align_items.read() : layout.align_self;
        if (horizontal && self == LayoutAlignment::baseline) {
            // A row aligns its baseline-aligned items by their first
            // baselines at their main sizes (9.4 step 8); a column's baseline
            // alignment falls back to start, so it needs none. A baseline
            // costs a text layout and a measure, so only those items are
            // asked; the panel's own baseline asks for the rest when it is
            // queried (solve_baselines).
            const stxlib::Optional<double> baseline = child.first_baseline(results[index].main_size);
            if (!is_alive()) {
                return;
            }
            if (baseline.present()) {
                cross.baseline = *baseline.value();
            }
        }
        if (inputs_[index].definite_cross) {
            cross.hypothetical_cross = definite_size_value(cross_size, cross_basis, item_fonts_[index]);
            continue;
        }
        const double main = results[index].main_size;
        const Size content = contents_[index].max_content;
        if (horizontal) {
            // The height at the final width; the max-content answer already
            // is that when the width did not change.
            if (main == content.width) {
                cross.hypothetical_cross = content.height;
                continue;
            }
            const LayoutConstraint constraint{query_extent(main), max_content_extent()};
            cross.hypothetical_cross = child.measure_for_layout(constraint).height;
            if (!is_alive()) {
                return;
            }
            continue;
        }
        // A column's item: its width is fit-content against the line's
        // available cross space (the content query already used a definite
        // width when the item is stretched against a definite container).
        double width = content.width;
        const Insets margin = child.margin.read();
        const double available = cross_basis.extent - (margin.left + margin.right + lead_inset_of(index));
        if (cross_basis.definite && width > available) {
            const LayoutConstraint minimum_constraint{min_content_extent(), query_extent(main)};
            const double minimum = child.measure_for_layout(minimum_constraint).width;
            if (!is_alive()) {
                return;
            }
            width = std::max(std::max(0.0, available), minimum);
        }
        cross.hypothetical_cross = width;
    }
}

void FlexPanel::publish_slots(const FlexLayoutWorkspace& workspace, Size content_box) {
    const LayoutDirection direction = effective_layout_direction();
    const BorrowedSpan<FlexItemResult> results = workspace.items();
    const Insets inset = padding.read();
    const Point offset = scroll_position();
    // A child laid out as contents spans the content box, from its origin;
    // the items inside it are placed relative to that origin.
    contents_origin_ = Point{inset.left + overflow_shift_.x - offset.x, inset.top + overflow_shift_.y - offset.y};
    for (const Control::Ptr& contents : contents_children_) {
        if (!current_item(contents)) {
            continue;
        }
        if ((*contents).parent().get() == this) {
            set_child_layout(contents, Rect{contents_origin_.x, contents_origin_.y, content_box.width,
                                            content_box.height});
        } else {
            set_contents_item_layout(contents, Rect{0.0, 0.0, content_box.width, content_box.height});
        }
    }
    arranged_ids_.clear();
    arranged_ids_.reserve(children_.size());
    for (std::size_t index = 0U; index < children_.size(); ++index) {
        const Control::Ptr& child = children_[index];
        arranged_ids_.push_back((*child).runtime_id());
        if (index >= results.size() || !current_item(child)) {
            continue;
        }
        const Rect bounds = results[index].bounds;
        const Point shift =
            relative_position_offset(record_for(*child).positioning, content_box, direction, item_fonts_[index]);
        const Rect slot{inset.left + bounds.x + overflow_shift_.x - offset.x + shift.x,
                        inset.top + bounds.y + overflow_shift_.y - offset.y + shift.y, bounds.width, bounds.height};
        publish_item_slot(child, slot);
        if (lead_inset_of(index) > 0.0) {
            publish_lead(item_leads_[index], *child, slot);
            if (!is_alive()) {
                return;
            }
        }
    }
}

Rect FlexPanel::content_margin_bounds(const FlexLayoutWorkspace& workspace) const noexcept {
    const BorrowedSpan<FlexItemResult> results = workspace.items();
    const std::size_t count = std::min(results.size(), inputs_.size());
    if (count == 0U) {
        return Rect{};
    }
    // Every item counts, an empty one too: its position still extends the
    // content.
    double left = std::numeric_limits<double>::infinity();
    double top = std::numeric_limits<double>::infinity();
    double right = -std::numeric_limits<double>::infinity();
    double bottom = -std::numeric_limits<double>::infinity();
    for (std::size_t index = 0U; index < count; ++index) {
        const Rect bounds = results[index].bounds;
        const BoxSides<FlexMargin>& margin = inputs_[index].margin;
        left = std::min(left, bounds.x - margin.left.length);
        top = std::min(top, bounds.y - margin.top.length);
        right = std::max(right, bounds.x + bounds.width + margin.right.length);
        bottom = std::max(bottom, bounds.y + bounds.height + margin.bottom.length);
    }
    const Rect result{left, top, right - left, bottom - top};
    return result;
}

Size FlexPanel::solve(const SolveRequest& request, FlexLayoutWorkspace& workspace) {
    gather_children();
    resolve_pairs(request.width);
    if (!is_alive()) {
        return {};
    }
    const FlexContainerInput container = container_input(request);
    if (children_.size() > maximum_flex_items) {
        // Refused before any child is measured (PLAN section 5): the solver
        // clears the workspace and no slot is published.
        inputs_.resize(children_.size());
        static_cast<void>(resolve_flex_main_sizes(container, inputs_, workspace));
        children_.clear();
        // The arranged workspace was cleared by the solver: its IDs go with
        // it, so layout_snapshot() and laid_out_children() stay parallel.
        if (request.assign) {
            arranged_ids_.clear();
            if (geometry_.clear_shapes(*this)) {
                invalidate(Dirty::paint);
            }
        }
        return {};
    }
    resolve_item_inputs(request);
    if (!is_alive()) {
        return {};
    }
    static_cast<void>(resolve_flex_main_sizes(container, inputs_, workspace));
    measure_item_crosses(request, workspace);
    if (!is_alive()) {
        return {};
    }
    static_cast<void>(place_flex_items(container, inputs_, crosses_, workspace));
    if (request.assign) {
        publish_slots(workspace, Size{request.width.extent, request.height.extent});
        resolve_geometry(container, workspace, Size{request.width.extent, request.height.extent});
    }
    const bool horizontal = horizontal_main(flex_direction.read());
    const FlexAvailableExtent& main_space = horizontal ? request.width : request.height;
    const FlexAvailableExtent& cross_space = horizontal ? request.height : request.width;
    const double main = main_space.definite ? main_space.extent : workspace.content_main();
    const double cross = cross_space.definite ? cross_space.extent : workspace.content_cross();
    const Size used = horizontal ? Size{main, cross} : Size{cross, main};
    return used;
}

double FlexPanel::intrinsic_content_width(bool minimum) {
    gather_children();
    const bool horizontal = horizontal_main(flex_direction.read());
    const FlexAvailableExtent indefinite{};
    resolve_pairs(indefinite);
    if (!is_alive()) {
        return 0.0;
    }
    const double gap = std::max(0.0, resolve_length_percentage(column_gap.read(), indefinite, container_font_));
    double sum = 0.0;
    double largest = 0.0;
    std::size_t counted = 0U;
    for (std::size_t item = 0U; item < children_.size(); ++item) {
        Control& child = *children_[item];
        const FontRelativeBasis& font = item_fonts_[item];
        FlexItemLayout layout = record_for(child);
        layout_style_property::transfer_aspect_ratio(layout.aspect_ratio, layout.width, layout.height, 0.0, false,
                                                     0.0, false, font);
        double width = 0.0;
        if (definite_size(layout.width, indefinite)) {
            width = definite_size_value(layout.width, indefinite, font);
        } else {
            const AvailableExtent query = minimum ? min_content_extent() : max_content_extent();
            width = child.measure_for_layout(LayoutConstraint{query, max_content_extent()}).width;
            if (!is_alive()) {
                return 0.0;
            }
        }
        const Size control_minimum = child.minimum_size.read();
        const Size control_maximum = child.maximum_size.read();
        const double low =
            std::max(resolve_minimum(layout.min_width, indefinite, width, width, font), control_minimum.width);
        const double high = std::min(resolve_maximum(layout.max_width, indefinite, width, width, font),
                                     maximum_or_unbounded(control_maximum.width));
        double clamped = std::max(low, std::min(width, high));
        const Insets margin = child.margin.read();
        const OperatorItem* const operated = has_operators() ? operator_item(child) : nullptr;
        if (horizontal && operated != nullptr && (*operated).role == PairRole::lead) {
            clamped = std::max(clamped, lead_width_ - margin.left - margin.right);
        }
        const double outer = clamped + margin.left + margin.right + lead_inset_of(item);
        sum += outer;
        largest = std::max(largest, outer);
        ++counted;
    }
    if (counted == 0U) {
        return 0.0;
    }
    // A row lays its items side by side (a wrapping row's narrowest is its
    // widest item); a column's width is its widest item.
    if (!horizontal) {
        return largest;
    }
    if (minimum && flex_wrap.read() != FlexWrap::nowrap) {
        return largest;
    }
    const double gaps = gap * static_cast<double>(counted - 1U);
    return sum + gaps;
}

Size FlexPanel::measure_intrinsic(const LayoutConstraint& constraint) {
    // Laid out as contents, the panel has no box: its children are its
    // parent's items.
    if (laid_out_as_contents()) {
        return {};
    }
    const Insets inset = padding.read();
    const double horizontal_padding = inset.left + inset.right;
    const double vertical_padding = inset.top + inset.bottom;
    const Rect requested = requested_bounds();

    // The border-box width: definite; filled or requested when the panel
    // is not auto-sized; otherwise from the content (fit-content for at
    // most).
    double width = 0.0;
    const AvailableExtentKind width_kind = constraint.width.kind;
    if (width_kind == AvailableExtentKind::definite) {
        width = constraint.width.extent.value();
    } else if (width_kind == AvailableExtentKind::at_most && !auto_size.read()) {
        const double available = constraint.width.extent.value();
        width = requested.width > 0.0 ? std::min(requested.width, available) : available;
    } else if (width_kind == AvailableExtentKind::min_content) {
        width = intrinsic_content_width(true) + horizontal_padding;
    } else if (width_kind == AvailableExtentKind::max_content) {
        width = intrinsic_content_width(false) + horizontal_padding;
    } else {
        const double available = constraint.width.extent.value();
        const double largest = intrinsic_content_width(false) + horizontal_padding;
        const double smallest = intrinsic_content_width(true) + horizontal_padding;
        width = std::min(largest, std::max(smallest, available));
    }
    if (!is_alive()) {
        return {};
    }

    double height = 0.0;
    const AvailableExtentKind height_kind = constraint.height.kind;
    if (height_kind == AvailableExtentKind::definite) {
        height = constraint.height.extent.value();
    } else if (height_kind == AvailableExtentKind::at_most && !auto_size.read()) {
        const double available = constraint.height.extent.value();
        height = requested.height > 0.0 ? std::min(requested.height, available) : available;
    } else {
        SolveRequest request{};
        request.width = FlexAvailableExtent{std::max(0.0, width - horizontal_padding), true};
        request.height = FlexAvailableExtent{};
        const Size used = solve(request, workspace_);
        if (!is_alive()) {
            return {};
        }
        height = used.height + vertical_padding;
        if (height_kind == AvailableExtentKind::at_most) {
            height = std::min(height, constraint.height.extent.value());
        }
    }
    const Size minimum = minimum_size.read();
    const Size maximum = maximum_size.read();
    width = std::min(std::max(width, minimum.width), maximum_or_unbounded(maximum.width));
    height = std::min(std::max(height, minimum.height), maximum_or_unbounded(maximum.height));
    const Size measured{width, height};
    return measured;
}

// Legacy measure(Size) callers (the Windows Forms containers, Dock/Anchor)
// ask as an at-most constraint.
Size FlexPanel::measure(Size available) {
    const double width = std::isfinite(available.width) ? available.width : practical_unbounded_extent;
    const double height = std::isfinite(available.height) ? available.height : practical_unbounded_extent;
    const Size bounded{std::clamp(width, 0.0, practical_unbounded_extent),
                       std::clamp(height, 0.0, practical_unbounded_extent)};
    return detail::call_out_last_to(&FlexPanel::measure_intrinsic, *this, layout_constraint_at_most(bounded));
}

// The panel's baselines at the border-box `width` (CSS Flexbox 8.5), from
// one solve at that width into the measure workspace; the children answer
// from their measure caches. Kept while the measure generation and the
// width hold, so a parent asking the first and then the last solves once.
// recursion-bound: maximum_control_tree_depth; stack 160 bytes per level
void FlexPanel::solve_baselines(double width) {
    const std::uint64_t generation = measure_generation();
    if (baseline_entry_.valid && baseline_entry_.width == width && baseline_entry_.generation == generation) {
        return;
    }
    baseline_entry_ = BaselineEntry{};
    const Insets inset = padding.read();
    SolveRequest request{};
    request.width = FlexAvailableExtent{std::max(0.0, width - inset.left - inset.right), true};
    request.height = FlexAvailableExtent{};
    static_cast<void>(solve(request, workspace_));
    if (!is_alive()) {
        return;
    }
    const BorrowedSpan<FlexLine> lines = workspace_.lines();
    const BorrowedSpan<std::uint32_t> order = workspace_.order();
    const BorrowedSpan<FlexItemResult> results = workspace_.items();
    if (lines.empty() || results.size() != children_.size() || crosses_.size() != children_.size()) {
        baseline_entry_ = BaselineEntry{width, generation, {}, {}, true};
        return;
    }
    const bool horizontal = horizontal_main(flex_direction.read());
    // The first line's baseline set: in a row, the shared baseline of its
    // items that align by baseline; otherwise its startmost item's own
    // baseline, or one synthesized from that item's border box bottom.
    const FlexLine& first_line = lines[0];
    stxlib::Optional<double> first{};
    if (horizontal) {
        for (std::uint32_t position = first_line.first; position < first_line.first + first_line.count; ++position) {
            const std::uint32_t index = order[position];
            const FlexItemLayout& layout = record_for(*children_[index]);
            const LayoutAlignment self = layout.align_self == LayoutAlignment::automatic ? align_items.read() : layout.align_self;
            if (self == LayoutAlignment::baseline && !std::isnan(crosses_[index].baseline)) {
                first.set(inset.top + results[index].bounds.y + crosses_[index].baseline);
                break;
            }
        }
    }
    if (first.absent() && first_line.count > 0U) {
        const std::uint32_t index = order[first_line.first];
        const Rect bounds = results[index].bounds;
        stxlib::Optional<double> own{};
        if (horizontal && !std::isnan(crosses_[index].baseline)) {
            own.set(crosses_[index].baseline);
        } else {
            own = (*children_[index]).first_baseline(bounds.width);
            if (!is_alive()) {
                return;
            }
        }
        const double item_baseline = own.present() ? *own.value() : bounds.height;
        first.set(inset.top + bounds.y + item_baseline);
    }
    // The last line's: its endmost item's last baseline, or its border box
    // bottom.
    const FlexLine& last_line = lines[lines.size() - 1U];
    stxlib::Optional<double> last{};
    if (last_line.count > 0U) {
        const std::uint32_t index = order[last_line.first + last_line.count - 1U];
        const Rect bounds = results[index].bounds;
        const stxlib::Optional<double> own = (*children_[index]).last_baseline(bounds.width);
        if (!is_alive()) {
            return;
        }
        const double item_baseline = own.present() ? *own.value() : bounds.height;
        last.set(inset.top + bounds.y + item_baseline);
    }
    baseline_entry_ = BaselineEntry{width, generation, first, last, true};
}

// recursion-bound: maximum_control_tree_depth; stack 32 bytes per level
stxlib::Optional<double> FlexPanel::first_baseline(double width) {
    solve_baselines(width);
    const stxlib::Optional<double> first = baseline_entry_.first;
    return first;
}

// recursion-bound: maximum_control_tree_depth; stack 32 bytes per level
stxlib::Optional<double> FlexPanel::last_baseline(double width) {
    solve_baselines(width);
    const stxlib::Optional<double> last = baseline_entry_.last;
    return last;
}

DisplayKind FlexPanel::inline_display() const noexcept { return DisplayKind::inline_flex; }

void FlexPanel::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    // Laid out as contents, its parent places its children.
    if (laid_out_as_contents()) {
        if (geometry_.clear_shapes(*this)) {
            invalidate(Dirty::paint);
        }
        return;
    }
    forget_departed_children();
    const Insets inset = padding.read();
    const Size client{final_bounds.width, final_bounds.height};
    Size available = client;
    // With auto_scroll, the bars a content overflow needs narrow the
    // viewport; lay out against it until the two settle (at most three
    // passes, as FlowLayoutPanelCompat).
    // The scroll extent is every item's margin box, on both axes, whatever
    // the direction and wrap: lines wrapped below the viewport, a nowrap
    // line running past it, and content a reversed axis pushes past the
    // content box's start (moved inside by overflow_shift_).
    overflow_shift_ = Point{};
    if (auto_scroll.read()) {
        for (std::int32_t pass = 0; pass < 3; ++pass) {
            SolveRequest request{};
            request.width = FlexAvailableExtent{std::max(0.0, available.width - inset.left - inset.right), true};
            request.height = FlexAvailableExtent{std::max(0.0, available.height - inset.top - inset.bottom), true};
            const Size used = solve(request, arranged_);
            if (!is_alive()) {
                return;
            }
            const Rect items = content_margin_bounds(arranged_);
            const double low_x = std::min(0.0, items.x);
            const double low_y = std::min(0.0, items.y);
            const double high_x = std::max(used.width, items.x + items.width);
            const double high_y = std::max(used.height, items.y + items.height);
            overflow_shift_ = Point{-low_x, -low_y};
            const Size extra = auto_scroll_margin.read();
            const Size content{high_x - low_x + inset.left + inset.right + extra.width,
                               high_y - low_y + inset.top + inset.bottom + extra.height};
            arrange_scroll_viewport(client, content);
            const Rect viewport = scroll_snapshot().viewport_rectangle;
            const Size next{viewport.width, viewport.height};
            if (next == available) {
                break;
            }
            available = next;
        }
        // Keep the view on the same content when the shift changes (and on
        // the main-axis start at first): the position moves with the shift,
        // clamped to the range the viewport just set. This arrange places
        // the items at that position now, so it asks for no further arrange
        // (place_scroll_in_arrange): content overflowing a mirrored or
        // reversed axis past the start no longer scrolls the panel inside
        // its own arrange (scroll_in_own_arrange).
        const Point moved{overflow_shift_.x - scrolled_shift_.x, overflow_shift_.y - scrolled_shift_.y};
        scrolled_shift_ = overflow_shift_;
        if (moved != Point{}) {
            const Point position = scroll_position();
            static_cast<void>(place_scroll_in_arrange(Point{position.x + moved.x, position.y + moved.y}));
            if (!is_alive()) {
                return;
            }
        }
    } else {
        scrolled_shift_ = Point{};
        arrange_scroll_viewport(client, client);
    }
    SolveRequest request{};
    request.width = FlexAvailableExtent{std::max(0.0, available.width - inset.left - inset.right), true};
    request.height = FlexAvailableExtent{std::max(0.0, available.height - inset.top - inset.bottom), true};
    request.assign = true;
    static_cast<void>(solve(request, arranged_));
    if (!is_alive()) {
        return;
    }
    place_absolute_children(client);
}

void FlexPanel::on_paint(Painter& painter, Rect local_damage) {
    // Laid out as contents, the panel has no box to paint.
    if (laid_out_as_contents()) {
        return;
    }
    ScrollableControl::on_paint(painter, local_damage);
    if (!geometry_.paints()) {
        return;
    }
    // The geometry is the panel's own parts, behind its children, which
    // paint after this (layout study 9.5, settle step 5).
    const Rect viewport = scroll_snapshot().viewport_rectangle;
    painter.save();
    painter.clip_rect(viewport);
    geometry_.paint(painter, *this, geometry_client_offset(*this));
    painter.restore();
}

void FlexPanel::place_absolute_children(Size client) {
    if (absolute_children_.empty()) {
        if (registered_dependencies_) {
            set_containing_block_dependencies({});
        }
        registered_dependencies_ = false;
        return;
    }
    const out_of_flow::ContainingBlock block = out_of_flow::resolve_containing_block(*this);
    out_of_flow::fill_dependency_path(*this, block, dependency_path_);
    set_containing_block_dependencies(dependency_path_);
    registered_dependencies_ = true;
    out_of_flow::AbsoluteContainer container{};
    container.padding = padding.read();
    container.size = client;
    container.scroll = scroll_position();
    container.direction = effective_layout_direction();
    container.scale = surface_scale();
    for (const Control::Ptr& child : absolute_children_) {
        if (!current_item(child)) {
            continue;
        }
        // The block holds its ancestor, so a measure callback that changes
        // the tree leaves it readable; such a change is laid out by the
        // next pass.
        note_containing_block(*child, *block.ancestor);
        const out_of_flow::AbsoluteItem item = out_of_flow::absolute_item(record_for(*child));
        const Rect slot = out_of_flow::place_absolute_child(*child, item, block, container);
        if (!is_alive()) {
            return;
        }
        if (!current_item(child)) {
            continue;
        }
        publish_item_slot(child, slot);
    }
}

ItemPositioning FlexPanel::item_positioning(const Control& child) const noexcept {
    if (child.parent().get() != this) {
        return ItemPositioning{};
    }
    return record_for(child).positioning;
}

bool FlexPanel::measures_children_in_arrange() const noexcept {
    return true;
}

SemanticDescriptor FlexPanel::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::group;
    descriptor.name = accessible_name.read();
    descriptor.description = accessible_description.read();
    descriptor.exposed = !descriptor.name.empty() || !descriptor.description.empty();
    return descriptor;
}

const ControlAnatomy& FlexPanel::anatomy() const noexcept {
    return flex_panel_anatomy;
}

namespace {

// The container settings as one CSS inline style text: a hand table entry
// (extra_entries) over the panel's settings.
constexpr PropertySpec flex_panel_style_spec{
    .name = "style",
    .kind = BindingValueKind::text,
    .category = "Layout",
    .description = "CSS inline layout with flex direction, wrapping, alignment and gaps; lines between rows and columns are seams.",
    .default_value = PropertyDefault::text(""),
    .effects = invalidation::bounds,
    .bindable = false,
};

} // namespace

// property_codemod begin FlexPanel (tools/property_families/flex_panel.json; generated, do not edit)

const std::array<PropertyEntry, FlexPanel::flex_panel_property_count>& FlexPanel::flex_panel_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 1U> own{{
        {"style", &describe_property<flex_panel_style_spec>,
         &read_member_entry<FlexPanel, decltype(&FlexPanel::style_property), &FlexPanel::style_property>,
         &write_member_entry<FlexPanel, decltype(&FlexPanel::set_style_property), &FlexPanel::set_style_property>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "FlexPanel's property table names a property twice");
    static const std::array<PropertyEntry, flex_panel_property_count> entries =
        join_property_tables(ScrollableControl::scrollable_control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> FlexPanel::property_table() const noexcept {
    const std::array<PropertyEntry, flex_panel_property_count>& entries = flex_panel_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void FlexPanel::prepare_write(const decltype(flex_direction)&, FlexDirection& incoming) {
    require_mutable();
    if (incoming > FlexDirection::column_reverse) {
        throw std::invalid_argument("FlexPanel flex direction is unknown");
    }
}

void FlexPanel::written(const decltype(flex_direction)&) {
    invalidate(invalidation::bounds);
}

void FlexPanel::prepare_write(const decltype(flex_wrap)&, FlexWrap& incoming) {
    require_mutable();
    if (incoming > FlexWrap::balance_reverse) {
        throw std::invalid_argument("FlexPanel flex wrap is unknown");
    }
}

void FlexPanel::written(const decltype(flex_wrap)&) {
    invalidate(invalidation::bounds);
}

void FlexPanel::prepare_write(const decltype(justify_content)&, LayoutAlignment& incoming) {
    require_mutable();
    if (!admitted_content_alignment(incoming) || incoming > LayoutAlignment::space_evenly) {
        throw std::invalid_argument("FlexPanel justify-content admits no such value");
    }
}

void FlexPanel::written(const decltype(justify_content)&) {
    invalidate(invalidation::bounds);
}

void FlexPanel::prepare_write(const decltype(align_content)&, LayoutAlignment& incoming) {
    require_mutable();
    if (!admitted_content_alignment(incoming) || incoming > LayoutAlignment::space_evenly) {
        throw std::invalid_argument("FlexPanel align-content admits no such value");
    }
}

void FlexPanel::written(const decltype(align_content)&) {
    invalidate(invalidation::bounds);
}

void FlexPanel::prepare_write(const decltype(align_items)&, LayoutAlignment& incoming) {
    require_mutable();
    if (!admitted_items_alignment(incoming)) {
        throw std::invalid_argument("FlexPanel align-items admits no such value");
    }
}

void FlexPanel::written(const decltype(align_items)&) {
    invalidate(invalidation::bounds);
}

void FlexPanel::prepare_write(const decltype(row_gap)&, LengthPercentage& incoming) {
    require_mutable();
    if (!admitted_gap(incoming)) {
        throw std::invalid_argument("FlexPanel row gap must be finite and nonnegative");
    }
    layout_style_property::require_held(incoming, style_expressions_, "FlexPanel row gap");
}

void FlexPanel::written(const decltype(row_gap)&) {
    invalidate(invalidation::bounds);
}

void FlexPanel::prepare_write(const decltype(column_gap)&, LengthPercentage& incoming) {
    require_mutable();
    if (!admitted_gap(incoming)) {
        throw std::invalid_argument("FlexPanel column gap must be finite and nonnegative");
    }
    layout_style_property::require_held(incoming, style_expressions_, "FlexPanel column gap");
}

void FlexPanel::written(const decltype(column_gap)&) {
    invalidate(invalidation::bounds);
}

// property_codemod end FlexPanel

// The slots are offset by the exact scroll position (publish_slots).
Point FlexPanel::scrolled_slot_shift(const Point position) const noexcept {
    return Point{-position.x, -position.y};
}

} // namespace gui_forms
