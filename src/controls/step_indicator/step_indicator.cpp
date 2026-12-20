#include "../../core/binding/property_table/local_entries.hpp"
#include "../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/step_indicator.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "../panel/details_columns.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "step_indicator_ic_checks.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <ios>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <typeinfo>

namespace gui_forms {
namespace ic = detail::ic::step_indicator;
namespace {

// Geometry in logical units: a chip's side, the gap between a chip and its
// connector, a connector's thickness, the gap above a name, and the least
// natural width of one step (a step is as wide as its widest name needs,
// with a caption gap either side; a name wider than its column is
// shortened with an ellipsis).
constexpr double chip_side = 24.0;
constexpr double connector_gap = 6.0;
constexpr double connector_thickness = 2.0;
constexpr double caption_gap = 4.0;
constexpr double natural_step_width = 120.0;
constexpr double check_side = 12.0;

constexpr stx::Array<PartField<StepIndicator::Parts>, 5> step_indicator_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &StepIndicator::Parts::region},
    {.declaration = {.name = "chip", .role = PartRole::chip, .composed_from = {}, .states = {}},
     .member = &StepIndicator::Parts::chip},
    {.declaration = {.name = "glyph", .role = PartRole::glyph, .composed_from = {}, .states = {}},
     .member = &StepIndicator::Parts::glyph},
    {.declaration = {.name = "divider", .role = PartRole::divider, .composed_from = {}, .states = {}},
     .member = &StepIndicator::Parts::divider},
    {.declaration = {.name = "caption", .role = PartRole::caption, .composed_from = {}, .states = {}},
     .member = &StepIndicator::Parts::caption},
}};

constexpr stx::Array<PartDeclaration, 5> step_indicator_parts = part_declarations(step_indicator_part_fields);

constexpr stx::Array<AnatomyState, 5> step_indicator_states{
    AnatomyState::normal, AnatomyState::selected, AnatomyState::checked, AnatomyState::enabled,
    AnatomyState::disabled,
};

constexpr ControlAnatomy step_indicator_anatomy{
    .control_id = "step_indicator",
    .parts = step_indicator_parts,
    .states = step_indicator_states,
    .custom_states = {},
    .item_systems = {},
};

Rect joined(Rect left, Rect right) noexcept {
    if (left.empty()) {
        return right;
    }
    if (right.empty()) {
        return left;
    }
    const double x = std::min(left.x, right.x);
    const double y = std::min(left.y, right.y);
    const double right_edge = std::max(left.x + left.width, right.x + right.width);
    const double bottom = std::max(left.y + left.height, right.y + right.height);
    const Rect result{x, y, right_edge - x, bottom - y};
    return result;
}

std::string decimal(std::size_t number) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << number;
    return text.str();
}

} // namespace

StepIndicator::StepIndicator(StableId stable_id) : Control(std::move(stable_id)) {
    follow_framework_states(typeid(StepIndicator));
    paint_declared_parts(typeid(StepIndicator));
    focusable = false;
    cursor = stxlib::Optional<CursorKind>::of(CursorKind::arrow);
}

void StepIndicator::set_steps(std::vector<std::string> steps) {
    require_mutable();
    for (const std::string& step : steps) {
        if (!validate_utf8(step).valid()) {
            throw std::invalid_argument("StepIndicator step names must be valid UTF-8");
        }
    }
    // The current step comes down first, while the old names stand (state
    // hunt C43): a refused write (a bound value's validation) then leaves
    // both as they were, where before the list was already shorter than
    // the current step.
    const std::uint32_t last = steps.empty() ? 0U : static_cast<std::uint32_t>(steps.size() - 1U);
    if (current_step.read() > last) {
        current_step = last;
    }
    steps_ = to_library(std::move(steps));
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

FontSpec StepIndicator::caption_font() const noexcept {
    const FontSpec font = text_font(product::typography(*this).caption);
    return font;
}

FontSpec StepIndicator::number_font() const noexcept {
    FontSpec font = text_font(product::typography(*this).control);
    font.weight = 600;
    return font;
}

std::vector<StepIndicator::StepPlacement> StepIndicator::placements(double width) const {
    std::vector<StepPlacement> placed;
    const std::size_t count = steps_.size();
    if (count == 0U || !(width > 0.0)) {
        return placed;
    }
    placed.reserve(count);
    // Each step owns an equal column; its chip is centred in the column and
    // the connector runs from this chip to the next one's.
    const double column = width / static_cast<double>(count);
    const Size caption_size = measure_text_extent_utf8("Ag", caption_font()).logical_size;
    const double caption_height = std::ceil(caption_size.height);
    for (std::size_t index = 0U; index < count; ++index) {
        StepPlacement step;
        const double centre = column * (static_cast<double>(index) + 0.5);
        step.chip = Rect{std::floor(centre - chip_side * 0.5), 0.0, chip_side, chip_side};
        step.caption = Rect{std::floor(column * static_cast<double>(index)), chip_side + caption_gap, std::floor(column),
                            caption_height};
        if (index + 1U < count) {
            const double start = step.chip.x + chip_side + connector_gap;
            const double end = std::floor(centre + column - chip_side * 0.5) - connector_gap;
            if (end > start) {
                step.connector = Rect{start, std::floor((chip_side - connector_thickness) * 0.5), end - start,
                                      connector_thickness};
            }
        }
        placed.push_back(step);
    }
    return placed;
}

stxlib::Optional<std::size_t> StepIndicator::step_at(Point local_point) const {
    const Rect client = client_rectangle();
    const std::vector<StepPlacement> placed = placements(client.width);
    for (std::size_t index = 0U; index < placed.size(); ++index) {
        if (placed[index].chip.contains(local_point) || placed[index].caption.contains(local_point)) {
            return stxlib::Optional<std::size_t>::of(index);
        }
    }
    return stxlib::Optional<std::size_t>::none();
}

Size StepIndicator::measure(Size available) {
    const Rect requested = requested_bounds();
    const Size caption_size = measure_text_extent_utf8("Ag", caption_font()).logical_size;
    const double natural_height = chip_side + caption_gap + std::ceil(caption_size.height);
    const FontSpec captions = caption_font();
    double step_width = natural_step_width;
    for (const std::string& name : steps_) {
        step_width = std::max(step_width, measure_text_extent_utf8(name, captions).logical_size.width + caption_gap * 2.0);
    }
    const double natural_width = step_width * static_cast<double>(std::max<std::size_t>(1U, steps_.size()));
    const double width = requested.width > 0.0 ? requested.width : natural_width;
    const double height = requested.height > 0.0 ? requested.height : natural_height;
    const Size measured{std::min(available.width, width), std::min(available.height, height)};
    return measured;
}

void StepIndicator::on_paint(Painter& painter, Rect) {
    const Rect client = client_rectangle();
    const std::vector<StepPlacement> placed = placements(client.width);
    const AnatomyStateSet states = anatomy_states();
    const std::size_t current = current_step.read();
    const FontSpec numbers = number_font();
    const FontSpec captions = caption_font();
    // One buffer for the names a narrow column shortens.
    std::string shown_name;
    for (std::size_t index = 0U; index < placed.size(); ++index) {
        const StepPlacement& step = placed[index];
        PartItemScope scope(painter, *this, PartItemIdentity{index, 0U}, Rect::united(step.chip, step.caption));
        // Every draw is a piece of a part the declaration publishes as the
        // union over the steps, keyed with the step's index (stage C, 2.10).
        const stxlib::Optional<std::size_t> step_index = stxlib::Optional<std::size_t>::of(index);
        const bool complete = index < current;
        const bool reached = index <= current;
        AnatomyStateSet chip_states = states;
        if (reached) {
            chip_states.insert(AnatomyState::selected);
        }
        if (complete) {
            chip_states.insert(AnatomyState::checked);
        }
        if (!step.connector.empty()) {
            AnatomyStateSet connector_states = states;
            if (complete) {
                connector_states.insert(AnatomyState::selected);
            }
            PartPaint connector{.role = PartRole::divider, .bounds = step.connector, .states = connector_states,
                                .family = ControlVisualRole::selection};
            connector.key.set(PartKey{"divider", {}, step_index});
            paint_part(painter, *this, connector);
        }
        // A step is a progress marker. Its unreached and current
        // faces use the track and fill respectively. A completed step
        // carries the same checked state as its check and caption.
        PartPaint chip{.role = PartRole::chip, .bounds = step.chip, .states = chip_states,
                       .family = ControlVisualRole::progress};
        chip.corner_radius.set(chip_side * 0.5);
        chip.key.set(PartKey{"chip", {}, step_index});
        paint_part(painter, *this, chip);
        if (complete) {
            const Rect check{step.chip.x + (chip_side - check_side) * 0.5, step.chip.y + (chip_side - check_side) * 0.5,
                             check_side, check_side};
            PartPaint glyph{.role = PartRole::glyph, .bounds = check, .states = chip_states,
                            .family = ControlVisualRole::selection};
            glyph.mark = PartMark::check;
            glyph.key.set(PartKey{"glyph", {}, step_index});
            paint_part(painter, *this, glyph);
        } else {
            const std::string number = decimal(index + 1U);
            PartPaint label{.role = PartRole::label, .bounds = step.chip, .states = chip_states,
                            .family = ControlVisualRole::progress};
            label.text = lend_paint_text(number);
            label.font = numbers;
            label.alignment = PartTextAlignment::center;
            // The step's number is no anatomy part: keyed outside the anatomy.
            label.key.set(PartKey{"step_number", {}, step_index});
            paint_part(painter, *this, label);
        }
        PartPaint caption{.role = PartRole::caption, .bounds = step.caption, .states = chip_states,
                          .family = ControlVisualRole::panel};
        details_detail::elide_to_width(painter, steps_[index], captions, step.caption.width, shown_name);
        caption.text = lend_paint_text(shown_name);
        caption.font = captions;
        caption.alignment = PartTextAlignment::center;
        caption.tone = index == current ? PartTextTone::ordinary : PartTextTone::secondary;
        caption.key.set(PartKey{"caption", {}, step_index});
        paint_part(painter, *this, caption);
    }
}

void StepIndicator::on_mouse_down(MouseEventArgs& arguments) {
    if (eligible_for_input() && arguments.button == PointerButton::primary) {
        const stxlib::Optional<std::size_t> pressed = step_at(arguments.location);
        if (pressed.present() && *pressed.value() < current_step.read()) {
            arguments.handled = true;
            if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this),
                                             step_clicked_, *pressed.value())) {
                return;
            }
            if (!is_alive()) {
                return;
            }
        }
    }
    Control::on_mouse_down(arguments);
}

bool StepIndicator::agrees_with_itself() const noexcept {
    // The current step names one of the steps (or is 0 with none).
    const std::uint32_t current = current_step.read();
    return steps_.empty() ? current == 0U : current < steps_.size();
}

SemanticDescriptor StepIndicator::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::group;
    descriptor.name = accessible_name.read();
    descriptor.description = accessible_description.read();
    if (!steps_.empty()) {
        const std::size_t current = current_step.read();
        std::string value = "Step " + decimal(current + 1U) + " of " + decimal(steps_.size());
        if (current < steps_.size() && !steps_[current].empty()) {
            value += ": " + steps_[current];
        }
        descriptor.value = value;
    }
    descriptor.states |= SemanticState::read_only;
    descriptor.exposed = true;
    return descriptor;
}

const ControlAnatomy& StepIndicator::anatomy() const noexcept {
    return step_indicator_anatomy;
}

void StepIndicator::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Rect client = client_rectangle();
    const std::vector<StepPlacement> placed = placements(client.width);
    Parts record;
    record.region = PartGeometry::from_bounds(client);
    Rect chips{};
    Rect checks{};
    Rect connectors{};
    Rect captions{};
    for (std::size_t index = 0U; index < placed.size(); ++index) {
        chips = joined(chips, placed[index].chip);
        if (index < current_step.read()) {
            checks = joined(checks, placed[index].chip);
        }
        connectors = joined(connectors, placed[index].connector);
        captions = joined(captions, placed[index].caption);
    }
    record.chip = PartGeometry::from_bounds(chips);
    record.glyph = PartGeometry::from_bounds(checks);
    record.divider = PartGeometry::from_bounds(connectors);
    record.caption = PartGeometry::from_bounds(captions);
    write_parts(anatomy(), step_indicator_part_fields, record, geometry);
}

StepIndicator::Parts StepIndicator::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), step_indicator_part_fields, published.parts(), record);
    return record;
}

// property_codemod begin StepIndicator (tools/property_families/step_indicator.json; generated, do not edit)

namespace {

constexpr PropertySpec step_indicator_current_step_spec{
    .name = "current_step",
    .kind = BindingValueKind::unsigned_integer,
    .category = "Behavior",
    .description = "The step under way, counted from zero.",
    .default_value = PropertyDefault::unsigned_integer(0U),
    .effects = Dirty::paint | Dirty::semantics,
    .range = PropertyRange::index_below("steps", 0.0),
    .operations = {true, true, false, true},
    .assignable_member = true,
};

} // namespace

const std::array<PropertyEntry, StepIndicator::step_indicator_property_count>& StepIndicator::step_indicator_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 1U> own{{
        {"current_step", &describe_property<step_indicator_current_step_spec>,
         &read_cell_entry<StepIndicator, decltype(&StepIndicator::current_step), &StepIndicator::current_step>,
         &write_cell_entry<StepIndicator, decltype(&StepIndicator::current_step), &StepIndicator::current_step>,
         nullptr, nullptr, nullptr,
         &connect_event_entry<StepIndicator, decltype(&StepIndicator::current_step_changed_), &StepIndicator::current_step_changed_>},
    }};
    static_assert(property_names_distinct(own), "StepIndicator's property table names a property twice");
    static const std::array<PropertyEntry, step_indicator_property_count> entries =
        join_property_tables(Control::control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> StepIndicator::property_table() const noexcept {
    const std::array<PropertyEntry, step_indicator_property_count>& entries = step_indicator_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void StepIndicator::prepare_write(const decltype(current_step)&, std::uint32_t& incoming) {
    require_mutable();
    if (!ic::admits_current_step(incoming, steps_.size())) {
        throw std::invalid_argument("StepIndicator current step is past the last step");
    }
}

void StepIndicator::written(const decltype(current_step)&) {
    invalidate(Dirty::paint | Dirty::semantics);
    publish_change(current_step_changed_, current_step.read());
}

// property_codemod end StepIndicator

namespace {

// The events StepIndicator adds to those of Control, in declaration order.
constexpr stx::Array<InteractionDeclaration, 2> step_indicator_interactions{{
    {.name = "step_clicked", .payload = "std::size_t", .mutable_payload = false},
    {.name = "current_step_changed", .payload = "std::uint32_t", .mutable_payload = false},
}};

} // namespace

void StepIndicator::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), step_indicator_interactions.begin(), step_indicator_interactions.end());
}

} // namespace gui_forms
