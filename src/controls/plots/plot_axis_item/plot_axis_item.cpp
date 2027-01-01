#include "../../../core/binding/property_table/local_entries.hpp"
#include "../../../core/collections/array.hpp"
#include "gui_forms/controls/plot_axis_item.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "plot_axis_item_ic_checks.hpp"

#include <cmath>
#include <memory>
#include <stdexcept>
#include <utility>

namespace gui_forms {
namespace ic = detail::ic::plot_axis_item;

namespace {

// The PlotAxisDirection and PlotAxisScale enumerations, numbered as
// declared. Static storage; any thread may read them.
constexpr stx::Array<PropertyEnumChoiceSpec, 2U> plot_axis_direction_enum_choices{{{"horizontal", 0}, {"vertical", 1}}};
constexpr PropertyEnumerationSpec plot_axis_direction_enum_spec{"plot_axis_direction", plot_axis_direction_enum_choices, false};
constexpr PropertyEnumerationSource plot_axis_direction_enum = &property_enumeration<plot_axis_direction_enum_spec>;

constexpr stx::Array<PropertyEnumChoiceSpec, 5U> plot_axis_scale_enum_choices{{{"linear", 0}, {"log10", 1}, {"symlog", 2}, {"time", 3}, {"category", 4}}};
constexpr PropertyEnumerationSpec plot_axis_scale_enum_spec{"plot_axis_scale", plot_axis_scale_enum_choices, false};
constexpr PropertyEnumerationSource plot_axis_scale_enum = &property_enumeration<plot_axis_scale_enum_spec>;

plots::ScaleKind scale_kind(PlotAxisScale scale) noexcept {
    switch (scale) {
    case PlotAxisScale::linear:
        return plots::ScaleKind::linear;
    case PlotAxisScale::log10:
        return plots::ScaleKind::log10;
    case PlotAxisScale::symlog:
        return plots::ScaleKind::symlog;
    case PlotAxisScale::time:
        return plots::ScaleKind::time;
    case PlotAxisScale::category:
        return plots::ScaleKind::category;
    }
    return plots::ScaleKind::linear;
}

void require_finite(double value, const char* message) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(message);
    }
}

} // namespace

// The base control's record under "plot_axis_item": a type that published its base's
// record matched no `plot-axis-item` selector, as subject or ancestor.
const ControlAnatomy& PlotAxisItem::anatomy() const noexcept {
    static const ControlAnatomy own{
        .control_id = "plot_axis_item",
        .parts = base_control_anatomy().parts,
        .states = base_control_anatomy().states,
        .custom_states = base_control_anatomy().custom_states,
        .item_systems = base_control_anatomy().item_systems,
        .style_properties = base_control_anatomy().style_properties,
    };
    return own;
}

PlotAxisItem::PlotAxisItem(StableId stable_id) : Control(std::move(stable_id)) {
    focusable = false;
    tab_stop = false;
}

plots::Axis PlotAxisItem::axis_description(plots::AxisSide side) const {
    plots::Axis axis{};
    axis.kind = scale_kind(scale.read());
    axis.range = plots::PlotRange{minimum.read(), maximum.read()};
    axis.side = side;
    axis.fit = auto_fit.read() ? plots::AxisFit::once : plots::AxisFit::none;
    const double span = follow_span.read();
    axis.follow = plots::AxisFollow{span > 0.0, span};
    return axis;
}

Size PlotAxisItem::measure(Size) {
    return Size{0.0, 0.0};
}

bool PlotAxisItem::hit_test_local(Point) const {
    return false;
}

SemanticDescriptor PlotAxisItem::semantic_descriptor() const {
    // The plot publishes its axes in its own description.
    SemanticDescriptor descriptor;
    descriptor.exposed = false;
    return descriptor;
}

void PlotAxisItem::notify_plot() {
    revision_ = revision_ + 1U;
    const Control::Ptr owner = parent();
    if (owner) {
        (*owner).invalidate(Dirty::arrange | Dirty::paint | Dirty::semantics);
    }
}

// -- property hooks --------------------------------------------------------------

void PlotAxisItem::prepare_write(const decltype(direction)&, PlotAxisDirection&) {
    require_mutable();
}

void PlotAxisItem::written(const decltype(direction)&) {
    notify_plot();
}

void PlotAxisItem::prepare_write(const decltype(scale)&, PlotAxisScale&) {
    require_mutable();
}

void PlotAxisItem::written(const decltype(scale)&) {
    notify_plot();
}

void PlotAxisItem::prepare_write(const decltype(minimum)&, double& incoming) {
    require_mutable();
    require_finite(incoming, "PlotAxisItem minimum must be finite");
}

void PlotAxisItem::written(const decltype(minimum)&) {
    notify_plot();
}

void PlotAxisItem::prepare_write(const decltype(maximum)&, double& incoming) {
    require_mutable();
    require_finite(incoming, "PlotAxisItem maximum must be finite");
}

void PlotAxisItem::written(const decltype(maximum)&) {
    notify_plot();
}

void PlotAxisItem::prepare_write(const decltype(label)&, std::string&) {
    require_mutable();
}

void PlotAxisItem::written(const decltype(label)&) {
    notify_plot();
}

void PlotAxisItem::prepare_write(const decltype(auto_fit)&, bool&) {
    require_mutable();
}

void PlotAxisItem::written(const decltype(auto_fit)&) {
    notify_plot();
}

void PlotAxisItem::prepare_write(const decltype(follow_span)&, double& incoming) {
    require_mutable();
    if (!ic::admits_follow_span(incoming)) {
        throw std::invalid_argument("PlotAxisItem follow_span must be finite and not negative");
    }
}

void PlotAxisItem::written(const decltype(follow_span)&) {
    notify_plot();
}

// property_codemod begin PlotAxisItem (tools/property_families/plot_axis_item.json; generated, do not edit)

namespace {

constexpr PropertySpec plot_axis_item_direction_spec{
    .name = "direction",
    .kind = BindingValueKind::enumeration,
    .category = "Layout",
    .description = "Which way the axis runs.",
    .default_value = PropertyDefault::enumerator("plot_axis_direction", "horizontal", 0),
    .effects = Dirty::paint | Dirty::semantics,
    .enumeration = plot_axis_direction_enum,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec plot_axis_item_scale_spec{
    .name = "scale",
    .kind = BindingValueKind::enumeration,
    .category = "Appearance",
    .description = "How the axis maps values.",
    .default_value = PropertyDefault::enumerator("plot_axis_scale", "linear", 0),
    .effects = Dirty::paint | Dirty::semantics,
    .enumeration = plot_axis_scale_enum,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec plot_axis_item_minimum_spec{
    .name = "minimum",
    .kind = BindingValueKind::number,
    .category = "Behavior",
    .description = "The smallest value shown.",
    .default_value = PropertyDefault::number(0.0),
    .effects = Dirty::paint | Dirty::semantics,
    .range = PropertyRange::finite(),
    .assignable_member = true,
};

constexpr PropertySpec plot_axis_item_maximum_spec{
    .name = "maximum",
    .kind = BindingValueKind::number,
    .category = "Behavior",
    .description = "The largest value shown.",
    .default_value = PropertyDefault::number(1.0),
    .effects = Dirty::paint | Dirty::semantics,
    .range = PropertyRange::finite(),
    .assignable_member = true,
};

constexpr PropertySpec plot_axis_item_label_spec{
    .name = "label",
    .kind = BindingValueKind::text,
    .category = "Appearance",
    .description = "The axis title.",
    .default_value = PropertyDefault::text(""),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec plot_axis_item_auto_fit_spec{
    .name = "auto_fit",
    .kind = BindingValueKind::boolean,
    .category = "Behavior",
    .description = "Whether the axis fits the data.",
    .default_value = PropertyDefault::boolean(true),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec plot_axis_item_follow_span_spec{
    .name = "follow_span",
    .kind = BindingValueKind::number,
    .category = "Behavior",
    .description = "The span a following axis shows before the newest x; 0 for none.",
    .default_value = PropertyDefault::number(0.0),
    .effects = Dirty::paint | Dirty::semantics,
    .range = PropertyRange::at_least(0.0),
    .bindable = false,
    .assignable_member = true,
};

} // namespace

PropertyType PropertyValueTraits<PlotAxisDirection>::type() {
    return PropertyType{BindingValueKind::enumeration, false, plot_axis_direction_enum()};
}

BindingValue PropertyValueTraits<PlotAxisDirection>::to_binding(PlotAxisDirection value) {
    BindingValue general = enumeration_value_to_binding(value, plot_axis_direction_enum());
    return general;
}

PlotAxisDirection PropertyValueTraits<PlotAxisDirection>::from_binding(const BindingValue& value) {
    const PlotAxisDirection typed = enumeration_value_from_binding<PlotAxisDirection>(value);
    return typed;
}

PropertyType PropertyValueTraits<PlotAxisScale>::type() {
    return PropertyType{BindingValueKind::enumeration, false, plot_axis_scale_enum()};
}

BindingValue PropertyValueTraits<PlotAxisScale>::to_binding(PlotAxisScale value) {
    BindingValue general = enumeration_value_to_binding(value, plot_axis_scale_enum());
    return general;
}

PlotAxisScale PropertyValueTraits<PlotAxisScale>::from_binding(const BindingValue& value) {
    const PlotAxisScale typed = enumeration_value_from_binding<PlotAxisScale>(value);
    return typed;
}

const std::array<PropertyEntry, PlotAxisItem::plot_axis_item_property_count>& PlotAxisItem::plot_axis_item_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 7U> own{{
        {"direction", &describe_property<plot_axis_item_direction_spec>,
         &read_cell_entry<PlotAxisItem, decltype(&PlotAxisItem::direction), &PlotAxisItem::direction>,
         &write_cell_entry<PlotAxisItem, decltype(&PlotAxisItem::direction), &PlotAxisItem::direction>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"scale", &describe_property<plot_axis_item_scale_spec>,
         &read_cell_entry<PlotAxisItem, decltype(&PlotAxisItem::scale), &PlotAxisItem::scale>,
         &write_cell_entry<PlotAxisItem, decltype(&PlotAxisItem::scale), &PlotAxisItem::scale>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"minimum", &describe_property<plot_axis_item_minimum_spec>,
         &read_cell_entry<PlotAxisItem, decltype(&PlotAxisItem::minimum), &PlotAxisItem::minimum>,
         &write_cell_entry<PlotAxisItem, decltype(&PlotAxisItem::minimum), &PlotAxisItem::minimum>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"maximum", &describe_property<plot_axis_item_maximum_spec>,
         &read_cell_entry<PlotAxisItem, decltype(&PlotAxisItem::maximum), &PlotAxisItem::maximum>,
         &write_cell_entry<PlotAxisItem, decltype(&PlotAxisItem::maximum), &PlotAxisItem::maximum>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"label", &describe_property<plot_axis_item_label_spec>,
         &read_cell_entry<PlotAxisItem, decltype(&PlotAxisItem::label), &PlotAxisItem::label>,
         &write_cell_entry<PlotAxisItem, decltype(&PlotAxisItem::label), &PlotAxisItem::label>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"auto_fit", &describe_property<plot_axis_item_auto_fit_spec>,
         &read_cell_entry<PlotAxisItem, decltype(&PlotAxisItem::auto_fit), &PlotAxisItem::auto_fit>,
         &write_cell_entry<PlotAxisItem, decltype(&PlotAxisItem::auto_fit), &PlotAxisItem::auto_fit>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"follow_span", &describe_property<plot_axis_item_follow_span_spec>,
         &read_cell_entry<PlotAxisItem, decltype(&PlotAxisItem::follow_span), &PlotAxisItem::follow_span>,
         &write_cell_entry<PlotAxisItem, decltype(&PlotAxisItem::follow_span), &PlotAxisItem::follow_span>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "PlotAxisItem's property table names a property twice");
    static const std::array<PropertyEntry, plot_axis_item_property_count> entries =
        join_property_tables(Control::control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> PlotAxisItem::property_table() const noexcept {
    const std::array<PropertyEntry, plot_axis_item_property_count>& entries = plot_axis_item_property_entries();
    return std::span<const PropertyEntry>(entries);
}

// property_codemod end PlotAxisItem

} // namespace gui_forms
