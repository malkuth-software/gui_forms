#include "../../core/binding/property_table/local_entries.hpp"
#include "../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/progress_ring.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"

#include "ring_dots.hpp"

#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/engine/motion_clock/motion_clock.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../basic/number_text.hpp"
#include "progress_ring_ic_checks.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <typeinfo>
#include <utility>

namespace gui_forms {
namespace ic = detail::ic::progress_ring;
namespace {

constexpr double natural_side = 32.0;

// The ProgressRingStyle enumeration, numbered as declared. Static storage;
// any thread may read it.
constexpr stx::Array<PropertyEnumChoiceSpec, 3U> progress_ring_style_enum_choices{{{"theme", 0}, {"dots", 1}, {"arc", 2}}};
constexpr PropertyEnumerationSpec progress_ring_style_enum_spec{"progress_ring_style", progress_ring_style_enum_choices, false};
constexpr PropertyEnumerationSource progress_ring_style_enum = &property_enumeration<progress_ring_style_enum_spec>;

// A whole turn in radians (PartArc's angles).
constexpr double whole_turn = 6.283185307179586476925;

constexpr stx::Array<PartField<ProgressRing::Parts>, 6> progress_ring_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &ProgressRing::Parts::region},
    {.declaration = {.name = "track", .role = PartRole::track, .composed_from = {}, .states = {}},
     .member = &ProgressRing::Parts::track},
    {.declaration = {.name = "fill", .role = PartRole::fill, .composed_from = {}, .states = {}},
     .member = &ProgressRing::Parts::fill},
    {.declaration = {.name = "activity", .role = PartRole::activity, .composed_from = {}, .states = {}},
     .member = &ProgressRing::Parts::activity},
    {.declaration = {.name = "arc_track", .role = PartRole::arc, .composed_from = {}, .states = {}},
     .member = &ProgressRing::Parts::arc_track},
    {.declaration = {.name = "value_arc", .role = PartRole::arc, .composed_from = {}, .states = {}},
     .member = &ProgressRing::Parts::value_arc},
}};

constexpr stx::Array<PartDeclaration, 6> progress_ring_parts = part_declarations(progress_ring_part_fields);

// "indeterminate" (AnatomyState::indeterminate, as on ProgressBar) names the
// turning ring for a theme's selectors (`:state(indeterminate)`).
constexpr stx::Array<AnatomyState, 5> progress_ring_states{
    AnatomyState::normal, AnatomyState::indeterminate, AnatomyState::enabled, AnatomyState::disabled,
    AnatomyState::reduced_motion,
};

constexpr ControlAnatomy progress_ring_anatomy{
    .control_id = "progress_ring",
    .parts = progress_ring_parts,
    .states = progress_ring_states,
    .custom_states = {},
    .item_systems = {},
};

constexpr FrameInterval step_interval =
    ProgressRing::turn_period / static_cast<std::int64_t>(ProgressRing::dot_count);

} // namespace

ProgressRing::ProgressRing(StableId stable_id) : Control(std::move(stable_id)) {
    paint_declared_parts(typeid(ProgressRing));
}

double ProgressRing::fraction() const noexcept {
    const double ratio = value.read() / maximum.read();
    const double clamped = std::clamp(ratio, 0.0, 1.0);
    return clamped;
}

std::size_t ProgressRing::lit_dots() const noexcept {
    const double share = fraction();
    if (!(share > 0.0)) {
        return 0U;
    }
    const double rounded = std::round(share * static_cast<double>(dot_count));
    const std::size_t lit =
        std::clamp(gui_forms::detail::saturating_cast<std::size_t>(rounded), std::size_t{1U}, dot_count);
    return lit;
}

bool ProgressRing::wants_motion() const noexcept {
    const Window* const host = attached_window();
    if (host == nullptr || !indeterminate.read()) {
        return false;
    }
    const bool moves = !(*host).motion_clock().ambient_suppressed();
    return moves;
}

bool ProgressRing::moving() const noexcept {
    const Window* const host = attached_window();
    const bool turning = host != nullptr && (*host).motion_clock().control_ambient(*this);
    return turning;
}

void ProgressRing::update_motion(bool painting) {
    Window* const host = attached_window();
    if (host == nullptr) {
        return;
    }
    MotionClock& clock = (*host).motion_clock();
    if (!wants_motion()) {
        clock.withdraw_control_ambient(*this);
        phase_ = 0U;
        return;
    }
    if (!painting && !clock.control_ambient(*this)) {
        return;
    }
    // One frame per dot step: the ring advances a dot a frame.
    const bool started = clock.enlist_control_ambient(*this, step_interval);
    if (!started) {
        return;
    }
    // The turn starts or resumes at twelve o'clock, with no catch-up for a
    // pause.
    motion_start_ = clock.now();
    phase_ = 0U;
    paints_seen_ = ~std::uint64_t{0};
}

bool ProgressRing::on_ambient_frame(FrameTime now) {
    if (paints_ == paints_seen_) {
        return false;
    }
    paints_seen_ = paints_;
    const std::int64_t steps = (now - motion_start_) / step_interval;
    const std::size_t next = steps > 0 ? static_cast<std::size_t>(steps) % dot_count : 0U;
    // Repainted every frame, a step moved or not: the paint keeps the ring
    // on the clock.
    phase_ = next;
    invalidate(Dirty::paint);
    return true;
}

void ProgressRing::on_detached_from_window() noexcept {
    Window* const host = attached_window();
    if (host != nullptr) {
        (*host).motion_clock().withdraw_control_ambient(*this);
    }
    phase_ = 0U;
    Control::on_detached_from_window();
}

bool ProgressRing::draws_arc() const {
    const ProgressRingStyle style = ring_style.read();
    if (style == ProgressRingStyle::arc) {
        return true;
    }
    if (style != ProgressRingStyle::theme) {
        return false;
    }
    const AnatomyStateSet states = anatomy_states();
    const ControlVisualContext context = part_visual_context(*this, states);
    const ResolvedControlRecipe resolved =
        product::part_recipe(*this, ControlVisualRole::progress, context, states);
    const bool arc = resolved.recipe().ring_style == RingStyle::arc;
    return arc;
}

// The track, then the value arc over it. Determinate, the value arc's
// sweep is the fraction's share of the turn from twelve o'clock (none for
// an empty ring); indeterminate, run_count / dot_count of the turn starting
// at the phase's step.
void ProgressRing::paint_arc_ring(Painter& painter) const {
    const ProgressRing::Parts declared = parts();
    PartPaint track{};
    track.role = PartRole::arc;
    track.family = ControlVisualRole::progress;
    track.bounds = declared.arc_track.bounds;
    track.key.set(PartKey{"arc_track", {}, {}});
    track.states = declared.arc_track.drawn_state_set();
    track.arc.set(PartArc{.start = 0.0, .sweep = whole_turn});
    paint_part(painter, *this, track);
    double start = 0.0;
    double sweep = whole_turn * fraction();
    if (indeterminate.read()) {
        const double steps = static_cast<double>(dot_count);
        start = whole_turn * static_cast<double>(phase_) / steps;
        sweep = whole_turn * static_cast<double>(run_count) / steps;
    }
    if (!(sweep > 0.0)) {
        return;
    }
    PartPaint lit = track;
    lit.bounds = declared.value_arc.bounds;
    lit.states = declared.value_arc.drawn_state_set();
    lit.key.set(PartKey{"value_arc", {}, {}});
    lit.arc.set(PartArc{.start = start, .sweep = sweep});
    paint_part(painter, *this, lit);
}

Rect ProgressRing::ring_square() const noexcept {
    const Rect client = client_rectangle();
    const double side = std::min(client.width, client.height);
    const Rect square{client.x + (client.width - side) * 0.5, client.y + (client.height - side) * 0.5, side, side};
    return square;
}

Size ProgressRing::measure(Size available) {
    const Rect requested = requested_bounds();
    const double width = requested.width > 0.0 ? requested.width : natural_side;
    const double height = requested.height > 0.0 ? requested.height : natural_side;
    const Size measured{std::min(available.width, width), std::min(available.height, height)};
    return measured;
}

void ProgressRing::on_paint(Painter& painter, Rect) {
    // A drawn turning ring enlists on the motion clock (or stays on it).
    if (indeterminate.read()) {
        ++paints_;
        update_motion(true);
    }
    if (draws_arc()) {
        paint_arc_ring(painter);
        return;
    }
    const detail::RingPlacement ring = detail::place_ring(ring_square(), dot_count);
    detail::RingLighting lighting{};
    lighting.count = dot_count;
    if (indeterminate.read()) {
        lighting.first = phase_;
        lighting.lit = run_count;
        lighting.lit_role = PartRole::activity;
        lighting.lit_part = "activity";
    } else {
        lighting.first = 0U;
        lighting.lit = lit_dots();
        lighting.lit_role = PartRole::fill;
        lighting.lit_part = "fill";
    }
    detail::paint_ring(painter, *this, ring, lighting, parts().track.drawn_state_set());
}

// A ring takes no input: the pointer reaches whatever lies beneath it.
bool ProgressRing::hit_test_local(Point) const {
    return false;
}

SemanticDescriptor ProgressRing::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::progress_bar;
    descriptor.name = accessible_name.read();
    descriptor.description = accessible_description.read();
    if (indeterminate.read()) {
        // No amount: busy, without a value.
        descriptor.states |= SemanticState::busy;
    } else {
        const double shown = std::clamp(value.read(), 0.0, maximum.read());
        // A default stream writes "%g" (six digits), but in the global C++
        // locale; this is the same text in the C locale
        // (A-gf-controls-10-F10).
        std::string text;
        number_text::append_number_text(text, shown, std::chars_format::general, 6);
        descriptor.value = text;
        descriptor.numeric_value.set(shown);
        descriptor.minimum_value.set(0.0);
        descriptor.maximum_value.set(maximum.read());
    }
    descriptor.exposed = true;
    return descriptor;
}

const ControlAnatomy& ProgressRing::anatomy() const noexcept {
    return progress_ring_anatomy;
}

AnatomyStateSet ProgressRing::anatomy_states() const {
    AnatomyStateSet states = base_anatomy_states();
    if (indeterminate.read()) {
        states.insert(AnatomyState::indeterminate);
    }
    if (surface_presentation().reduced_motion) {
        states.insert(AnatomyState::reduced_motion);
    }
    return states;
}

void ProgressRing::publish_part_geometry(std::span<PartGeometry> geometry) const {
    Parts record;
    const Rect square = ring_square();
    record.region = PartGeometry::from_bounds(client_rectangle());
    if (draws_arc()) {
        record.arc_track = PartGeometry::from_bounds(square);
        if (indeterminate.read() || fraction() > 0.0) {
            record.value_arc = PartGeometry::from_bounds(square);
        }
        record.arc_track.drawn_states.set(anatomy_states());
        AnatomyStateSet lit_states = anatomy_states();
        lit_states.insert(AnatomyState::selected);
        record.value_arc.drawn_states.set(lit_states);
        write_parts(anatomy(), progress_ring_part_fields, record, geometry);
        return;
    }
    record.track = PartGeometry::from_bounds(square);
    if (indeterminate.read()) {
        record.activity = PartGeometry::from_bounds(square);
    } else if (lit_dots() != 0U) {
        record.fill = PartGeometry::from_bounds(square);
    }
    record.track.drawn_states.set(anatomy_states());
    AnatomyStateSet lit_states = anatomy_states();
    lit_states.insert(AnatomyState::selected);
    record.fill.drawn_states.set(lit_states);
    record.activity.drawn_states.set(lit_states);
    write_parts(anatomy(), progress_ring_part_fields, record, geometry);
}

void ProgressRing::prepare_write(const decltype(indeterminate)&, bool&) {
    require_mutable();
}

// Turning indeterminate shows the run, whose next paint starts it on the
// motion clock; turning determinate withdraws it from the clock.
void ProgressRing::written(const decltype(indeterminate)&) {
    invalidate(Dirty::paint | Dirty::semantics);
    update_motion(false);
}

ProgressRing::Parts ProgressRing::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), progress_ring_part_fields, published.parts(), record);
    return record;
}

// property_codemod begin ProgressRing (tools/property_families/progress_ring.json; generated, do not edit)

namespace {

constexpr PropertySpec progress_ring_value_spec{
    .name = "value",
    .kind = BindingValueKind::number,
    .category = "Behavior",
    .description = "The progress, from 0 to maximum.",
    .default_value = PropertyDefault::number(0.0),
    .effects = Dirty::paint | Dirty::semantics,
    .range = PropertyRange::finite(),
    .assignable_member = true,
};

constexpr PropertySpec progress_ring_maximum_spec{
    .name = "maximum",
    .kind = BindingValueKind::number,
    .category = "Behavior",
    .description = "The value of a full ring.",
    .default_value = PropertyDefault::number(100.0),
    .effects = Dirty::paint | Dirty::semantics,
    .range = PropertyRange::positive(),
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec progress_ring_indeterminate_spec{
    .name = "indeterminate",
    .kind = BindingValueKind::boolean,
    .category = "Behavior",
    .description = "Whether the ring turns instead of showing the value.",
    .default_value = PropertyDefault::boolean(false),
    .effects = Dirty::paint | Dirty::semantics,
    .assignable_member = true,
};

constexpr PropertySpec progress_ring_ring_style_spec{
    .name = "ring_style",
    .kind = BindingValueKind::enumeration,
    .category = "Appearance",
    .description = "How the ring is drawn: as the theme says, as dots or as one continuous arc.",
    .default_value = PropertyDefault::enumerator("progress_ring_style", "theme", 0),
    .effects = Dirty::paint,
    .enumeration = progress_ring_style_enum,
    .bindable = false,
    .assignable_member = true,
};

} // namespace

PropertyType PropertyValueTraits<ProgressRingStyle>::type() {
    return PropertyType{BindingValueKind::enumeration, false, progress_ring_style_enum()};
}

BindingValue PropertyValueTraits<ProgressRingStyle>::to_binding(ProgressRingStyle value) {
    BindingValue general = enumeration_value_to_binding(value, progress_ring_style_enum());
    return general;
}

ProgressRingStyle PropertyValueTraits<ProgressRingStyle>::from_binding(const BindingValue& value) {
    const ProgressRingStyle typed = enumeration_value_from_binding<ProgressRingStyle>(value);
    return typed;
}

const std::array<PropertyEntry, ProgressRing::progress_ring_property_count>& ProgressRing::progress_ring_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 4U> own{{
        {"value", &describe_property<progress_ring_value_spec>,
         &read_cell_entry<ProgressRing, decltype(&ProgressRing::value), &ProgressRing::value>,
         &write_cell_entry<ProgressRing, decltype(&ProgressRing::value), &ProgressRing::value>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"maximum", &describe_property<progress_ring_maximum_spec>,
         &read_cell_entry<ProgressRing, decltype(&ProgressRing::maximum), &ProgressRing::maximum>,
         &write_cell_entry<ProgressRing, decltype(&ProgressRing::maximum), &ProgressRing::maximum>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"indeterminate", &describe_property<progress_ring_indeterminate_spec>,
         &read_cell_entry<ProgressRing, decltype(&ProgressRing::indeterminate), &ProgressRing::indeterminate>,
         &write_cell_entry<ProgressRing, decltype(&ProgressRing::indeterminate), &ProgressRing::indeterminate>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"ring_style", &describe_property<progress_ring_ring_style_spec>,
         &read_cell_entry<ProgressRing, decltype(&ProgressRing::ring_style), &ProgressRing::ring_style>,
         &write_cell_entry<ProgressRing, decltype(&ProgressRing::ring_style), &ProgressRing::ring_style>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "ProgressRing's property table names a property twice");
    static const std::array<PropertyEntry, progress_ring_property_count> entries =
        join_property_tables(Control::control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> ProgressRing::property_table() const noexcept {
    const std::array<PropertyEntry, progress_ring_property_count>& entries = progress_ring_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void ProgressRing::prepare_write(const decltype(value)&, double& incoming) {
    require_mutable();
    if (!ic::admits_value(incoming)) {
        throw std::invalid_argument("ProgressRing value must be finite");
    }
}

void ProgressRing::written(const decltype(value)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

void ProgressRing::prepare_write(const decltype(maximum)&, double& incoming) {
    require_mutable();
    if (!ic::admits_maximum(incoming)) {
        throw std::invalid_argument("ProgressRing maximum must be finite and greater than zero");
    }
}

void ProgressRing::written(const decltype(maximum)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

void ProgressRing::prepare_write(const decltype(ring_style)&, ProgressRingStyle&) {
    require_mutable();
}

void ProgressRing::written(const decltype(ring_style)&) {
    invalidate(Dirty::paint);
}

// property_codemod end ProgressRing

} // namespace gui_forms
