#include "../../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/linear_gauge.hpp"

#include "gui_forms/text.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <typeinfo>

namespace gui_forms {
namespace {

// Metrics in logical units: the bar's thickness, the tick band's depth and
// its gap from the bar, a mark's width, the gap before the value text and
// the text's size.
constexpr double bar_thickness = 12.0;
constexpr double tick_depth = 4.0;
constexpr double tick_gap = 2.0;
constexpr double mark_width = 1.0;
constexpr double caption_gap = 6.0;
constexpr double caption_font_size = 11.0;

constexpr stx::Array<PartField<LinearGauge::Parts>, 6> linear_gauge_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &LinearGauge::Parts::region},
    {.declaration = {.name = "plot", .role = PartRole::plot, .composed_from = {}, .states = {}},
     .member = &LinearGauge::Parts::plot},
    {.declaration = {.name = "alarm_zone", .role = PartRole::track, .composed_from = {}, .states = {}},
     .member = &LinearGauge::Parts::alarm_zone},
    {.declaration = {.name = "trace", .role = PartRole::trace, .composed_from = {}, .states = {}},
     .member = &LinearGauge::Parts::trace},
    {.declaration = {.name = "graticule", .role = PartRole::graticule, .composed_from = {}, .states = {}},
     .member = &LinearGauge::Parts::graticule},
    {.declaration = {.name = "caption", .role = PartRole::caption, .composed_from = {}, .states = {}},
     .member = &LinearGauge::Parts::caption},
}};

constexpr stx::Array<PartDeclaration, 6> linear_gauge_parts = part_declarations(linear_gauge_part_fields);

constexpr stx::Array<AnatomyState, 5> linear_gauge_states{
    AnatomyState::normal, AnatomyState::selected, AnatomyState::enabled, AnatomyState::disabled,
    AnatomyState::invalid,
};

constexpr ControlAnatomy linear_gauge_anatomy{
    .control_id = "linear_gauge",
    .parts = linear_gauge_parts,
    .states = linear_gauge_states,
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

} // namespace

LinearGauge::LinearGauge(StableId stable_id) : GaugeBase(std::move(stable_id)) {
    follow_framework_states(typeid(LinearGauge));
    // Its routine draws the parts its declaration gives (stage C, 2.10).
    paint_declared_parts(typeid(LinearGauge));
}

double LinearGauge::caption_size() const noexcept {
    const double size = caption_font_size;
    return size;
}

LinearGauge::Placement LinearGauge::placement(Size size) const {
    Placement placed;
    placed.horizontal = orientation.read() == Orientation::horizontal;
    placed.frame = Rect{0.0, 0.0, size.width, size.height};
    placed.mirrored = placed.horizontal && effective_layout_direction() == LayoutDirection::right_to_left;
    placed.reading = prepare_caption(caption_size());
    placed.marks = tick_grid();
    const Size text{std::ceil(placed.reading.size.width), std::ceil(placed.reading.size.height)};
    const double band = placed.marks.count == 0 ? 0.0 : tick_gap + tick_depth;
    if (placed.horizontal) {
        const double caption_width = text.width > 0.0 ? text.width + caption_gap : 0.0;
        const double length = std::max(0.0, size.width - caption_width);
        const double thickness = std::min(bar_thickness, std::max(0.0, size.height - band));
        const double top = std::floor(std::max(0.0, (size.height - thickness - band) * 0.5));
        placed.plot = Rect{0.0, top, length, thickness};
        const double filled = std::round(length * ratio_of(value.read()));
        placed.trace = Rect{0.0, top, filled, thickness};
        if (band > 0.0) {
            placed.ticks = Rect{0.0, top + thickness + tick_gap, length, tick_depth};
        }
        if (text.width > 0.0) {
            placed.caption = Rect{length + caption_gap, std::floor((size.height - text.height) * 0.5), text.width,
                                  text.height};
        }
        return placed;
    }
    const double caption_height = text.height > 0.0 ? text.height + caption_gap : 0.0;
    const double length = std::max(0.0, size.height - caption_height);
    const double thickness = std::min(bar_thickness, std::max(0.0, size.width - band));
    const double left = std::floor(std::max(0.0, (size.width - thickness - band) * 0.5));
    placed.plot = Rect{left, 0.0, thickness, length};
    const double filled = std::round(length * ratio_of(value.read()));
    placed.trace = Rect{left, length - filled, thickness, filled};
    if (band > 0.0) {
        placed.ticks = Rect{left + thickness + tick_gap, 0.0, tick_depth, length};
    }
    if (text.height > 0.0) {
        placed.caption = Rect{std::floor((size.width - text.width) * 0.5), length + caption_gap, text.width,
                              text.height};
    }
    return placed;
}

Rect LinearGauge::placed_rect(const Placement& placed, Rect laid) noexcept {
    if (!placed.mirrored) {
        return laid;
    }
    const Rect mirrored = horizontally_mirrored(laid, placed.frame);
    return mirrored;
}

Rect LinearGauge::mark_at(const Placement& placed, double ratio) const noexcept {
    const Rect along = placed.ticks;
    const double width = mark_width;
    if (placed.horizontal) {
        const double x = std::clamp(along.x + along.width * ratio - width * 0.5, along.x,
                                    along.x + std::max(0.0, along.width - width));
        const Rect mark{x, along.y, width, along.height};
        return placed_rect(placed, mark);
    }
    const double y = std::clamp(along.y + along.height * (1.0 - ratio) - width * 0.5, along.y,
                                along.y + std::max(0.0, along.height - width));
    const Rect mark{along.x, y, along.width, width};
    return mark;
}

Rect LinearGauge::zone_between(const Placement& placed, double first, double last) noexcept {
    const Rect field = placed.plot;
    if (placed.horizontal) {
        const double left = std::round(field.x + field.width * first);
        const double right = std::round(field.x + field.width * last);
        const Rect zone{left, field.y, std::max(0.0, right - left), field.height};
        return placed_rect(placed, zone);
    }
    // A vertical bar reads from the bottom.
    const double top = std::round(field.y + field.height * (1.0 - last));
    const double bottom = std::round(field.y + field.height * (1.0 - first));
    const Rect zone{field.x, top, field.width, std::max(0.0, bottom - top)};
    return zone;
}

Size LinearGauge::measure(Size available) {
    const Rect requested = requested_bounds();
    const bool horizontal = orientation.read() == Orientation::horizontal;
    const Size natural = horizontal ? Size{200.0, 28.0} : Size{48.0, 160.0};
    const double width = requested.width > 0.0 ? requested.width : natural.width;
    const double height = requested.height > 0.0 ? requested.height : natural.height;
    const Size measured{std::min(available.width, width), std::min(available.height, height)};
    return measured;
}

void LinearGauge::on_paint(Painter& painter, Rect) {
    const Rect client = client_rectangle();
    const Placement placed = placement(Size{client.width, client.height});
    const LinearGauge::Parts declared = placed_parts(placed);
    PartPaint plot{.role = PartRole::plot, .bounds = declared.plot.bounds, .states = declared.plot.drawn_state_set(),
                   .family = ControlVisualRole::progress};
    plot.key.set(PartKey{"plot", {}, {}});
    paint_part(painter, *this, plot);

    // The alarm ranges, over the field and under the reading: pieces of
    // the alarm zone (whose rectangle is their union), keyed under the
    // piece name "range".
    const AnatomyStateSet alarm_states = declared.alarm_zone.drawn_state_set();
    PartPaint alarm{.role = PartRole::track, .states = alarm_states, .family = ControlVisualRole::progress};
    const double* low = low_alarm.read().value();
    const double* high = high_alarm.read().value();
    if (low != nullptr && ratio_of(*low) > 0.0) {
        alarm.bounds = zone_between(placed, 0.0, ratio_of(*low));
        alarm.key.set(PartKey{"alarm_zone", "range", stxlib::Optional<std::size_t>::of(0U)});
        paint_part(painter, *this, alarm);
    }
    if (high != nullptr && ratio_of(*high) < 1.0) {
        alarm.bounds = zone_between(placed, ratio_of(*high), 1.0);
        alarm.key.set(PartKey{"alarm_zone", "range", stxlib::Optional<std::size_t>::of(1U)});
        paint_part(painter, *this, alarm);
    }

    PartPaint trace{.role = PartRole::trace, .bounds = declared.trace.bounds, .states = declared.trace.drawn_state_set(),
                    .family = ControlVisualRole::progress};
    trace.key.set(PartKey{"trace", {}, {}});
    paint_part(painter, *this, trace);

    // The ticks are pieces of the graticule, keyed under the piece name
    // "tick".
    PartPaint tick{.role = PartRole::graticule, .states = declared.graticule.drawn_state_set(),
                   .family = ControlVisualRole::progress};
    for (std::size_t index = 0U; index < placed.marks.count; ++index) {
        tick.bounds = mark_at(placed, placed.marks.at(index));
        tick.key.set(PartKey{"graticule", "tick", stxlib::Optional<std::size_t>::of(index)});
        paint_part(painter, *this, tick);
    }

    if (!declared.caption.bounds.empty()) {
        PartPaint caption{.role = PartRole::caption, .bounds = declared.caption.bounds,
                          .states = declared.caption.drawn_state_set(), .family = ControlVisualRole::panel};
        caption.text = lend_paint_text(placed.reading.text);
        caption.font = placed.reading.font;
        caption.alignment = PartTextAlignment::center;
        caption.key.set(PartKey{"caption", {}, {}});
        paint_part(painter, *this, caption);
    }
}

const ControlAnatomy& LinearGauge::anatomy() const noexcept {
    return linear_gauge_anatomy;
}

void LinearGauge::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Rect client = client_rectangle();
    const Placement placed = placement(Size{client.width, client.height});
    const Parts record = placed_parts(placed);
    write_parts(anatomy(), linear_gauge_part_fields, record, geometry);
}

LinearGauge::Parts LinearGauge::placed_parts(const Placement& placed) const {
    Parts record;
    record.region = PartGeometry::from_bounds(placed.frame);
    record.plot = PartGeometry::from_bounds(placed_rect(placed, placed.plot));
    record.trace = PartGeometry::from_bounds(placed_rect(placed, placed.trace));
    record.graticule = PartGeometry::from_bounds(placed_rect(placed, placed.ticks));
    Rect alarms{};
    const double* low = low_alarm.read().value();
    const double* high = high_alarm.read().value();
    if (low != nullptr && ratio_of(*low) > 0.0) {
        alarms = joined(alarms, zone_between(placed, 0.0, ratio_of(*low)));
    }
    if (high != nullptr && ratio_of(*high) < 1.0) {
        alarms = joined(alarms, zone_between(placed, ratio_of(*high), 1.0));
    }
    record.alarm_zone = PartGeometry::from_bounds(alarms);
    record.caption = PartGeometry::from_bounds(placed_rect(placed, placed.caption));
    // Drawn in the gauge's states; the alarm zone also invalid, the trace
    // in the reading's states.
    const AnatomyStateSet drawn_states = anatomy_states();
    AnatomyStateSet alarm_states = drawn_states;
    alarm_states.insert(AnatomyState::invalid);
    record.plot.drawn_states.set(drawn_states);
    record.graticule.drawn_states.set(drawn_states);
    record.caption.drawn_states.set(drawn_states);
    record.alarm_zone.drawn_states.set(alarm_states);
    record.trace.drawn_states.set(reading_states());
    return record;
}

LinearGauge::Parts LinearGauge::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), linear_gauge_part_fields, published.parts(), record);
    return record;
}

} // namespace gui_forms
