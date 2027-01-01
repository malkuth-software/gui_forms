#include "../../../core/binding/property_table/local_entries.hpp"
#include "gui_forms/controls/plot_annotation_item.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "plot_annotation_item_ic_checks.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace gui_forms {
namespace ic = detail::ic::plot_annotation_item;

// The base control's record under "plot_annotation_item": a type that published its base's
// record matched no `plot-annotation-item` selector, as subject or ancestor.
const ControlAnatomy& PlotAnnotationItem::anatomy() const noexcept {
    static const ControlAnatomy own{
        .control_id = "plot_annotation_item",
        .parts = base_control_anatomy().parts,
        .states = base_control_anatomy().states,
        .custom_states = base_control_anatomy().custom_states,
        .item_systems = base_control_anatomy().item_systems,
        .style_properties = base_control_anatomy().style_properties,
    };
    return own;
}

PlotAnnotationItem::PlotAnnotationItem(StableId stable_id) : Control(std::move(stable_id)) {
    focusable = false;
    tab_stop = false;
}

Size PlotAnnotationItem::measure(Size) {
    return Size{0.0, 0.0};
}

bool PlotAnnotationItem::hit_test_local(Point) const {
    return false;
}

SemanticDescriptor PlotAnnotationItem::semantic_descriptor() const {
    // The plot reads its annotations into its own description.
    SemanticDescriptor descriptor;
    descriptor.exposed = false;
    return descriptor;
}

void PlotAnnotationItem::notify_plot() {
    const Control::Ptr owner = parent();
    if (owner) {
        (*owner).invalidate(Dirty::paint | Dirty::semantics);
    }
}

// -- property hooks --------------------------------------------------------------

void PlotAnnotationItem::prepare_write(const decltype(text)&, std::string&) {
    require_mutable();
}

void PlotAnnotationItem::written(const decltype(text)&) {
    notify_plot();
}

void PlotAnnotationItem::prepare_write(const decltype(x)&, double& incoming) {
    require_mutable();
    if (!ic::admits_x(incoming)) {
        throw std::invalid_argument("PlotAnnotationItem x must be finite");
    }
}

void PlotAnnotationItem::written(const decltype(x)&) {
    notify_plot();
}

void PlotAnnotationItem::prepare_write(const decltype(y)&, double& incoming) {
    require_mutable();
    if (!ic::admits_y(incoming)) {
        throw std::invalid_argument("PlotAnnotationItem y must be finite");
    }
}

void PlotAnnotationItem::written(const decltype(y)&) {
    notify_plot();
}

// property_codemod begin PlotAnnotationItem (tools/property_families/plot_annotation_item.json; generated, do not edit)

namespace {

constexpr PropertySpec plot_annotation_item_text_spec{
    .name = "text",
    .kind = BindingValueKind::text,
    .category = "Appearance",
    .description = "The annotation's words.",
    .default_value = PropertyDefault::text(""),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec plot_annotation_item_x_spec{
    .name = "x",
    .kind = BindingValueKind::number,
    .category = "Layout",
    .description = "The anchor's x.",
    .default_value = PropertyDefault::number(0.0),
    .effects = Dirty::paint | Dirty::semantics,
    .range = PropertyRange::finite(),
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec plot_annotation_item_y_spec{
    .name = "y",
    .kind = BindingValueKind::number,
    .category = "Layout",
    .description = "The anchor's y.",
    .default_value = PropertyDefault::number(0.0),
    .effects = Dirty::paint | Dirty::semantics,
    .range = PropertyRange::finite(),
    .bindable = false,
    .assignable_member = true,
};

} // namespace

const std::array<PropertyEntry, PlotAnnotationItem::plot_annotation_item_property_count>& PlotAnnotationItem::plot_annotation_item_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 3U> own{{
        {"text", &describe_property<plot_annotation_item_text_spec>,
         &read_cell_entry<PlotAnnotationItem, decltype(&PlotAnnotationItem::text), &PlotAnnotationItem::text>,
         &write_cell_entry<PlotAnnotationItem, decltype(&PlotAnnotationItem::text), &PlotAnnotationItem::text>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"x", &describe_property<plot_annotation_item_x_spec>,
         &read_cell_entry<PlotAnnotationItem, decltype(&PlotAnnotationItem::x), &PlotAnnotationItem::x>,
         &write_cell_entry<PlotAnnotationItem, decltype(&PlotAnnotationItem::x), &PlotAnnotationItem::x>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"y", &describe_property<plot_annotation_item_y_spec>,
         &read_cell_entry<PlotAnnotationItem, decltype(&PlotAnnotationItem::y), &PlotAnnotationItem::y>,
         &write_cell_entry<PlotAnnotationItem, decltype(&PlotAnnotationItem::y), &PlotAnnotationItem::y>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "PlotAnnotationItem's property table names a property twice");
    static const std::array<PropertyEntry, plot_annotation_item_property_count> entries =
        join_property_tables(Control::control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> PlotAnnotationItem::property_table() const noexcept {
    const std::array<PropertyEntry, plot_annotation_item_property_count>& entries = plot_annotation_item_property_entries();
    return std::span<const PropertyEntry>(entries);
}

// property_codemod end PlotAnnotationItem

} // namespace gui_forms
