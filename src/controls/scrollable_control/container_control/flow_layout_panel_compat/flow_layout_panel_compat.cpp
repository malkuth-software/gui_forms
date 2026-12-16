#include "../../../../core/binding/property_table/local_entries.hpp"
#include "../../../../core/collections/array.hpp"
#include "gui_forms/controls/flow_layout_panel_compat.hpp"
#include "../container_layout_utilities.hpp"
#include "../../scrollable_anatomy.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "flow_layout_panel_compat_ic_checks.hpp"
#include "gui_forms/layout/types/layout_types.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string>
#include <utility>

namespace gui_forms {
namespace ic = detail::ic::flow_layout_panel_compat;

using namespace container_layout_detail;

namespace {

PropertyDescriptor flow_break_descriptor() {
    PropertyDescriptor descriptor{"flow_break", BindingValueKind::boolean, "Layout",
                                  "Whether the flow continues on a new line after this child.", BindingValue{false},
                                  invalidation::bounds};
    // The write is the child view's assignment (generated forms assign it).
    descriptor.assignable_member = true;
    return descriptor;
}

const PropertyDescriptor& describe_flow_break() {
    static const PropertyDescriptor descriptor =
        property_table_descriptor(flow_break_descriptor(), PropertyOperations{true, true, false, false});
    return descriptor;
}

BindingValue read_flow_break(const Component& container, const Control& child) {
    const FlowLayoutPanelCompat& flow = static_cast<const FlowLayoutPanelCompat&>(container);
    const bool value = flow.flow_break[child].read();
    return BindingValue{value};
}

void write_flow_break(Component& container, const Control& child, const BindingValue& value) {
    FlowLayoutPanelCompat& flow = static_cast<FlowLayoutPanelCompat&>(container);
    flow.flow_break[child] = std::get<bool>(value);
}

constexpr stx::Array<PropertyEnumChoiceSpec, 4U> flow_direction_enum_choices{{{"left_to_right", 0}, {"right_to_left", 1}, {"top_down", 2}, {"bottom_up", 3}}};
constexpr PropertyEnumerationSpec flow_direction_enum_spec{"flow_direction", flow_direction_enum_choices, false};
constexpr PropertyEnumerationSource flow_direction_enum = &property_enumeration<flow_direction_enum_spec>;

std::shared_ptr<const PropertyEnumDescriptor> main_alignment_enum() {
    static const std::shared_ptr<const PropertyEnumDescriptor> value =
        gui_forms::detail::make_library_shared<const PropertyEnumDescriptor>(PropertyEnumDescriptor{
            "flow_main_alignment",
            {{"start", 0}, {"center", 1}, {"end", 2}, {"space_between", 3}, {"space_around", 4}, {"space_evenly", 5}},
            false});
    return value;
}

constexpr stx::Array<PropertyEnumChoiceSpec, 4U> cross_alignment_enum_choices{{{"start", 0}, {"center", 1}, {"end", 2}, {"stretch", 3}}};
constexpr PropertyEnumerationSpec cross_alignment_enum_spec{"flow_cross_alignment", cross_alignment_enum_choices, false};
constexpr PropertyEnumerationSource cross_alignment_enum = &property_enumeration<cross_alignment_enum_spec>;

} // namespace

FlowLayoutPanelCompat::FlowLayoutPanelCompat(StableId stable_id)
    : ContainerControl(std::move(stable_id)) {}

const std::array<ChildPropertyEntry, FlowLayoutPanelCompat::flow_child_property_count>&
FlowLayoutPanelCompat::flow_child_property_entries() noexcept {
    static constexpr std::array<ChildPropertyEntry, flow_child_property_count> entries{{
        {"flow_break", &describe_flow_break, &read_flow_break, &write_flow_break, nullptr, nullptr},
    }};
    static_assert(property_names_distinct(entries), "FlowLayoutPanelCompat's child table names a property twice");
    return entries;
}

std::span<const ChildPropertyEntry> FlowLayoutPanelCompat::child_property_table() const noexcept {
    const std::array<ChildPropertyEntry, flow_child_property_count>& entries = flow_child_property_entries();
    return std::span<const ChildPropertyEntry>(entries);
}

void FlowLayoutPanelCompat::prepare_write(
    const ChildPropertyView<bool, FlowBreakCapability<FlowLayoutPanelCompat>>& property, const Control& child,
    bool& incoming) const {
    static_cast<void>(property);
    static_cast<void>(incoming);
    require_mutable();
    require_direct_child(child);
}

void FlowLayoutPanelCompat::written(
    const ChildPropertyView<bool, FlowBreakCapability<FlowLayoutPanelCompat>>& property, const Control& child) {
    static_cast<void>(property);
    static_cast<void>(child);
    invalidate(invalidation::bounds);
}

bool FlowLayoutPanelCompat::replace_flow_break(const Control& child, bool value) {
    const std::uint64_t id = child.runtime_id().value;
    if (recorded_flow_break(id) == value) {
        return false;
    }
    records_[id].flow_break = value;
    erase_default_record(id);
    return true;
}

bool FlowLayoutPanelCompat::stored_flow_break(const Control& child) const {
    require_direct_child(child);
    const bool value = recorded_flow_break(child.runtime_id().value);
    return value;
}

bool FlowLayoutPanelCompat::recorded_flow_break(std::uint64_t id) const noexcept {
    const ItemMap::const_iterator found = records_.find(id);
    const bool value = found != records_.end() && (*found).second.flow_break;
    return value;
}

void FlowLayoutPanelCompat::child_leaving(const Control& child) noexcept {
    records_.erase(child.runtime_id().value);
}

void FlowLayoutPanelCompat::erase_default_record(std::uint64_t id) {
    const ItemMap::iterator found = records_.find(id);
    if (found == records_.end()) {
        return;
    }
    if (!(*found).second.flow_break && (*found).second.grow == 0.0) {
        records_.erase(found);
    }
}

void FlowLayoutPanelCompat::set_flex_grow(const Control& child, double grow) {
    require_mutable();
    if (child.parent().get() != this || !child.is_alive()) {
        throw std::invalid_argument(
            "FlowLayoutPanelCompat flex grow requires a live direct child");
    }
    if (!std::isfinite(grow) || grow < 0.0 || grow > 1024.0) {
        throw std::invalid_argument(
            "FlowLayoutPanelCompat flex grow must be finite and between zero and 1024");
    }
    const std::uint64_t id = child.runtime_id().value;
    if (flex_grow(child) == grow) {
        return;
    }
    records_[id].grow = grow;
    erase_default_record(id);
    invalidate(invalidation::bounds);
}

double FlowLayoutPanelCompat::flex_grow(const Control& child) const {
    if (child.parent().get() != this || !child.is_alive()) {
        return 0.0;
    }
    const ItemMap::const_iterator found = records_.find(child.runtime_id().value);
    return found == records_.end() ? 0.0 : (*found).second.grow;
}

// Drops the records of children that have left, by marking the live ones
// with this pass's number (no per-pass set).
void FlowLayoutPanelCompat::reconcile_records(std::uint64_t pass) {
    if (records_.empty()) {
        return;
    }
    for (const Control::Ptr& child : children()) {
        if (!child || !(*child).is_alive() || (*child).parent().get() != this) {
            continue;
        }
        const ItemMap::iterator found = records_.find((*child).runtime_id().value);
        if (found != records_.end()) {
            (*found).second.seen_pass = pass;
        }
    }
    ItemMap::iterator entry = records_.begin();
    while (entry != records_.end()) {
        if ((*entry).second.seen_pass != pass) {
            entry = records_.erase(entry);
        } else {
            ++entry;
        }
    }
}

namespace {

// Where a line's first item starts along the line, and the extra space
// between items, for `count` items with `free` space left over.
struct MainPlacement final {
    double origin{};
    double spacing{};
};

MainPlacement place_along(FlowMainAlignment alignment, double free, std::size_t count) noexcept {
    MainPlacement placement{};
    switch (alignment) {
    case FlowMainAlignment::start:
        return placement;
    case FlowMainAlignment::center:
        placement.origin = free * 0.5;
        return placement;
    case FlowMainAlignment::end:
        placement.origin = free;
        return placement;
    case FlowMainAlignment::space_between:
        if (count > 1U) {
            placement.spacing = free / static_cast<double>(count - 1U);
        }
        return placement;
    case FlowMainAlignment::space_around:
        if (count != 0U) {
            placement.spacing = free / static_cast<double>(count);
            placement.origin = placement.spacing * 0.5;
        }
        return placement;
    case FlowMainAlignment::space_evenly:
        if (count != 0U) {
            placement.spacing = free / static_cast<double>(count + 1U);
            placement.origin = placement.spacing;
        }
        return placement;
    }
    // An alignment outside the enumeration packs the line at its start.
    return placement;
}

// Where an item starts across its line and how much of the line it takes:
// its `desired` extent, or the line less its `margin` when stretched.
// `item` is its desired extent with margins.
struct CrossPlacement final {
    double origin{};
    double extent{};
};

CrossPlacement place_across(FlowCrossAlignment alignment, double line, double item,
                            double desired, double margin) noexcept {
    CrossPlacement placement{0.0, desired};
    switch (alignment) {
    case FlowCrossAlignment::start:
        return placement;
    case FlowCrossAlignment::center:
        placement.origin = std::max(0.0, line - item) * 0.5;
        return placement;
    case FlowCrossAlignment::end:
        placement.origin = std::max(0.0, line - item);
        return placement;
    case FlowCrossAlignment::stretch:
        placement.extent = std::max(0.0, line - margin);
        return placement;
    }
    // An alignment outside the enumeration keeps the item at the line's start.
    return placement;
}

} // namespace

Size FlowLayoutPanelCompat::layout_children(Size available, bool assign) {
    if (workspace_busy_) {
        // A child's measure laid this panel out again inside a pass: the
        // nested pass takes its own storage, so the outer pass's survives.
        Workspace nested{};
        const Size nested_size = layout_pass(available, assign, nested);
        return nested_size;
    }
    workspace_busy_ = true;
    struct Release final {
        bool& busy;
        ~Release() { busy = false; }
    } release{workspace_busy_};
    const Size size = layout_pass(available, assign, workspace_);
    return size;
}

Size FlowLayoutPanelCompat::layout_pass(Size available, bool assign, Workspace& workspace) {
    reconcile_records(++pass_);
    const Insets inset = padding.read();
    const Size inner{std::max(0.0, available.width - horizontal_extent(inset)),
                     std::max(0.0, available.height - vertical_extent(inset))};
    const bool right_to_left = effective_layout_direction() == LayoutDirection::right_to_left;
    const bool horizontal = flow_direction.read() == FlowDirection::left_to_right ||
                            flow_direction.read() == FlowDirection::right_to_left;
    const double main_limit = horizontal ? inner.width : inner.height;
    const double cross_limit = horizontal ? inner.height : inner.width;
    const double main_spacing = horizontal ? item_spacing.read().width
                                           : item_spacing.read().height;
    const double cross_spacing = horizontal ? item_spacing.read().height
                                            : item_spacing.read().width;

    // The children, held for the pass: a measure callback may change the
    // tree, so each is revalidated after it is measured.
    const Control::ChildView all = children();
    workspace.retained.assign(all.begin(), all.end());
    workspace.items.clear();
    workspace.items.reserve(workspace.retained.size());
    workspace.lines.clear();
    FlowLine line{};
    for (const Control::Ptr& child : workspace.retained) {
        if (!child || !is_current_layout_child(child) || !(*child).visible.read()) {
            continue;
        }
        const Size desired = preferred_child_size(child, inner);
        if (!is_alive()) {
            return {};
        }
        if (!is_current_layout_child(child) || !(*child).visible.read()) {
            continue;
        }
        const bool break_after = recorded_flow_break((*child).runtime_id().value);
        const FlowItem item{child, desired, (*child).margin.read(), flex_grow(*child), break_after};
        const double item_main = horizontal
            ? horizontal_extent(item.margin) + item.desired.width
            : vertical_extent(item.margin) + item.desired.height;
        const double item_cross = horizontal
            ? vertical_extent(item.margin) + item.desired.height
            : horizontal_extent(item.margin) + item.desired.width;
        const double preceding_spacing = line.count == 0U ? 0.0 : main_spacing;
        if (line.count != 0U && wrap_contents.read() &&
            line.main + preceding_spacing + item_main > main_limit) {
            workspace.lines.push_back(line);
            line = FlowLine{workspace.items.size(), 0U, 0.0, 0.0};
        }
        if (line.count != 0U) {
            line.main += main_spacing;
        }
        line.main += item_main;
        line.cross = std::max(line.cross, item_cross);
        workspace.items.push_back(item);
        ++line.count;
        if (item.break_after) {
            workspace.lines.push_back(line);
            line = FlowLine{workspace.items.size(), 0U, 0.0, 0.0};
        }
    }
    if (line.count != 0U) {
        workspace.lines.push_back(line);
    }
    // The items are held by the workspace now; the snapshot's references
    // are not needed past this point.
    workspace.retained.clear();

    double cross_origin = 0.0;
    double content_main = 0.0;
    for (std::size_t line_index = 0U; line_index < workspace.lines.size(); ++line_index) {
        const FlowLine& current = workspace.lines[line_index];
        const std::span<const FlowItem> line_items =
            std::span<const FlowItem>(workspace.items).subspan(current.first, current.count);
        const double available_main = std::max(0.0, main_limit - current.main);
        double total_grow = 0.0;
        for (const FlowItem& item : line_items) {
            total_grow += item.grow;
        }
        const double free_main = assign && total_grow > 0.0
            ? 0.0 : available_main;
        const MainPlacement main_placement =
            place_along(main_alignment.read(), free_main, line_items.size());
        double main_origin = main_placement.origin;
        const double distributed_spacing = main_placement.spacing;
        const double line_cross = assign && workspace.lines.size() == 1U
            ? cross_limit : current.cross;
        for (std::size_t item_index = 0U; item_index < line_items.size();
             ++item_index) {
            const FlowItem& item = line_items[item_index];
            if (item_index != 0U) {
                main_origin += main_spacing + distributed_spacing;
            }
            const double item_cross = horizontal
                ? vertical_extent(item.margin) + item.desired.height
                : horizontal_extent(item.margin) + item.desired.width;
            const double desired_cross = horizontal
                ? item.desired.height : item.desired.width;
            const double margin_cross = horizontal
                ? vertical_extent(item.margin) : horizontal_extent(item.margin);
            const double assigned_main = (horizontal
                ? item.desired.width : item.desired.height) +
                (assign && total_grow > 0.0
                    ? available_main * item.grow / total_grow : 0.0);
            const CrossPlacement cross_placement = place_across(
                cross_alignment.read(), line_cross, item_cross, desired_cross, margin_cross);
            const double cross_item_origin = cross_placement.origin;
            const double assigned_cross = cross_placement.extent;
            Rect slot;
            if (horizontal) {
                slot.width = assigned_main;
                slot.height = assigned_cross;
                slot.y = inset.top + cross_origin + cross_item_origin +
                         item.margin.top;
                if (flow_direction.read() == FlowDirection::left_to_right) {
                    slot.x = inset.left + main_origin + item.margin.left;
                } else {
                    slot.x = inset.left + inner.width - main_origin -
                             item.margin.right - assigned_main;
                }
                main_origin += horizontal_extent(item.margin) + assigned_main;
            } else {
                slot.width = assigned_cross;
                slot.height = assigned_main;
                slot.x = inset.left + cross_origin + cross_item_origin +
                         item.margin.left;
                if (flow_direction.read() == FlowDirection::top_down) {
                    slot.y = inset.top + main_origin + item.margin.top;
                } else {
                    slot.y = inset.top + inner.height - main_origin -
                             item.margin.bottom - assigned_main;
                }
                main_origin += vertical_extent(item.margin) + assigned_main;
            }
            if (assign && is_current_layout_child(item.control)) {
                // Right to left mirrors the scrolled slot about the
                // viewport, once, at output.
                const Point offset = scroll_position();
                slot.x -= offset.x;
                slot.y -= offset.y;
                if (right_to_left) {
                    slot.x = available.width - slot.x - slot.width;
                }
                set_child_layout(item.control, slot);
            }
        }
        content_main = std::max(content_main, current.main);
        cross_origin += current.cross;
        if (line_index + 1U < workspace.lines.size()) {
            cross_origin += cross_spacing;
        }
    }
    // Releases the pass's references to the children; the capacity stays.
    workspace.items.clear();
    const Size content = horizontal ? Size{content_main, cross_origin}
                                    : Size{cross_origin, content_main};
    return {content.width + horizontal_extent(inset),
            content.height + vertical_extent(inset)};
}

Size FlowLayoutPanelCompat::measure(Size available) {
    available = {std::max(0.0, available.width),
                 std::max(0.0, available.height)};
    if (auto_size.read()) {
        Size desired = layout_children(available, false);
        if (auto_size_mode.read() == AutoSizeMode::grow_only) {
            const Rect requested = requested_bounds();
            desired.width = std::max(desired.width, requested.width);
            desired.height = std::max(desired.height, requested.height);
        }
        Size result{std::min(available.width, desired.width),
                    std::min(available.height, desired.height)};
        const Size minimum = minimum_size.read();
        const Size maximum = maximum_size.read();
        result.width = std::max(result.width, minimum.width);
        result.height = std::max(result.height, minimum.height);
        if (maximum.width > 0.0) {
            result.width = std::min(result.width, maximum.width);
        }
        if (maximum.height > 0.0) {
            result.height = std::min(result.height, maximum.height);
        }
        return result;
    }
    const Rect requested = requested_bounds();
    return {std::min(available.width,
                     requested.width > 0.0 ? requested.width : available.width),
            std::min(available.height,
                     requested.height > 0.0 ? requested.height : available.height)};
}

// Without auto-size the measure echoes its offer; the least is what the
// children's layout needs offered nothing on the asked axis, the other
// axis at its offer (layout_children measures, assigns nothing).
Size FlowLayoutPanelCompat::measure_intrinsic(const LayoutConstraint& constraint) {
    const Size measured = ContainerControl::measure_intrinsic(constraint);
    const Size offer = measure_available_size(constraint);
    Size least{};
    if (constraint.width.kind == AvailableExtentKind::min_content && unconstrained_extent(measured.width)) {
        least.width = layout_children(Size{0.0, offer.height}, false).width;
        if (!is_alive()) {
            return measured;
        }
    }
    if (constraint.height.kind == AvailableExtentKind::min_content && unconstrained_extent(measured.height)) {
        least.height = layout_children(Size{offer.width, 0.0}, false).height;
        if (!is_alive()) {
            return measured;
        }
    }
    return min_content_within(constraint, measured, least);
}

void FlowLayoutPanelCompat::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    const Size client{final_bounds.width, final_bounds.height};
    Size available = client;
    // A vertical bar can cause another wrapped row. Re-measure against the
    // viewport until the two scrollbar decisions settle (at most three passes).
    for (std::int32_t pass = 0; pass < 3; ++pass) {
        Size content = layout_children(available, false);
        if (!is_alive()) {
            return;
        }
        const Size extra = auto_scroll_margin.read();
        content.width += extra.width;
        content.height += extra.height;
        arrange_scroll_viewport(client, content);
        const Rect viewport = scroll_snapshot().viewport_rectangle;
        const Size next{viewport.width, viewport.height};
        if (next == available) {
            break;
        }
        available = next;
    }
    static_cast<void>(layout_children(available, true));
}

SemanticDescriptor FlowLayoutPanelCompat::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::group;
    descriptor.name = accessible_name.read();
    descriptor.description = accessible_description.read();
    descriptor.exposed = !descriptor.name.empty() || !descriptor.description.empty();
    return descriptor;
}

namespace {

constexpr ControlAnatomy flow_layout_panel_compat_anatomy{
    .control_id = "flow_layout_panel_compat",
    .parts = scrollable_detail::parts,
    .states = scrollable_detail::states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

const ControlAnatomy& FlowLayoutPanelCompat::anatomy() const noexcept {
    return flow_layout_panel_compat_anatomy;
}

// property_codemod begin FlowLayoutPanelCompat (tools/property_families/flow_layout_panel_compat.json; generated, do not edit)

namespace {

constexpr PropertySpec flow_layout_panel_compat_flow_direction_spec{
    .name = "flow_direction",
    .kind = BindingValueKind::enumeration,
    .category = "Layout",
    .description = "The direction children follow one another: left to right, right to left, top down or bottom up.",
    .default_value = PropertyDefault::signed_integer(0),
    .effects = invalidation::bounds,
    .enumeration = flow_direction_enum,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec flow_layout_panel_compat_wrap_contents_spec{
    .name = "wrap_contents",
    .kind = BindingValueKind::boolean,
    .category = "Layout",
    .description = "Whether a child that does not fit the rest of the line starts a new one.",
    .default_value = PropertyDefault::boolean(true),
    .effects = invalidation::bounds,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec flow_layout_panel_compat_item_spacing_spec{
    .name = "item_spacing",
    .kind = BindingValueKind::size,
    .category = "Layout",
    .description = "The space between items along a line (width) and between lines (height).",
    .default_value = PropertyDefault::size(Size{}),
    .effects = invalidation::bounds,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec flow_layout_panel_compat_main_alignment_spec{
    .name = "main_alignment",
    .kind = BindingValueKind::enumeration,
    .category = "Layout",
    .description = "How a line's items share its free space along the flow.",
    .default_value = PropertyDefault::signed_integer(0),
    .effects = invalidation::bounds,
    .enumeration = main_alignment_enum,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec flow_layout_panel_compat_cross_alignment_spec{
    .name = "cross_alignment",
    .kind = BindingValueKind::enumeration,
    .category = "Layout",
    .description = "Where an item sits across its line: start, center, end or stretched.",
    .default_value = PropertyDefault::signed_integer(0),
    .effects = invalidation::bounds,
    .enumeration = cross_alignment_enum,
    .bindable = false,
    .assignable_member = true,
};

} // namespace

PropertyType PropertyValueTraits<FlowDirection>::type() {
    return PropertyType{BindingValueKind::enumeration, false, flow_direction_enum()};
}

BindingValue PropertyValueTraits<FlowDirection>::to_binding(FlowDirection value) {
    BindingValue general = enumeration_value_to_binding(value, flow_direction_enum());
    return general;
}

FlowDirection PropertyValueTraits<FlowDirection>::from_binding(const BindingValue& value) {
    const FlowDirection typed = enumeration_value_from_binding<FlowDirection>(value);
    return typed;
}

PropertyType PropertyValueTraits<FlowMainAlignment>::type() {
    return PropertyType{BindingValueKind::enumeration, false, main_alignment_enum()};
}

BindingValue PropertyValueTraits<FlowMainAlignment>::to_binding(FlowMainAlignment value) {
    BindingValue general = enumeration_value_to_binding(value, main_alignment_enum());
    return general;
}

FlowMainAlignment PropertyValueTraits<FlowMainAlignment>::from_binding(const BindingValue& value) {
    const FlowMainAlignment typed = enumeration_value_from_binding<FlowMainAlignment>(value);
    return typed;
}

PropertyType PropertyValueTraits<FlowCrossAlignment>::type() {
    return PropertyType{BindingValueKind::enumeration, false, cross_alignment_enum()};
}

BindingValue PropertyValueTraits<FlowCrossAlignment>::to_binding(FlowCrossAlignment value) {
    BindingValue general = enumeration_value_to_binding(value, cross_alignment_enum());
    return general;
}

FlowCrossAlignment PropertyValueTraits<FlowCrossAlignment>::from_binding(const BindingValue& value) {
    const FlowCrossAlignment typed = enumeration_value_from_binding<FlowCrossAlignment>(value);
    return typed;
}

const std::array<PropertyEntry, FlowLayoutPanelCompat::flow_layout_panel_compat_property_count>& FlowLayoutPanelCompat::flow_layout_panel_compat_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 5U> own{{
        {"flow_direction", &describe_property<flow_layout_panel_compat_flow_direction_spec>,
         &read_cell_entry<FlowLayoutPanelCompat, decltype(&FlowLayoutPanelCompat::flow_direction), &FlowLayoutPanelCompat::flow_direction>,
         &write_cell_entry<FlowLayoutPanelCompat, decltype(&FlowLayoutPanelCompat::flow_direction), &FlowLayoutPanelCompat::flow_direction>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"wrap_contents", &describe_property<flow_layout_panel_compat_wrap_contents_spec>,
         &read_cell_entry<FlowLayoutPanelCompat, decltype(&FlowLayoutPanelCompat::wrap_contents), &FlowLayoutPanelCompat::wrap_contents>,
         &write_cell_entry<FlowLayoutPanelCompat, decltype(&FlowLayoutPanelCompat::wrap_contents), &FlowLayoutPanelCompat::wrap_contents>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"item_spacing", &describe_property<flow_layout_panel_compat_item_spacing_spec>,
         &read_cell_entry<FlowLayoutPanelCompat, decltype(&FlowLayoutPanelCompat::item_spacing), &FlowLayoutPanelCompat::item_spacing>,
         &write_cell_entry<FlowLayoutPanelCompat, decltype(&FlowLayoutPanelCompat::item_spacing), &FlowLayoutPanelCompat::item_spacing>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"main_alignment", &describe_property<flow_layout_panel_compat_main_alignment_spec>,
         &read_cell_entry<FlowLayoutPanelCompat, decltype(&FlowLayoutPanelCompat::main_alignment), &FlowLayoutPanelCompat::main_alignment>,
         &write_cell_entry<FlowLayoutPanelCompat, decltype(&FlowLayoutPanelCompat::main_alignment), &FlowLayoutPanelCompat::main_alignment>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"cross_alignment", &describe_property<flow_layout_panel_compat_cross_alignment_spec>,
         &read_cell_entry<FlowLayoutPanelCompat, decltype(&FlowLayoutPanelCompat::cross_alignment), &FlowLayoutPanelCompat::cross_alignment>,
         &write_cell_entry<FlowLayoutPanelCompat, decltype(&FlowLayoutPanelCompat::cross_alignment), &FlowLayoutPanelCompat::cross_alignment>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "FlowLayoutPanelCompat's property table names a property twice");
    static const std::array<PropertyEntry, flow_layout_panel_compat_property_count> entries =
        join_property_tables(ScrollableControl::scrollable_control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> FlowLayoutPanelCompat::property_table() const noexcept {
    const std::array<PropertyEntry, flow_layout_panel_compat_property_count>& entries = flow_layout_panel_compat_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void FlowLayoutPanelCompat::prepare_write(const decltype(flow_direction)&, FlowDirection&) {
    require_mutable();
}

void FlowLayoutPanelCompat::written(const decltype(flow_direction)&) {
    invalidate(invalidation::bounds);
}

void FlowLayoutPanelCompat::prepare_write(const decltype(wrap_contents)&, bool&) {
    require_mutable();
}

void FlowLayoutPanelCompat::written(const decltype(wrap_contents)&) {
    invalidate(invalidation::bounds);
}

void FlowLayoutPanelCompat::prepare_write(const decltype(item_spacing)&, Size& incoming) {
    require_mutable();
    if (!ic::admits_item_spacing(incoming)) {
        throw std::invalid_argument("FlowLayoutPanelCompat item spacing must be finite and between zero and 256");
    }
}

void FlowLayoutPanelCompat::written(const decltype(item_spacing)&) {
    invalidate(invalidation::bounds);
}

void FlowLayoutPanelCompat::prepare_write(const decltype(main_alignment)&, FlowMainAlignment& incoming) {
    require_mutable();
    if (incoming > FlowMainAlignment::space_evenly) {
        throw std::invalid_argument("FlowLayoutPanelCompat main alignment is unknown");
    }
}

void FlowLayoutPanelCompat::written(const decltype(main_alignment)&) {
    invalidate(invalidation::bounds);
}

void FlowLayoutPanelCompat::prepare_write(const decltype(cross_alignment)&, FlowCrossAlignment& incoming) {
    require_mutable();
    if (incoming > FlowCrossAlignment::stretch) {
        throw std::invalid_argument("FlowLayoutPanelCompat cross alignment is unknown");
    }
}

void FlowLayoutPanelCompat::written(const decltype(cross_alignment)&) {
    invalidate(invalidation::bounds);
}

// property_codemod end FlowLayoutPanelCompat

// The slots are offset by the exact scroll position, then mirrored about the
// viewport under right to left (the flow's output).
Point FlowLayoutPanelCompat::scrolled_slot_shift(const Point position) const noexcept {
    const bool right_to_left = effective_layout_direction() == LayoutDirection::right_to_left;
    return Point{right_to_left ? position.x : -position.x, -position.y};
}

} // namespace gui_forms
