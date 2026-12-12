#include "../../../../core/collections/array.hpp"
#include "calendar_overlay.hpp"

#include "gui_forms/engine/part_painting/part_painting.hpp"
#include <cstddef>

namespace gui_forms {

CalendarOverlay::~CalendarOverlay() {}

namespace {

// A mark's square, `side` units across on whole units, centred on `centre`.
Rect mark_square(Point centre, double side) noexcept {
    const Rect square{std::floor(centre.x - side * 0.5), std::floor(centre.y - side * 0.5), side, side};
    return square;
}

} // namespace

// The overlay lies over the window's content, so it casts the theme's overlay
// shadow from its square face (owner decision RB-37). The face is the
// panel's; the month title, weekday names and hint are labels, the names
// and the hint in the secondary tone; each month arrow is a menu item's
// actuator and arrow mark, unavailable at the end of the range. A day is a
// menu item's plate (selected, hot under the pointer, disabled outside the
// range) with its number as content: days of the neighbouring months are
// secondary text. The focus ring marks the selected day while the overlay has
// focus.
void CalendarOverlay::on_paint(Painter& painter, Rect) {
    const Rect arranged = committed_arranged_bounds();
    const double s = effective_text_scale();
    const Rect body{0.0, 0.0, std::max(0.0, arranged.width - 3.0 * s),
                    std::max(0.0, arranged.height - 3.0 * s)};
    PartPaint surface;
    surface.family = ControlVisualRole::panel;
    surface.role = PartRole::shadow;
    surface.bounds = body;
    surface.corner_radius.set(0.0);
    paint_part(painter, *this, surface);
    surface.role = PartRole::face;
    paint_part(painter, *this, surface);

    // Each part below is a record of its own, every field set for its call
    // (no field is carried from one call to the next).
    const std::string title = provider_.month_names[display_month_ - 1U] + " " +
                              std::to_string(display_year_);
    PartPaint heading;
    heading.family = ControlVisualRole::panel;
    heading.role = PartRole::label;
    heading.alignment = PartTextAlignment::center;
    heading.tone = PartTextTone::ordinary;
    heading.font = effective_font({FontRole::control, 12.0, 700, false});
    heading.bounds = {40.0 * s, 8.0 * s, std::max(0.0, body.width - 80.0 * s), 24.0 * s};
    heading.text = lend_paint_text(title);
    paint_part(painter, *this, heading);

    // Each arrow's mark takes its button's states.
    const double mark_side = std::round(8.0 * s);
    AnatomyStateSet previous_states{};
    if (!can_change_month(-1)) {
        previous_states.insert(AnatomyState::unavailable);
    }
    PartPaint previous_button;
    previous_button.family = ControlVisualRole::menu_item;
    previous_button.role = PartRole::actuator;
    previous_button.states = previous_states;
    previous_button.bounds = {8.0 * s, 8.0 * s, 24.0 * s, 24.0 * s};
    paint_part(painter, *this, previous_button);
    PartPaint previous_mark;
    previous_mark.family = ControlVisualRole::menu_item;
    previous_mark.role = PartRole::glyph;
    previous_mark.mark = PartMark::arrow_left;
    previous_mark.states = previous_states;
    previous_mark.bounds = mark_square({20.0 * s, 20.0 * s}, mark_side);
    paint_part(painter, *this, previous_mark);
    AnatomyStateSet next_states{};
    if (!can_change_month(1)) {
        next_states.insert(AnatomyState::unavailable);
    }
    PartPaint next_button;
    next_button.family = ControlVisualRole::menu_item;
    next_button.role = PartRole::actuator;
    next_button.states = next_states;
    next_button.bounds = {body.width - 32.0 * s, 8.0 * s, 24.0 * s, 24.0 * s};
    paint_part(painter, *this, next_button);
    PartPaint next_mark;
    next_mark.family = ControlVisualRole::menu_item;
    next_mark.role = PartRole::glyph;
    next_mark.mark = PartMark::arrow_right;
    next_mark.states = next_states;
    next_mark.bounds = mark_square({body.width - 20.0 * s, 20.0 * s}, mark_side);
    paint_part(painter, *this, next_mark);

    constexpr stx::Array<std::string_view, 7> narrow_days{"S", "M", "T", "W", "T", "F", "S"};
    const FontSpec day_name_font = effective_font({FontRole::control, 10.0, 700, false});
    std::size_t next_narrow_days_position = 0;
    for (const std::string_view& narrow_days_item : narrow_days.view()) {
        const std::size_t column = next_narrow_days_position;
        ++next_narrow_days_position;
        const Rect cell = calendar_detail::month_grid_cell_bounds(calendar_overlay_grid, column, s);
        PartPaint day_name;
        day_name.family = ControlVisualRole::panel;
        day_name.role = PartRole::label;
        day_name.alignment = PartTextAlignment::center;
        day_name.tone = PartTextTone::secondary;
        day_name.font = day_name_font;
        day_name.bounds = {cell.x, 44.0 * s, cell.width, 18.0 * s};
        day_name.text = lend_paint_text(narrow_days_item);
        paint_part(painter, *this, day_name);
    }

    const std::array<DateTimeValue, 42> dates = cell_dates();
    const FontSpec day_font = effective_font({FontRole::content, 11.0, 400, false});
    FontSpec selected_font = day_font;
    selected_font.weight = 700;
    for (std::size_t cell = 0U; cell < dates.size(); ++cell) {
        const DateTimeValue date = dates[cell];
        const bool in_range = civil_in_range(date, minimum_, maximum_);
        const bool in_month = date.month == display_month_ && date.year == display_year_;
        const bool selected = date.year == selected_.year && date.month == selected_.month &&
                              date.day == selected_.day;
        const Rect cell_bounds = calendar_detail::month_grid_cell_bounds(calendar_overlay_grid, cell, s);
        PartItemScope scope(painter, *this, PartItemIdentity{cell, 0U}, cell_bounds);
        AnatomyStateSet day_states{};
        if (selected) {
            day_states.insert(AnatomyState::selected);
        }
        if (!selected && in_range && hovered_cell_ == cell) {
            day_states.insert(AnatomyState::hot);
        }
        if (!in_range) {
            day_states.insert(AnatomyState::disabled);
        }
        PartPaint face;
        face.family = ControlVisualRole::menu_item;
        face.role = PartRole::face;
        face.alignment = PartTextAlignment::center;
        face.states = day_states;
        face.bounds = cell_bounds;
        paint_part(painter, *this, face);
        const std::string number = std::to_string(date.day);
        PartPaint content;
        content.family = ControlVisualRole::menu_item;
        content.role = PartRole::content;
        content.alignment = PartTextAlignment::center;
        content.states = day_states;
        content.bounds = cell_bounds;
        content.font = selected ? selected_font : day_font;
        content.tone = in_month || selected ? PartTextTone::ordinary : PartTextTone::secondary;
        content.text = lend_paint_text(number);
        paint_part(painter, *this, content);
        if (focused_ && selected) {
            PartPaint ring;
            ring.family = ControlVisualRole::menu_item;
            ring.role = PartRole::focus;
            ring.alignment = PartTextAlignment::center;
            ring.states = day_states;
            ring.states.insert(AnatomyState::focus_visible);
            ring.bounds = cell_bounds;
            paint_part(painter, *this, ring);
        }
    }

    PartPaint rule;
    rule.family = ControlVisualRole::panel;
    rule.role = PartRole::divider;
    rule.bounds = {8.0 * s, 231.0 * s - 0.5, std::max(0.0, body.width - 16.0 * s), 1.0};
    paint_part(painter, *this, rule);
    // The keys' hint, a secondary line as the day names are.
    PartPaint hint;
    hint.family = ControlVisualRole::panel;
    hint.role = PartRole::label;
    hint.alignment = PartTextAlignment::start;
    hint.tone = PartTextTone::secondary;
    hint.font = effective_font({FontRole::content, 9.0, 400, false});
    hint.text = lend_paint_text("Arrows move · Enter selects · Esc cancels");
    paint_text_part_at(painter, *this, hint, {10.0 * s, 248.0 * s}, std::max(0.0, body.width - 20.0 * s));
}

Insets CalendarOverlay::visual_outsets() const noexcept {
    const Insets result = overlay_shadow_outsets(*this);
    return result;
}

} // namespace gui_forms
