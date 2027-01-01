#include "../../../core/binding/property_table/local_entries.hpp"
#include "gui_forms/controls/gauge_base.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"

#include "gui_forms/text.hpp"
#include "gui_forms/control/product/resolved_product.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gauge_base_ic_checks.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <ios>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace gui_forms {
namespace ic = detail::ic::gauge_base;
namespace {

// The most scale marks a gauge draws.
constexpr std::size_t maximum_ticks = 101U;

} // namespace

// RangeControl's record under "gauge_base": a type that published its base's
// record matched no `gauge-base` selector, as subject or ancestor.
const ControlAnatomy& GaugeBase::anatomy() const noexcept {
    static const ControlAnatomy own{
        .control_id = "gauge_base",
        .parts = RangeControl::anatomy().parts,
        .states = RangeControl::anatomy().states,
        .custom_states = RangeControl::anatomy().custom_states,
        .item_systems = RangeControl::anatomy().item_systems,
        .style_properties = RangeControl::anatomy().style_properties,
    };
    return own;
}

GaugeBase::GaugeBase(StableId stable_id) : RangeControl(std::move(stable_id)) {}

bool GaugeBase::in_alarm() const noexcept {
    const double current = value.read();
    const double* low = low_alarm.read().value();
    const double* high = high_alarm.read().value();
    const bool below = low != nullptr && current < *low;
    const bool above = high != nullptr && current > *high;
    return below || above;
}

std::string GaugeBase::value_text() const {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::fixed << std::setprecision(static_cast<std::int32_t>(decimal_places.read())) << value.read();
    const std::string& unit = units.read();
    if (!unit.empty()) {
        text << ' ' << unit;
    }
    return text.str();
}

double GaugeBase::ratio_of(double candidate) const noexcept {
    const double span = maximum.read() - minimum.read();
    if (!(span > 0.0)) {
        return 0.0;
    }
    const double ratio = (candidate - minimum.read()) / span;
    const double clamped = std::clamp(ratio, 0.0, 1.0);
    return clamped;
}

// A regular progression with a pinned final endpoint. This also handles
// a maximum that falls between two regular ticks without retaining a list.
GaugeBase::TickGrid GaugeBase::tick_grid() const {
    const double frequency = tick_frequency.read();
    const double span = maximum.read() - minimum.read();
    if (!(frequency > 0.0) || !(span > 0.0)) { return {}; }
    const double requested = std::floor(span / frequency);
    const double most = static_cast<double>(maximum_ticks - 1U);
    const bool exact = requested <= most;
    const std::size_t steps = gui_forms::detail::saturating_cast<std::size_t>(exact ? requested : most);
    const double step = exact && steps > 0 ? frequency / span : 1.0 / most;
    const std::size_t extra = static_cast<double>(steps) * step < 1.0 - 1e-6 ? 1U : 0U;
    return TickGrid{steps + 1U + extra, step};
}

std::vector<double> GaugeBase::tick_ratios() const {
    const TickGrid grid = tick_grid();
    std::vector<double> ratios(grid.count);
    for (std::size_t i = 0; i < grid.count; ++i) {
        ratios[i] = grid.at(i);
    }
    return ratios;
}

GaugeBase::Caption GaugeBase::prepare_caption(double size) const {
    Caption answer{};
    if (!show_value.read()) { return answer; }
    answer.text = value_text();
    const FontSpec own{FontRole::content, size, 600, false};
    const ResolvedFont resolved = product::part_font(*this, own, "caption", anatomy_states());
    answer.font = effective_font(resolved.font);
    answer.size = measure_text_extent_utf8(answer.text, answer.font).logical_size;
    return answer;
}

FontSpec GaugeBase::value_font(double size) const noexcept {
    const FontSpec own{FontRole::content, size, 600, false};
    const FontSpec font = effective_font(own);
    return font;
}

AnatomyStateSet GaugeBase::anatomy_states() const {
    AnatomyStateSet states = base_anatomy_states();
    if (in_alarm()) {
        states.insert(AnatomyState::invalid);
    }
    return states;
}

AnatomyStateSet GaugeBase::reading_states() const {
    AnatomyStateSet states = anatomy_states();
    states.insert(AnatomyState::selected);
    return states;
}

SemanticDescriptor GaugeBase::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::meter;
    descriptor.name = accessible_name.read();
    descriptor.description = accessible_description.read();
    const double current = std::clamp(value.read(), minimum.read(), maximum.read());
    descriptor.numeric_value.set(current);
    descriptor.minimum_value.set(minimum.read());
    descriptor.maximum_value.set(maximum.read());
    std::string shown = value_text();
    if (in_alarm()) {
        const double* low = low_alarm.read().value();
        const bool below = low != nullptr && value.read() < *low;
        shown += below ? " (low alarm)" : " (high alarm)";
        descriptor.states |= SemanticState::invalid;
    }
    descriptor.value = shown;
    descriptor.states |= SemanticState::read_only;
    descriptor.exposed = true;
    return descriptor;
}

// property_codemod begin GaugeBase (tools/property_families/gauge_base.json; generated, do not edit)

namespace {

constexpr PropertySpec gauge_base_tick_frequency_spec{
    .name = "tick_frequency",
    .kind = BindingValueKind::number,
    .category = "Appearance",
    .description = "Distance in value units between scale marks.",
    .default_value = PropertyDefault::number(10.0),
    .effects = Dirty::paint,
    .range = PropertyRange::at_least(0.0),
    .assignable_member = true,
};

constexpr PropertySpec gauge_base_units_spec{
    .name = "units",
    .kind = BindingValueKind::text,
    .category = "Appearance",
    .description = "The unit shown after the value.",
    .default_value = PropertyDefault::text(""),
    .effects = Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec gauge_base_decimal_places_spec{
    .name = "decimal_places",
    .kind = BindingValueKind::unsigned_integer,
    .category = "Appearance",
    .description = "Digits after the decimal point in the shown value.",
    .default_value = PropertyDefault::unsigned_integer(0U),
    .effects = Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::semantics,
    .range = PropertyRange::between(0.0, 6.0),
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec gauge_base_show_value_spec{
    .name = "show_value",
    .kind = BindingValueKind::boolean,
    .category = "Appearance",
    .description = "Whether the value is shown as text.",
    .default_value = PropertyDefault::boolean(true),
    .effects = Dirty::measure | Dirty::arrange | Dirty::paint,
    .bindable = false,
    .assignable_member = true,
};

} // namespace

const std::array<PropertyEntry, GaugeBase::gauge_base_property_count>& GaugeBase::gauge_base_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 4U> own{{
        {"tick_frequency", &describe_property<gauge_base_tick_frequency_spec>,
         &read_cell_entry<GaugeBase, decltype(&GaugeBase::tick_frequency), &GaugeBase::tick_frequency>,
         &write_cell_entry<GaugeBase, decltype(&GaugeBase::tick_frequency), &GaugeBase::tick_frequency>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"units", &describe_property<gauge_base_units_spec>,
         &read_cell_entry<GaugeBase, decltype(&GaugeBase::units), &GaugeBase::units>,
         &write_cell_entry<GaugeBase, decltype(&GaugeBase::units), &GaugeBase::units>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"decimal_places", &describe_property<gauge_base_decimal_places_spec>,
         &read_cell_entry<GaugeBase, decltype(&GaugeBase::decimal_places), &GaugeBase::decimal_places>,
         &write_cell_entry<GaugeBase, decltype(&GaugeBase::decimal_places), &GaugeBase::decimal_places>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"show_value", &describe_property<gauge_base_show_value_spec>,
         &read_cell_entry<GaugeBase, decltype(&GaugeBase::show_value), &GaugeBase::show_value>,
         &write_cell_entry<GaugeBase, decltype(&GaugeBase::show_value), &GaugeBase::show_value>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "GaugeBase's property table names a property twice");
    static const std::array<PropertyEntry, gauge_base_property_count> entries =
        join_property_tables(RangeControl::range_control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> GaugeBase::property_table() const noexcept {
    const std::array<PropertyEntry, gauge_base_property_count>& entries = gauge_base_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void GaugeBase::prepare_write(const decltype(tick_frequency)&, double& incoming) {
    require_mutable();
    if (!ic::admits_tick_frequency(incoming)) {
        throw std::invalid_argument("gauge tick frequency must be finite and not negative");
    }
}

void GaugeBase::written(const decltype(tick_frequency)&) {
    invalidate(Dirty::paint);
}

void GaugeBase::prepare_write(const decltype(units)&, std::string& incoming) {
    require_mutable();
    if (!validate_utf8(incoming).valid()) {
        throw std::invalid_argument("gauge units must be valid UTF-8");
    }
}

void GaugeBase::written(const decltype(units)&) {
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::semantics);
}

void GaugeBase::prepare_write(const decltype(decimal_places)&, std::uint32_t& incoming) {
    require_mutable();
    if (!ic::admits_decimal_places(incoming)) {
        throw std::invalid_argument("gauge decimal places must be at most 6");
    }
}

void GaugeBase::written(const decltype(decimal_places)&) {
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::semantics);
}

void GaugeBase::prepare_write(const decltype(show_value)&, bool&) {
    require_mutable();
}

void GaugeBase::written(const decltype(show_value)&) {
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint);
}

void GaugeBase::prepare_write(const decltype(low_alarm)&, stxlib::Optional<double>& incoming) {
    require_mutable();
    const double* incoming_value = incoming.value();
    if (incoming_value != nullptr && !std::isfinite(*incoming_value)) {
        throw std::invalid_argument("gauge alarm must be finite");
    }
}

void GaugeBase::written(const decltype(low_alarm)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

void GaugeBase::prepare_write(const decltype(high_alarm)&, stxlib::Optional<double>& incoming) {
    require_mutable();
    const double* incoming_value = incoming.value();
    if (incoming_value != nullptr && !std::isfinite(*incoming_value)) {
        throw std::invalid_argument("gauge alarm must be finite");
    }
}

void GaugeBase::written(const decltype(high_alarm)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

// property_codemod end GaugeBase

} // namespace gui_forms
