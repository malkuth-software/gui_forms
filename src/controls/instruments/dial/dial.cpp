#include "../../../core/binding/property_table/local_entries.hpp"
#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/dial.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "stxlib/math.hpp"

#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "../../basic/number_text.hpp"
#include "dial_ic_checks.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <exception>
#include <numbers>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include <typeinfo>

namespace gui_forms {
namespace ic = detail::ic::dial;
namespace {

// The scale: from -135 to +135 degrees about twelve o'clock.
constexpr double sweep_start = -0.75 * std::numbers::pi;
constexpr double sweep = 1.5 * std::numbers::pi;
// At most this many scale marks, one per tick_frequency.
constexpr std::size_t most_marks = 101U;
// A scale mark is this share of the face's side; the knob this share; the
// needle stops this share of the knob's side short of its edge.
constexpr double mark_share = 0.035;
constexpr double knob_share = 0.56;
constexpr double needle_inset_share = 0.1;

constexpr stx::Array<PartField<Dial::Parts>, 7> dial_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &Dial::Parts::region},
    {.declaration = {.name = "track", .role = PartRole::arc, .composed_from = {}, .states = {}},
     .member = &Dial::Parts::track},
    {.declaration = {.name = "value_arc", .role = PartRole::arc, .composed_from = {}, .states = {}},
     .member = &Dial::Parts::value_arc},
    {.declaration = {.name = "graticule", .role = PartRole::graticule, .composed_from = {}, .states = {}},
     .member = &Dial::Parts::graticule},
    {.declaration = {.name = "thumb", .role = PartRole::thumb, .composed_from = {}, .states = {}},
     .member = &Dial::Parts::thumb},
    {.declaration = {.name = "needle", .role = PartRole::needle, .composed_from = {}, .states = {}},
     .member = &Dial::Parts::needle},
    {.declaration = {.name = "focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &Dial::Parts::focus},
}};

constexpr stx::Array<PartDeclaration, 7> dial_parts = part_declarations(dial_part_fields);

constexpr stx::Array<AnatomyState, 9> dial_states{
    AnatomyState::normal,  AnatomyState::pressed, AnatomyState::captured,
    AnatomyState::enabled, AnatomyState::disabled, AnatomyState::focused,
    AnatomyState::focus_visible, AnatomyState::selected, AnatomyState::hot,
};

constexpr ControlAnatomy dial_anatomy{
    .control_id = "dial",
    .parts = dial_parts,
    .states = dial_states,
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

// The square of side twice `half` centred on `centre`.
Rect centred_square(Point centre, double half) noexcept {
    const Rect square{centre.x - half, centre.y - half, half * 2.0, half * 2.0};
    return square;
}

} // namespace

Dial::Dial(StableId stable_id) : RangeControl(std::move(stable_id)) {
    follow_framework_states(typeid(Dial));
    // Its routine draws the parts its declaration gives (stage C, 2.10).
    paint_declared_parts(typeid(Dial));
    focusable = true;
    cursor = stxlib::Optional<CursorKind>::of(CursorKind::hand);
    // A finger turns the dial in any direction, so no drag over it pans
    // (TouchAction); two fingers still pinch the view around it.
    set_touch_action(TouchAction::pinch_zoom);
}

double Dial::ratio() const noexcept {
    const double span = maximum.read() - minimum.read();
    if (!(span > 0.0)) {
        return 0.0;
    }
    const double result = std::clamp((value.read() - minimum.read()) / span, 0.0, 1.0);
    return result;
}

double Dial::pointer_angle() const noexcept {
    const double angle = sweep_start + sweep * ratio();
    return angle;
}

Dial::Face Dial::face() const noexcept {
    Face placed;
    const Rect bounds = local_bounds();
    const double side = std::floor(std::min(bounds.width, bounds.height));
    if (!(side > 0.0)) {
        return placed;
    }
    placed.centre = Point{bounds.x + bounds.width * 0.5, bounds.y + bounds.height * 0.5};
    placed.mark = std::max(2.0, std::round(side * mark_share));
    // The marks ring the outside, a mark in from the edge; the arc lies
    // inside them, a mark and a half further in, around the knob.
    placed.mark_radius = std::max(0.0, side * 0.5 - placed.mark);
    placed.arc = centred_square(placed.centre, std::max(0.0, placed.mark_radius - placed.mark * 1.5));
    placed.knob = std::floor(side * knob_share);
    return placed;
}

Rect Dial::mark_at(Point centre, double radius, double at, double side) noexcept {
    // Clockwise from twelve o'clock, in y-down coordinates.
    const double angle = sweep_start + sweep * at;
    double turn_sine = 0.0;
    double turn_cosine = 0.0;
    stxlib::math::sincos(angle, turn_sine, turn_cosine);
    const double x = centre.x + radius * turn_sine;
    const double y = centre.y - radius * turn_cosine;
    const Rect square{x - side * 0.5, y - side * 0.5, side, side};
    return square;
}

Rect Dial::knob_bounds() const noexcept {
    const Face placed = face();
    const Rect knob{placed.centre.x - placed.knob * 0.5, placed.centre.y - placed.knob * 0.5, placed.knob,
                    placed.knob};
    return knob;
}

Rect Dial::needle_bounds() const noexcept {
    const Face placed = face();
    const double half = std::max(0.0, placed.knob * (0.5 - needle_inset_share));
    const Rect needle = centred_square(placed.centre, half);
    return needle;
}

double Dial::value_from_window_point(Point point, double previous) const noexcept {
    // A disposed dial is hit by nothing: the value stays.
    const stxlib::Optional<Point> mapped = hit_point_from_window(point);
    if (mapped.absent()) {
        return previous;
    }
    const Point local = (*mapped.value());
    const Face placed = face();
    const double dx = local.x - placed.centre.x;
    const double dy = local.y - placed.centre.y;
    if (dx == 0.0 && dy == 0.0) {
        return previous;
    }
    // Clockwise from twelve o'clock, from -pi to pi.
    // 0.0 - dy, never -0: STXlib's atan2 follows Annex F at signed zeros
    // (atan2(+0, -0) = pi), and the centre keeps angle 0.
    const double angle = stxlib::math::atan2(dx, 0.0 - dy);
    double at = 0.0;
    if (angle < sweep_start || angle > sweep_start + sweep) {
        // In the gap at the bottom: stay at the end the value is nearer.
        const double span = maximum.read() - minimum.read();
        const double previous_ratio = span > 0.0 ? (previous - minimum.read()) / span : 0.0;
        at = previous_ratio < 0.5 ? 0.0 : 1.0;
    } else {
        at = (angle - sweep_start) / sweep;
    }
    const double result = minimum.read() + at * (maximum.read() - minimum.read());
    return result;
}

AnatomyStateSet Dial::anatomy_states() const {
    AnatomyStateSet states = base_anatomy_states();
    if (tracking_) {
        states.erase(AnatomyState::normal);
        states.insert(AnatomyState::pressed);
        states.insert(AnatomyState::captured);
    }
    return states;
}

Size Dial::measure(Size available) {
    const Rect requested = requested_bounds();
    const double width = requested.width > 0.0 ? requested.width : 72.0;
    const double height = requested.height > 0.0 ? requested.height : 72.0;
    const Size measured{std::min(available.width, width), std::min(available.height, height)};
    return measured;
}

void Dial::on_paint(Painter& painter, Rect) {
    const Face placed = face();
    if (placed.arc.empty()) {
        return;
    }
    const Dial::Parts declared = parts();
    const double reading = ratio();

    PartPaint track{.role = PartRole::arc, .bounds = declared.track.bounds, .states = declared.track.drawn_state_set(),
                    .family = ControlVisualRole::progress};
    track.arc.set(PartArc{.start = sweep_start, .sweep = sweep});
    track.key.set(PartKey{"track", {}, {}});
    paint_part(painter, *this, track);
    if (show_arc.read() && reading > 0.0) {
        PartPaint lit{.role = PartRole::arc, .bounds = declared.value_arc.bounds,
                      .states = declared.value_arc.drawn_state_set(), .family = ControlVisualRole::progress};
        lit.arc.set(PartArc{.start = sweep_start, .sweep = sweep * reading});
        lit.key.set(PartKey{"value_arc", {}, {}});
        paint_part(painter, *this, lit);
    }

    // One mark per tick_frequency, at most most_marks.
    const double frequency = tick_frequency.read();
    const double span = maximum.read() - minimum.read();
    if (frequency > 0.0 && span > 0.0) {
        const double requested = std::floor(span / frequency) + 1.0;
        const double held = std::clamp(requested, 2.0, static_cast<double>(most_marks));
        const std::size_t marks = gui_forms::detail::saturating_cast<std::size_t>(held);
        PartPaint mark{.role = PartRole::graticule, .states = declared.graticule.drawn_state_set(),
                       .family = ControlVisualRole::progress};
        mark.corner_radius.set(placed.mark * 0.5);
        for (std::size_t index = 0U; index < marks; ++index) {
            const double at = static_cast<double>(index) / static_cast<double>(marks - 1U);
            mark.bounds = mark_at(placed.centre, placed.mark_radius, at, placed.mark);
            // A piece of the graticule (whose rectangle is the marks'
            // extent), keyed under the piece name "mark".
            mark.key.set(PartKey{"graticule", "mark", stxlib::Optional<std::size_t>::of(index)});
            paint_part(painter, *this, mark);
        }
    }

    const Rect knob = declared.thumb.bounds;
    PartPaint thumb{.role = PartRole::thumb, .bounds = knob, .states = declared.thumb.drawn_state_set(),
                    .family = ControlVisualRole::button};
    thumb.corner_radius.set(knob.width * 0.5);
    thumb.key.set(PartKey{"thumb", {}, {}});
    paint_part(painter, *this, thumb);

    PartPaint needle{.role = PartRole::needle, .bounds = declared.needle.bounds,
                     .states = declared.needle.drawn_state_set(), .family = ControlVisualRole::progress};
    needle.arc.set(PartArc{.start = pointer_angle(), .sweep = 0.0});
    needle.key.set(PartKey{"needle", {}, {}});
    paint_part(painter, *this, needle);

    if (focused_in_surface()) {
        PartPaint focus = thumb;
        focus.bounds = declared.focus.bounds;
        focus.states = declared.focus.drawn_state_set();
        focus.role = PartRole::focus;
        focus.key.set(PartKey{"focus", {}, {}});
        paint_part(painter, *this, focus);
    }
}

void Dial::on_mouse_wheel(MouseEventArgs& arguments) {
    if (arguments.wheel_delta.y != 0.0) {
        const bool incrementing = arguments.wheel_delta.y > 0.0;
        set_value_from_input(value.read() + (incrementing ? small_change.read() : -small_change.read()),
                             incrementing ? RangeAction::small_increment : RangeAction::small_decrement);
        arguments.handled = true;
    }
    RangeControl::on_mouse_wheel(arguments);
}

void Dial::on_mouse_down(MouseEventArgs& arguments) {
    if (arguments.button == PointerButton::primary) {
        tracking_ = true;
        set_value_from_input(value_from_window_point(arguments.window_position, value.read()),
                             RangeAction::thumb_track);
        invalidate_states();
        arguments.handled = true;
    }
    RangeControl::on_mouse_down(arguments);
}

void Dial::on_mouse_move(MouseEventArgs& arguments) {
    if (tracking_) {
        set_value_from_input(value_from_window_point(arguments.window_position, value.read()),
                             RangeAction::thumb_track);
        arguments.handled = true;
    }
    RangeControl::on_mouse_move(arguments);
}

void Dial::on_mouse_up(MouseEventArgs& arguments) {
    if (arguments.button == PointerButton::primary && tracking_) {
        tracking_ = false;
        set_value_from_input(value_from_window_point(arguments.window_position, value.read()),
                             RangeAction::thumb_position);
        invalidate_states();
        arguments.handled = true;
    }
    RangeControl::on_mouse_up(arguments);
}

// The window ends a primary press's capture after its release, when
// tracking has already ended; any other loss ends the drag here, so a later
// hover move does not set the value (A-gf-controls-05-F4).
void Dial::on_mouse_capture_changed() {
    RangeControl::on_mouse_capture_changed();
    if (!tracking_) {
        return;
    }
    tracking_ = false;
    invalidate_states();
}

void Dial::on_key_down(KeyEventArgs& arguments) {
    RangeControl::on_key_down(arguments);
    if (arguments.handled) {
        return;
    }
    double next = value.read();
    RangeAction action = RangeAction::thumb_position;
    bool recognized = true;
    switch (arguments.physical_key) {
    case PhysicalKey::left:
    case PhysicalKey::down:
        next -= small_change.read();
        action = RangeAction::small_decrement;
        break;
    case PhysicalKey::right:
    case PhysicalKey::up:
        next += small_change.read();
        action = RangeAction::small_increment;
        break;
    case PhysicalKey::page_down:
        next -= large_change.read();
        action = RangeAction::large_decrement;
        break;
    case PhysicalKey::page_up:
        next += large_change.read();
        action = RangeAction::large_increment;
        break;
    case PhysicalKey::home:
        next = minimum.read();
        action = RangeAction::first;
        break;
    case PhysicalKey::end:
        next = maximum.read();
        action = RangeAction::last;
        break;
    default:
        recognized = false;
        break;
    }
    if (recognized) {
        set_value_from_input(next, action);
        arguments.handled = true;
    }
}

void Dial::on_focus_changed(bool focused) {
    Dirty changed = Dirty::semantics;
    if (!focused) {
        if (tracking_) {
            changed |= Dirty::paint;
        }
        tracking_ = false;
    }
    invalidate(changed);
}

SemanticDescriptor Dial::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::slider;
    descriptor.name = accessible_name.read();
    descriptor.description = accessible_description.read();
    std::ostringstream shown;
    shown.imbue(std::locale::classic());
    shown << value.read();
    descriptor.value = shown.str();
    descriptor.numeric_value.set(value.read());
    descriptor.minimum_value.set(minimum.read());
    descriptor.maximum_value.set(maximum.read());
    descriptor.small_step.set(small_change.read());
    descriptor.large_step.set(large_change.read());
    descriptor.actions = {SemanticAction::focus, SemanticAction::increment, SemanticAction::decrement,
                          SemanticAction::set_value};
    descriptor.exposed = true;
    return descriptor;
}

bool Dial::on_semantic_action(SemanticAction action, std::string_view value_text) {
    if (action == SemanticAction::increment || action == SemanticAction::decrement) {
        const bool increasing = action == SemanticAction::increment;
        set_value_from_input(value.read() + (increasing ? small_change.read() : -small_change.read()),
                             increasing ? RangeAction::small_increment : RangeAction::small_decrement);
        return true;
    }
    if (action == SemanticAction::set_value) {
        double parsed{};
        if (!number_text::parse_finite_decimal(value_text, parsed)) {
            return false;
        }
        // A refusal by a bound value's validation fails the client's request.
        try {
            const bool changed = set_value_from_input(parsed, RangeAction::thumb_position);
            return changed || parsed == value.read();
        } catch (const std::exception&) {
            return false;
        }
    }
    return RangeControl::on_semantic_action(action, value_text);
}

const ControlAnatomy& Dial::anatomy() const noexcept {
    return dial_anatomy;
}

void Dial::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Face placed = face();
    Parts record;
    record.region = PartGeometry::from_bounds(local_bounds());
    if (!placed.arc.empty()) {
        record.track = PartGeometry::from_bounds(placed.arc);
        if (show_arc.read() && ratio() > 0.0) {
            record.value_arc = PartGeometry::from_bounds(placed.arc);
        }
        if (tick_frequency.read() > 0.0) {
            // The marks' extent: the ends, twelve o'clock and the sides.
            const Rect low = mark_at(placed.centre, placed.mark_radius, 0.0, placed.mark);
            const Rect top = mark_at(placed.centre, placed.mark_radius, 0.5, placed.mark);
            const Rect high = mark_at(placed.centre, placed.mark_radius, 1.0, placed.mark);
            const Rect left_side = mark_at(placed.centre, placed.mark_radius, 1.0 / 6.0, placed.mark);
            const Rect right_side = mark_at(placed.centre, placed.mark_radius, 5.0 / 6.0, placed.mark);
            record.graticule = PartGeometry::from_bounds(joined(joined(joined(low, top), joined(high, left_side)),
                                                                right_side));
        }
        const Rect knob = knob_bounds();
        record.thumb = PartGeometry::from_bounds(knob);
        record.needle = PartGeometry::from_bounds(needle_bounds());
        record.focus = PartGeometry::from_bounds(knob);
        // Drawn in the dial's states; the value arc and needle lit
        // (selected), the focus ring with focus_visible.
        const AnatomyStateSet drawn_states = anatomy_states();
        AnatomyStateSet lit_states = drawn_states;
        lit_states.insert(AnatomyState::selected);
        AnatomyStateSet focus_states = drawn_states;
        focus_states.insert(AnatomyState::focus_visible);
        record.track.drawn_states.set(drawn_states);
        record.value_arc.drawn_states.set(lit_states);
        record.graticule.drawn_states.set(drawn_states);
        record.thumb.drawn_states.set(drawn_states);
        record.needle.drawn_states.set(lit_states);
        record.focus.drawn_states.set(focus_states);
    }
    write_parts(anatomy(), dial_part_fields, record, geometry);
}

Dial::Parts Dial::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), dial_part_fields, published.parts(), record);
    return record;
}

// property_codemod begin Dial (tools/property_families/dial.json; generated, do not edit)

namespace {

constexpr PropertySpec dial_tick_frequency_spec{
    .name = "tick_frequency",
    .kind = BindingValueKind::number,
    .category = "Appearance",
    .description = "Distance in value units between scale marks.",
    .default_value = PropertyDefault::number(10.0),
    .effects = Dirty::paint,
    .range = PropertyRange::at_least(0.0),
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec dial_show_arc_spec{
    .name = "show_arc",
    .kind = BindingValueKind::boolean,
    .category = "Appearance",
    .description = "Whether the scale lights the arc up to the value.",
    .default_value = PropertyDefault::boolean(true),
    .effects = Dirty::paint,
    .bindable = false,
    .assignable_member = true,
};

} // namespace

const std::array<PropertyEntry, Dial::dial_property_count>& Dial::dial_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 2U> own{{
        {"tick_frequency", &describe_property<dial_tick_frequency_spec>,
         &read_cell_entry<Dial, decltype(&Dial::tick_frequency), &Dial::tick_frequency>,
         &write_cell_entry<Dial, decltype(&Dial::tick_frequency), &Dial::tick_frequency>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"show_arc", &describe_property<dial_show_arc_spec>,
         &read_cell_entry<Dial, decltype(&Dial::show_arc), &Dial::show_arc>,
         &write_cell_entry<Dial, decltype(&Dial::show_arc), &Dial::show_arc>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "Dial's property table names a property twice");
    static const std::array<PropertyEntry, dial_property_count> entries =
        join_property_tables(RangeControl::range_control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> Dial::property_table() const noexcept {
    const std::array<PropertyEntry, dial_property_count>& entries = dial_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void Dial::prepare_write(const decltype(tick_frequency)&, double& incoming) {
    require_mutable();
    if (!ic::admits_tick_frequency(incoming)) {
        throw std::invalid_argument("dial tick frequency must be finite and not negative");
    }
}

void Dial::written(const decltype(tick_frequency)&) {
    invalidate(Dirty::paint);
}

void Dial::prepare_write(const decltype(show_arc)&, bool&) {
    require_mutable();
}

void Dial::written(const decltype(show_arc)&) {
    invalidate(Dirty::paint);
}

// property_codemod end Dial

} // namespace gui_forms
