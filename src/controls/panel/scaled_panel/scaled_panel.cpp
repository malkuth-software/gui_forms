#include "../../../core/binding/property_table/local_entries.hpp"
#include "../../../core/collections/array.hpp"
#include "gui_forms/controls/scaled_panel.hpp"
#include "gui_forms/binding/property_spec/property_spec.hpp"
#include "../../scrollable_control/container_control/scaled_aspect_property.hpp"
#include "../../scrollable_control/container_control/scaled_layout_utilities.hpp"
#include "../panel_anatomy.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>

namespace gui_forms {

ScaledPanel::ScaledPanel(StableId stable_id, Size initial_design_size) : Panel(std::move(stable_id)) {
    design_size = initial_design_size;
}

void ScaledPanel::add_at(Control::Ptr child, Rect design_bounds) {
    require_mutable();
    if (!child) {
        throw std::invalid_argument("scaled layout child may not be null");
    }
    scaled_layout_detail::validate_design_bounds(design_bounds);
    const RuntimeId id = (*child).runtime_id();
    add_child(std::move(child));
    slots_[id.value] = design_bounds;
    invalidate(Dirty::layout);
}

void ScaledPanel::set_design_bounds(const Control& child, Rect design_bounds) {
    require_mutable();
    scaled_layout_detail::validate_design_bounds(design_bounds);
    if (child.parent().get() != this) {
        throw std::logic_error("scaled layout child must belong to the panel");
    }
    slots_[child.runtime_id().value] = design_bounds;
    invalidate(Dirty::layout);
}

stxlib::Optional<Rect> ScaledPanel::design_bounds(const Control& child) const {
    const SlotMap::const_iterator found =
        slots_.find(child.runtime_id().value);
    if (found == slots_.end()) {
        return stxlib::Optional<Rect>::none();
    }
    const stxlib::Optional<Rect> result = stxlib::Optional<Rect>::of((*found).second);
    return result;
}

void ScaledPanel::reconcile_slots() {
    scaled_layout_detail::reconcile_slots(*this, slots_);
}

void ScaledPanel::arrange(Rect final_bounds) {
    reconcile_slots();
    arrange_self(final_bounds);
    const Size design_space = scaled_layout_detail::effective_design_size(design_size.read());
    const scaled_layout_detail::DesignMap map = scaled_layout_detail::design_map(
        design_space, final_bounds, aspect.read(), viewport_fit.read().alignment);
    for (const Control::Ptr& child : children()) {
        // A child added without design bounds (a form document's child,
        // added by add_child) is placed by its own authored bounds, read in
        // design coordinates.
        const SlotMap::iterator slot =
            slots_.find((*child).runtime_id().value);
        const Rect design = slot == slots_.end() ? (*child).requested_bounds() : (*slot).second;
        set_child_layout(child, scaled_layout_detail::child_bounds(map, design));
    }
}

Size ScaledPanel::measure_intrinsic(const LayoutConstraint& constraint) {
    reconcile_slots();
    const Size measured = Panel::measure_intrinsic(constraint);
    if (!is_alive()) {
        return measured;
    }
    const Size extent = scaled_layout_detail::design_content_extent(
        *this, slots_, scaled_layout_detail::effective_design_size(design_size.read()), aspect.read(), constraint,
        measured);
    return extent;
}

namespace {

constexpr ControlAnatomy scaled_panel_anatomy{
    .control_id = "scaled_panel",
    .parts = panel_detail::parts,
    .states = scrollable_detail::states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

const ControlAnatomy& ScaledPanel::anatomy() const noexcept {
    return scaled_panel_anatomy;
}

namespace {

constexpr stx::Array<PropertyEnumChoiceSpec, 2U> scaled_aspect_enum_choices{{{"stretch", 0}, {"uniform", 1}}};
constexpr PropertyEnumerationSpec scaled_aspect_enum_spec{"scaled_aspect", scaled_aspect_enum_choices, false};

} // namespace

std::shared_ptr<const PropertyEnumDescriptor> scaled_layout_detail::scaled_aspect_enum() {
    std::shared_ptr<const PropertyEnumDescriptor> held = property_enumeration<scaled_aspect_enum_spec>();
    return held;
}

bool ScaledPanel::scales_design_space() const noexcept { return true; }

stxlib::Optional<double> ScaledPanel::applied_viewport_scale() const noexcept {
    const stxlib::Optional<double> scale =
        scaled_layout_detail::stretch_scale(design_size.read(), committed_arranged_bounds());
    return scale;
}

// property_codemod begin ScaledPanel (tools/property_families/scaled_panel.json; generated, do not edit)

namespace {

constexpr PropertySpec scaled_panel_aspect_spec{
    .name = "aspect",
    .kind = BindingValueKind::enumeration,
    .category = "Layout",
    .description = "How the design space maps onto the arranged size: stretch or uniform.",
    .default_value = PropertyDefault::enumerator("scaled_aspect", "stretch", 0),
    .effects = Dirty::layout,
    .enumeration = scaled_layout_detail::scaled_aspect_enum,
    .bindable = false,
    .assignable_member = true,
};

} // namespace

const std::array<PropertyEntry, ScaledPanel::scaled_panel_property_count>& ScaledPanel::scaled_panel_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 1U> own{{
        {"aspect", &describe_property<scaled_panel_aspect_spec>,
         &read_cell_entry<ScaledPanel, decltype(&ScaledPanel::aspect), &ScaledPanel::aspect>,
         &write_cell_entry<ScaledPanel, decltype(&ScaledPanel::aspect), &ScaledPanel::aspect>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "ScaledPanel's property table names a property twice");
    static const std::array<PropertyEntry, scaled_panel_property_count> entries =
        join_property_tables(Panel::panel_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> ScaledPanel::property_table() const noexcept {
    const std::array<PropertyEntry, scaled_panel_property_count>& entries = scaled_panel_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void ScaledPanel::prepare_write(const decltype(aspect)&, ScaledAspect& incoming) {
    require_mutable();
    if (static_cast<std::uint8_t>(incoming) > static_cast<std::uint8_t>(ScaledAspect::uniform)) {
        throw std::invalid_argument("ScaledPanel aspect is not a ScaledAspect");
    }
}

void ScaledPanel::written(const decltype(aspect)&) {
    invalidate(Dirty::layout);
}

// property_codemod end ScaledPanel

} // namespace gui_forms
