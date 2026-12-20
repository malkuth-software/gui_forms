#include "../../../core/binding/property_table/local_entries.hpp"
#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/rating.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"

#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "../../basic/number_text.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <stdexcept>
#include <string>
#include <utility>
#include <typeinfo>

namespace gui_forms {
namespace {

// At most this many items, whatever the range.
constexpr double most_items = 100.0;
// The gap between items, as a share of an item's side.
constexpr double gap_share = 0.2;
// The side an item asks for when nothing sizes the rating.
constexpr double preferred_side = 20.0;
// The focus ring stands this far outside the row.
constexpr double focus_outset = 2.0;

constexpr stx::Array<PartField<Rating::Parts>, 3> rating_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &Rating::Parts::region},
    {.declaration = {.name = "item", .role = PartRole::glyph, .composed_from = {}, .states = {}},
     .member = &Rating::Parts::item},
    {.declaration = {.name = "focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &Rating::Parts::focus},
}};

constexpr stx::Array<PartDeclaration, 3> rating_parts = part_declarations(rating_part_fields);

constexpr stx::Array<AnatomyState, 9> rating_states{
    AnatomyState::normal,  AnatomyState::pressed, AnatomyState::captured,
    AnatomyState::enabled, AnatomyState::disabled, AnatomyState::focused,
    AnatomyState::focus_visible, AnatomyState::selected, AnatomyState::hot,
};

constexpr ControlAnatomy rating_anatomy{
    .control_id = "rating",
    .parts = rating_parts,
    .states = rating_states,
    .custom_states = {},
    .item_systems = {},
};

// The RatingGlyph enumeration, numbered as declared. Static storage; any
// thread may read it.
constexpr stx::Array<PropertyEnumChoiceSpec, 2U> rating_glyph_enum_choices{{{"star", 0}, {"pip", 1}}};
constexpr PropertyEnumerationSpec rating_glyph_enum_spec{"rating_glyph", rating_glyph_enum_choices, false};
constexpr PropertyEnumerationSource rating_glyph_enum = &property_enumeration<rating_glyph_enum_spec>;

} // namespace

Rating::Rating(StableId stable_id) : RangeControl(std::move(stable_id)) {
    follow_framework_states(typeid(Rating));
    focusable = true;
    cursor = stxlib::Optional<CursorKind>::of(CursorKind::hand);
    // Five items, keys and the wheel by one item.
    set_range(0.0, 5.0);
    small_change = 1.0;
    large_change = 1.0;
    // A finger drags along the row, so no horizontal pan starts over it.
    set_touch_action(TouchAction::pan_y);
}

std::size_t Rating::item_count() const noexcept {
    const double span = maximum.read() - minimum.read();
    const double held = std::clamp(std::ceil(span), 1.0, most_items);
    const std::size_t result = gui_forms::detail::saturating_cast<std::size_t>(held);
    return result;
}

double Rating::step() const noexcept {
    const double result = allow_half.read() ? 0.5 : 1.0;
    return result;
}

Rating::Row Rating::row() const noexcept {
    Row placed;
    const Rect bounds = local_bounds();
    placed.count = item_count();
    const double count = static_cast<double>(placed.count);
    const double across = count + gap_share * (count - 1.0);
    const double side = std::floor(std::min(bounds.height, bounds.width / across));
    if (!(side > 0.0)) {
        placed.count = 0U;
        return placed;
    }
    placed.side = side;
    placed.gap = side * gap_share;
    const double extent = side * count + placed.gap * (count - 1.0);
    placed.top = bounds.y + std::floor((bounds.height - side) * 0.5);
    placed.left = mirrored_axis() ? bounds.x + bounds.width - extent : bounds.x;
    return placed;
}

Rect Rating::item_in(const Row& placed, const std::size_t index) const noexcept {
    if (index >= placed.count) {
        return Rect{};
    }
    // Item 0 leads: at the left, or at the right of a mirrored row.
    const std::size_t from_left = mirrored_axis() ? placed.count - 1U - index : index;
    const double x = placed.left + static_cast<double>(from_left) * (placed.side + placed.gap);
    const Rect square{x, placed.top, placed.side, placed.side};
    return square;
}

Rect Rating::item_bounds(const std::size_t index) const noexcept {
    const Rect square = item_in(row(), index);
    return square;
}

namespace {

// The next step from `value` towards `direction` (+1 or -1) on the grid
// of `unit` from `low`, within the range: one step from a value on the
// grid, else the first step past it, so an arrow key from a value off the
// grid lands on the step it was between.
struct next_step_t final {
    double operator()(const double value, const double direction, const double low, const double high,
                      const double unit) const noexcept {
        const double steps = (value - low) / unit;
        const double whole = std::round(steps);
        const bool on_grid = std::abs(steps - whole) <= 1.0e-9;
        const double next = on_grid ? whole + direction : (direction > 0.0 ? std::ceil(steps) : std::floor(steps));
        const double result = std::clamp(low + next * unit, low, high);
        return result;
    }
};
inline constexpr next_step_t next_step{};

} // namespace

double Rating::on_step(const double requested) const noexcept {
    const double low = minimum.read();
    const double high = maximum.read();
    const double unit = step();
    const double stepped = low + std::round((requested - low) / unit) * unit;
    const double result = std::clamp(stepped, low, high);
    return result;
}

double Rating::value_from_window_point(const Point point, const double previous) const noexcept {
    // A disposed rating is hit by nothing: the value stays.
    const stxlib::Optional<Point> mapped = hit_point_from_window(point);
    if (mapped.absent()) {
        return previous;
    }
    const Row placed = row();
    if (placed.count == 0U) {
        return previous;
    }
    const double pitch = placed.side + placed.gap;
    const double extent = pitch * static_cast<double>(placed.count) - placed.gap;
    const double x = (*mapped.value()).x - placed.left;
    // Distance from the leading edge along the reading direction.
    const double along = std::clamp(mirrored_axis() ? extent - x : x, 0.0, extent);
    const double index = std::min(std::floor(along / pitch), static_cast<double>(placed.count - 1U));
    const double within = std::clamp((along - index * pitch) / placed.side, 0.0, 1.0);
    const double items = allow_half.read() && within < 0.5 ? index + 0.5 : index + 1.0;
    const double result = std::min(minimum.read() + items, maximum.read());
    return result;
}

double Rating::lit_share(const double shown, const std::size_t index) const noexcept {
    const double lit = shown - minimum.read() - static_cast<double>(index);
    const double result = std::clamp(lit, 0.0, 1.0);
    return result;
}

void Rating::set_preview(const stxlib::Optional<double> preview) {
    const bool same = preview.present() == preview_.present() &&
                      (preview.absent() || *preview.value() == *preview_.value());
    if (same) {
        return;
    }
    preview_ = preview;
    // The preview is paint only: the value, the parts and the semantics stay.
    invalidate(Dirty::paint);
}

AnatomyStateSet Rating::anatomy_states() const {
    AnatomyStateSet states = base_anatomy_states();
    if (tracking_) {
        states.erase(AnatomyState::normal);
        states.insert(AnatomyState::pressed);
        states.insert(AnatomyState::captured);
    }
    return states;
}

Size Rating::measure(const Size available) {
    const Rect requested = requested_bounds();
    const double count = static_cast<double>(item_count());
    const double natural = preferred_side * (count + gap_share * (count - 1.0));
    const double width = requested.width > 0.0 ? requested.width : natural;
    const double height = requested.height > 0.0 ? requested.height : preferred_side;
    const Size measured{std::min(available.width, width), std::min(available.height, height)};
    return measured;
}

void Rating::on_paint(Painter& painter, Rect) {
    const Row placed = row();
    if (placed.count == 0U) {
        return;
    }
    const Rating::Parts declared = parts();
    const PartMark mark = glyph.read() == RatingGlyph::pip ? PartMark::radio_dot : PartMark::star;
    const bool previewing = preview_.present() && !tracking_;
    const double shown = previewing ? *preview_.value() : value.read();
    const AnatomyStateSet drawn = declared.item.drawn_state_set();
    AnatomyStateSet lit_states = drawn;
    lit_states.insert(AnatomyState::selected);
    if (previewing) {
        lit_states.insert(AnatomyState::hot);
    }
    // A rating is a choice on the parent's paper. Using a progress
    // fill's foreground here made selected items white on white.
    PartPaint item{.role = PartRole::glyph, .states = drawn, .family = ControlVisualRole::choice, .mark = mark};
    for (std::size_t index = 0U; index < placed.count; ++index) {
        item.bounds = item_in(placed, index);
        item.key.set(PartKey{"item", {}, stxlib::Optional<std::size_t>::of(index)});
        const double share = lit_share(shown, index);
        if (share >= 1.0) {
            item.states = lit_states;
            item.hollow_mark = false;
            paint_part(painter, *this, item);
            continue;
        }
        item.states = drawn;
        item.hollow_mark = true;
        paint_part(painter, *this, item);
        if (share <= 0.0) {
            continue;
        }
        // Part lit: the lit drawing over the unlit, clipped to the lit
        // share from the leading edge.
        const double lit_width = item.bounds.width * share;
        const double lit_x = mirrored_axis() ? item.bounds.x + item.bounds.width - lit_width : item.bounds.x;
        painter.save();
        painter.clip_rect(Rect{lit_x, item.bounds.y, lit_width, item.bounds.height});
        item.states = lit_states;
        item.hollow_mark = false;
        paint_part(painter, *this, item);
        painter.restore();
    }

    if (focused_in_surface()) {
        PartPaint focus{.role = PartRole::focus, .bounds = declared.focus.bounds,
                        .states = declared.focus.drawn_state_set(), .family = ControlVisualRole::progress};
        focus.key.set(PartKey{"focus", {}, {}});
        paint_part(painter, *this, focus);
    }
}

void Rating::on_mouse_down(MouseEventArgs& arguments) {
    if (arguments.button == PointerButton::primary) {
        const double pressed = value_from_window_point(arguments.window_position, value.read());
        tracking_ = true;
        clear_on_release_ = pressed == value.read() && value.read() > minimum.read();
        if (!clear_on_release_) {
            set_value_from_input(pressed, RangeAction::thumb_track);
        }
        set_preview(stxlib::Optional<double>());
        invalidate_states();
        arguments.handled = true;
    }
    RangeControl::on_mouse_down(arguments);
}

void Rating::on_mouse_move(MouseEventArgs& arguments) {
    const double pointed = value_from_window_point(arguments.window_position, value.read());
    if (tracking_) {
        if (clear_on_release_ && pointed == value.read()) {
            arguments.handled = true;
            RangeControl::on_mouse_move(arguments);
            return;
        }
        // A drag onto another item keeps the value it reaches.
        clear_on_release_ = false;
        set_value_from_input(pointed, RangeAction::thumb_track);
        arguments.handled = true;
    } else if (effectively_enabled()) {
        set_preview(stxlib::Optional<double>::of(pointed));
    }
    RangeControl::on_mouse_move(arguments);
}

void Rating::on_mouse_up(MouseEventArgs& arguments) {
    if (arguments.button == PointerButton::primary && tracking_) {
        tracking_ = false;
        if (clear_on_release_) {
            clear_on_release_ = false;
            set_value_from_input(minimum.read(), RangeAction::first);
        } else {
            set_value_from_input(value_from_window_point(arguments.window_position, value.read()),
                                 RangeAction::thumb_position);
        }
        invalidate_states();
        arguments.handled = true;
    }
    RangeControl::on_mouse_up(arguments);
}

void Rating::on_mouse_leave() {
    RangeControl::on_mouse_leave();
    set_preview(stxlib::Optional<double>());
}

void Rating::on_mouse_capture_changed() {
    RangeControl::on_mouse_capture_changed();
    if (!tracking_) {
        return;
    }
    tracking_ = false;
    clear_on_release_ = false;
    invalidate_states();
}

void Rating::on_key_down(KeyEventArgs& arguments) {
    RangeControl::on_key_down(arguments);
    if (arguments.handled) {
        return;
    }
    std::uint32_t key = arguments.physical_key;
    // Under right-to-left layout the leading item is at the right.
    if (mirrored_axis() && key == PhysicalKey::left) {
        key = PhysicalKey::right;
    } else if (mirrored_axis() && key == PhysicalKey::right) {
        key = PhysicalKey::left;
    }
    double next = value.read();
    RangeAction action = RangeAction::thumb_position;
    bool recognized = true;
    switch (key) {
    case PhysicalKey::left:
    case PhysicalKey::down:
        next = next_step(value.read(), -1.0, minimum.read(), maximum.read(), step());
        action = RangeAction::small_decrement;
        break;
    case PhysicalKey::right:
    case PhysicalKey::up:
        next = next_step(value.read(), 1.0, minimum.read(), maximum.read(), step());
        action = RangeAction::small_increment;
        break;
    case PhysicalKey::page_down:
        next = on_step(value.read() - 1.0);
        action = RangeAction::large_decrement;
        break;
    case PhysicalKey::page_up:
        next = on_step(value.read() + 1.0);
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

void Rating::on_focus_changed(const bool focused) {
    const Dirty changed = Dirty::semantics | Dirty::paint;
    if (!focused) {
        tracking_ = false;
        clear_on_release_ = false;
    }
    invalidate(changed);
}

SemanticDescriptor Rating::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::slider;
    descriptor.name = accessible_name.read();
    descriptor.description = accessible_description.read();
    std::string shown{};
    number_text::append_number_text(shown, value.read(), std::chars_format::general, 6);
    descriptor.value = std::move(shown);
    descriptor.numeric_value.set(value.read());
    descriptor.minimum_value.set(minimum.read());
    descriptor.maximum_value.set(maximum.read());
    descriptor.small_step.set(step());
    descriptor.large_step.set(1.0);
    descriptor.actions = {SemanticAction::focus, SemanticAction::increment, SemanticAction::decrement,
                          SemanticAction::set_value};
    descriptor.exposed = true;
    return descriptor;
}

bool Rating::on_semantic_action(const SemanticAction action, const std::string_view value_text) {
    if (action == SemanticAction::increment || action == SemanticAction::decrement) {
        const bool increasing = action == SemanticAction::increment;
        const double next = on_step(value.read() + (increasing ? step() : -step()));
        set_value_from_input(next, increasing ? RangeAction::small_increment : RangeAction::small_decrement);
        return true;
    }
    if (action == SemanticAction::set_value) {
        double parsed{};
        if (!number_text::parse_finite_decimal(value_text, parsed)) {
            return false;
        }
        // A refusal by a bound value's validation fails the client's request.
        try {
            const double stepped = on_step(parsed);
            const bool changed = set_value_from_input(stepped, RangeAction::thumb_position);
            return changed || stepped == value.read();
        } catch (const std::exception&) {
            return false;
        }
    }
    return RangeControl::on_semantic_action(action, value_text);
}

const ControlAnatomy& Rating::anatomy() const noexcept {
    return rating_anatomy;
}

void Rating::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Row placed = row();
    Parts record;
    record.region = PartGeometry::from_bounds(local_bounds());
    if (placed.count != 0U) {
        const double extent = (placed.side + placed.gap) * static_cast<double>(placed.count) - placed.gap;
        const Rect items{placed.left, placed.top, extent, placed.side};
        record.item = PartGeometry::from_bounds(items);
        record.focus = PartGeometry::from_bounds(Rect{items.x - focus_outset, items.y - focus_outset,
                                                      items.width + focus_outset * 2.0,
                                                      items.height + focus_outset * 2.0});
        const AnatomyStateSet drawn_states = anatomy_states();
        AnatomyStateSet focus_states = drawn_states;
        focus_states.insert(AnatomyState::focus_visible);
        record.item.drawn_states.set(drawn_states);
        record.focus.drawn_states.set(focus_states);
    }
    write_parts(anatomy(), rating_part_fields, record, geometry);
}

Rating::Parts Rating::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), rating_part_fields, published.parts(), record);
    return record;
}

// property_codemod begin Rating (tools/property_families/rating.json; generated, do not edit)

namespace {

constexpr PropertySpec rating_allow_half_spec{
    .name = "allow_half",
    .kind = BindingValueKind::boolean,
    .category = "Behavior",
    .description = "Whether input lands on half items as well as whole ones.",
    .default_value = PropertyDefault::boolean(false),
    .effects = Dirty::semantics,
    .assignable_member = true,
};

constexpr PropertySpec rating_glyph_spec{
    .name = "glyph",
    .kind = BindingValueKind::enumeration,
    .category = "Appearance",
    .description = "What the items are drawn as: stars or pips.",
    .default_value = PropertyDefault::enumerator("rating_glyph", "star", 0),
    .effects = Dirty::paint,
    .enumeration = rating_glyph_enum,
    .assignable_member = true,
};

} // namespace

PropertyType PropertyValueTraits<RatingGlyph>::type() {
    return PropertyType{BindingValueKind::enumeration, false, rating_glyph_enum()};
}

BindingValue PropertyValueTraits<RatingGlyph>::to_binding(RatingGlyph value) {
    BindingValue general = enumeration_value_to_binding(value, rating_glyph_enum());
    return general;
}

RatingGlyph PropertyValueTraits<RatingGlyph>::from_binding(const BindingValue& value) {
    const RatingGlyph typed = enumeration_value_from_binding<RatingGlyph>(value);
    return typed;
}

const std::array<PropertyEntry, Rating::rating_property_count>& Rating::rating_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 2U> own{{
        {"allow_half", &describe_property<rating_allow_half_spec>,
         &read_cell_entry<Rating, decltype(&Rating::allow_half), &Rating::allow_half>,
         &write_cell_entry<Rating, decltype(&Rating::allow_half), &Rating::allow_half>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"glyph", &describe_property<rating_glyph_spec>,
         &read_cell_entry<Rating, decltype(&Rating::glyph), &Rating::glyph>,
         &write_cell_entry<Rating, decltype(&Rating::glyph), &Rating::glyph>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "Rating's property table names a property twice");
    static const std::array<PropertyEntry, rating_property_count> entries =
        join_property_tables(RangeControl::range_control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> Rating::property_table() const noexcept {
    const std::array<PropertyEntry, rating_property_count>& entries = rating_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void Rating::prepare_write(const decltype(allow_half)&, bool&) {
    require_mutable();
}

void Rating::written(const decltype(allow_half)&) {
    invalidate(Dirty::semantics);
}

void Rating::prepare_write(const decltype(glyph)&, RatingGlyph& incoming) {
    require_mutable();
    if (static_cast<std::uint8_t>(incoming) > static_cast<std::uint8_t>(RatingGlyph::pip)) {
        throw std::invalid_argument("Rating glyph is invalid");
    }
}

void Rating::written(const decltype(glyph)&) {
    invalidate(Dirty::paint);
}

// property_codemod end Rating

} // namespace gui_forms
