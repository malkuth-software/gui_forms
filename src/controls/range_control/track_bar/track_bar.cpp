#include "../../../core/binding/property_table/local_entries.hpp"
#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/track_bar.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"

#include "../range_control_rendering.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../basic/number_text.hpp"
#include "track_bar_ic_checks.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <typeinfo>

namespace gui_forms {
namespace ic = detail::ic::track_bar;
using namespace range_control_detail;

namespace {

// The TrackBarVisualStyle enumeration, numbered as declared. Static storage; any thread
// may read it.
constexpr stx::Array<PropertyEnumChoiceSpec, 3U> track_bar_visual_style_enum_choices{{{"classic", 0}, {"filled", 1}, {"compact", 2}}};
constexpr PropertyEnumerationSpec track_bar_visual_style_enum_spec{"track_bar_visual_style", track_bar_visual_style_enum_choices, false};
constexpr PropertyEnumerationSource track_bar_visual_style_enum = &property_enumeration<track_bar_visual_style_enum_spec>;

} // namespace

TrackBar::TrackBar(StableId stable_id)
    : RangeControl(std::move(stable_id)) {
    follow_framework_states(typeid(TrackBar));
    paint_declared_parts(typeid(TrackBar));
    focusable = true;
    cursor = stxlib::Optional<CursorKind>::of(CursorKind::hand);
}

TouchDeclaration TrackBar::touch_declaration(Point window_position) const {
    TouchDeclaration declaration = RangeControl::touch_declaration(window_position);
    if (declaration.allows != TouchAction::automatic) {
        return declaration;
    }
    const TouchAction across =
        orientation.read() == Orientation::horizontal ? TouchAction::pan_y : TouchAction::pan_x;
    declaration.allows = across | TouchAction::pinch_zoom;
    return declaration;
}

Size TrackBar::measure(Size available) {
    const Rect requested = requested_bounds();
    const Size preferred = orientation.read() == Orientation::horizontal
        ? Size{requested.width > 0.0 ? requested.width : 160.0,
               requested.height > 0.0 ? requested.height : 28.0}
        : Size{requested.width > 0.0 ? requested.width : 28.0,
               requested.height > 0.0 ? requested.height : 160.0};
    return {std::min(available.width, preferred.width),
            std::min(available.height, preferred.height)};
}

namespace {

// The thumb is pressed and captures the pointer while dragged.
constexpr stx::Array<AnatomyState, 2> track_bar_thumb_states{{
    AnatomyState::pressed, AnatomyState::captured}};

constexpr stx::Array<PartField<TrackBar::Parts>, 6> track_bar_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &TrackBar::Parts::region},
    {.declaration = {.name = "track", .role = PartRole::track, .composed_from = {}, .states = {}},
     .member = &TrackBar::Parts::track},
    {.declaration = {.name = "fill", .role = PartRole::fill, .composed_from = {}, .states = {}},
     .member = &TrackBar::Parts::fill},
    {.declaration = {.name = "ticks", .role = PartRole::glyph, .composed_from = {}, .states = {}},
     .member = &TrackBar::Parts::ticks},
    {.declaration = {.name = "thumb", .role = PartRole::thumb, .composed_from = {},
                     .states = track_bar_thumb_states},
     .member = &TrackBar::Parts::thumb},
    {.declaration = {.name = "focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &TrackBar::Parts::focus},
}};

constexpr stx::Array<StateField<TrackBar::States>, 7> track_bar_state_fields{{
    {.state = AnatomyState::normal, .member = &TrackBar::States::normal},
    {.state = AnatomyState::pressed, .member = &TrackBar::States::pressed},
    {.state = AnatomyState::captured, .member = &TrackBar::States::captured},
    {.state = AnatomyState::enabled, .member = &TrackBar::States::enabled},
    {.state = AnatomyState::disabled, .member = &TrackBar::States::disabled},
    {.state = AnatomyState::focused, .member = &TrackBar::States::focused},
    {.state = AnatomyState::focus_visible, .member = &TrackBar::States::focus_visible},
}};

constexpr stx::Array<PartDeclaration, 6> track_bar_parts =
    part_declarations(track_bar_part_fields);
constexpr stx::Array<AnatomyState, 7> track_bar_states =
    state_declarations(track_bar_state_fields);

constexpr ControlAnatomy track_bar_anatomy{
    .control_id = "track_bar",
    .parts = track_bar_parts,
    .states = track_bar_states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

bool TrackBar::minimum_at_far_end() const noexcept {
    // Horizontal: the minimum is at the inline start, the right of a
    // mirrored bar, and `reversed` swaps the ends. Vertical: the minimum is
    // at the bottom, and `reversed` puts it at the top.
    if (orientation.read() == Orientation::horizontal) {
        const bool far = mirrored_axis() != reversed.read();
        return far;
    }
    return reversed.read();
}

Rect TrackBar::value_span_bounds() const noexcept {
    const Rect bounds = local_bounds();
    if (orientation.read() == Orientation::horizontal) {
        const Rect span{track_inset, bounds.height * 0.5 - 2.5,
                        std::max(0.0, bounds.width - track_inset * 2.0), 5.0};
        return span;
    }
    const Rect span{bounds.width * 0.5 - 2.5, track_inset, 5.0,
                    std::max(0.0, bounds.height - track_inset * 2.0)};
    return span;
}

Rect TrackBar::track_bounds() const noexcept {
    const Rect span = value_span_bounds();
    if (visual_style.read() == TrackBarVisualStyle::classic) {
        return span;
    }
    if (orientation.read() == Orientation::horizontal) {
        const Rect groove{span.x, span.y + 1.5, span.width, 2.0};
        return groove;
    }
    const Rect groove{span.x + 1.5, span.y, 2.0, span.height};
    return groove;
}

Rect TrackBar::fill_bounds() const noexcept {
    if (visual_style.read() == TrackBarVisualStyle::classic) {
        return {};
    }
    Rect filled = track_bounds();
    if (orientation.read() == Orientation::horizontal) {
        // From the minimum's end: the right of a mirrored bar (or of a
        // reversed one).
        const double width = filled.width * normalized_value();
        if (minimum_at_far_end()) {
            filled.x += filled.width - width;
        }
        filled.width = width;
    } else {
        // From the bottom, or from the top of a reversed bar.
        const double height = filled.height * normalized_value();
        if (!minimum_at_far_end()) {
            filled.y += filled.height - height;
        }
        filled.height = height;
    }
    return filled;
}

Rect TrackBar::thumb_bounds() const noexcept {
    const Rect bounds = local_bounds();
    const Rect span = value_span_bounds();
    const double ratio = normalized_value();
    double thumb_side = 14.0;
    if (visual_style.read() == TrackBarVisualStyle::compact) {
        thumb_side = 8.0;
    } else if (visual_style.read() == TrackBarVisualStyle::filled) {
        thumb_side = 12.0;
    }
    if (thumb_extent.read() > 0.0) {
        thumb_side = thumb_extent.read();
    }
    if (orientation.read() == Orientation::horizontal) {
        const double along = minimum_at_far_end() ? 1.0 - ratio : ratio;
        const Rect thumb{span.x + along * span.width - thumb_side * 0.5,
                         std::max(2.0, (bounds.height - thumb_side) * 0.5),
                         thumb_side, thumb_side};
        return thumb;
    }
    const double down = minimum_at_far_end() ? ratio : 1.0 - ratio;
    const Rect thumb{std::max(2.0, (bounds.width - thumb_side) * 0.5),
                     span.y + down * span.height - thumb_side * 0.5,
                     thumb_side, thumb_side};
    return thumb;
}

bool TrackBar::ticks_drawn() const noexcept {
    return show_ticks.read() && visual_style.read() != TrackBarVisualStyle::compact;
}

Rect TrackBar::ticks_bounds() const noexcept {
    if (!ticks_drawn()) {
        return {};
    }
    // Tick lines are one unit wide and centred on their positions, so the
    // band reaches half a unit past each end of the value span.
    const Rect span = value_span_bounds();
    if (orientation.read() == Orientation::horizontal) {
        const Rect band{span.x - 0.5, span.bottom() + 2.0, span.width + 1.0, 3.0};
        return band;
    }
    const Rect band{span.right() + 2.0, span.y - 0.5, 3.0, span.height + 1.0};
    return band;
}

const ControlAnatomy& TrackBar::anatomy() const noexcept {
    return track_bar_anatomy;
}

void TrackBar::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Rect thumb = thumb_bounds();
    Parts record;
    record.region = PartGeometry::from_bounds(local_bounds());
    record.track = PartGeometry::from_bounds(track_bounds());
    record.fill = PartGeometry::from_bounds(fill_bounds());
    record.ticks = PartGeometry::from_bounds(ticks_bounds());
    record.thumb = PartGeometry::from_bounds(thumb);
    if (tracking_) {
        record.thumb.states.insert(AnatomyState::pressed);
        record.thumb.states.insert(AnatomyState::captured);
    }
    // The track bar shows focus on its thumb.
    record.focus = PartGeometry::from_bounds(thumb);
    // Where and in which states on_paint draws them: the track over the
    // value span in the classic style; every part in the control's states,
    // the fill selected and the focus ring focus visible.
    record.track.drawn.set(visual_style.read() == TrackBarVisualStyle::classic ? value_span_bounds() : track_bounds());
    const AnatomyStateSet drawn_states = anatomy_states();
    record.track.drawn_states.set(drawn_states);
    AnatomyStateSet lit = drawn_states;
    lit.insert(AnatomyState::selected);
    record.fill.drawn_states.set(lit);
    record.ticks.drawn_states.set(drawn_states);
    record.thumb.drawn_states.set(drawn_states);
    AnatomyStateSet focus_states = drawn_states;
    focus_states.insert(AnatomyState::focus_visible);
    record.focus.drawn_states.set(focus_states);
    write_parts(anatomy(), track_bar_part_fields, record, geometry);
}

AnatomyStateSet TrackBar::anatomy_states() const {
    AnatomyStateSet states = base_anatomy_states();
    if (tracking_) {
        states.erase(AnatomyState::normal);
        states.insert(AnatomyState::pressed);
        states.insert(AnatomyState::captured);
    }
    return states;
}

TrackBar::Parts TrackBar::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), track_bar_part_fields, published.parts(), record);
    return record;
}

TrackBar::States TrackBar::states() const {
    States record;
    read_states(track_bar_state_fields, anatomy_states(), record);
    return record;
}

// The track, the fill (modern style), the ticks, the thumb and the focus
// cue are parts the theme's engine draws in the control's anatomy states.
// The classic style shows the value span as its track and no fill; the
// modern style the full track and the filled part of it.
void TrackBar::on_paint(Painter& painter, Rect) {
    const bool horizontal = orientation.read() == Orientation::horizontal;
    const TrackBar::Parts declared = parts();
    const Rect span = value_span_bounds();
    const bool classic = visual_style.read() == TrackBarVisualStyle::classic;
    PartPaint track;
    track.family = ControlVisualRole::progress;
    track.role = PartRole::track;
    track.bounds = declared.track.drawn_bounds();
    track.states = declared.track.drawn_state_set();
    track.key.set(PartKey{"track", {}, {}});
    paint_part(painter, *this, track);
    if (!classic) {
        PartPaint fill;
        fill.family = ControlVisualRole::progress;
        fill.role = PartRole::fill;
        fill.bounds = declared.fill.bounds;
        fill.states = declared.fill.drawn_state_set();
        fill.key.set(PartKey{"fill", {}, {}});
        paint_part(painter, *this, fill);
    }

    if (ticks_drawn()) {
        const double value_range = maximum.read() - minimum.read();
        const double requested_count = std::floor(value_range / tick_frequency.read());
        const std::size_t bounded_count = gui_forms::detail::saturating_cast<std::size_t>(
            std::min(requested_count, 256.0));
        PartPaint tick;
        tick.family = ControlVisualRole::panel;
        tick.role = PartRole::divider;
        tick.states = declared.ticks.drawn_state_set();
        for (std::size_t index = 0; index <= bounded_count; ++index) {
            const double ratio = bounded_count == 0U
                ? 0.0 : static_cast<double>(index) /
                    static_cast<double>(bounded_count);
            if (horizontal) {
                const double x = span.x + ratio * span.width;
                tick.bounds = {x - 0.5, span.y + span.height + 2.0, 1.0, 3.0};
            } else {
                const double y = span.y + (1.0 - ratio) * span.height;
                tick.bounds = {span.x + span.width + 2.0, y - 0.5, 3.0, 1.0};
            }
            // One piece of the ticks part per tick, keyed by its index.
            tick.key.set(PartKey{"ticks", {}, stxlib::Optional<std::size_t>::of(index)});
            paint_part(painter, *this, tick);
        }
    }

    PartPaint thumb;
    thumb.family = ControlVisualRole::button;
    thumb.role = PartRole::thumb;
    thumb.bounds = declared.thumb.bounds;
    thumb.states = declared.thumb.drawn_state_set();
    thumb.key.set(PartKey{"thumb", {}, {}});
    paint_part(painter, *this, thumb);
    if (focused_in_surface()) {
        PartPaint focus = thumb;
        focus.role = PartRole::focus;
        focus.bounds = declared.focus.bounds;
        focus.states = declared.focus.drawn_state_set();
        focus.key.set(PartKey{"focus", {}, {}});
        paint_part(painter, *this, focus);
    }
}

double TrackBar::value_from_window_point(Point point, double previous) const noexcept {
    // A disposed track bar is hit by nothing: the value stays.
    const stxlib::Optional<Point> mapped = hit_point_from_window(point);
    if (mapped.absent()) {
        return previous;
    }
    const Point local = (*mapped.value());
    const Rect own = client_rectangle();
    double ratio = 0.0;
    if (orientation.read() == Orientation::horizontal) {
        const double span = std::max(1.0, own.width - track_inset * 2.0);
        const double from_left = (local.x - track_inset) / span;
        ratio = minimum_at_far_end() ? 1.0 - from_left : from_left;
    } else {
        const double span = std::max(1.0, own.height - track_inset * 2.0);
        const double from_top = (local.y - track_inset) / span;
        ratio = minimum_at_far_end() ? from_top : 1.0 - from_top;
    }
    ratio = std::clamp(ratio, 0.0, 1.0);
    return minimum.read() + ratio * (maximum.read() - minimum.read());
}

void TrackBar::on_mouse_wheel(MouseEventArgs& arguments) {
    if (arguments.wheel_delta.y != 0.0) {
        const bool incrementing = arguments.wheel_delta.y > 0.0;
        set_value_from_input(value.read() + (incrementing ? small_change.read() : -small_change.read()),
                             incrementing ? RangeAction::small_increment
                                          : RangeAction::small_decrement);
        arguments.handled = true;
    }
    RangeControl::on_mouse_wheel(arguments);
}

void TrackBar::on_mouse_down(MouseEventArgs& arguments) {
    if (arguments.button == PointerButton::primary) {
        tracking_ = true;
        invalidate_states();
        set_value_from_input(value_from_window_point(arguments.window_position, value.read()),
                             RangeAction::thumb_track);
        arguments.handled = true;
    }
    RangeControl::on_mouse_down(arguments);
}

void TrackBar::on_mouse_move(MouseEventArgs& arguments) {
    if (tracking_) {
        set_value_from_input(value_from_window_point(arguments.window_position, value.read()),
                             RangeAction::thumb_track);
        arguments.handled = true;
    }
    RangeControl::on_mouse_move(arguments);
}

void TrackBar::on_mouse_up(MouseEventArgs& arguments) {
    if (arguments.button == PointerButton::primary && tracking_) {
        tracking_ = false;
        invalidate_states();
        arguments.handled = true;
        if (!end_thumb_drag(value_from_window_point(arguments.window_position, value.read()))) {
            return;
        }
    }
    RangeControl::on_mouse_up(arguments);
}

// The window ends a primary press's capture after its release, when
// tracking has already ended; any other loss ends the drag here, so a later
// plain move does not set the value (A-gf-controls-11-F3).
void TrackBar::on_mouse_capture_changed() {
    RangeControl::on_mouse_capture_changed();
    if (!tracking_) {
        return;
    }
    tracking_ = false;
    invalidate_states();
}

void TrackBar::on_key_down(KeyEventArgs& arguments) {
    RangeControl::on_key_down(arguments);
    if (arguments.handled) {
        return;
    }
    double next = value.read();
    RangeAction action = RangeAction::thumb_position;
    bool recognized = true;
    // The arrows move the thumb their way: on a bar whose minimum is at
    // the far end (mirrored, or reversed) Left and Up increment.
    std::uint32_t key = arguments.physical_key;
    const bool horizontal = orientation.read() == Orientation::horizontal;
    const bool far = minimum_at_far_end();
    if (far && horizontal && key == PhysicalKey::left) {
        key = PhysicalKey::right;
    } else if (far && horizontal && key == PhysicalKey::right) {
        key = PhysicalKey::left;
    } else if (far && !horizontal && key == PhysicalKey::up) {
        key = PhysicalKey::down;
    } else if (far && !horizontal && key == PhysicalKey::down) {
        key = PhysicalKey::up;
    }
    switch (key) {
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

void TrackBar::on_focus_changed(bool focused) {
    Dirty changed = Dirty::semantics;
    if (!focused) {
        if (tracking_) {
            changed |= Dirty::paint;
        }
        tracking_ = false;
    }
    invalidate(changed);
}

SemanticDescriptor TrackBar::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::slider;
    descriptor.name = accessible_name.read();
    descriptor.description = accessible_description.read();
    // A default stream writes "%g" in the global C++ locale; this is that
    // text in the C locale's form, which set_value parses back
    // (A-gf-controls-11-F5).
    std::string value_text;
    number_text::append_number_text(value_text, value.read(), std::chars_format::general, 6);
    descriptor.value = value_text;
    descriptor.numeric_value.set(value.read());
    descriptor.minimum_value.set(minimum.read());
    descriptor.maximum_value.set(maximum.read());
    // The arrow keys move by the small change, the page keys by the large.
    descriptor.small_step.set(small_change.read());
    descriptor.large_step.set(large_change.read());
    descriptor.actions = {SemanticAction::focus, SemanticAction::increment,
                          SemanticAction::decrement, SemanticAction::set_value};
    descriptor.exposed = true;
    return descriptor;
}

bool TrackBar::on_semantic_action(SemanticAction action, std::string_view value_text) {
    if (action == SemanticAction::increment || action == SemanticAction::decrement) {
        const bool increasing = action == SemanticAction::increment;
        set_value_from_input(value.read() + (increasing ? small_change.read() : -small_change.read()),
                             increasing ? RangeAction::small_increment
                                        : RangeAction::small_decrement);
        return true;
    }
    if (action == SemanticAction::set_value) {
        double parsed{};
        if (!number_text::parse_finite_decimal(value_text, parsed)) {
            return false;
        }
        // A refusal by a bound value's validation fails the client's request.
        try {
            return set_value_from_input(parsed, RangeAction::thumb_position) || parsed == value.read();
        } catch (const std::exception&) {
            return false;
        }
    }
    return RangeControl::on_semantic_action(action, value_text);
}

// property_codemod begin TrackBar (tools/property_families/track_bar.json; generated, do not edit)

namespace {

constexpr PropertySpec track_bar_tick_frequency_spec{
    .name = "tick_frequency",
    .kind = BindingValueKind::number,
    .category = "Appearance",
    .description = "Distance in value units between tick marks.",
    .default_value = PropertyDefault::number(10.0),
    .effects = Dirty::paint | Dirty::semantics,
    .range = PropertyRange::positive(),
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec track_bar_visual_style_spec{
    .name = "visual_style",
    .kind = BindingValueKind::enumeration,
    .category = "Appearance",
    .description = "How the rail and thumb draw: classic ticks, a filled rail or a compact rail.",
    .default_value = PropertyDefault::enumerator("track_bar_visual_style", "classic", 0),
    .effects = Dirty::paint | Dirty::semantics,
    .enumeration = track_bar_visual_style_enum,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec track_bar_thumb_extent_spec{
    .name = "thumb_extent",
    .kind = BindingValueKind::number,
    .category = "Appearance",
    .description = "The thumb's side in pixels; 0 takes the visual style's.",
    .default_value = PropertyDefault::number(0.0),
    .effects = Dirty::paint | Dirty::semantics,
    .range = PropertyRange::between(0.0, 64.0),
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec track_bar_reversed_spec{
    .name = "reversed",
    .kind = BindingValueKind::boolean,
    .category = "Appearance",
    .description = "Whether the minimum is at the far end of the track.",
    .default_value = PropertyDefault::boolean(false),
    .effects = Dirty::paint | Dirty::hit_test | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

} // namespace

PropertyType PropertyValueTraits<TrackBarVisualStyle>::type() {
    return PropertyType{BindingValueKind::enumeration, false, track_bar_visual_style_enum()};
}

BindingValue PropertyValueTraits<TrackBarVisualStyle>::to_binding(TrackBarVisualStyle value) {
    BindingValue general = enumeration_value_to_binding(value, track_bar_visual_style_enum());
    return general;
}

TrackBarVisualStyle PropertyValueTraits<TrackBarVisualStyle>::from_binding(const BindingValue& value) {
    const TrackBarVisualStyle typed = enumeration_value_from_binding<TrackBarVisualStyle>(value);
    return typed;
}

const std::array<PropertyEntry, TrackBar::track_bar_property_count>& TrackBar::track_bar_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 4U> own{{
        {"tick_frequency", &describe_property<track_bar_tick_frequency_spec>,
         &read_cell_entry<TrackBar, decltype(&TrackBar::tick_frequency), &TrackBar::tick_frequency>,
         &write_cell_entry<TrackBar, decltype(&TrackBar::tick_frequency), &TrackBar::tick_frequency>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"visual_style", &describe_property<track_bar_visual_style_spec>,
         &read_cell_entry<TrackBar, decltype(&TrackBar::visual_style), &TrackBar::visual_style>,
         &write_cell_entry<TrackBar, decltype(&TrackBar::visual_style), &TrackBar::visual_style>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"thumb_extent", &describe_property<track_bar_thumb_extent_spec>,
         &read_cell_entry<TrackBar, decltype(&TrackBar::thumb_extent), &TrackBar::thumb_extent>,
         &write_cell_entry<TrackBar, decltype(&TrackBar::thumb_extent), &TrackBar::thumb_extent>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"reversed", &describe_property<track_bar_reversed_spec>,
         &read_cell_entry<TrackBar, decltype(&TrackBar::reversed), &TrackBar::reversed>,
         &write_cell_entry<TrackBar, decltype(&TrackBar::reversed), &TrackBar::reversed>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "TrackBar's property table names a property twice");
    static const std::array<PropertyEntry, track_bar_property_count> entries =
        join_property_tables(RangeControl::range_control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> TrackBar::property_table() const noexcept {
    const std::array<PropertyEntry, track_bar_property_count>& entries = track_bar_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void TrackBar::prepare_write(const decltype(tick_frequency)&, double& incoming) {
    require_mutable();
    require_finite(incoming, "tick frequency must be finite");
    if (!ic::admits_tick_frequency(incoming)) {
        throw std::invalid_argument("tick frequency must be positive");
    }
}

void TrackBar::written(const decltype(tick_frequency)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

void TrackBar::prepare_write(const decltype(show_ticks)&, bool&) {
    require_mutable();
}

void TrackBar::written(const decltype(show_ticks)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

void TrackBar::prepare_write(const decltype(visual_style)&, TrackBarVisualStyle&) {
    require_mutable();
}

void TrackBar::written(const decltype(visual_style)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

void TrackBar::prepare_write(const decltype(thumb_extent)&, double& incoming) {
    require_mutable();
    require_finite(incoming, "thumb extent must be finite");
    if (!ic::admits_thumb_extent(incoming)) {
        throw std::invalid_argument("thumb extent must be between 0 and 64");
    }
}

void TrackBar::written(const decltype(thumb_extent)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

void TrackBar::prepare_write(const decltype(reversed)&, bool&) {
    require_mutable();
}

void TrackBar::written(const decltype(reversed)&) {
    invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

// property_codemod end TrackBar

} // namespace gui_forms
