#include "../../../core/binding/property_table/local_entries.hpp"
#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/sweep_scope.hpp"

#include "gui_forms/controls/sweep_scope_effects.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "../../../core/failure/fail_fast.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <typeinfo>
#include <utility>

namespace gui_forms {

namespace {

// The scope's layout, in logical units: the caption's band across the top,
// the plot below it, both inset from the scope's edges.
constexpr double scope_inset = 8.0;
constexpr double caption_top = 2.0;
constexpr double caption_height = 18.0;
constexpr double plot_top = caption_top + caption_height + 2.0;
constexpr double plot_bottom_inset = 8.0;
constexpr double graticule_thickness = 1.0;

// The sweep period's admitted range.
constexpr FrameInterval shortest_sweep_period{std::chrono::milliseconds(100)};
constexpr FrameInterval longest_sweep_period{std::chrono::seconds(60)};

// The accents the trace and the sweep take from the theme's ramp: teal
// rising, amber falling (the Gallery exhibit's cyan and amber).
constexpr AccentIndex rising_accent{5U};
constexpr AccentIndex falling_accent{0U};
// The ramp's tints are translucent washes over a material; the trace is
// drawn opaque and the sweep at a little over half.
constexpr std::uint8_t trace_alpha = 255U;
constexpr std::uint8_t sweep_alpha = 150U;

Color with_alpha(Color color, std::uint8_t alpha) noexcept {
    Color result = color;
    result.alpha = alpha;
    return result;
}

constexpr stx::Array<PartField<SweepScope::Parts>, 6> sweep_scope_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &SweepScope::Parts::region},
    {.declaration = {.name = "caption", .role = PartRole::caption, .composed_from = {}, .states = {}},
     .member = &SweepScope::Parts::caption},
    {.declaration = {.name = "plot", .role = PartRole::well, .composed_from = {}, .states = {}},
     .member = &SweepScope::Parts::plot},
    {.declaration = {.name = "graticule", .role = PartRole::divider, .composed_from = {}, .states = {}},
     .member = &SweepScope::Parts::graticule},
    {.declaration = {.name = "indicator", .role = PartRole::indicator, .composed_from = {}, .states = {}},
     .member = &SweepScope::Parts::indicator},
    {.declaration = {.name = "activity", .role = PartRole::activity, .composed_from = {}, .states = {}},
     .member = &SweepScope::Parts::activity},
}};

constexpr stx::Array<StateField<SweepScope::States>, 4> sweep_scope_state_fields{{
    {.state = AnatomyState::normal, .member = &SweepScope::States::normal},
    {.state = AnatomyState::enabled, .member = &SweepScope::States::enabled},
    {.state = AnatomyState::disabled, .member = &SweepScope::States::disabled},
    {.state = AnatomyState::reduced_motion, .member = &SweepScope::States::reduced_motion},
}};

constexpr stx::Array<PartDeclaration, 6> sweep_scope_parts = part_declarations(sweep_scope_part_fields);
constexpr stx::Array<AnatomyState, 4> sweep_scope_states = state_declarations(sweep_scope_state_fields);

constexpr ControlAnatomy sweep_scope_anatomy{
    .control_id = "sweep_scope",
    .parts = sweep_scope_parts,
    .states = sweep_scope_states,
    .custom_states = {},
    .item_systems = {},
};

// The registered scope_sweep effect.
const EffectEntry* scope_sweep_entry() noexcept {
    // The registry is made on first use; failing to allocate it is
    // exhaustion, reported and stopped at the gate (STXC A5).
    const EffectRegistry& registry = detail::call_failing_fast("sweep_scope.effect", &built_in_effect_registry);
    const EffectEntry* const entry = registry.find(ScopeSweep::declaration.name);
    return entry;
}

} // namespace

SweepScope::SweepScope(StableId stable_id)
    : RangeControl(std::move(stable_id)) {
    focusable = false;
    // Its routine draws the parts its declaration gives (stage C, 2.10).
    paint_declared_parts(typeid(SweepScope));
}

// -- properties ----------------------------------------------------------------

void SweepScope::prepare_write(const decltype(sweep_period)&, FrameInterval& incoming) {
    require_mutable();
    if (incoming < shortest_sweep_period || incoming > longest_sweep_period) {
        throw std::out_of_range("SweepScope sweep period must be from 0.1 to 60 seconds");
    }
}

// The period changes only how the trace moves: the plot repaints.
void SweepScope::written(const decltype(sweep_period)&) {
    invalidate(plot_bounds());
}

// The sweep period's table value: seconds.
BindingValue SweepScope::sweep_period_property_value() const {
    const double seconds = std::chrono::duration<double>(sweep_period.read()).count();
    return BindingValue{seconds};
}

void SweepScope::write_sweep_period_property(const BindingValue& value) {
    const double seconds = std::get<double>(value);
    // Converting seconds whose tick count does not fit the interval's integer
    // is undefined (A-gf-controls-05-F2), so values far outside the range are
    // refused before the conversion; prepare_write then checks the exact
    // range on the rounded interval, as before. NaN fails the test too.
    if (!(seconds >= 0.0 && seconds <= 120.0)) {
        throw std::out_of_range("SweepScope sweep period must be from 0.1 to 60 seconds");
    }
    const FrameInterval period = std::chrono::round<FrameInterval>(std::chrono::duration<double>(seconds));
    sweep_period = period;
}

// -- geometry ------------------------------------------------------------------

Size SweepScope::measure(Size available) {
    const Rect requested = requested_bounds();
    const Size preferred{requested.width > 0.0 ? requested.width : 220.0,
                         requested.height > 0.0 ? requested.height : 120.0};
    return {std::min(available.width, preferred.width), std::min(available.height, preferred.height)};
}

Rect SweepScope::plot_bounds() const noexcept {
    const Rect bounds = local_bounds();
    const Rect plot{scope_inset, plot_top, std::max(0.0, bounds.width - scope_inset * 2.0),
                    std::max(0.0, bounds.height - plot_top - plot_bottom_inset)};
    return plot;
}

double SweepScope::graticule_y(std::int32_t line) const noexcept {
    const Rect plot = plot_bounds();
    const double y = plot.y + plot.height * static_cast<double>(line) / static_cast<double>(graticule_lines + 1);
    return y;
}

std::string SweepScope::caption_text() const {
    std::array<char, 32> percent{};
    // snprintf terminates the text even when it cuts it; a cut label is harmless here.
    static_cast<void>(std::snprintf(percent.data(), percent.size(), " %.0f%%", normalized_value() * 100.0));
    std::string text = caption.read();
    text += percent.data();
    return text;
}

// -- anatomy -------------------------------------------------------------------

const ControlAnatomy& SweepScope::anatomy() const noexcept {
    return sweep_scope_anatomy;
}

void SweepScope::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Rect bounds = local_bounds();
    const Rect plot = plot_bounds();
    Parts record;
    record.region.bounds = bounds;
    record.region.present = true;
    record.caption.bounds = Rect{scope_inset, caption_top, plot.width, caption_height};
    record.caption.present = true;
    record.plot.bounds = plot;
    record.plot.present = true;
    // The graticule's extent: its first line to its last.
    const double first = graticule_y(1);
    const double last = graticule_y(graticule_lines);
    record.graticule.bounds = Rect{plot.x, first, plot.width, last - first + graticule_thickness};
    record.graticule.present = true;
    // The trace and the sweep are the effect's, drawn anywhere in the plot.
    record.indicator.bounds = plot;
    record.indicator.present = true;
    record.activity.bounds = plot;
    record.activity.present = true;
    // Plot, graticule and caption are drawn in the scope's states.
    const AnatomyStateSet drawn_states = anatomy_states();
    record.plot.drawn_states.set(drawn_states);
    record.graticule.drawn_states.set(drawn_states);
    record.caption.drawn_states.set(drawn_states);
    write_parts(anatomy(), sweep_scope_part_fields, record, geometry);
}

AnatomyStateSet SweepScope::anatomy_states() const {
    AnatomyStateSet states = base_anatomy_states();
    if (surface_presentation().reduced_motion) {
        states.insert(AnatomyState::reduced_motion);
    }
    return states;
}

SweepScope::Parts SweepScope::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), sweep_scope_part_fields, published.parts(), record);
    return record;
}

SweepScope::States SweepScope::states() const {
    States record;
    read_states(sweep_scope_state_fields, anatomy_states(), record);
    return record;
}

// -- motion --------------------------------------------------------------------

bool SweepScope::sweep_moves() const noexcept {
    if (window() == nullptr || effect_instance_.entry() == nullptr) {
        return false;
    }
    const PresentationSettings settings = surface_presentation();
    const bool moves = !settings.reduced_motion && settings.ambient_motion;
    return moves;
}

void SweepScope::update_sweep_ambient(bool painting) {
    if (window() == nullptr) {
        return;
    }
    MotionClock& clock = (*window()).motion_clock();
    if (!sweep_moves()) {
        clock.withdraw_control_ambient(*this);
        return;
    }
    if (!painting && !clock.control_ambient(*this)) {
        return;
    }
    const double rate = (*(*effect_instance_.entry()).declaration).frames_per_second;
    const FrameInterval interval =
        std::chrono::ceil<FrameInterval>(std::chrono::duration<double>(1.0 / rate));
    const bool started = clock.enlist_control_ambient(*this, interval);
    if (!started) {
        return;
    }
    // Motion starts or resumes: the sweep's time restarts, with no catch-up
    // for the pause.
    effect_instance_.rebase(clock.now());
    effect_paints_seen_ = ~std::uint64_t{0};
}

bool SweepScope::on_ambient_frame(FrameTime now) {
    if (effect_paints_ == effect_paints_seen_) {
        return false;
    }
    effect_paints_seen_ = effect_paints_;
    static_cast<void>(effect_instance_.advance(now));
    invalidate(plot_bounds());
    return true;
}

void SweepScope::on_attached_to_window() {
    RangeControl::on_attached_to_window();
    if (window() != nullptr) {
        presentation_subscription_ = (*window()).presentation_changed().subscribe(
            *this,
            Delegate<const PresentationSettings&>::bind<SweepScope, &SweepScope::on_presentation_changed>(*this));
    }
    update_sweep_ambient(false);
}

void SweepScope::on_presentation_changed(const PresentationSettings&) {
    update_sweep_ambient(false);
    invalidate(Dirty::paint | Dirty::semantics);
}

void SweepScope::on_detached_from_window() noexcept {
    presentation_subscription_.disconnect();
    if (window() != nullptr) {
        (*window()).motion_clock().withdraw_control_ambient(*this);
    }
    RangeControl::on_detached_from_window();
}

// -- paint ---------------------------------------------------------------------

void SweepScope::on_paint(Painter& painter, Rect) {
    const Rect bounds = local_bounds();
    const Rect plot = plot_bounds();
    const SweepScope::Parts declared = parts();
    const AnatomyStateSet states = anatomy_states();
    PartPaint part{};
    part.states = states;
    part.family = ControlVisualRole::panel;
    part.role = PartRole::face;
    part.bounds = bounds;
    // The region's ground is no part of the anatomy: keyed by what it
    // draws (stage C, 2.10).
    part.key.set(PartKey{"face", {}, {}});
    paint_part(painter, *this, part);
    part.family = ControlVisualRole::editor;
    part.role = PartRole::well;
    part.states = declared.plot.drawn_state_set();
    part.bounds = declared.plot.bounds;
    part.key.set(PartKey{"plot", {}, {}});
    paint_part(painter, *this, part);
    // One divider per line: pieces of the graticule (whose rectangle is
    // their extent), keyed under the piece name "line".
    part.role = PartRole::divider;
    part.states = declared.graticule.drawn_state_set();
    for (std::int32_t line = 1; line <= graticule_lines; ++line) {
        part.bounds = Rect{plot.x, graticule_y(line), plot.width, graticule_thickness};
        part.key.set(PartKey{"graticule", "line", stxlib::Optional<std::size_t>::of(static_cast<std::size_t>(line - 1))});
        paint_part(painter, *this, part);
    }
    const std::string caption_line = caption_text();
    part.family = ControlVisualRole::panel;
    part.role = PartRole::caption;
    part.states = declared.caption.drawn_state_set();
    part.bounds = declared.caption.bounds;
    part.text = lend_paint_text(caption_line);
    part.font = effective_font(FontSpec{FontRole::monospace, 12.0, 600, false});
    part.key.set(PartKey{"caption", {}, {}});
    paint_part(painter, *this, part);

    // The trace and the sweep (effect programs, design note section 8),
    // drawn in the plot; still while motion is reduced or off.
    const EffectEntry* const entry = scope_sweep_entry();
    if (entry == nullptr) {
        return;
    }
    if (effect_instance_.entry() != entry) {
        effect_instance_.attach(*entry, effect_default_seed(stable_id().value(), ScopeSweep::declaration.name),
                                FrameClock::now());
    }
    // A paint after the clock dropped the sweep (the scope was hidden)
    // enlists it again.
    effect_paints_ = effect_paints_ + 1U;
    update_sweep_ambient(true);
    EffectView<SweepScope> view{};
    view.fraction = normalized_value();
    view.plot = Size{plot.width, plot.height};
    view.rising = with_alpha(product::accent_colour(*this, rising_accent), trace_alpha);
    view.falling = with_alpha(product::accent_colour(*this, falling_accent), trace_alpha);
    view.sweep = with_alpha(product::accent_colour(*this, rising_accent), sweep_alpha);
    view.period_seconds = std::chrono::duration<double>(sweep_period.read()).count();
    const bool suppressed = window() != nullptr && (*window()).motion_clock().ambient_suppressed();
    const bool still = !sweep_moves() || suppressed;
    const double scale = surface_scale();
    effect_instance_.paint(painter, plot, scale, still, view);
}

// -- semantics and input -------------------------------------------------------

bool SweepScope::hit_test_local(Point) const {
    // The scope is read-only: the pointer passes through it.
    return false;
}

SemanticDescriptor SweepScope::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    // It measures a signal within a known range; it reports no task's
    // progress, so it is a meter, as a gauge is.
    descriptor.role = SemanticRole::meter;
    descriptor.name = accessible_name.read().empty() ? caption.read() : accessible_name.read();
    descriptor.description = accessible_description.read();
    descriptor.value = caption_text();
    descriptor.numeric_value.set(value.read());
    descriptor.minimum_value.set(minimum.read());
    descriptor.maximum_value.set(maximum.read());
    descriptor.exposed = true;
    return descriptor;
}

// property_codemod begin SweepScope (tools/property_families/sweep_scope.json; generated, do not edit)

namespace {

constexpr PropertySpec sweep_scope_caption_spec{
    .name = "caption",
    .kind = BindingValueKind::text,
    .category = "Appearance",
    .description = "The words drawn before the level's percentage.",
    .default_value = PropertyDefault::text("LEVEL"),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec sweep_scope_sweep_period_spec{
    .name = "sweep_period",
    .kind = BindingValueKind::number,
    .category = "Behavior",
    .description = "Seconds the sweep takes to cross the trace once, from 0.1 to 60.",
    .default_value = PropertyDefault::number(1.234568),
    .effects = Dirty::paint,
    .range = PropertyRange::between(0.1, 60.0),
    .bindable = false,
};

} // namespace

const std::array<PropertyEntry, SweepScope::sweep_scope_property_count>& SweepScope::sweep_scope_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 2U> own{{
        {"caption", &describe_property<sweep_scope_caption_spec>,
         &read_cell_entry<SweepScope, decltype(&SweepScope::caption), &SweepScope::caption>,
         &write_cell_entry<SweepScope, decltype(&SweepScope::caption), &SweepScope::caption>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"sweep_period", &describe_property<sweep_scope_sweep_period_spec>,
         &read_member_entry<SweepScope, decltype(&SweepScope::sweep_period_property_value), &SweepScope::sweep_period_property_value>,
         &write_member_entry<SweepScope, decltype(&SweepScope::write_sweep_period_property), &SweepScope::write_sweep_period_property>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "SweepScope's property table names a property twice");
    static const std::array<PropertyEntry, sweep_scope_property_count> entries =
        join_property_tables(RangeControl::range_control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> SweepScope::property_table() const noexcept {
    const std::array<PropertyEntry, sweep_scope_property_count>& entries = sweep_scope_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void SweepScope::prepare_write(const decltype(caption)&, std::string&) {
    require_mutable();
}

void SweepScope::written(const decltype(caption)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

// property_codemod end SweepScope

} // namespace gui_forms
