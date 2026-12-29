#include "../../core/binding/property_table/local_entries.hpp"
#include "../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/range_control.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "range_control_rendering.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "range_control_ic_checks.hpp"
#include "../../core/failure/fail_fast.hpp"

#include <array>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace gui_forms {
namespace ic = detail::ic::range_control;
using namespace range_control_detail;

namespace {

// The Orientation enumeration, numbered as declared. Static storage; any
// thread may read it.
constexpr stx::Array<PropertyEnumChoiceSpec, 2U> orientation_enum_choices{{{"horizontal", 0}, {"vertical", 1}}};
constexpr PropertyEnumerationSpec orientation_enum_spec{"orientation", orientation_enum_choices, false};
constexpr PropertyEnumerationSource orientation_enum = &property_enumeration<orientation_enum_spec>;

// Whether the bound value accepts `candidate` from user input. A refusal
// (this control's or another bound control's range, or an application's
// validating handler) is an exception from the binding; during pointer, key,
// wheel or timer handling it must mean "no change", not leave the handler,
// where the fail-fast boundary would end the process (A-gf-controls-11-F8).
// Nothing has changed when the binding refuses.
bool bound_value_accepts(const detail::ScalarBinding<RangeControl, double>& binding, double candidate) {
    try {
        binding.validate_update(candidate);
    } catch (const std::exception&) {
        return false;
    }
    return true;
}

} // namespace

void RangeControl::bind(Value<double>& model) {
    require_mutable();
    const Control::Ptr retained = weak_from_this().lock();
    std::unique_ptr<detail::ScalarBinding<RangeControl, double>> binding =
        std::make_unique<detail::ScalarBinding<RangeControl, double>>(
            *this, model, value_changed_, &RangeControl::bound_value, &RangeControl::write_bound_value,
            &RangeControl::validate_bound_value);
    // Retire the old model before the initial model-wins publication.
    value_binding_ = std::move(binding);
    (*value_binding_).synchronize();
}

void RangeControl::validate_bound_value(const double candidate) const {
    if (candidate < minimum_ || candidate > maximum_) {
        throw std::out_of_range("bound value is outside the control range");
    }
}

void RangeControl::unbind() noexcept { value_binding_.reset(); }

RangeControl::RangeControl(StableId stable_id)
    : Control(std::move(stable_id)) {}

double RangeControl::normalized_value() const noexcept {
    const double current = checked_value();
    return (current - minimum_) / (maximum_ - minimum_);
}

void RangeControl::require_sound_bounds() const noexcept {
    const bool sound = std::isfinite(minimum_) && std::isfinite(maximum_) && minimum_ < maximum_;
    if (!sound) {
        detail::fail_fast("range_control.bounds", "range bounds are not finite and ordered (corrupted storage)");
    }
}

double RangeControl::checked_value() const noexcept {
    require_sound_bounds();
    if (!(value_ >= minimum_)) {
        return minimum_;
    }
    if (value_ > maximum_) {
        return maximum_;
    }
    return value_;
}

bool RangeControl::mirrored_axis() const noexcept {
    const bool mirrored = orientation.read() == Orientation::horizontal &&
                          effective_layout_direction() == LayoutDirection::right_to_left;
    return mirrored;
}

void RangeControl::set_range(double minimum_value, double maximum_value) {
    require_mutable();
    const Control::Ptr retained = weak_from_this().lock();
    require_finite(minimum_value, "range minimum must be finite");
    require_finite(maximum_value, "range maximum must be finite");
    if (minimum_value >= maximum_value) {
        throw std::invalid_argument("range maximum must be greater than minimum");
    }
    if (minimum_ == minimum_value && maximum_ == maximum_value) {
        return;
    }
    const double old_value = value_;
    // A stored value that is not a number takes the new minimum (clamp
    // would keep it).
    const double held = std::isnan(value_) ? minimum_value : value_;
    const double next_value = std::clamp(held, minimum_value, maximum_value);
    if (value_binding_) {
        (*value_binding_).validate_update(next_value);
    }
    if (!is_alive()) {
        return;
    }
    minimum_ = minimum_value;
    maximum_ = maximum_value;
    value_ = next_value;
    invalidate(Dirty::paint | Dirty::semantics);
    publish_change(range_changed_, minimum_, maximum_);
    if (is_alive() && old_value != value_) {
        on_value_changed();
    }
}

void RangeControl::write_bound_value(double incoming) {
    value = incoming;
}

// The value's write, in set_value's order: validate, let a bound Value
// refuse, store, invalidate, then raise value_changed.
void RangeControl::write_view(const decltype(value)&, double incoming) {
    require_mutable();
    const Control::Ptr retained = weak_from_this().lock();
    require_finite(incoming, "range value must be finite");
    if (incoming < minimum_ || incoming > maximum_) {
        throw std::out_of_range("range value is outside minimum and maximum");
    }
    if (checked_value() == incoming && value_ == incoming) {
        return;
    }
    if (value_binding_) {
        (*value_binding_).validate_update(incoming);
    }
    if (!is_alive()) {
        return;
    }
    value_ = incoming;
    invalidate(Dirty::paint | Dirty::semantics);
    on_value_changed();
}

double RangeControl::read_view(const decltype(value)&) const {
    return checked_value();
}

void RangeControl::write_view(const decltype(minimum)&, double incoming) {
    set_range(incoming, maximum_);
}

double RangeControl::read_view(const decltype(minimum)&) const {
    require_sound_bounds();
    return minimum_;
}

void RangeControl::write_view(const decltype(maximum)&, double incoming) {
    set_range(minimum_, incoming);
}

double RangeControl::read_view(const decltype(maximum)&) const {
    require_sound_bounds();
    return maximum_;
}

void RangeControl::set_style(BasicControlStyle style) {
    require_mutable();
    if (style_ == style) {
        return;
    }
    style_ = std::move(style);
    invalidate(Dirty::paint | Dirty::semantics);
}

void RangeControl::increment(double delta) {
    require_mutable();
    require_finite(delta, "range increment must be finite");
    value = std::clamp(checked_value() + delta, minimum_, maximum_);
}

Rect RangeControl::local_bounds() const noexcept {
    const Rect arranged = committed_arranged_bounds();
    return {0.0, 0.0, arranged.width, arranged.height};
}

bool RangeControl::set_value_from_input(double requested, RangeAction action) {
    require_mutable();
    const Control::Ptr retained = weak_from_this().lock();
    require_finite(requested, "input range value must be finite");
    const double current = checked_value();
    const double next = std::clamp(requested, minimum_, maximum_);
    if (next == current && next == value_) {
        return false;
    }
    if (value_binding_ && !bound_value_accepts(*value_binding_, next)) {
        return false;
    }
    if (!is_alive()) {
        return false;
    }
    const RangeScrollEvent event{current, next, action};
    value_ = next;
    invalidate(Dirty::paint | Dirty::semantics);
    if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this), scroll_, event)) {
        return false;
    }
    if (is_alive()) {
        on_value_changed();
    }
    return true;
}

bool RangeControl::end_thumb_drag(double requested) {
    const Control::Ptr retained = weak_from_this().lock();
    if (set_value_from_input(requested, RangeAction::thumb_position)) {
        return is_alive();
    }
    if (!is_alive()) {
        return false;
    }
    // The value stands (the drag ended where it last tracked, or a binding
    // refused the move): the end is announced at the value held.
    const double current = checked_value();
    const RangeScrollEvent event{current, current, RangeAction::thumb_position};
    if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this), scroll_, event)) {
        return false;
    }
    return is_alive();
}

namespace {

constexpr stx::Array<PartField<RangeControl::Parts>, 2> range_control_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &RangeControl::Parts::region},
    {.declaration = {.name = "focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &RangeControl::Parts::focus},
}};

constexpr stx::Array<StateField<RangeControl::States>, 5> range_control_state_fields{{
    {.state = AnatomyState::normal, .member = &RangeControl::States::normal},
    {.state = AnatomyState::enabled, .member = &RangeControl::States::enabled},
    {.state = AnatomyState::disabled, .member = &RangeControl::States::disabled},
    {.state = AnatomyState::focused, .member = &RangeControl::States::focused},
    {.state = AnatomyState::focus_visible, .member = &RangeControl::States::focus_visible},
}};

constexpr stx::Array<PartDeclaration, 2> range_control_parts =
    part_declarations(range_control_part_fields);
constexpr stx::Array<AnatomyState, 5> range_control_states =
    state_declarations(range_control_state_fields);

constexpr ControlAnatomy range_control_anatomy{
    .control_id = "range_control",
    .parts = range_control_parts,
    .states = range_control_states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

const ControlAnatomy& RangeControl::anatomy() const noexcept {
    return range_control_anatomy;
}

void RangeControl::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Rect bounds = client_rectangle();
    Parts record;
    record.region = PartGeometry::from_bounds(bounds);
    record.focus = PartGeometry::from_bounds(bounds);
    write_parts(anatomy(), range_control_part_fields, record, geometry);
}

RangeControl::Parts RangeControl::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), range_control_part_fields, published.parts(), record);
    return record;
}

RangeControl::States RangeControl::states() const {
    States record;
    read_states(range_control_state_fields, anatomy_states(), record);
    return record;
}

namespace {

// The events RangeControl adds to those of Control, in declaration order.
constexpr stx::Array<InteractionDeclaration, 3> range_control_interactions{{
    {.name = "range_changed", .payload = "double, double", .mutable_payload = false},
    {.name = "value_changed", .payload = "double", .mutable_payload = false},
    {.name = "scroll", .payload = "RangeScrollEvent", .mutable_payload = false},
}};

} // namespace

void RangeControl::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), range_control_interactions.begin(), range_control_interactions.end());
}

// property_codemod begin RangeControl (tools/property_families/range_control.json; generated, do not edit)

namespace {

constexpr PropertySpec range_control_value_spec{
    .name = "value",
    .kind = BindingValueKind::number,
    .category = "Behavior",
    .description = "Current value within the retained range.",
    .default_value = PropertyDefault::number(0.0),
    .effects = Dirty::paint | Dirty::semantics,
    .range = PropertyRange::within("minimum", "maximum"),
    .operations = {true, true, false, true},
    .assignable_member = true,
    .binding_direction = PropertyBindingDirection::two_way,
};

constexpr PropertySpec range_control_minimum_spec{
    .name = "minimum",
    .kind = BindingValueKind::number,
    .category = "Behavior",
    .description = "Lower bound of the range; below the maximum.",
    .default_value = PropertyDefault::number(0.0),
    .effects = Dirty::paint | Dirty::semantics,
    .range = PropertyRange::finite(),
    .operations = {true, true, false, true},
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec range_control_maximum_spec{
    .name = "maximum",
    .kind = BindingValueKind::number,
    .category = "Behavior",
    .description = "Upper bound of the range; above the minimum.",
    .default_value = PropertyDefault::number(100.0),
    .effects = Dirty::paint | Dirty::semantics,
    .range = PropertyRange::finite(),
    .operations = {true, true, false, true},
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec range_control_orientation_spec{
    .name = "orientation",
    .kind = BindingValueKind::enumeration,
    .category = "Appearance",
    .description = "Horizontal or vertical; a vertical range has its minimum at the bottom.",
    .default_value = PropertyDefault::enumerator("orientation", "horizontal", 0),
    .effects = Dirty::measure | Dirty::paint | Dirty::hit_test | Dirty::semantics,
    .enumeration = orientation_enum,
    .bindable = false,
    .assignable_member = true,
};

} // namespace

PropertyType PropertyValueTraits<Orientation>::type() {
    return PropertyType{BindingValueKind::enumeration, false, orientation_enum()};
}

BindingValue PropertyValueTraits<Orientation>::to_binding(Orientation value) {
    BindingValue general = enumeration_value_to_binding(value, orientation_enum());
    return general;
}

Orientation PropertyValueTraits<Orientation>::from_binding(const BindingValue& value) {
    const Orientation typed = enumeration_value_from_binding<Orientation>(value);
    return typed;
}

const std::array<PropertyEntry, RangeControl::range_control_property_count>& RangeControl::range_control_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 4U> own{{
        {"value", &describe_property<range_control_value_spec>,
         &read_cell_entry<RangeControl, decltype(&RangeControl::value), &RangeControl::value>,
         &write_cell_entry<RangeControl, decltype(&RangeControl::value), &RangeControl::value>,
         nullptr, nullptr, nullptr,
         &connect_event_entry<RangeControl, decltype(&RangeControl::value_changed_), &RangeControl::value_changed_>},
        {"minimum", &describe_property<range_control_minimum_spec>,
         &read_cell_entry<RangeControl, decltype(&RangeControl::minimum), &RangeControl::minimum>,
         &write_cell_entry<RangeControl, decltype(&RangeControl::minimum), &RangeControl::minimum>,
         nullptr, nullptr, nullptr,
         &connect_event_entry<RangeControl, decltype(&RangeControl::range_changed_), &RangeControl::range_changed_>},
        {"maximum", &describe_property<range_control_maximum_spec>,
         &read_cell_entry<RangeControl, decltype(&RangeControl::maximum), &RangeControl::maximum>,
         &write_cell_entry<RangeControl, decltype(&RangeControl::maximum), &RangeControl::maximum>,
         nullptr, nullptr, nullptr,
         &connect_event_entry<RangeControl, decltype(&RangeControl::range_changed_), &RangeControl::range_changed_>},
        {"orientation", &describe_property<range_control_orientation_spec>,
         &read_cell_entry<RangeControl, decltype(&RangeControl::orientation), &RangeControl::orientation>,
         &write_cell_entry<RangeControl, decltype(&RangeControl::orientation), &RangeControl::orientation>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "RangeControl's property table names a property twice");
    static const std::array<PropertyEntry, range_control_property_count> entries =
        join_property_tables(Control::control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> RangeControl::property_table() const noexcept {
    const std::array<PropertyEntry, range_control_property_count>& entries = range_control_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void RangeControl::on_value_changed() {
    publish_change(value_changed_, value.read());
}

void RangeControl::prepare_write(const decltype(small_change)&, double& incoming) {
    require_mutable();
    require_finite(incoming, "small change must be finite");
    if (!ic::admits_small_change(incoming)) {
        throw std::invalid_argument("small change must be positive");
    }
}

void RangeControl::written(const decltype(small_change)&) {
    invalidate(Dirty::semantics);
}

void RangeControl::prepare_write(const decltype(large_change)&, double& incoming) {
    require_mutable();
    require_finite(incoming, "large change must be finite");
    if (!ic::admits_large_change(incoming)) {
        throw std::invalid_argument("large change must be positive");
    }
}

void RangeControl::written(const decltype(large_change)&) {
    invalidate(Dirty::semantics);
}

void RangeControl::prepare_write(const decltype(orientation)&, Orientation&) {
    require_mutable();
}

void RangeControl::written(const decltype(orientation)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

// property_codemod end RangeControl

} // namespace gui_forms
