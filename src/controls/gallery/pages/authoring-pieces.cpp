#include "demo_parts.hpp"
#include "../../../core/collections/array.hpp"
#include "gui_forms/controls/check_box.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "gui_forms/controls/color_value_editor.hpp"
#include "gui_forms/controls/drawing_surface.hpp"
#include "gui_forms/controls/list_box.hpp"
#include "gui_forms/controls/search_field.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "gui_forms/controls/value_bar.hpp"
#include "gui_forms/events/key_events/key_events.hpp"
#include "gui_forms/events/mouse_events/mouse_events.hpp"
#include "gui_forms/layout/radial_layout/radial_layout.hpp"
#include "gui_forms/types/paint_recipes/paint_recipes.hpp"
#include "gui_forms/window/window.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/types/rounding/rounding.hpp"
#include "stxlib/math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The authoring-pieces page: the controls and gestures an authoring tool
// needs beyond the stock set (notes: BLENDER-DNA study, "What is still
// missing"), each composed from stock parts with no new API.
// - Multi-field drag: a press on a ValueBar dragged down past 4 units
//   collects every bar it crosses (the pane watches the column's preview
//   route and takes the pointer with a transparent DrawingSurface over the
//   column); sideways then moves them all by the same amount, each held to
//   its own soft range; the release commits them as one edit, Escape or a
//   right press restores them. A sideways drag keeps the bar's own scrub.
// - Vector field: three ValueBars laid flush, the outer corners rounded by
//   per-bar inline styles placed with joined_segment_position, one seam
//   drawn between them by the column's overlay.
// - Checkbox sweep: a press on one CheckBox dragged across the others sets
//   each to the state the first took; one stroke is one edit.
// - Pie menu: eight items placed by radial_layout round a right press (or
//   the "Open pie" button), the direction ring showing the pick; release
//   on an item picks, a click then a click also works, Escape or a release
//   in the dead centre after leaving it cancels.
// - Colour ramp: a gradient bar over a checkerboard with stop markers;
//   stops are dragged (held between their neighbours), added by a click on
//   the bar, removed by dragging far below it, coloured by a
//   ColorValueEditor; linear interpolation between stops.
// - Curve editor: a monotone cubic (Fritsch and Carlson) through points
//   on a 4 x 4 grid, so the curve never leaves the box; drag, click the
//   curve to add, Delete or Backspace to remove.
// - Type-to-search menu: a PopupPanel holding a SearchField over a ListBox
//   of thirty commands, filtered by word-initial and substring match.
// - Panel reorder and pin: three panels with a drawn header (grip, title,
//   pin, open arrow); a grip drag shows an insertion line; pinned panels
//   stay first.
// - Eyedropper: the next press in the window reads that pixel from the
//   window's own picture (capture_window); where the window gives none, the
//   press samples this page's colour field from the function that paints it.
// - Small ones: a hotkey field, a keyed-state decorator beside a ValueBar,
//   a direction ball.
// - Undo: a pane-level history of value snapshots (64 steps) for the bars,
//   the sweep, the ramp, the curve, the panels and the decorator.
namespace gui_forms::gallery::pages {
namespace {

// -- shared numbers -----------------------------------------------------------
constexpr std::size_t history_limit = 64U;
constexpr double press_threshold = 4.0;

// `value` with two decimals, as the status line shows numbers.
[[nodiscard]] std::string fixed2(double value) {
    const std::int64_t scaled = gui_forms::detail::round_to_int64(value * 100.0);
    const std::int64_t magnitude = scaled < 0 ? -scaled : scaled;
    const std::int64_t whole = magnitude / 100;
    const std::int64_t hundredths = magnitude % 100;
    std::string text = scaled < 0 ? "-" : "";
    text += std::to_string(whole);
    text += hundredths < 10 ? ".0" : ".";
    text += std::to_string(hundredths);
    return text;
}

[[nodiscard]] std::string signed2(double value) {
    const std::string sign = value >= 0.0 ? "+" : "";
    return sign + fixed2(value);
}

[[nodiscard]] std::string percent_text(double amount) {
    const std::int64_t rounded = gui_forms::detail::round_to_int64(amount * 100.0);
    return std::to_string(rounded) + "%";
}

[[nodiscard]] std::string hex_colour(Color colour) {
    constexpr std::string_view digits = "0123456789ABCDEF";
    const stx::Array<std::uint8_t, 3> channels{{colour.red, colour.green, colour.blue}};
    std::string text = "#";
    for (const std::uint8_t channel : channels.view()) {
        text += digits[static_cast<std::size_t>(channel >> 4U)];
        text += digits[static_cast<std::size_t>(channel & 0x0FU)];
    }
    return text;
}

[[nodiscard]] std::uint8_t mix_channel(std::uint8_t from, std::uint8_t to, double amount) {
    const double mixed = static_cast<double>(from) + (static_cast<double>(to) - static_cast<double>(from)) * amount;
    const std::int64_t rounded = gui_forms::detail::round_to_int64(std::clamp(mixed, 0.0, 255.0));
    return static_cast<std::uint8_t>(rounded);
}

[[nodiscard]] Color mix_colour(Color from, Color to, double amount) {
    const Color mixed{mix_channel(from.red, to.red, amount), mix_channel(from.green, to.green, amount),
                      mix_channel(from.blue, to.blue, amount), mix_channel(from.alpha, to.alpha, amount)};
    return mixed;
}

// -- value bars (multi-field drag and vector field) ----------------------------
constexpr std::size_t bar_count = 7U;
constexpr std::size_t column_bars = 4U;
constexpr std::array<std::string_view, bar_count> bar_names{"Location X", "Location Y", "Location Z", "Scale",
                                                            "X", "Y", "Z"};
constexpr std::array<std::string_view, bar_count> bar_ids{
    "gallery.authoring.bars.location-x", "gallery.authoring.bars.location-y", "gallery.authoring.bars.location-z",
    "gallery.authoring.bars.scale",      "gallery.authoring.vector.x",        "gallery.authoring.vector.y",
    "gallery.authoring.vector.z"};
constexpr std::array<double, bar_count> bar_start_values{0.0, 1.5, 0.25, 1.0, 1.2, 0.4, 2.0};
// Each bar's top in the group's design units; the bars are 22 high and
// the vector field's three touch.
constexpr std::array<double, bar_count> bar_tops{30.0, 54.0, 78.0, 102.0, 160.0, 182.0, 204.0};
constexpr double bar_height = 22.0;
constexpr Rect bars_overlay_design{12.0, 30.0, 296.0, 196.0};

enum class MultiMode : std::uint8_t { idle, pressed, single, collecting };

struct BarsOverlayState final {
    std::array<bool, bar_count> collected{};
};

// Draws the vector field's seams and, during a multi-field drag, a ring
// round each collected bar. The overlay covers the bars exactly, so the
// design rows scale to its bounds.
class BarsOverlayPaint final {
public:
    explicit BarsOverlayPaint(std::shared_ptr<const BarsOverlayState> state) : state_(std::move(state)) {}

    void operator()(Painter& painter, Rect bounds, Rect damage) const {
        static_cast<void>(damage);
        const double x_scale = bounds.width / bars_overlay_design.width;
        const double y_scale = bounds.height / bars_overlay_design.height;
        for (std::size_t bar = column_bars + 1U; bar < bar_count; ++bar) {
            const double seam = bounds.y + (bar_tops[bar] - bars_overlay_design.y) * y_scale;
            painter.draw_line({bounds.x + 2.0 * x_scale, seam}, {bounds.right() - 2.0 * x_scale, seam}, rule, 1.0);
        }
        for (std::size_t bar = 0; bar < bar_count; ++bar) {
            if (!(*state_).collected[bar]) {
                continue;
            }
            const Rect row{bounds.x + 1.0, bounds.y + (bar_tops[bar] - bars_overlay_design.y) * y_scale + 1.0,
                           bounds.width - 2.0, bar_height * y_scale - 2.0};
            painter.stroke_rounded_rect(row, 4.0, accent, 2.0);
        }
    }

private:
    std::shared_ptr<const BarsOverlayState> state_;
};

// -- checkbox sweep -----------------------------------------------------------
constexpr std::array<std::string_view, 6> sweep_names{"Show in viewport", "Selectable", "Renderable",
                                                      "Cast shadows",     "Receive shadows", "Holdout"};
constexpr std::array<bool, 6> sweep_start{true, true, true, false, true, false};

// -- pie menu -----------------------------------------------------------------
constexpr std::array<std::string_view, 8> pie_items{"Move", "Rotate", "Scale", "Mirror",
                                                    "Duplicate", "Delete", "Hide", "Select"};
constexpr double pie_radius = 62.0;
constexpr Size pie_item_size{66.0, 20.0};
constexpr double pie_dead_zone = 18.0;

struct PieState final {
    bool open{};
    Point centre{};
    RadialPick pick{};
};

[[nodiscard]] RadialLayout pie_layout(Point centre) {
    RadialLayout layout{};
    layout.center = centre;
    layout.radius = pie_radius;
    layout.item_size = pie_item_size;
    layout.start_degrees = -90.0;
    layout.count = static_cast<std::uint32_t>(pie_items.size());
    layout.alignment = RadialItemAlignment::centred;
    return layout;
}

class PiePaint final {
public:
    explicit PiePaint(std::shared_ptr<const PieState> state) : state_(std::move(state)) {}

    void operator()(Painter& painter, Rect bounds, Rect damage) const {
        static_cast<void>(damage);
        painter.fill_rounded_rect(bounds, 6.0, Color::rgba(236, 241, 246));
        const FontSpec font{FontRole::control, 10.0, 400, false};
        if (!(*state_).open) {
            painter.draw_text_utf8({bounds.x + 14.0, bounds.y + bounds.height * 0.5 + 4.0},
                                   "Right-press here, or use Open pie", font, muted);
            return;
        }
        const RadialLayout layout = pie_layout({bounds.x + (*state_).centre.x, bounds.y + (*state_).centre.y});
        DirectionRingStyle ring{};
        ring.inner_radius = 12.0;
        ring.outer_radius = 22.0;
        ring.track = Color::rgba(208, 216, 224);
        ring.pick = accent;
        paint_direction_ring(painter, layout, (*state_).pick, ring);
        std::array<RadialSlot, pie_items.size()> slots{};
        const std::size_t placed = place_radial_items(layout, slots);
        for (std::size_t item = 0; item < placed; ++item) {
            const bool hot = (*state_).pick.picked && static_cast<std::size_t>((*state_).pick.index) == item;
            painter.fill_rounded_rect(slots[item].bounds, 4.0, hot ? accent : paper);
            painter.stroke_rounded_rect(slots[item].bounds, 4.0, rule, 1.0);
            const std::string_view text = pie_items[item];
            const Point origin{slots[item].bounds.x + slots[item].bounds.width * 0.5 -
                                   static_cast<double>(text.size()) * 2.8,
                               slots[item].bounds.y + slots[item].bounds.height * 0.5 + 4.0};
            painter.draw_text_utf8(origin, text, font, hot ? paper : ink);
        }
    }

private:
    std::shared_ptr<const PieState> state_;
};

// -- colour ramp --------------------------------------------------------------
struct RampStop final {
    double offset{};
    Color colour{};
};

// The most stops a ramp holds: two more (at 0 and 1) make the painter's
// gradient limit.
constexpr std::size_t maximum_ramp_stops = maximum_gradient_stops - 2U;
constexpr double ramp_stop_gap = 0.005;
constexpr double ramp_remove_drop = 44.0;

struct RampState final {
    std::vector<RampStop> stops{};
    std::size_t selected{};
    bool removing{};
};

[[nodiscard]] std::vector<RampStop> default_ramp() {
    std::vector<RampStop> stops{};
    stops.push_back(RampStop{0.0, Color::rgba(24, 45, 96)});
    stops.push_back(RampStop{0.45, Color::rgba(211, 121, 42, 210)});
    stops.push_back(RampStop{1.0, Color::rgba(250, 236, 160, 110)});
    return stops;
}

// The ramp's colour at `offset`: the end stops' colours outside them,
// linear between neighbours.
[[nodiscard]] Color ramp_colour_at(const std::vector<RampStop>& stops, double offset) {
    if (stops.empty()) {
        return Color{};
    }
    if (offset <= stops.front().offset) {
        return stops.front().colour;
    }
    for (std::size_t stop = 1; stop < stops.size(); ++stop) {
        if (offset > stops[stop].offset) {
            continue;
        }
        const RampStop& before = stops[stop - 1U];
        const RampStop& after = stops[stop];
        const double span = after.offset - before.offset;
        const double amount = span > 0.0 ? (offset - before.offset) / span : 0.0;
        return mix_colour(before.colour, after.colour, amount);
    }
    return stops.back().colour;
}

// The bar inside a ramp surface of `bounds`, and the band of its markers.
[[nodiscard]] Rect ramp_bar(Rect bounds) {
    const Rect bar{bounds.x + 8.0, bounds.y + 6.0, std::max(1.0, bounds.width - 16.0), 26.0};
    return bar;
}

class RampPaint final {
public:
    explicit RampPaint(std::shared_ptr<const RampState> state) : state_(std::move(state)) {}

    void operator()(Painter& painter, Rect bounds, Rect damage) const {
        static_cast<void>(damage);
        const RampState& state = *state_;
        const Rect bar = ramp_bar(bounds);
        CheckerPattern checker{};
        checker.cell = 6.0;
        checker.first = Color::rgba(204, 210, 216);
        checker.second = Color::rgba(255, 255, 255);
        checker.anchor = Point{bar.x, bar.y};
        painter.fill_checker(bar, checker);
        std::array<GradientStop, maximum_gradient_stops> gradient{};
        std::size_t count = 0;
        if (!state.stops.empty() && state.stops.front().offset > 0.0) {
            gradient[count] = GradientStop{0.0, state.stops.front().colour};
            ++count;
        }
        for (const RampStop& stop : state.stops) {
            if (count >= gradient.size()) {
                break;
            }
            gradient[count] = GradientStop{stop.offset, stop.colour};
            ++count;
        }
        if (!state.stops.empty() && state.stops.back().offset < 1.0 && count < gradient.size()) {
            gradient[count] = GradientStop{1.0, state.stops.back().colour};
            ++count;
        }
        const std::span<const GradientStop> shown(gradient.data(), count);
        if (valid_gradient_stops(shown)) {
            painter.fill_linear_gradient(bar, Point{bar.x, bar.y}, Point{bar.right(), bar.y}, shown);
        }
        painter.stroke_rect(bar, rule, 1.0);
        for (std::size_t stop = 0; stop < state.stops.size(); ++stop) {
            const double x = bar.x + state.stops[stop].offset * bar.width;
            const bool selected = stop == state.selected;
            const stx::Array<Point, 3> tip{Point{x, bar.bottom() + 1.0}, Point{x - 6.0, bar.bottom() + 9.0},
                                           Point{x + 6.0, bar.bottom() + 9.0}};
            const Color edge = selected ? (state.removing ? orange : accent) : muted;
            painter.fill_polygon(tip, edge, PolygonFillRule::nonzero);
            const Rect chip{x - 6.0, bar.bottom() + 9.0, 12.0, 11.0};
            painter.fill_rect(chip, paper);
            painter.fill_rect(chip, state.stops[stop].colour);
            painter.stroke_rect(chip, edge, selected ? 2.0 : 1.0);
        }
    }

private:
    std::shared_ptr<const RampState> state_;
};

// -- curve editor -------------------------------------------------------------
constexpr double curve_inset = 8.0;
constexpr double curve_point_gap = 0.01;
constexpr std::size_t curve_samples = 64U;

struct CurveState final {
    // Points in unit coordinates, x strictly increasing, the first at x 0
    // and the last at x 1.
    std::vector<Point> points{};
    // The monotone cubic's tangent at each point (refresh_tangents).
    std::vector<double> tangents{};
    std::int32_t selected{-1};
};

[[nodiscard]] std::vector<Point> default_curve() {
    std::vector<Point> points{};
    points.push_back(Point{0.0, 0.0});
    points.push_back(Point{0.25, 0.15});
    points.push_back(Point{0.75, 0.85});
    points.push_back(Point{1.0, 1.0});
    return points;
}

// The Fritsch and Carlson tangents: secant averages, flattened where the
// secants change sign and scaled so no piece overshoots its two points.
void refresh_tangents(CurveState& state) {
    const std::vector<Point>& points = state.points;
    const std::size_t count = points.size();
    state.tangents.assign(count, 0.0);
    if (count < 2U) {
        return;
    }
    std::vector<double> secants(count - 1U, 0.0);
    for (std::size_t piece = 0; piece + 1U < count; ++piece) {
        const double run = points[piece + 1U].x - points[piece].x;
        secants[piece] = run > 0.0 ? (points[piece + 1U].y - points[piece].y) / run : 0.0;
    }
    state.tangents[0] = secants[0];
    state.tangents[count - 1U] = secants[count - 2U];
    for (std::size_t point = 1; point + 1U < count; ++point) {
        const double before = secants[point - 1U];
        const double after = secants[point];
        state.tangents[point] = before * after <= 0.0 ? 0.0 : (before + after) * 0.5;
    }
    for (std::size_t piece = 0; piece + 1U < count; ++piece) {
        const double secant = secants[piece];
        if (secant == 0.0) {
            state.tangents[piece] = 0.0;
            state.tangents[piece + 1U] = 0.0;
            continue;
        }
        const double left = state.tangents[piece] / secant;
        const double right = state.tangents[piece + 1U] / secant;
        const double length = left * left + right * right;
        if (length > 9.0) {
            const double scale = 3.0 / std::sqrt(length);
            state.tangents[piece] = scale * left * secant;
            state.tangents[piece + 1U] = scale * right * secant;
        }
    }
}

// The curve's y at unit `x` (Hermite on the piece holding it), in 0..1.
[[nodiscard]] double curve_at(const CurveState& state, double x) {
    const std::vector<Point>& points = state.points;
    if (points.size() < 2U || state.tangents.size() != points.size()) {
        return x;
    }
    std::size_t piece = 0;
    while (piece + 2U < points.size() && x > points[piece + 1U].x) {
        ++piece;
    }
    const Point start = points[piece];
    const Point end = points[piece + 1U];
    const double run = end.x - start.x;
    if (run <= 0.0) {
        return std::clamp(start.y, 0.0, 1.0);
    }
    const double t = std::clamp((x - start.x) / run, 0.0, 1.0);
    const double t2 = t * t;
    const double t3 = t2 * t;
    const double value = (2.0 * t3 - 3.0 * t2 + 1.0) * start.y + (t3 - 2.0 * t2 + t) * run * state.tangents[piece] +
                         (-2.0 * t3 + 3.0 * t2) * end.y + (t3 - t2) * run * state.tangents[piece + 1U];
    return std::clamp(value, 0.0, 1.0);
}

[[nodiscard]] Rect curve_plot(Rect bounds) {
    const Rect plot{bounds.x + curve_inset, bounds.y + curve_inset, std::max(1.0, bounds.width - 2.0 * curve_inset),
                    std::max(1.0, bounds.height - 2.0 * curve_inset)};
    return plot;
}

[[nodiscard]] Point curve_to_local(Rect plot, Point unit) {
    const Point local{plot.x + unit.x * plot.width, plot.bottom() - unit.y * plot.height};
    return local;
}

class CurvePaint final {
public:
    explicit CurvePaint(std::shared_ptr<const CurveState> state) : state_(std::move(state)) {}

    void operator()(Painter& painter, Rect bounds, Rect damage) const {
        static_cast<void>(damage);
        const Rect plot = curve_plot(bounds);
        painter.fill_rect(bounds, paper);
        for (std::size_t rung = 0; rung <= 4U; ++rung) {
            const double amount = static_cast<double>(rung) / 4.0;
            const Color colour = rung == 0U || rung == 4U ? rule : Color::rgba(220, 226, 232);
            painter.draw_line({plot.x + amount * plot.width, plot.y}, {plot.x + amount * plot.width, plot.bottom()},
                              colour, 1.0);
            painter.draw_line({plot.x, plot.y + amount * plot.height}, {plot.right(), plot.y + amount * plot.height},
                              colour, 1.0);
        }
        std::array<Point, curve_samples + 1U> line{};
        for (std::size_t sample = 0; sample <= curve_samples; ++sample) {
            const double x = static_cast<double>(sample) / static_cast<double>(curve_samples);
            line[sample] = curve_to_local(plot, Point{x, curve_at(*state_, x)});
        }
        StrokeStyle style{};
        style.color = accent;
        style.width = 2.0;
        style.join = StrokeJoin::round;
        style.cap = StrokeCap::round;
        painter.stroke_polyline(line, style);
        for (std::size_t point = 0; point < (*state_).points.size(); ++point) {
            const Point centre = curve_to_local(plot, (*state_).points[point]);
            const bool selected = static_cast<std::int32_t>(point) == (*state_).selected;
            const Rect mark{centre.x - 4.0, centre.y - 4.0, 8.0, 8.0};
            painter.fill_rect(mark, selected ? accent : paper);
            painter.stroke_rect(mark, selected ? accent : ink, 1.0);
        }
    }

private:
    std::shared_ptr<const CurveState> state_;
};

// -- command menu -------------------------------------------------------------
constexpr std::array<std::string_view, 30> menu_commands{
    "Add Cube",          "Add Sphere",          "Add Cylinder",     "Add Plane",            "Add Light",
    "Add Camera",        "Add Empty",           "Apply Scale",      "Apply Rotation",       "Clear Parent",
    "Set Parent",        "Duplicate Linked",    "Join Objects",     "Separate Selection",   "Subdivide",
    "Smooth Shading",    "Flat Shading",        "Merge by Distance", "Recalculate Normals", "Extrude Region",
    "Inset Faces",       "Bevel Edges",         "Loop Cut",         "Snap Cursor to Selected", "Origin to Geometry",
    "Mirror Along X",    "Bake Lighting",       "Render Image",     "Save Copy",            "Export Selection"};

// The words of `text`, split at spaces (empty words dropped).
[[nodiscard]] std::vector<std::string> split_words(std::string_view text) {
    std::vector<std::string> words{};
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t space = text.find(' ', at);
        const std::size_t end = space == std::string_view::npos ? text.size() : space;
        if (end > at) {
            words.push_back(std::string(text.substr(at, end - at)));
        }
        at = end + 1U;
    }
    return words;
}

// How well `query` (lower case words) names `command`: 0 for no match;
// each query word scores 2 when it starts a word of the command and 1 when
// it only lies inside it, so "ad cu" finds "Add Cube" first.
[[nodiscard]] std::int32_t command_score(const std::vector<std::string>& query, std::string_view command) {
    if (query.empty()) {
        return 1;
    }
    const std::string lowered = ascii_lower(command);
    const std::vector<std::string> words = split_words(lowered);
    std::int32_t total = 0;
    for (const std::string& wanted : query) {
        std::int32_t best = 0;
        for (const std::string& word : words) {
            if (word.starts_with(wanted)) {
                best = 2;
            }
        }
        if (best == 0 && lowered.find(wanted) != std::string::npos) {
            best = 1;
        }
        if (best == 0) {
            return 0;
        }
        total += best;
    }
    return total;
}

struct CommandScoreHigher final {
    const std::vector<std::int32_t>* scores{};

    bool operator()(std::size_t left, std::size_t right) const { return (*scores)[right] < (*scores)[left]; }
};

// -- panels -------------------------------------------------------------------
constexpr std::size_t panel_count = 3U;
constexpr std::array<std::string_view, panel_count> panel_titles{"Transform", "Shading", "Visibility"};
constexpr std::array<std::string_view, panel_count> panel_bodies{
    "Location, rotation and scale of the selection.", "Smooth or flat normals and the auto-smooth angle.",
    "Shown in the viewport and in renders; selectable."};
constexpr Rect panels_design{12.0, 30.0, 296.0, 190.0};
constexpr double panel_header_height = 22.0;
constexpr double panel_body_height = 30.0;
constexpr double panel_gap = 4.0;
constexpr double panel_grip_width = 20.0;
constexpr double panel_pin_left = 252.0;
constexpr double panel_pin_right = 274.0;

struct PanelsState final {
    std::array<bool, panel_count> pinned{};
    std::array<bool, panel_count> open{true, true, true};
    std::array<std::size_t, panel_count> order{0U, 1U, 2U};
    std::int32_t dragging{-1};
    bool line_shown{};
    // The insertion line, in the stack's design units from its top.
    double line_y{};
};

struct PanelPinned final {
    const std::array<bool, panel_count>* pinned{};

    bool operator()(std::size_t panel) const { return (*pinned)[panel]; }
};

class PanelHeaderPaint final {
public:
    PanelHeaderPaint(std::shared_ptr<const PanelsState> state, std::size_t panel)
        : state_(std::move(state)), panel_(panel) {}

    void operator()(Painter& painter, Rect bounds, Rect damage) const {
        static_cast<void>(damage);
        const PanelsState& state = *state_;
        const double x_scale = bounds.width / panels_design.width;
        const double middle = bounds.y + bounds.height * 0.5;
        painter.fill_rounded_rect(bounds, 3.0, Color::rgba(226, 232, 238));
        if (state.dragging == static_cast<std::int32_t>(panel_)) {
            painter.stroke_rounded_rect(bounds, 3.0, accent, 1.5);
        }
        for (std::size_t row = 0; row < 3U; ++row) {
            for (std::size_t column = 0; column < 2U; ++column) {
                const Rect dot{bounds.x + (6.0 + 4.0 * static_cast<double>(column)) * x_scale,
                               middle - 5.0 + 4.0 * static_cast<double>(row), 2.0, 2.0};
                painter.fill_rect(dot, muted);
            }
        }
        const FontSpec font{FontRole::control, 10.0, 600, false};
        painter.draw_text_utf8({bounds.x + 24.0 * x_scale, middle + 4.0}, panel_titles[panel_], font, ink);
        const double pin_centre = bounds.x + (panel_pin_left + panel_pin_right) * 0.5 * x_scale;
        const Rect pin{pin_centre - 4.0, middle - 4.0, 8.0, 8.0};
        if (state.pinned[panel_]) {
            painter.fill_rounded_rect(pin, 4.0, accent);
        } else {
            painter.stroke_rounded_rect(pin, 4.0, muted, 1.0);
        }
        const double arrow = bounds.right() - 11.0 * x_scale;
        if (state.open[panel_]) {
            const stx::Array<Point, 3> down{Point{arrow - 4.0, middle - 2.0}, Point{arrow + 4.0, middle - 2.0},
                                            Point{arrow, middle + 3.0}};
            painter.fill_polygon(down, ink, PolygonFillRule::nonzero);
        } else {
            const stx::Array<Point, 3> right{Point{arrow - 2.0, middle - 4.0}, Point{arrow - 2.0, middle + 4.0},
                                             Point{arrow + 3.0, middle}};
            painter.fill_polygon(right, ink, PolygonFillRule::nonzero);
        }
    }

private:
    std::shared_ptr<const PanelsState> state_;
    std::size_t panel_{};
};

class PanelLinePaint final {
public:
    explicit PanelLinePaint(std::shared_ptr<const PanelsState> state) : state_(std::move(state)) {}

    void operator()(Painter& painter, Rect bounds, Rect damage) const {
        static_cast<void>(damage);
        if (!(*state_).line_shown) {
            return;
        }
        const double y = bounds.y + (*state_).line_y * bounds.height / panels_design.height;
        painter.fill_rect({bounds.x, y - 1.0, bounds.width, 2.0}, accent);
    }

private:
    std::shared_ptr<const PanelsState> state_;
};

// -- eyedropper ---------------------------------------------------------------
constexpr std::size_t field_columns = 48U;
constexpr std::size_t field_rows = 8U;

struct EyedropperState final {
    Color picked{Color::rgba(255, 255, 255)};
    bool armed{};
};

// One cell of the colour field: hue across, darker down. The field's
// paint and the eyedropper's fallback both read it.
[[nodiscard]] Color field_colour(std::size_t column, std::size_t row) {
    const double hue = static_cast<double>(column) / static_cast<double>(field_columns) * 6.0;
    const double value = 1.0 - static_cast<double>(row) / static_cast<double>(field_rows) * 0.7;
    const double saturation = 0.85;
    const double chroma = value * saturation;
    const double sector = std::floor(hue);
    const double fraction = hue - sector;
    const double low = value - chroma;
    const double falling = value - chroma * fraction;
    const double rising = value - chroma * (1.0 - fraction);
    stx::Array<double, 3> rgb{{value, rising, low}};
    const std::int32_t part = static_cast<std::int32_t>(sector) % 6;
    if (part == 1) {
        rgb.at<0>() = falling;
        rgb.at<1>() = value;
        rgb.at<2>() = low;
    }
    if (part == 2) {
        rgb.at<0>() = low;
        rgb.at<1>() = value;
        rgb.at<2>() = rising;
    }
    if (part == 3) {
        rgb.at<0>() = low;
        rgb.at<1>() = falling;
        rgb.at<2>() = value;
    }
    if (part == 4) {
        rgb.at<0>() = rising;
        rgb.at<1>() = low;
        rgb.at<2>() = value;
    }
    if (part == 5) {
        rgb.at<0>() = value;
        rgb.at<1>() = low;
        rgb.at<2>() = falling;
    }
    const Color colour = Color::rgba(static_cast<std::uint8_t>(gui_forms::detail::round_to_int64(rgb.at<0>() * 255.0)),
                                     static_cast<std::uint8_t>(gui_forms::detail::round_to_int64(rgb.at<1>() * 255.0)),
                                     static_cast<std::uint8_t>(gui_forms::detail::round_to_int64(rgb.at<2>() * 255.0)));
    return colour;
}

class FieldPaint final {
public:
    void operator()(Painter& painter, Rect bounds, Rect damage) const {
        static_cast<void>(damage);
        std::array<Rect, field_columns * field_rows> cells{};
        std::array<Color, field_columns * field_rows> colours{};
        const double width = bounds.width / static_cast<double>(field_columns);
        const double height = bounds.height / static_cast<double>(field_rows);
        for (std::size_t row = 0; row < field_rows; ++row) {
            for (std::size_t column = 0; column < field_columns; ++column) {
                const std::size_t cell = row * field_columns + column;
                cells[cell] = Rect{bounds.x + static_cast<double>(column) * width,
                                   bounds.y + static_cast<double>(row) * height, width + 0.5, height + 0.5};
                colours[cell] = field_colour(column, row);
            }
        }
        painter.fill_rects_each(cells, colours);
        painter.stroke_rect(bounds, rule, 1.0);
    }
};

class SwatchPaint final {
public:
    explicit SwatchPaint(std::shared_ptr<const EyedropperState> state) : state_(std::move(state)) {}

    void operator()(Painter& painter, Rect bounds, Rect damage) const {
        static_cast<void>(damage);
        painter.fill_rect(bounds, (*state_).picked);
        painter.stroke_rect(bounds, (*state_).armed ? accent : rule, (*state_).armed ? 2.0 : 1.0);
    }

private:
    std::shared_ptr<const EyedropperState> state_;
};

// -- small ones ---------------------------------------------------------------
struct HotkeyState final {
    std::string text{};
    bool focused{};
};

[[nodiscard]] bool modifier_key(std::uint32_t key) {
    const bool modifier = key == PhysicalKey::left_control || key == PhysicalKey::right_control ||
                          key == PhysicalKey::left_shift || key == PhysicalKey::right_shift ||
                          key == PhysicalKey::left_alt || key == PhysicalKey::right_alt ||
                          key == PhysicalKey::left_meta || key == PhysicalKey::right_meta;
    return modifier;
}

[[nodiscard]] std::string key_name(std::uint32_t key) {
    if (key >= PhysicalKey::a && key <= PhysicalKey::z) {
        return std::string(1U, static_cast<char>('A' + static_cast<std::int32_t>(key - PhysicalKey::a)));
    }
    // The digit row: HID 0x1E to 0x26 are 1 to 9, 0x27 is 0.
    if (key >= 0x1EU && key <= 0x26U) {
        return std::string(1U, static_cast<char>('1' + static_cast<std::int32_t>(key - 0x1EU)));
    }
    if (key == 0x27U) {
        return "0";
    }
    if (key >= PhysicalKey::f1 && key <= PhysicalKey::f12) {
        return "F" + std::to_string(key - PhysicalKey::f1 + 1U);
    }
    if (key == PhysicalKey::enter) {
        return "Enter";
    }
    if (key == PhysicalKey::escape) {
        return "Esc";
    }
    if (key == PhysicalKey::backspace) {
        return "Backspace";
    }
    if (key == PhysicalKey::tab) {
        return "Tab";
    }
    if (key == PhysicalKey::space) {
        return "Space";
    }
    if (key == PhysicalKey::minus) {
        return "-";
    }
    if (key == PhysicalKey::equal) {
        return "=";
    }
    if (key == PhysicalKey::slash) {
        return "/";
    }
    if (key == PhysicalKey::insert) {
        return "Insert";
    }
    if (key == PhysicalKey::home) {
        return "Home";
    }
    if (key == PhysicalKey::end) {
        return "End";
    }
    if (key == PhysicalKey::page_up) {
        return "PageUp";
    }
    if (key == PhysicalKey::page_down) {
        return "PageDown";
    }
    if (key == PhysicalKey::delete_forward) {
        return "Delete";
    }
    if (key == PhysicalKey::left) {
        return "Left";
    }
    if (key == PhysicalKey::right) {
        return "Right";
    }
    if (key == PhysicalKey::up) {
        return "Up";
    }
    if (key == PhysicalKey::down) {
        return "Down";
    }
    return "Key " + std::to_string(key);
}

[[nodiscard]] std::string chord_text(Modifier modifiers, std::uint32_t key) {
    std::string text{};
    if (has_modifier(modifiers, Modifier::control)) {
        text += "Ctrl+";
    }
    if (has_modifier(modifiers, Modifier::alt)) {
        text += "Alt+";
    }
    if (has_modifier(modifiers, Modifier::shift)) {
        text += "Shift+";
    }
    if (has_modifier(modifiers, Modifier::meta)) {
        text += "Meta+";
    }
    text += key_name(key);
    return text;
}

class HotkeyPaint final {
public:
    explicit HotkeyPaint(std::shared_ptr<const HotkeyState> state) : state_(std::move(state)) {}

    void operator()(Painter& painter, Rect bounds, Rect damage) const {
        static_cast<void>(damage);
        painter.fill_rounded_rect(bounds, 3.0, paper);
        painter.stroke_rounded_rect(bounds, 3.0, (*state_).focused ? accent : rule, (*state_).focused ? 2.0 : 1.0);
        const FontSpec font{FontRole::content, 10.0, 400, false};
        const bool empty = (*state_).text.empty();
        const std::string_view hint = (*state_).focused ? "Press a chord" : "Click, then press a chord";
        const std::string_view shown = empty ? hint : std::string_view((*state_).text);
        painter.draw_text_utf8({bounds.x + 6.0, bounds.y + bounds.height * 0.5 + 4.0}, shown, font,
                               empty ? muted : ink);
    }

private:
    std::shared_ptr<const HotkeyState> state_;
};

constexpr std::array<std::string_view, 4> decorator_names{"none", "keyed", "animated", "driven"};
constexpr std::array<Color, 4> decorator_colours{Color::rgba(91, 107, 121), Color::rgba(222, 184, 40),
                                                 Color::rgba(60, 160, 90), Color::rgba(140, 84, 196)};

struct DecoratorState final {
    std::size_t state{};
};

class DecoratorPaint final {
public:
    explicit DecoratorPaint(std::shared_ptr<const DecoratorState> state) : state_(std::move(state)) {}

    void operator()(Painter& painter, Rect bounds, Rect damage) const {
        static_cast<void>(damage);
        const std::size_t state = (*state_).state;
        const Color colour = decorator_colours[state];
        const Point centre{bounds.x + bounds.width * 0.5, bounds.y + bounds.height * 0.5};
        const double reach = std::min(bounds.width, bounds.height) * 0.3;
        const stx::Array<Point, 4> diamond{Point{centre.x, centre.y - reach}, Point{centre.x + reach, centre.y},
                                           Point{centre.x, centre.y + reach}, Point{centre.x - reach, centre.y}};
        if (state == 0U) {
            const stx::Array<Point, 5> outline{diamond.at<0>(), diamond.at<1>(), diamond.at<2>(), diamond.at<3>(), diamond.at<0>()};
            StrokeStyle style{};
            style.color = colour;
            style.width = 1.5;
            painter.stroke_polyline(outline, style);
            return;
        }
        painter.fill_polygon(diamond, colour, PolygonFillRule::nonzero);
        if (state == 3U) {
            const double ring = reach + 3.0;
            painter.stroke_rounded_rect({centre.x - ring, centre.y - ring, ring * 2.0, ring * 2.0}, ring, colour, 1.5);
        }
    }

private:
    std::shared_ptr<const DecoratorState> state_;
};

struct BallState final {
    double x{};
    double y{};
    double z{1.0};
};

class BallPaint final {
public:
    explicit BallPaint(std::shared_ptr<const BallState> state) : state_(std::move(state)) {}

    void operator()(Painter& painter, Rect bounds, Rect damage) const {
        static_cast<void>(damage);
        const double radius = std::max(1.0, std::min(bounds.width, bounds.height) * 0.5 - 4.0);
        const Point centre{bounds.x + bounds.width * 0.5, bounds.y + bounds.height * 0.5};
        const Rect square{centre.x - radius, centre.y - radius, radius * 2.0, radius * 2.0};
        const stx::Array<GradientStop, 3> shade{GradientStop{0.0, Color::rgba(250, 252, 255)},
                                                GradientStop{0.45, Color::rgba(150, 168, 186)},
                                                GradientStop{1.0, Color::rgba(46, 60, 76)}};
        painter.save();
        painter.clip_rounded_rect(square, radius);
        painter.fill_focal_radial_gradient(square, centre, Size{radius, radius},
                                           Point{centre.x - radius * 0.35, centre.y - radius * 0.4}, shade,
                                           GradientSpreadMode::pad);
        painter.restore();
        painter.stroke_rounded_rect(square, radius, rule, 1.0);
        const Point tip{centre.x + (*state_).x * radius, centre.y - (*state_).y * radius};
        painter.draw_line(centre, tip, accent, 2.0);
        painter.fill_rounded_rect({tip.x - 4.0, tip.y - 4.0, 8.0, 8.0}, 4.0, accent);
    }

private:
    std::shared_ptr<const BallState> state_;
};

// -- undo ---------------------------------------------------------------------
// Every value the page's undo covers, as one step's picture.
struct PaneSnapshot final {
    std::array<double, bar_count> bars{};
    std::array<bool, 6> checks{};
    std::vector<RampStop> stops{};
    std::vector<Point> curve{};
    std::array<std::size_t, panel_count> panel_order{};
    std::array<bool, panel_count> pinned{};
    std::size_t decorator{};
};

[[nodiscard]] bool same_snapshot(const PaneSnapshot& left, const PaneSnapshot& right) {
    if (left.bars != right.bars || left.checks != right.checks || left.panel_order != right.panel_order ||
        left.pinned != right.pinned || left.decorator != right.decorator) {
        return false;
    }
    if (left.stops.size() != right.stops.size() || left.curve.size() != right.curve.size()) {
        return false;
    }
    for (std::size_t stop = 0; stop < left.stops.size(); ++stop) {
        if (left.stops[stop].offset != right.stops[stop].offset) {
            return false;
        }
        if (!(left.stops[stop].colour == right.stops[stop].colour)) {
            return false;
        }
    }
    for (std::size_t point = 0; point < left.curve.size(); ++point) {
        if (!(left.curve[point] == right.curve[point])) {
            return false;
        }
    }
    return true;
}

class AuthoringPiecesPage final : public gui_forms::Component {
public:
    explicit AuthoringPiecesPage(const std::shared_ptr<Surface>& body) : body_(body) {}

    void build(const std::shared_ptr<PageContext>& context) {
        Surface& body = *body_;
        add_page_heading(body, "authoring", "AUTHORING PIECES",
                         "A vector field scrubbed as one, a checkbox sweep, a pie menu, a color ramp, a curve "
                         "editor and other authoring controls, composed from stock parts.");
        undo_button_ = make_control<Button>(StableId("gallery.authoring.undo"), "Undo");
        (*undo_button_).accessible_name = "Undo the last edit on this page";
        body.add_at(undo_button_, {720.0, 18.0, 120.0, 28.0});
        redo_button_ = make_control<Button>(StableId("gallery.authoring.redo"), "Redo");
        (*redo_button_).accessible_name = "Redo the last undone edit on this page";
        body.add_at(redo_button_, {852.0, 18.0, 120.0, 28.0});
        build_bars(body);
        build_pie(body);
        build_curve(body);
        build_ramp(body);
        build_panels(body);
        build_sweep(body);
        build_menu(body, context);
        build_eyedropper(body);
        build_small(body);
        status_ = label("gallery.authoring.status", "Try any piece; Ctrl+Z undoes edits across the page.", 11.0, 400,
                        "muted");
        body.add_at(status_, {24.0, 820.0, 940.0, 22.0});
        committed_ = capture_snapshot();
        show_history();
    }

    void connect() {
        on((*body_).arranged_bounds_changed(), *this, &AuthoringPiecesPage::on_body_arranged);
        on((*undo_button_).clicked(), *this, &AuthoringPiecesPage::undo);
        on((*redo_button_).clicked(), *this, &AuthoringPiecesPage::redo);
        for (std::size_t bar = 0; bar < bar_count; ++bar) {
            on((*bars_[bar]).value_changed(), *this, &AuthoringPiecesPage::on_bar_value, bar);
            on((*bars_[bar]).value_committed(), *this, &AuthoringPiecesPage::on_bar_committed, bar);
        }
        on((*bars_group_).pointer_preview_observed(), *this, &AuthoringPiecesPage::on_bars_pointer);
        on((*bars_overlay_).mouse_capture_changed(), *this, &AuthoringPiecesPage::on_bars_capture_lost);
        on((*pie_open_).clicked(), *this, &AuthoringPiecesPage::on_pie_button);
        on((*pie_).mouse_down(), *this, &AuthoringPiecesPage::on_pie_down);
        on((*pie_).mouse_move(), *this, &AuthoringPiecesPage::on_pie_move);
        on((*pie_).mouse_up(), *this, &AuthoringPiecesPage::on_pie_up);
        on((*curve_).mouse_down(), *this, &AuthoringPiecesPage::on_curve_down);
        on((*curve_).mouse_move(), *this, &AuthoringPiecesPage::on_curve_move);
        on((*curve_).mouse_up(), *this, &AuthoringPiecesPage::on_curve_up);
        on((*curve_).key_down(), *this, &AuthoringPiecesPage::on_curve_key);
        on((*curve_reset_).clicked(), *this, &AuthoringPiecesPage::on_curve_reset);
        on((*ramp_).mouse_down(), *this, &AuthoringPiecesPage::on_ramp_down);
        on((*ramp_).mouse_move(), *this, &AuthoringPiecesPage::on_ramp_move);
        on((*ramp_).mouse_up(), *this, &AuthoringPiecesPage::on_ramp_up);
        on((*ramp_editor_).value_changed(), *this, &AuthoringPiecesPage::on_ramp_colour);
        for (std::size_t panel = 0; panel < panel_count; ++panel) {
            on((*panel_headers_[panel]).mouse_down(), *this, &AuthoringPiecesPage::on_panel_down, panel);
            on((*panel_headers_[panel]).mouse_move(), *this, &AuthoringPiecesPage::on_panel_move, panel);
            on((*panel_headers_[panel]).mouse_up(), *this, &AuthoringPiecesPage::on_panel_up, panel);
        }
        for (std::size_t box = 0; box < sweep_boxes_.size(); ++box) {
            on((*sweep_boxes_[box]).checked_changed(), *this, &AuthoringPiecesPage::on_box_checked, box);
        }
        on((*sweep_group_).pointer_preview_observed(), *this, &AuthoringPiecesPage::on_sweep_pointer);
        on((*sweep_group_).mouse_capture_changed(), *this, &AuthoringPiecesPage::on_sweep_capture_lost);
        // The popup subscribes its anchor first, so the page's handler runs
        // after the popup has opened or closed.
        (*menu_popup_).connect();
        on((*menu_open_).clicked(), *this, &AuthoringPiecesPage::on_menu_anchor);
        on((*menu_search_).text_changed(), *this, &AuthoringPiecesPage::on_menu_query);
        on((*menu_search_).search_requested(), *this, &AuthoringPiecesPage::on_menu_query);
        on((*menu_list_).item_activated(), *this, &AuthoringPiecesPage::on_menu_activated);
        on((*eyedropper_pick_).clicked(), *this, &AuthoringPiecesPage::on_eyedropper_arm);
        on((*eyedropper_swatch_).mouse_down(), *this, &AuthoringPiecesPage::on_eyedropper_press);
        on((*eyedropper_swatch_).mouse_capture_changed(), *this, &AuthoringPiecesPage::on_eyedropper_capture_lost);
        on((*hotkey_).preview_key_down(), *this, &AuthoringPiecesPage::on_hotkey_preview);
        on((*hotkey_).key_down(), *this, &AuthoringPiecesPage::on_hotkey_key);
        on((*hotkey_).focus_observed(), *this, &AuthoringPiecesPage::on_hotkey_focus);
        on((*decorator_).mouse_down(), *this, &AuthoringPiecesPage::on_decorator_down);
        on((*ball_).mouse_down(), *this, &AuthoringPiecesPage::on_ball_down);
        on((*ball_).mouse_move(), *this, &AuthoringPiecesPage::on_ball_move);
        on((*ball_).mouse_up(), *this, &AuthoringPiecesPage::on_ball_up);
    }

private:
    // -- window hooks ---------------------------------------------------------
    // The page is built before it is attached; the window's key preview
    // (Escape, the undo keys, the open menu's Enter and arrows) is joined
    // the first time the body is laid out in a window, or the first time
    // the pointer reaches the column.
    void on_body_arranged(Rect bounds) {
        static_cast<void>(bounds);
        ensure_window_hooks();
    }

    void ensure_window_hooks() {
        if (window_hooked_) {
            return;
        }
        Window* const window = (*body_).attached_window();
        if (window == nullptr) {
            return;
        }
        window_hooked_ = true;
        on((*window).key_down(), *this, &AuthoringPiecesPage::on_window_key);
    }

    void on_window_key(KeyEventArgs& arguments) {
        if (arguments.handled || !(*body_).effectively_visible()) {
            return;
        }
        Window* const window = (*body_).attached_window();
        if (window == nullptr) {
            return;
        }
        const Control::Ptr focused = (*window).focused_control();
        // The hotkey field records every chord itself.
        if (focused && focused == hotkey_) {
            return;
        }
        const std::uint32_t key = arguments.physical_key;
        const bool plain = arguments.modifiers == Modifier::none;
        if (key == PhysicalKey::escape && plain) {
            if (cancel_gestures()) {
                arguments.handled = true;
            }
            return;
        }
        if ((*menu_popup_).is_open()) {
            if (key == PhysicalKey::enter && plain) {
                pick_menu_selection();
                arguments.handled = true;
            } else if ((key == PhysicalKey::down || key == PhysicalKey::up) && plain) {
                move_menu_selection(key == PhysicalKey::down);
                arguments.handled = true;
            }
            return;
        }
        const bool primary = has_modifier(arguments.modifiers, Modifier::control) ||
                             has_modifier(arguments.modifiers, Modifier::meta);
        if (!primary || (key != PhysicalKey::z && key != PhysicalKey::y)) {
            return;
        }
        // Undo acts on the page: focus elsewhere in the shell, or in a text
        // field (which keeps its own undo), leaves the key alone.
        if (focused && (!(*body_).contains(*focused) || std::dynamic_pointer_cast<TextBox>(focused))) {
            return;
        }
        const bool redoing = key == PhysicalKey::y || has_modifier(arguments.modifiers, Modifier::shift);
        if (redoing) {
            redo();
        } else {
            undo();
        }
        arguments.handled = true;
    }

    // Escape: ends the gesture or popup in progress; false when none was.
    bool cancel_gestures() {
        if (multi_mode_ == MultiMode::collecting) {
            cancel_collect();
            return true;
        }
        if ((*pie_state_).open) {
            close_pie(RadialPick{});
            return true;
        }
        if ((*menu_popup_).is_open()) {
            (*menu_popup_).close();
            report("Menu closed");
            return true;
        }
        if ((*eyedropper_state_).armed) {
            disarm_eyedropper();
            report("Eyedropper: cancelled");
            return true;
        }
        return false;
    }

    // -- value bars -----------------------------------------------------------
    void build_bars(Surface& body) {
        bars_group_ = group("gallery.authoring.bars", "Multi-field drag and vector field", {320.0, 262.0});
        body.add_at(bars_group_, {24.0, 92.0, 320.0, 262.0});
        bool corners_refused = false;
        for (std::size_t bar = 0; bar < bar_count; ++bar) {
            std::shared_ptr<ValueBar> control = make_control<ValueBar>(StableId(std::string(bar_ids[bar])));
            const bool scale = bar == 3U;
            const bool vector = bar >= column_bars;
            (*control).set_range(scale ? 0.0 : -1000.0, scale ? 100.0 : 1000.0);
            (*control).soft_minimum = stxlib::Optional<double>::of(scale ? 0.0 : (vector ? -5.0 : -10.0));
            (*control).soft_maximum = stxlib::Optional<double>::of(scale ? 4.0 : (vector ? 5.0 : 10.0));
            (*control).precision = 2;
            (*control).default_value = scale ? 1.0 : 0.0;
            (*control).value = bar_start_values[bar];
            (*control).label = std::string(bar_names[bar]);
            (*control).accessible_name = vector ? "Vector " + std::string(bar_names[bar]) : std::string(bar_names[bar]);
            if (vector) {
                const JoinedSegmentPosition position = joined_segment_position(bar - column_bars, bar_count - column_bars);
                const InlineStyleResult styled = (*control).set_inline_style(joined_corner_style(position));
                if (!styled.succeeded()) {
                    corners_refused = true;
                }
            }
            (*bars_group_).add_at(control, {12.0, bar_tops[bar], 296.0, bar_height});
            bars_[bar] = control;
        }
        (*bars_group_).add_at(wrapped_label("gallery.authoring.bars.note",
                                            "Press a bar and drag down across others, then sideways: all move together.",
                                            9.0, 400, "muted"),
                              {12.0, 128.0, 296.0, 28.0});
        const std::string vector_note = corners_refused
                                            ? "Vector field: laid flush; the theme refused the per-bar corner style."
                                            : "Vector field: one joined column, outer corners rounded, one seam each.";
        (*bars_group_).add_at(wrapped_label("gallery.authoring.vector.note", vector_note, 9.0, 400, "muted"),
                              {12.0, 230.0, 296.0, 26.0});
        bars_overlay_state_ = gui_forms::detail::make_library_shared<BarsOverlayState>();
        bars_overlay_ = make_control<DrawingSurface>(StableId("gallery.authoring.bars.overlay"));
        (*bars_overlay_).hit_test_visible = false;
        (*bars_overlay_).set_paint_callback(BarsOverlayPaint(bars_overlay_state_));
        (*bars_group_).add_at(bars_overlay_, bars_overlay_design);
    }

    // The inline style rounding only a joined bar's outer corners.
    [[nodiscard]] static std::string joined_corner_style(JoinedSegmentPosition position) {
        std::string radius = "0px";
        if (position == JoinedSegmentPosition::first) {
            radius = "4px 4px 0px 0px";
        }
        if (position == JoinedSegmentPosition::last) {
            radius = "0px 0px 4px 4px";
        }
        if (position == JoinedSegmentPosition::only) {
            radius = "4px";
        }
        return "::part(track) { border-radius: " + radius + " } ::part(fill) { border-radius: " + radius + " }";
    }

    void on_bar_value(std::size_t bar, double value) {
        if (multi_mode_ == MultiMode::collecting) {
            return;
        }
        if (bar >= column_bars) {
            report("Vector: X " + fixed2((*bars_[4]).value.read()) + ", Y " + fixed2((*bars_[5]).value.read()) +
                   ", Z " + fixed2((*bars_[6]).value.read()));
            return;
        }
        report(std::string(bar_names[bar]) + ": " + fixed2(value));
    }

    void on_bar_committed(std::size_t bar, double value) {
        static_cast<void>(bar);
        static_cast<void>(value);
        if (multi_mode_ == MultiMode::collecting || applying_) {
            return;
        }
        record_edit();
    }

    // The bar whose rows hold `position` (window coordinates); with
    // `rows_only` the x is not checked, so a drag down the column collects
    // a bar it passes beside.
    [[nodiscard]] std::int32_t bar_at(Point position, bool rows_only) const {
        for (std::size_t bar = 0; bar < bar_count; ++bar) {
            const Rect bounds = (*bars_[bar]).absolute_bounds();
            const bool in_rows = position.y >= bounds.y && position.y < bounds.bottom();
            if (in_rows && (rows_only || bounds.contains(position))) {
                return static_cast<std::int32_t>(bar);
            }
        }
        return -1;
    }

    // Every pointer event bound for the column passes here first (the
    // preview route), so a press stays the bar's own until a drag down
    // makes it the column's.
    void on_bars_pointer(const PointerEvent& event) {
        ensure_window_hooks();
        if (event.action == PointerAction::down) {
            if (event.button == PointerButton::secondary && multi_mode_ == MultiMode::collecting) {
                cancel_collect();
                return;
            }
            if (event.button != PointerButton::primary) {
                return;
            }
            const std::int32_t bar = bar_at(event.position, false);
            if (bar < 0) {
                return;
            }
            multi_mode_ = MultiMode::pressed;
            multi_origin_ = static_cast<std::size_t>(bar);
            multi_press_ = event.position;
            multi_delta_ = 0.0;
            for (std::size_t index = 0; index < bar_count; ++index) {
                multi_start_[index] = (*bars_[index]).value.read();
            }
            return;
        }
        if (event.action == PointerAction::move) {
            if (multi_mode_ == MultiMode::pressed) {
                const double across = std::fabs(event.position.x - multi_press_.x);
                const double down = std::fabs(event.position.y - multi_press_.y);
                if ((*bars_[multi_origin_]).scrubbing()) {
                    multi_mode_ = MultiMode::single;
                } else if (down >= press_threshold && down > across) {
                    begin_collect();
                } else if (across >= press_threshold) {
                    multi_mode_ = MultiMode::single;
                }
            }
            if (multi_mode_ == MultiMode::collecting) {
                update_collect(event);
            }
            return;
        }
        if (event.action == PointerAction::up && event.button == PointerButton::primary) {
            if (multi_mode_ == MultiMode::collecting) {
                finish_collect();
                return;
            }
            multi_mode_ = MultiMode::idle;
        }
    }

    void begin_collect() {
        multi_mode_ = MultiMode::collecting;
        (*bars_overlay_state_).collected = {};
        (*bars_overlay_state_).collected[multi_origin_] = true;
        const ValueBar& origin = *bars_[multi_origin_];
        const double width = origin.absolute_bounds().width;
        const double span = origin.effective_soft_maximum() - origin.effective_soft_minimum();
        multi_rate_ = width > 0.0 ? span / width : 0.0;
        // Taking the pointer ends the bar's own press (a bar that loses the
        // capture restores its start value, which it still holds).
        (*bars_overlay_).set_pointer_capture(true);
        (*bars_overlay_).invalidate(Dirty::paint);
        report("Multi-field: collecting from " + std::string(bar_names[multi_origin_]));
    }

    void update_collect(const PointerEvent& event) {
        const std::int32_t crossed = bar_at(event.position, true);
        if (crossed >= 0 && !(*bars_overlay_state_).collected[static_cast<std::size_t>(crossed)]) {
            (*bars_overlay_state_).collected[static_cast<std::size_t>(crossed)] = true;
            (*bars_overlay_).invalidate(Dirty::paint);
        }
        const double across = event.position.x - multi_press_.x;
        const double fine = has_modifier(event.modifiers, Modifier::shift) ? 0.1 : 1.0;
        multi_delta_ = std::fabs(across) >= press_threshold ? across * multi_rate_ * fine : 0.0;
        for (std::size_t bar = 0; bar < bar_count; ++bar) {
            if (!(*bars_overlay_state_).collected[bar]) {
                continue;
            }
            ValueBar& control = *bars_[bar];
            const double start = multi_start_[bar];
            const double low = std::min(start, control.effective_soft_minimum());
            const double high = std::max(start, control.effective_soft_maximum());
            control.value = std::clamp(start + multi_delta_, low, high);
        }
    }

    void finish_collect() {
        multi_mode_ = MultiMode::idle;
        std::string names{};
        std::size_t count = 0;
        for (std::size_t bar = 0; bar < bar_count; ++bar) {
            if (!(*bars_overlay_state_).collected[bar]) {
                continue;
            }
            names += count == 0U ? "" : ", ";
            names += bar_names[bar];
            ++count;
        }
        (*bars_overlay_state_).collected = {};
        (*bars_overlay_).invalidate(Dirty::paint);
        if (multi_delta_ == 0.0) {
            report("Multi-field: nothing moved");
            return;
        }
        record_edit();
        report("Multi-field: " + std::to_string(count) + " bars moved by " + signed2(multi_delta_) + " (" + names + ")");
    }

    void cancel_collect() {
        multi_mode_ = MultiMode::idle;
        for (std::size_t bar = 0; bar < bar_count; ++bar) {
            (*bars_[bar]).value = multi_start_[bar];
        }
        (*bars_overlay_state_).collected = {};
        (*bars_overlay_).invalidate(Dirty::paint);
        (*bars_overlay_).set_pointer_capture(false);
        report("Multi-field: restored");
    }

    // The window took the pointer back mid-drag (a deactivation): the
    // drag ends as Escape ends it.
    void on_bars_capture_lost() {
        if (multi_mode_ == MultiMode::collecting) {
            cancel_collect();
        }
    }

    // -- pie menu -------------------------------------------------------------
    void build_pie(Surface& body) {
        const std::shared_ptr<LayoutGroup> box = group("gallery.authoring.pie", "Pie menu", {320.0, 262.0});
        body.add_at(box, {356.0, 92.0, 320.0, 262.0});
        pie_open_ = make_control<Button>(StableId("gallery.authoring.pie.open"), "Open pie");
        (*box).add_at(pie_open_, {12.0, 30.0, 100.0, 26.0});
        (*box).add_at(wrapped_label("gallery.authoring.pie.note", "Release on an item, or click twice.", 9.0, 400,
                                    "muted"),
                      {120.0, 32.0, 188.0, 24.0});
        pie_state_ = gui_forms::detail::make_library_shared<PieState>();
        pie_ = make_control<DrawingSurface>(StableId("gallery.authoring.pie.surface"));
        (*pie_).accessible_name = "Pie menu area";
        (*pie_).hit_test_visible = true;
        (*pie_).set_paint_callback(PiePaint(pie_state_));
        (*box).add_at(pie_, {12.0, 62.0, 296.0, 188.0});
    }

    // The pie's centre for a press at `location`, held where every item
    // stays inside the area.
    [[nodiscard]] Point pie_centre(Point location) const {
        const Rect bounds = (*pie_).client_rectangle();
        const double reach_x = pie_radius + pie_item_size.width * 0.5 + 2.0;
        const double reach_y = pie_radius + pie_item_size.height * 0.5 + 2.0;
        const Point centre{std::clamp(location.x, reach_x, std::max(reach_x, bounds.width - reach_x)),
                           std::clamp(location.y, reach_y, std::max(reach_y, bounds.height - reach_y))};
        return centre;
    }

    void open_pie(Point centre) {
        PieState& state = *pie_state_;
        state.open = true;
        state.centre = centre;
        state.pick = RadialPick{};
        (*pie_).invalidate(Dirty::paint);
    }

    void on_pie_button() {
        const Rect bounds = (*pie_).client_rectangle();
        open_pie(pie_centre({bounds.width * 0.5, bounds.height * 0.5}));
        pie_pressed_ = false;
        report("Pie: open; click an item, or the center to cancel");
    }

    void on_pie_down(const MouseEventArgs& arguments) {
        PieState& state = *pie_state_;
        if (state.open && !pie_pressed_) {
            // The second click of click-then-click: an item picks, the dead
            // centre cancels.
            close_pie(pick_radial_item(pie_layout(state.centre), arguments.location, pie_dead_zone));
            return;
        }
        if (arguments.button != PointerButton::secondary) {
            return;
        }
        open_pie(pie_centre(arguments.location));
        pie_pressed_ = true;
        pie_left_centre_ = false;
        // A secondary press takes no capture of its own.
        (*pie_).set_pointer_capture(true);
        report("Pie: open; drag toward an item and release");
    }

    void on_pie_move(const MouseEventArgs& arguments) {
        PieState& state = *pie_state_;
        if (!state.open) {
            return;
        }
        const RadialPick pick = pick_radial_item(pie_layout(state.centre), arguments.location, pie_dead_zone);
        if (pie_pressed_ && pick.picked) {
            pie_left_centre_ = true;
        }
        if (pick == state.pick) {
            return;
        }
        state.pick = pick;
        (*pie_).invalidate(Dirty::paint);
    }

    void on_pie_up(const MouseEventArgs& arguments) {
        if (!pie_pressed_ || arguments.button != PointerButton::secondary) {
            return;
        }
        pie_pressed_ = false;
        (*pie_).set_pointer_capture(false);
        const RadialPick pick = pick_radial_item(pie_layout((*pie_state_).centre), arguments.location, pie_dead_zone);
        if (pick.picked || pie_left_centre_) {
            close_pie(pick);
            return;
        }
        report("Pie: open; click an item, or the center to cancel");
    }

    void close_pie(RadialPick pick) {
        PieState& state = *pie_state_;
        state.open = false;
        state.pick = RadialPick{};
        if (pie_pressed_) {
            (*pie_).set_pointer_capture(false);
        }
        pie_pressed_ = false;
        (*pie_).invalidate(Dirty::paint);
        if (!pick.picked || pick.index >= pie_items.size()) {
            report("Pie: cancelled");
            return;
        }
        report("Pie: picked " + std::string(pie_items[pick.index]));
    }

    // -- curve editor ---------------------------------------------------------
    void build_curve(Surface& body) {
        const std::shared_ptr<LayoutGroup> box = group("gallery.authoring.curve", "Curve editor", {288.0, 262.0});
        body.add_at(box, {688.0, 92.0, 288.0, 262.0});
        curve_state_ = gui_forms::detail::make_library_shared<CurveState>();
        (*curve_state_).points = default_curve();
        refresh_tangents(*curve_state_);
        curve_ = make_control<DrawingSurface>(StableId("gallery.authoring.curve.surface"));
        (*curve_).hit_test_visible = true;
        (*curve_).focusable = true;
        (*curve_).set_paint_callback(CurvePaint(curve_state_));
        (*box).add_at(curve_, {12.0, 30.0, 264.0, 196.0});
        curve_reset_ = make_control<Button>(StableId("gallery.authoring.curve.reset"), "Reset");
        (*box).add_at(curve_reset_, {12.0, 230.0, 80.0, 24.0});
        (*box).add_at(label("gallery.authoring.curve.note", "Click the curve to add; Delete removes.", 9.0, 400,
                            "muted"),
                      {100.0, 232.0, 176.0, 20.0});
        name_curve();
    }

    void name_curve() {
        (*curve_).accessible_name = "Curve, " + std::to_string((*curve_state_).points.size()) + " points";
    }

    [[nodiscard]] Point curve_unit(Point local) const {
        const Rect client = (*curve_).client_rectangle();
        const Rect plot = curve_plot({0.0, 0.0, client.width, client.height});
        const Point unit{(local.x - plot.x) / plot.width, (plot.bottom() - local.y) / plot.height};
        return unit;
    }

    void on_curve_down(const MouseEventArgs& arguments) {
        if (arguments.button != PointerButton::primary) {
            return;
        }
        CurveState& state = *curve_state_;
        const Rect client = (*curve_).client_rectangle();
        const Rect plot = curve_plot({0.0, 0.0, client.width, client.height});
        std::int32_t nearest = -1;
        double nearest_distance = 7.0;
        for (std::size_t point = 0; point < state.points.size(); ++point) {
            const Point local = curve_to_local(plot, state.points[point]);
            const double distance = stxlib::math::hypot(local.x - arguments.location.x, local.y - arguments.location.y);
            if (distance <= nearest_distance) {
                nearest = static_cast<std::int32_t>(point);
                nearest_distance = distance;
            }
        }
        curve_changed_ = false;
        if (nearest >= 0) {
            state.selected = nearest;
            curve_dragging_ = true;
            (*curve_).invalidate(Dirty::paint);
            return;
        }
        const Point unit = curve_unit(arguments.location);
        const bool inside = unit.x > 0.0 && unit.x < 1.0;
        const double on_curve = plot.bottom() - curve_at(state, unit.x) * plot.height;
        if (!inside || std::fabs(on_curve - arguments.location.y) > 8.0) {
            state.selected = -1;
            curve_dragging_ = false;
            (*curve_).invalidate(Dirty::paint);
            return;
        }
        std::size_t at = 1;
        while (at < state.points.size() && state.points[at].x < unit.x) {
            ++at;
        }
        const bool crowded = unit.x - state.points[at - 1U].x < 2.0 * curve_point_gap ||
                             (at < state.points.size() && state.points[at].x - unit.x < 2.0 * curve_point_gap);
        if (crowded || at >= state.points.size()) {
            return;
        }
        const Point added{unit.x, curve_at(state, unit.x)};
        state.points.insert(state.points.begin() + static_cast<std::ptrdiff_t>(at), added);
        state.selected = static_cast<std::int32_t>(at);
        refresh_tangents(state);
        curve_dragging_ = true;
        curve_changed_ = true;
        name_curve();
        (*curve_).invalidate(Dirty::paint);
        report("Curve: added a point at (" + fixed2(added.x) + ", " + fixed2(added.y) + ")");
    }

    void on_curve_move(const MouseEventArgs& arguments) {
        CurveState& state = *curve_state_;
        if (!curve_dragging_ || state.selected <= 0) {
            return;
        }
        const std::size_t selected = static_cast<std::size_t>(state.selected);
        if (selected + 1U >= state.points.size()) {
            return;
        }
        const Point unit = curve_unit(arguments.location);
        const double low = state.points[selected - 1U].x + curve_point_gap;
        const double high = state.points[selected + 1U].x - curve_point_gap;
        if (low > high) {
            return;
        }
        const Point moved{std::clamp(unit.x, low, high), std::clamp(unit.y, 0.0, 1.0)};
        if (moved == state.points[selected]) {
            return;
        }
        state.points[selected] = moved;
        refresh_tangents(state);
        curve_changed_ = true;
        (*curve_).invalidate(Dirty::paint);
    }

    void on_curve_up(const MouseEventArgs& arguments) {
        static_cast<void>(arguments);
        if (!curve_dragging_) {
            return;
        }
        curve_dragging_ = false;
        if (!curve_changed_) {
            return;
        }
        curve_changed_ = false;
        record_edit();
        const CurveState& state = *curve_state_;
        if (state.selected < 0) {
            return;
        }
        const Point point = state.points[static_cast<std::size_t>(state.selected)];
        report("Curve: point at (" + fixed2(point.x) + ", " + fixed2(point.y) + ")");
    }

    void on_curve_key(KeyEventArgs& arguments) {
        const bool removing = arguments.physical_key == PhysicalKey::delete_forward ||
                              arguments.physical_key == PhysicalKey::backspace;
        CurveState& state = *curve_state_;
        if (!removing || state.selected <= 0) {
            return;
        }
        const std::size_t selected = static_cast<std::size_t>(state.selected);
        if (selected + 1U >= state.points.size()) {
            report("Curve: the end points stay");
            return;
        }
        state.points.erase(state.points.begin() + static_cast<std::ptrdiff_t>(selected));
        state.selected = -1;
        refresh_tangents(state);
        name_curve();
        (*curve_).invalidate(Dirty::paint);
        record_edit();
        report("Curve: removed a point; " + std::to_string(state.points.size()) + " points");
        arguments.handled = true;
    }

    void on_curve_reset() {
        CurveState& state = *curve_state_;
        state.points = default_curve();
        state.selected = -1;
        refresh_tangents(state);
        name_curve();
        (*curve_).invalidate(Dirty::paint);
        record_edit();
        report("Curve: reset");
    }

    // -- colour ramp ----------------------------------------------------------
    void build_ramp(Surface& body) {
        const std::shared_ptr<LayoutGroup> box = group("gallery.authoring.ramp", "Color ramp", {320.0, 230.0});
        body.add_at(box, {24.0, 366.0, 320.0, 230.0});
        ramp_state_ = gui_forms::detail::make_library_shared<RampState>();
        (*ramp_state_).stops = default_ramp();
        ramp_ = make_control<DrawingSurface>(StableId("gallery.authoring.ramp.surface"));
        (*ramp_).hit_test_visible = true;
        (*ramp_).set_paint_callback(RampPaint(ramp_state_));
        (*box).add_at(ramp_, {12.0, 30.0, 296.0, 64.0});
        ramp_editor_ = make_control<ColorValueEditor>(StableId("gallery.authoring.ramp.colour"),
                                                      (*ramp_state_).stops.front().colour);
        (*ramp_editor_).accessible_name = "Selected stop color";
        (*box).add_at(ramp_editor_, {12.0, 104.0, 180.0, 26.0});
        ramp_selected_ = label("gallery.authoring.ramp.selected", "", 10.0, 400, "ink");
        (*box).add_at(ramp_selected_, {200.0, 106.0, 108.0, 22.0});
        (*box).add_at(wrapped_label("gallery.authoring.ramp.note",
                                    "Drag a stop (it stays between its neighbors); click the bar to add one; drag "
                                    "a stop far below the bar to remove it.",
                                    9.0, 400, "muted"),
                      {12.0, 138.0, 296.0, 80.0});
        show_ramp_selection();
    }

    void show_ramp_selection() {
        const RampState& state = *ramp_state_;
        (*ramp_).accessible_name = "Color ramp, " + std::to_string(state.stops.size()) + " stops";
        if (state.selected >= state.stops.size()) {
            return;
        }
        (*ramp_selected_).text = "Stop " + std::to_string(state.selected + 1U) + " at " +
                                 percent_text(state.stops[state.selected].offset);
        ramp_syncing_ = true;
        (*ramp_editor_).value = state.stops[state.selected].colour;
        ramp_syncing_ = false;
    }

    void on_ramp_down(const MouseEventArgs& arguments) {
        if (arguments.button != PointerButton::primary) {
            return;
        }
        RampState& state = *ramp_state_;
        const Rect client = (*ramp_).client_rectangle();
        const Rect bar = ramp_bar({0.0, 0.0, client.width, client.height});
        std::int32_t nearest = -1;
        double nearest_distance = 7.0;
        const bool in_markers = arguments.location.y >= bar.bottom() && arguments.location.y <= bar.bottom() + 22.0;
        for (std::size_t stop = 0; stop < state.stops.size() && in_markers; ++stop) {
            const double distance = std::fabs(bar.x + state.stops[stop].offset * bar.width - arguments.location.x);
            if (distance <= nearest_distance) {
                nearest = static_cast<std::int32_t>(stop);
                nearest_distance = distance;
            }
        }
        ramp_changed_ = false;
        if (nearest >= 0) {
            state.selected = static_cast<std::size_t>(nearest);
            ramp_dragging_ = true;
            show_ramp_selection();
            (*ramp_).invalidate(Dirty::paint);
            return;
        }
        if (!bar.contains(arguments.location)) {
            return;
        }
        const double offset = std::clamp((arguments.location.x - bar.x) / bar.width, 0.0, 1.0);
        if (state.stops.size() >= maximum_ramp_stops) {
            report("Ramp: " + std::to_string(maximum_ramp_stops) + " stops at most");
            return;
        }
        std::size_t at = 0;
        while (at < state.stops.size() && state.stops[at].offset < offset) {
            ++at;
        }
        const bool crowded = (at > 0U && offset - state.stops[at - 1U].offset < 2.0 * ramp_stop_gap) ||
                             (at < state.stops.size() && state.stops[at].offset - offset < 2.0 * ramp_stop_gap);
        if (crowded) {
            return;
        }
        const RampStop added{offset, ramp_colour_at(state.stops, offset)};
        state.stops.insert(state.stops.begin() + static_cast<std::ptrdiff_t>(at), added);
        state.selected = at;
        ramp_dragging_ = true;
        ramp_changed_ = true;
        show_ramp_selection();
        (*ramp_).invalidate(Dirty::paint);
        report("Ramp: added a stop at " + percent_text(offset) + ", " + hex_colour(added.colour));
    }

    void on_ramp_move(const MouseEventArgs& arguments) {
        if (!ramp_dragging_) {
            return;
        }
        RampState& state = *ramp_state_;
        if (state.selected >= state.stops.size()) {
            return;
        }
        const Rect client = (*ramp_).client_rectangle();
        const Rect bar = ramp_bar({0.0, 0.0, client.width, client.height});
        const std::size_t selected = state.selected;
        const double low = selected > 0U ? state.stops[selected - 1U].offset + ramp_stop_gap : 0.0;
        const double high = selected + 1U < state.stops.size() ? state.stops[selected + 1U].offset - ramp_stop_gap : 1.0;
        const bool removing = arguments.location.y > bar.bottom() + ramp_remove_drop && state.stops.size() > 2U;
        if (removing != state.removing) {
            state.removing = removing;
            (*ramp_).invalidate(Dirty::paint);
        }
        if (low > high) {
            return;
        }
        const double offset = std::clamp((arguments.location.x - bar.x) / bar.width, low, high);
        if (offset == state.stops[selected].offset) {
            return;
        }
        state.stops[selected].offset = offset;
        ramp_changed_ = true;
        (*ramp_selected_).text = "Stop " + std::to_string(selected + 1U) + " at " + percent_text(offset);
        (*ramp_).invalidate(Dirty::paint);
    }

    void on_ramp_up(const MouseEventArgs& arguments) {
        static_cast<void>(arguments);
        if (!ramp_dragging_) {
            return;
        }
        ramp_dragging_ = false;
        RampState& state = *ramp_state_;
        if (state.removing && state.selected < state.stops.size() && state.stops.size() > 2U) {
            state.stops.erase(state.stops.begin() + static_cast<std::ptrdiff_t>(state.selected));
            state.selected = std::min(state.selected, state.stops.size() - 1U);
            state.removing = false;
            show_ramp_selection();
            (*ramp_).invalidate(Dirty::paint);
            record_edit();
            report("Ramp: removed a stop; " + std::to_string(state.stops.size()) + " stops");
            return;
        }
        state.removing = false;
        (*ramp_).invalidate(Dirty::paint);
        if (!ramp_changed_) {
            return;
        }
        ramp_changed_ = false;
        show_ramp_selection();
        record_edit();
        if (state.selected < state.stops.size()) {
            report("Ramp: stop " + std::to_string(state.selected + 1U) + " at " +
                   percent_text(state.stops[state.selected].offset));
        }
    }

    void on_ramp_colour(Color colour) {
        if (ramp_syncing_ || applying_) {
            return;
        }
        RampState& state = *ramp_state_;
        if (state.selected >= state.stops.size() || state.stops[state.selected].colour == colour) {
            return;
        }
        state.stops[state.selected].colour = colour;
        (*ramp_).invalidate(Dirty::paint);
        record_edit();
        report("Ramp: stop " + std::to_string(state.selected + 1U) + " is " + hex_colour(colour));
    }

    // -- panels ---------------------------------------------------------------
    void build_panels(Surface& body) {
        panels_group_ = group("gallery.authoring.panels", "Panel reorder and pin", {320.0, 230.0});
        body.add_at(panels_group_, {356.0, 366.0, 320.0, 230.0});
        panels_state_ = gui_forms::detail::make_library_shared<PanelsState>();
        for (std::size_t panel = 0; panel < panel_count; ++panel) {
            const std::string id = "gallery.authoring.panels." + ascii_lower(panel_titles[panel]);
            std::shared_ptr<DrawingSurface> header = make_control<DrawingSurface>(StableId(id + ".header"));
            (*header).accessible_name = std::string(panel_titles[panel]) + " panel header";
            (*header).hit_test_visible = true;
            (*header).set_paint_callback(PanelHeaderPaint(panels_state_, panel));
            (*panels_group_).add_at(header, {panels_design.x, panels_design.y, panels_design.width, panel_header_height});
            panel_headers_[panel] = header;
            std::shared_ptr<Label> content = wrapped_label(id + ".body", std::string(panel_bodies[panel]), 10.0, 400,
                                                           "muted");
            (*panels_group_).add_at(content, {panels_design.x, panels_design.y, panels_design.width, panel_body_height});
            panel_bodies_[panel] = content;
        }
        panels_overlay_ = make_control<DrawingSurface>(StableId("gallery.authoring.panels.overlay"));
        (*panels_overlay_).hit_test_visible = false;
        (*panels_overlay_).set_paint_callback(PanelLinePaint(panels_state_));
        (*panels_group_).add_at(panels_overlay_, panels_design);
        layout_panels();
    }

    // Places the headers and open bodies in order, top down, and records
    // each panel's span in the stack's design units.
    void layout_panels() {
        const PanelsState& state = *panels_state_;
        double y = 0.0;
        for (std::size_t slot = 0; slot < panel_count; ++slot) {
            const std::size_t panel = state.order[slot];
            panel_top_[panel] = y;
            (*panels_group_).set_design_bounds(*panel_headers_[panel], {panels_design.x, panels_design.y + y,
                                                                        panels_design.width, panel_header_height});
            const bool open = state.open[panel];
            (*panel_bodies_[panel]).visible = open;
            if (open) {
                (*panels_group_).set_design_bounds(*panel_bodies_[panel],
                                                   {panels_design.x + 6.0, panels_design.y + y + panel_header_height + 2.0,
                                                    panels_design.width - 6.0, panel_body_height - 2.0});
            }
            y += panel_header_height + (open ? panel_body_height : 0.0) + panel_gap;
            panel_bottom_[panel] = y - panel_gap;
        }
    }

    // Pinned panels first, each run keeping its order.
    void pin_first() {
        PanelsState& state = *panels_state_;
        const PanelPinned pinned{&state.pinned};
        static_cast<void>(std::stable_partition(state.order.begin(), state.order.end(), pinned));
    }

    void on_panel_down(std::size_t panel, const MouseEventArgs& arguments) {
        if (arguments.button != PointerButton::primary) {
            return;
        }
        PanelsState& state = *panels_state_;
        const double width = (*panel_headers_[panel]).client_rectangle().width;
        const double x = width > 0.0 ? arguments.location.x * panels_design.width / width : 0.0;
        if (x < panel_grip_width) {
            if (state.pinned[panel]) {
                report("Panels: a pinned panel stays first");
                return;
            }
            state.dragging = static_cast<std::int32_t>(panel);
            panel_drop_ = -1;
            (*panel_headers_[panel]).invalidate(Dirty::paint);
            return;
        }
        if (x >= panel_pin_left && x < panel_pin_right) {
            state.pinned[panel] = !state.pinned[panel];
            pin_first();
            layout_panels();
            for (const std::shared_ptr<DrawingSurface>& header : panel_headers_) {
                (*header).invalidate(Dirty::paint);
            }
            record_edit();
            report("Panels: " + std::string(panel_titles[panel]) + (state.pinned[panel] ? " pinned" : " unpinned"));
            return;
        }
        state.open[panel] = !state.open[panel];
        layout_panels();
        (*panel_headers_[panel]).invalidate(Dirty::paint);
        report("Panels: " + std::string(panel_titles[panel]) + (state.open[panel] ? " opened" : " closed"));
    }

    // The panels other than `panel`, in order.
    [[nodiscard]] std::vector<std::size_t> other_panels(std::size_t panel) const {
        std::vector<std::size_t> others{};
        for (const std::size_t shown : (*panels_state_).order) {
            if (shown != panel) {
                others.push_back(shown);
            }
        }
        return others;
    }

    void on_panel_move(std::size_t panel, const MouseEventArgs& arguments) {
        PanelsState& state = *panels_state_;
        if (state.dragging != static_cast<std::int32_t>(panel)) {
            return;
        }
        const Point local = (*panels_overlay_).point_from_window(arguments.window_position);
        const double height = (*panels_overlay_).client_rectangle().height;
        const double y = height > 0.0 ? local.y * panels_design.height / height : 0.0;
        const std::vector<std::size_t> others = other_panels(panel);
        std::size_t slot = 0;
        std::size_t pinned = 0;
        for (const std::size_t other : others) {
            if ((panel_top_[other] + panel_bottom_[other]) * 0.5 < y) {
                ++slot;
            }
            if (state.pinned[other]) {
                ++pinned;
            }
        }
        slot = std::max(slot, pinned);
        const double line = slot < others.size() ? panel_top_[others[slot]] - panel_gap * 0.5
                                                 : panel_bottom_[others.back()] + panel_gap * 0.5;
        if (state.line_shown && panel_drop_ == static_cast<std::int32_t>(slot)) {
            return;
        }
        panel_drop_ = static_cast<std::int32_t>(slot);
        state.line_shown = true;
        state.line_y = line;
        (*panels_overlay_).invalidate(Dirty::paint);
    }

    void on_panel_up(std::size_t panel, const MouseEventArgs& arguments) {
        static_cast<void>(arguments);
        PanelsState& state = *panels_state_;
        if (state.dragging != static_cast<std::int32_t>(panel)) {
            return;
        }
        state.dragging = -1;
        state.line_shown = false;
        (*panels_overlay_).invalidate(Dirty::paint);
        (*panel_headers_[panel]).invalidate(Dirty::paint);
        if (panel_drop_ < 0) {
            return;
        }
        std::vector<std::size_t> order = other_panels(panel);
        const std::size_t slot = std::min(static_cast<std::size_t>(panel_drop_), order.size());
        order.insert(order.begin() + static_cast<std::ptrdiff_t>(slot), panel);
        panel_drop_ = -1;
        bool moved = false;
        for (std::size_t index = 0; index < panel_count; ++index) {
            if (state.order[index] != order[index]) {
                moved = true;
            }
            state.order[index] = order[index];
        }
        if (!moved) {
            return;
        }
        layout_panels();
        record_edit();
        report("Panels: " + std::string(panel_titles[panel]) + " moved to place " + std::to_string(slot + 1U));
    }

    // -- checkbox sweep -------------------------------------------------------
    void build_sweep(Surface& body) {
        sweep_group_ = group("gallery.authoring.sweep", "Checkbox sweep", {288.0, 230.0});
        body.add_at(sweep_group_, {688.0, 366.0, 288.0, 230.0});
        for (std::size_t box = 0; box < sweep_boxes_.size(); ++box) {
            const std::string id = "gallery.authoring.sweep.box." + std::to_string(box);
            std::shared_ptr<CheckBox> control = make_control<CheckBox>(StableId(id), std::string(sweep_names[box]));
            (*control).checked = sweep_start[box];
            (*sweep_group_).add_at(control, {12.0, 30.0 + 24.0 * static_cast<double>(box), 180.0, 22.0});
            sweep_boxes_[box] = control;
        }
        (*sweep_group_).add_at(wrapped_label("gallery.authoring.sweep.note",
                                             "Press one box and drag across the others: each takes the state the "
                                             "first one took. One stroke is one undo step.",
                                             9.0, 400, "muted"),
                               {12.0, 178.0, 264.0, 44.0});
    }

    // The box whose row holds `position` (window coordinates); with
    // `rows_only` the x is not checked.
    [[nodiscard]] std::int32_t box_at(Point position, bool rows_only) const {
        for (std::size_t box = 0; box < sweep_boxes_.size(); ++box) {
            const Rect bounds = (*sweep_boxes_[box]).absolute_bounds();
            const bool in_row = position.y >= bounds.y && position.y < bounds.bottom();
            if (in_row && (rows_only || bounds.contains(position))) {
                return static_cast<std::int32_t>(box);
            }
        }
        return -1;
    }

    void sweep_box(std::size_t box) {
        CheckBox& control = *sweep_boxes_[box];
        if (control.checked.read() == sweep_target_) {
            return;
        }
        control.checked = sweep_target_;
        ++sweep_count_;
    }

    void on_sweep_pointer(const PointerEvent& event) {
        ensure_window_hooks();
        if (event.action == PointerAction::down && event.button == PointerButton::primary) {
            sweep_pressed_ = box_at(event.position, false);
            if (sweep_pressed_ < 0) {
                return;
            }
            sweep_last_ = sweep_pressed_;
            sweep_target_ = !(*sweep_boxes_[static_cast<std::size_t>(sweep_pressed_)]).checked.read();
            sweep_active_ = false;
            sweep_count_ = 0U;
            return;
        }
        if (event.action == PointerAction::move && sweep_pressed_ >= 0) {
            const std::int32_t crossed = box_at(event.position, true);
            if (crossed < 0) {
                return;
            }
            if (!sweep_active_) {
                if (crossed == sweep_pressed_) {
                    return;
                }
                // The sweep takes the pointer from the first box, so its
                // release is no click on it.
                sweep_active_ = true;
                (*sweep_group_).set_pointer_capture(true);
                sweep_box(static_cast<std::size_t>(sweep_pressed_));
            }
            const std::int32_t first = std::min(sweep_last_, crossed);
            const std::int32_t last = std::max(sweep_last_, crossed);
            for (std::int32_t box = first; box <= last; ++box) {
                sweep_box(static_cast<std::size_t>(box));
            }
            sweep_last_ = crossed;
            return;
        }
        if (event.action == PointerAction::up && event.button == PointerButton::primary) {
            end_sweep();
        }
    }

    void end_sweep() {
        const bool active = sweep_active_;
        sweep_pressed_ = -1;
        sweep_active_ = false;
        if (!active) {
            return;
        }
        record_edit();
        report("Sweep: " + std::to_string(sweep_count_) + " boxes set " + (sweep_target_ ? "on" : "off"));
    }

    void on_sweep_capture_lost() {
        if (sweep_active_) {
            end_sweep();
        }
    }

    void on_box_checked(std::size_t box, bool checked) {
        if (applying_ || sweep_active_) {
            return;
        }
        record_edit();
        report("Sweep: " + std::string(sweep_names[box]) + (checked ? " on" : " off"));
    }

    // -- command menu ---------------------------------------------------------
    void build_menu(Surface& body, const std::shared_ptr<PageContext>& context) {
        const std::shared_ptr<LayoutGroup> box = group("gallery.authoring.menu", "Type to search in a menu",
                                                       {320.0, 200.0});
        body.add_at(box, {24.0, 608.0, 320.0, 200.0});
        menu_open_ = make_control<Button>(StableId("gallery.authoring.menu.open"), "Commands");
        (*box).add_at(menu_open_, {12.0, 30.0, 140.0, 26.0});
        (*box).add_at(wrapped_label("gallery.authoring.menu.note",
                                    "Open the menu and type: words match at their start or anywhere, so \"ad cu\" "
                                    "finds Add Cube. Up and Down move, Enter runs, Escape closes.",
                                    9.0, 400, "muted"),
                      {12.0, 64.0, 296.0, 60.0});
        menu_last_ = label("gallery.authoring.menu.last", "Nothing run yet", 10.0, 400, "ink");
        (*box).add_at(menu_last_, {12.0, 130.0, 296.0, 22.0});
        std::shared_ptr<Panel> content = make_control<Panel>(StableId("gallery.authoring.menu.popup"));
        static_cast<void>((*content).add_class("paper"));
        menu_search_ = make_control<SearchField>(StableId("gallery.authoring.menu.search"));
        (*menu_search_).accessible_name = "Search commands";
        (*menu_search_).set_requested_bounds({8.0, 8.0, 264.0, 28.0});
        (*content).add_child(menu_search_);
        menu_list_ = make_control<ListBox>(StableId("gallery.authoring.menu.list"));
        (*menu_list_).accessible_name = "Commands";
        (*menu_list_).set_requested_bounds({8.0, 42.0, 264.0, 250.0});
        (*content).add_child(menu_list_);
        menu_popup_ = gui_forms::detail::make_library_shared<PopupPanel>("gallery.authoring.menu.layer", menu_open_,
                                                                       content, menu_search_, Size{280.0, 300.0});
        (*context).components.add(menu_popup_);
        on_menu_query("");
    }

    void on_menu_anchor() {
        if (!(*menu_popup_).is_open()) {
            return;
        }
        static_cast<void>((*menu_search_).clear());
        on_menu_query("");
    }

    void on_menu_query(const std::string& query) {
        const std::vector<std::string> wanted = split_words(ascii_lower(query));
        std::vector<std::int32_t> scores(menu_commands.size(), 0);
        menu_shown_.clear();
        for (std::size_t command = 0; command < menu_commands.size(); ++command) {
            scores[command] = command_score(wanted, menu_commands[command]);
            if (scores[command] > 0) {
                menu_shown_.push_back(command);
            }
        }
        const CommandScoreHigher higher{&scores};
        std::stable_sort(menu_shown_.begin(), menu_shown_.end(), higher);
        std::vector<std::string> lines{};
        for (const std::size_t command : menu_shown_) {
            lines.push_back(std::string(menu_commands[command]));
        }
        (*menu_list_).items = std::move(lines);
        if (!menu_shown_.empty()) {
            (*menu_list_).select_index(0U);
        }
    }

    void move_menu_selection(bool down) {
        if (menu_shown_.empty()) {
            return;
        }
        const stxlib::Optional<std::size_t> selected = (*menu_list_).selected_index();
        const std::size_t row = selected.absent() ? 0U : *selected.value();
        const std::size_t next = down ? std::min(row + 1U, menu_shown_.size() - 1U) : (row > 0U ? row - 1U : 0U);
        (*menu_list_).select_index(next);
    }

    void pick_menu_selection() {
        const stxlib::Optional<std::size_t> selected = (*menu_list_).selected_index();
        if (selected.absent()) {
            report("Menu: nothing matches");
            return;
        }
        on_menu_activated(*selected.value());
    }

    void on_menu_activated(std::size_t row) {
        if (row >= menu_shown_.size()) {
            return;
        }
        const std::string name(menu_commands[menu_shown_[row]]);
        (*menu_popup_).close();
        (*menu_last_).text = "Last run: " + name;
        report("Menu: ran " + name);
    }

    // -- eyedropper -----------------------------------------------------------
    void build_eyedropper(Surface& body) {
        const std::shared_ptr<LayoutGroup> box = group("gallery.authoring.eyedropper", "Eyedropper", {320.0, 200.0});
        body.add_at(box, {356.0, 608.0, 320.0, 200.0});
        eyedropper_pick_ = make_control<Button>(StableId("gallery.authoring.eyedropper.pick"), "Pick a color");
        (*box).add_at(eyedropper_pick_, {12.0, 30.0, 140.0, 26.0});
        eyedropper_state_ = gui_forms::detail::make_library_shared<EyedropperState>();
        eyedropper_swatch_ = make_control<DrawingSurface>(StableId("gallery.authoring.eyedropper.swatch"));
        (*eyedropper_swatch_).accessible_name = "Picked color";
        (*eyedropper_swatch_).hit_test_visible = true;
        (*eyedropper_swatch_).set_paint_callback(SwatchPaint(eyedropper_state_));
        (*box).add_at(eyedropper_swatch_, {164.0, 30.0, 40.0, 26.0});
        eyedropper_hex_ = label("gallery.authoring.eyedropper.hex", hex_colour((*eyedropper_state_).picked), 11.0, 600,
                                "ink");
        (*box).add_at(eyedropper_hex_, {212.0, 32.0, 96.0, 22.0});
        eyedropper_field_ = make_control<DrawingSurface>(StableId("gallery.authoring.eyedropper.field"));
        (*eyedropper_field_).accessible_name = "Color field to pick from";
        (*eyedropper_field_).set_paint_callback(FieldPaint{});
        (*box).add_at(eyedropper_field_, {12.0, 64.0, 296.0, 80.0});
        (*box).add_at(wrapped_label("gallery.authoring.eyedropper.note",
                                    "The next press anywhere in the window reads that pixel from the window's own "
                                    "picture. Where the window gives no picture, it samples this field from the "
                                    "function that paints it.",
                                    9.0, 400, "muted"),
                      {12.0, 148.0, 296.0, 46.0});
    }

    // Arms the eyedropper: the swatch takes the pointer, so the next press
    // anywhere in the window comes to it instead of what lies under it.
    void on_eyedropper_arm() {
        (*eyedropper_state_).armed = true;
        (*eyedropper_swatch_).set_pointer_capture(true);
        (*eyedropper_swatch_).invalidate(Dirty::paint);
        report("Eyedropper: press anywhere in the window");
    }

    void disarm_eyedropper() {
        (*eyedropper_state_).armed = false;
        (*eyedropper_swatch_).set_pointer_capture(false);
        (*eyedropper_swatch_).invalidate(Dirty::paint);
    }

    void on_eyedropper_capture_lost() {
        if (!(*eyedropper_state_).armed) {
            return;
        }
        (*eyedropper_state_).armed = false;
        (*eyedropper_swatch_).invalidate(Dirty::paint);
    }

    void on_eyedropper_press(const MouseEventArgs& arguments) {
        if (!(*eyedropper_state_).armed) {
            return;
        }
        (*eyedropper_state_).armed = false;
        if (arguments.button != PointerButton::primary) {
            (*eyedropper_swatch_).set_pointer_capture(false);
        }
        const Point at = arguments.window_position;
        const stxlib::Optional<Color> from_window = window_pixel(at);
        const bool from_field = from_window.absent();
        const stxlib::Optional<Color> picked = from_field ? field_pixel(at) : from_window;
        const std::string source = from_field ? "the color field (the window gave no picture)" : "the window";
        (*eyedropper_swatch_).invalidate(Dirty::paint);
        if (picked.absent()) {
            report("Eyedropper: the window gave no picture to read; press on the color field");
            return;
        }
        const Color colour = *picked.value();
        (*eyedropper_state_).picked = colour;
        (*eyedropper_hex_).text = hex_colour(colour);
        report("Eyedropper: " + hex_colour(colour) + " from " + source);
    }

    // The window's pixel at `at` (window units), read from its own picture
    // at scale 1; none where the window has no framebuffer painter.
    [[nodiscard]] stxlib::Optional<Color> window_pixel(Point at) const {
        Window* const window = (*body_).attached_window();
        if (window == nullptr) {
            return stxlib::Optional<Color>::none();
        }
        WindowCaptureOptions options{};
        options.scale = 1.0;
        const std::optional<WindowCapture> picture = (*window).capture_window(options);
        if (!picture.has_value()) {
            return stxlib::Optional<Color>::none();
        }
        const WindowCapture& capture = *picture;
        if (at.x < 0.0 || at.y < 0.0) {
            return stxlib::Optional<Color>::none();
        }
        const std::size_t column = gui_forms::detail::saturating_cast<std::size_t>(at.x * capture.scale);
        const std::size_t row = gui_forms::detail::saturating_cast<std::size_t>(at.y * capture.scale);
        if (column >= capture.pixel_width || row >= capture.pixel_height) {
            return stxlib::Optional<Color>::none();
        }
        const std::size_t first = (row * static_cast<std::size_t>(capture.pixel_width) + column) * 4U;
        if (first + 3U >= capture.bgra.size()) {
            return stxlib::Optional<Color>::none();
        }
        const std::uint32_t alpha = std::to_integer<std::uint32_t>(capture.bgra[first + 3U]);
        // The capture's pixels are premultiplied; the swatch shows the
        // straight colour.
        const std::uint32_t blue = std::to_integer<std::uint32_t>(capture.bgra[first]);
        const std::uint32_t green = std::to_integer<std::uint32_t>(capture.bgra[first + 1U]);
        const std::uint32_t red = std::to_integer<std::uint32_t>(capture.bgra[first + 2U]);
        const std::uint32_t divisor = alpha == 0U ? 1U : alpha;
        const Color colour = Color::rgba(static_cast<std::uint8_t>(std::min(255U, red * 255U / divisor)),
                                         static_cast<std::uint8_t>(std::min(255U, green * 255U / divisor)),
                                         static_cast<std::uint8_t>(std::min(255U, blue * 255U / divisor)));
        return stxlib::Optional<Color>::of(colour);
    }

    // The colour field's cell under `at` (window units), from the function
    // that paints it; none outside the field.
    [[nodiscard]] stxlib::Optional<Color> field_pixel(Point at) const {
        const Rect bounds = (*eyedropper_field_).absolute_bounds();
        if (!bounds.contains(at)) {
            return stxlib::Optional<Color>::none();
        }
        const double across = (at.x - bounds.x) / bounds.width;
        const double down = (at.y - bounds.y) / bounds.height;
        const std::size_t column =
            std::min(field_columns - 1U, static_cast<std::size_t>(across * static_cast<double>(field_columns)));
        const std::size_t row = std::min(field_rows - 1U, static_cast<std::size_t>(down * static_cast<double>(field_rows)));
        return stxlib::Optional<Color>::of(field_colour(column, row));
    }

    // -- small ones -----------------------------------------------------------
    void build_small(Surface& body) {
        const std::shared_ptr<LayoutGroup> box = group("gallery.authoring.small", "Hotkey, decorator, direction",
                                                       {288.0, 200.0});
        body.add_at(box, {688.0, 608.0, 288.0, 200.0});
        (*box).add_at(label("gallery.authoring.hotkey.label", "Hotkey", 10.0, 600, "ink"), {12.0, 32.0, 60.0, 20.0});
        hotkey_state_ = gui_forms::detail::make_library_shared<HotkeyState>();
        hotkey_ = make_control<DrawingSurface>(StableId("gallery.authoring.hotkey.field"));
        (*hotkey_).accessible_name = "Hotkey field";
        (*hotkey_).hit_test_visible = true;
        (*hotkey_).focusable = true;
        (*hotkey_).set_paint_callback(HotkeyPaint(hotkey_state_));
        (*box).add_at(hotkey_, {76.0, 30.0, 200.0, 24.0});
        decorator_bar_ = make_control<ValueBar>(StableId("gallery.authoring.decorator.bar"));
        (*decorator_bar_).set_range(0.0, 1.0);
        (*decorator_bar_).precision = 2;
        (*decorator_bar_).value = 0.6;
        (*decorator_bar_).label = std::string("Strength");
        (*box).add_at(decorator_bar_, {12.0, 62.0, 236.0, 22.0});
        decorator_state_ = gui_forms::detail::make_library_shared<DecoratorState>();
        decorator_ = make_control<DrawingSurface>(StableId("gallery.authoring.decorator.mark"));
        (*decorator_).accessible_name = "Strength decorator: none";
        (*decorator_).hit_test_visible = true;
        (*decorator_).set_paint_callback(DecoratorPaint(decorator_state_));
        (*box).add_at(decorator_, {254.0, 62.0, 22.0, 22.0});
        ball_state_ = gui_forms::detail::make_library_shared<BallState>();
        ball_ = make_control<DrawingSurface>(StableId("gallery.authoring.ball.surface"));
        (*ball_).accessible_name = "Direction ball";
        (*ball_).hit_test_visible = true;
        (*ball_).set_paint_callback(BallPaint(ball_state_));
        (*box).add_at(ball_, {12.0, 94.0, 96.0, 96.0});
        ball_value_ = wrapped_label("gallery.authoring.ball.value", "", 10.0, 400, "ink");
        (*box).add_at(ball_value_, {116.0, 116.0, 160.0, 44.0});
        show_ball();
    }

    void on_hotkey_preview(PreviewKeyDownEventArgs& arguments) {
        // Every key but Tab is the field's own while it has focus, so Tab
        // still leaves it.
        if (arguments.physical_key != PhysicalKey::tab) {
            arguments.is_input_key = true;
        }
    }

    void on_hotkey_key(KeyEventArgs& arguments) {
        if (modifier_key(arguments.physical_key)) {
            return;
        }
        arguments.handled = true;
        arguments.suppress_key_press = true;
        if (arguments.physical_key == PhysicalKey::escape && arguments.modifiers == Modifier::none) {
            (*hotkey_state_).text.clear();
            (*hotkey_).invalidate(Dirty::paint);
            report("Hotkey: cleared");
            return;
        }
        (*hotkey_state_).text = chord_text(arguments.modifiers, arguments.physical_key);
        (*hotkey_).accessible_name = "Hotkey field: " + (*hotkey_state_).text;
        (*hotkey_).invalidate(Dirty::paint);
        report("Hotkey: " + (*hotkey_state_).text);
    }

    void on_hotkey_focus(bool focused) {
        (*hotkey_state_).focused = focused;
        (*hotkey_).invalidate(Dirty::paint);
    }

    void show_decorator() {
        const std::size_t state = (*decorator_state_).state;
        (*decorator_bar_).label = state == 0U ? std::string("Strength")
                                              : "Strength (" + std::string(decorator_names[state]) + ")";
        (*decorator_).accessible_name = "Strength decorator: " + std::string(decorator_names[state]);
        (*decorator_).invalidate(Dirty::paint);
    }

    void on_decorator_down(const MouseEventArgs& arguments) {
        if (arguments.button != PointerButton::primary) {
            return;
        }
        DecoratorState& state = *decorator_state_;
        state.state = (state.state + 1U) % decorator_names.size();
        show_decorator();
        record_edit();
        report("Decorator: " + std::string(decorator_names[state.state]));
    }

    void show_ball() {
        const BallState& state = *ball_state_;
        (*ball_value_).text = "Direction: X " + fixed2(state.x) + ", Y " + fixed2(state.y) + ", Z " + fixed2(state.z);
    }

    // Turns the direction to the point of the front half of the sphere
    // under `location`; past the rim it lies on the rim.
    void turn_ball(Point location) {
        const Rect client = (*ball_).client_rectangle();
        const double radius = std::max(1.0, std::min(client.width, client.height) * 0.5 - 4.0);
        const double x = (location.x - client.width * 0.5) / radius;
        const double y = (client.height * 0.5 - location.y) / radius;
        const double length = std::sqrt(x * x + y * y);
        BallState& state = *ball_state_;
        if (length > 1.0) {
            state.x = x / length;
            state.y = y / length;
            state.z = 0.0;
        } else {
            state.x = x;
            state.y = y;
            state.z = std::sqrt(std::max(0.0, 1.0 - length * length));
        }
        show_ball();
        (*ball_).invalidate(Dirty::paint);
        report("Ball: X " + fixed2(state.x) + ", Y " + fixed2(state.y) + ", Z " + fixed2(state.z));
    }

    void on_ball_down(const MouseEventArgs& arguments) {
        if (arguments.button != PointerButton::primary) {
            return;
        }
        ball_dragging_ = true;
        turn_ball(arguments.location);
    }

    void on_ball_move(const MouseEventArgs& arguments) {
        if (ball_dragging_) {
            turn_ball(arguments.location);
        }
    }

    void on_ball_up(const MouseEventArgs& arguments) {
        static_cast<void>(arguments);
        ball_dragging_ = false;
    }

    // -- undo -----------------------------------------------------------------
    [[nodiscard]] PaneSnapshot capture_snapshot() const {
        PaneSnapshot snapshot{};
        for (std::size_t bar = 0; bar < bar_count; ++bar) {
            snapshot.bars[bar] = (*bars_[bar]).value.read();
        }
        for (std::size_t box = 0; box < sweep_boxes_.size(); ++box) {
            snapshot.checks[box] = (*sweep_boxes_[box]).checked.read();
        }
        snapshot.stops = (*ramp_state_).stops;
        snapshot.curve = (*curve_state_).points;
        snapshot.panel_order = (*panels_state_).order;
        snapshot.pinned = (*panels_state_).pinned;
        snapshot.decorator = (*decorator_state_).state;
        return snapshot;
    }

    // Writes `snapshot` back into every piece; the writes raise no edit.
    void apply_snapshot(const PaneSnapshot& snapshot) {
        applying_ = true;
        for (std::size_t bar = 0; bar < bar_count; ++bar) {
            (*bars_[bar]).value = snapshot.bars[bar];
        }
        for (std::size_t box = 0; box < sweep_boxes_.size(); ++box) {
            (*sweep_boxes_[box]).checked = snapshot.checks[box];
        }
        RampState& ramp = *ramp_state_;
        ramp.stops = snapshot.stops;
        ramp.selected = std::min(ramp.selected, ramp.stops.empty() ? 0U : ramp.stops.size() - 1U);
        ramp.removing = false;
        show_ramp_selection();
        (*ramp_).invalidate(Dirty::paint);
        CurveState& curve = *curve_state_;
        curve.points = snapshot.curve;
        curve.selected = -1;
        refresh_tangents(curve);
        name_curve();
        (*curve_).invalidate(Dirty::paint);
        (*panels_state_).order = snapshot.panel_order;
        (*panels_state_).pinned = snapshot.pinned;
        layout_panels();
        for (const std::shared_ptr<DrawingSurface>& header : panel_headers_) {
            (*header).invalidate(Dirty::paint);
        }
        (*decorator_state_).state = snapshot.decorator;
        show_decorator();
        applying_ = false;
    }

    // One finished edit: the picture before it joins the undo history
    // (64 steps kept) and the redo history ends. Nothing when nothing
    // changed.
    void record_edit() {
        if (applying_) {
            return;
        }
        PaneSnapshot current = capture_snapshot();
        if (same_snapshot(current, committed_)) {
            return;
        }
        undo_history_.push_back(std::move(committed_));
        if (undo_history_.size() > history_limit) {
            undo_history_.erase(undo_history_.begin());
        }
        redo_history_.clear();
        committed_ = std::move(current);
        show_history();
    }

    void undo() {
        if (undo_history_.empty() || gesture_running()) {
            return;
        }
        redo_history_.push_back(std::move(committed_));
        committed_ = std::move(undo_history_.back());
        undo_history_.pop_back();
        apply_snapshot(committed_);
        show_history();
        report("Undo: " + std::to_string(undo_history_.size()) + " steps left");
    }

    void redo() {
        if (redo_history_.empty() || gesture_running()) {
            return;
        }
        undo_history_.push_back(std::move(committed_));
        committed_ = std::move(redo_history_.back());
        redo_history_.pop_back();
        apply_snapshot(committed_);
        show_history();
        report("Redo: " + std::to_string(redo_history_.size()) + " steps left");
    }

    [[nodiscard]] bool gesture_running() const {
        return multi_mode_ == MultiMode::collecting || sweep_active_ || ramp_dragging_ || curve_dragging_ ||
               (*panels_state_).dragging >= 0;
    }

    void show_history() {
        (*undo_button_).enabled = !undo_history_.empty();
        (*redo_button_).enabled = !redo_history_.empty();
    }

    void report(std::string text) { (*status_).text = std::move(text); }

    std::shared_ptr<Surface> body_;
    std::shared_ptr<Label> status_;
    bool window_hooked_{};

    std::shared_ptr<Button> undo_button_;
    std::shared_ptr<Button> redo_button_;
    std::vector<PaneSnapshot> undo_history_{};
    std::vector<PaneSnapshot> redo_history_{};
    PaneSnapshot committed_{};
    bool applying_{};

    std::shared_ptr<LayoutGroup> bars_group_;
    std::array<std::shared_ptr<ValueBar>, bar_count> bars_{};
    std::shared_ptr<BarsOverlayState> bars_overlay_state_;
    std::shared_ptr<DrawingSurface> bars_overlay_;
    MultiMode multi_mode_{MultiMode::idle};
    std::size_t multi_origin_{};
    Point multi_press_{};
    std::array<double, bar_count> multi_start_{};
    double multi_rate_{};
    double multi_delta_{};

    std::shared_ptr<Button> pie_open_;
    std::shared_ptr<PieState> pie_state_;
    std::shared_ptr<DrawingSurface> pie_;
    bool pie_pressed_{};
    bool pie_left_centre_{};

    std::shared_ptr<CurveState> curve_state_;
    std::shared_ptr<DrawingSurface> curve_;
    std::shared_ptr<Button> curve_reset_;
    bool curve_dragging_{};
    bool curve_changed_{};

    std::shared_ptr<RampState> ramp_state_;
    std::shared_ptr<DrawingSurface> ramp_;
    std::shared_ptr<ColorValueEditor> ramp_editor_;
    std::shared_ptr<Label> ramp_selected_;
    bool ramp_dragging_{};
    bool ramp_changed_{};
    bool ramp_syncing_{};

    std::shared_ptr<LayoutGroup> panels_group_;
    std::shared_ptr<PanelsState> panels_state_;
    std::array<std::shared_ptr<DrawingSurface>, panel_count> panel_headers_{};
    std::array<std::shared_ptr<Label>, panel_count> panel_bodies_{};
    std::shared_ptr<DrawingSurface> panels_overlay_;
    std::array<double, panel_count> panel_top_{};
    std::array<double, panel_count> panel_bottom_{};
    std::int32_t panel_drop_{-1};

    std::shared_ptr<LayoutGroup> sweep_group_;
    std::array<std::shared_ptr<CheckBox>, sweep_names.size()> sweep_boxes_{};
    std::int32_t sweep_pressed_{-1};
    std::int32_t sweep_last_{-1};
    bool sweep_target_{};
    bool sweep_active_{};
    std::size_t sweep_count_{};

    std::shared_ptr<Button> menu_open_;
    std::shared_ptr<SearchField> menu_search_;
    std::shared_ptr<ListBox> menu_list_;
    std::shared_ptr<PopupPanel> menu_popup_;
    std::shared_ptr<Label> menu_last_;
    std::vector<std::size_t> menu_shown_{};

    std::shared_ptr<Button> eyedropper_pick_;
    std::shared_ptr<EyedropperState> eyedropper_state_;
    std::shared_ptr<DrawingSurface> eyedropper_swatch_;
    std::shared_ptr<Label> eyedropper_hex_;
    std::shared_ptr<DrawingSurface> eyedropper_field_;

    std::shared_ptr<HotkeyState> hotkey_state_;
    std::shared_ptr<DrawingSurface> hotkey_;
    std::shared_ptr<ValueBar> decorator_bar_;
    std::shared_ptr<DecoratorState> decorator_state_;
    std::shared_ptr<DrawingSurface> decorator_;
    std::shared_ptr<BallState> ball_state_;
    std::shared_ptr<DrawingSurface> ball_;
    std::shared_ptr<Label> ball_value_;
    bool ball_dragging_{};
};

} // namespace

void add_authoring_pieces(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    const std::shared_ptr<AuthoringPiecesPage> owner = gui_forms::detail::make_library_shared<AuthoringPiecesPage>(page);
    (*owner).build(context);
    (*context).components.add(owner);
    (*owner).connect();
}

} // namespace gui_forms::gallery::pages
