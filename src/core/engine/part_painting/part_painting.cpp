#include "../../collections/array.hpp"
#include "../../allocation/process_scope/process_lock.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/surface_material/paint_group_effect/paint_group_effect.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "gui_forms/engine/recording/recording_services.hpp"
#include "gui_forms/engine/light_planes/light_planes.hpp"

#include "built_in_recipe.hpp"
#include "../theme_recipes/theme_recipes.hpp"
#include "record_painting.hpp"
#include "../../control/control/control_tree_access.hpp"
#include "../../types/painter/text_turn.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/resources/stock_icons/stock_icons.hpp"
#include "../../resources/stock_icons/stock_icon_cache.hpp"
#include "stxlib/math.hpp"
#include <stxlib/inline_vector.hpp>
#include <stxlib/threads.hpp>
#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/layout/types/layout_types.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "../../surface_root/access/surface_engine_access.hpp"
#include "gui_forms/surface_material/painting/surface_material_painting.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/types/painter/painter.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>
#include <type_traits>

namespace gui_forms {
namespace {

// Bounds whose arithmetic is meaningful: finite and not empty.
bool paintable(Rect bounds) noexcept {
    const bool result = bounds.finite() && !bounds.empty();
    return result;
}

// Roles painted as a surface of the recipe's material: the ones an accent
// tints.
bool surface_role(PartRole role) noexcept {
    switch (role) {
    case PartRole::face:
    case PartRole::well:
    case PartRole::track:
    case PartRole::fill:
    case PartRole::thumb:
    case PartRole::actuator:
    case PartRole::chip:
    case PartRole::cap:
    case PartRole::activity:
    case PartRole::selection:
    case PartRole::plot:
    case PartRole::legend:
    case PartRole::color_scale:
    case PartRole::node:
    case PartRole::header:
    case PartRole::port:
    case PartRole::lamp:
    case PartRole::marquee:
        return true;
    case PartRole::region:
    case PartRole::shadow:
    case PartRole::edge:
    case PartRole::keyline:
    case PartRole::perimeter:
    case PartRole::sheen:
    case PartRole::seam:
    case PartRole::divider:
    case PartRole::caption:
    case PartRole::indicator:
    case PartRole::glyph:
    case PartRole::icon:
    case PartRole::label:
    case PartRole::content:
    case PartRole::caret:
    case PartRole::disclosure:
    case PartRole::grip:
    case PartRole::focus:
    case PartRole::preselect:
    case PartRole::validation:
    case PartRole::drop:
    case PartRole::image:
    case PartRole::graticule:
    case PartRole::trace:
    case PartRole::axis:
    case PartRole::tick:
    case PartRole::tick_label:
    case PartRole::grid_major:
    case PartRole::grid_minor:
    case PartRole::legend_entry:
    case PartRole::marker:
    case PartRole::crosshair:
    case PartRole::annotation:
    case PartRole::series:
    case PartRole::arc:
    case PartRole::needle:
    case PartRole::beak:
    case PartRole::scrim:
    case PartRole::link:
    case PartRole::count:
        return false;
    }
    // A role outside the enumeration is not a surface.
    return false;
}

// The corner radius a surface part is drawn with: its own, when set (never
// negative), else its recipe's material's.
double part_corner_radius(const PartPaint& part, const ControlVisualRecipe& recipe) noexcept {
    if (part.corner_radius.present()) {
        const double result = std::max(0.0, *part.corner_radius.value());
        return result;
    }
    return recipe.material.corner_radius;
}

// The overlay shadow's layers around `part.bounds`, in theme order, before
// the casting surface is painted over them.
void paint_overlay_shadow(Painter& painter, const PartPaint& part, const ControlVisualRecipe& recipe,
                          const std::span<const MaterialShadow> layers) {
    const double radius = part_corner_radius(part, recipe);
    for (const MaterialShadow& shadow : layers) {
        painter.draw_box_shadow(part.bounds, radius, shadow.offset, shadow.blur_radius, shadow.spread,
                                shadow.color);
    }
}

bool any_state(AnatomyStateSet states, AnatomyState first, AnatomyState second) noexcept {
    const bool result = states.contains(first) || states.contains(second);
    return result;
}

// The surface of a part whose role is a plate, well or mark ground.
void paint_surface(Painter& painter, const PartPaint& part, const ControlVisualRecipe& recipe) {
    const bool frameless = part.frame == PartFrame::none;
    if (!part.corner_radius.present() && !frameless) {
        paint_surface_material(painter, part.bounds, recipe.material);
        return;
    }
    // A copy for this paint: the part's corner radius, and a frameless
    // part's ground without the material's borders (PartPaint::frame).
    SurfaceMaterial shaped = recipe.material;
    if (part.corner_radius.present()) {
        shaped.corner_radius = std::max(0.0, *part.corner_radius.value());
    }
    if (frameless) {
        shaped.border.reset();
        shaped.border_edges = MaterialBorderEdges{};
    }
    paint_surface_material(painter, part.bounds, shaped);
}

// A divider or seam: one line across the long axis of `bounds`, centred.
void paint_rule(Painter& painter, Rect bounds, const ControlVisualRecipe& recipe) {
    const Color color = recipe.material.border.present() ? (*recipe.material.border.value()).color : recipe.muted_text;
    if (bounds.width >= bounds.height) {
        const double y = bounds.y + bounds.height * 0.5;
        painter.draw_line({bounds.x, y}, {bounds.x + bounds.width, y}, color, 1.0);
    } else {
        const double x = bounds.x + bounds.width * 0.5;
        painter.draw_line({x, bounds.y}, {x, bounds.y + bounds.height}, color, 1.0);
    }
}

// The preselect (default) ring, inside the part's bounds, following a
// surface whose corners have `radius`.
void paint_preselect(Painter& painter, Rect bounds, const ControlVisualRecipe& recipe, double radius) {
    const double width = recipe.default_width;
    if (width <= 0.0 || bounds.width <= width * 2.0 || bounds.height <= width * 2.0) {
        return;
    }
    const double inset = width * 0.5;
    const Rect ring{bounds.x + inset, bounds.y + inset,
                    bounds.width - inset * 2.0, bounds.height - inset * 2.0};
    painter.stroke_rounded_rect(ring, std::max(0.0, radius - inset), recipe.default_ring, width);
}

// One side of a dotted ring: `count` square dots `width` across, the first
// with its top-left corner at `start`, each next one two widths further
// along `step` (a unit axis).
void paint_dot_run(Painter& painter, Point start, Point step, std::size_t count, double width, Color colour) {
    const double pitch = width * 2.0;
    for (std::size_t index = 0; index < count; ++index) {
        const double along = pitch * static_cast<double>(index);
        const Rect dot{start.x + step.x * along, start.y + step.y * along, width, width};
        painter.fill_rect(dot, colour);
    }
}

// The narrowest dotted ring drawn as dots, in units: half a unit is one
// device pixel at twice the scale. A theme may author a far thinner outline
// (only an upper bound is checked); its dots would number the ring's side
// over twice the width, so it is stroked solid instead (A-gf-core-14-F1).
constexpr double least_dotted_width = 0.5;
// The most dots one side of a dotted ring holds; a longer side (a very
// large focused part) is stroked solid instead, so a paint stays bounded.
constexpr double maximum_dots_per_side = 4096.0;
// The most grip dots across or down one grip_dots mark.
constexpr double maximum_grip_dots_per_side = 256.0;

// A dotted ring whose stroke is centred on `ring`'s edges: square dots one
// width across, one every two widths, clockwise from the top-left corner,
// which always holds a dot. Each side holds the dots that start before the
// next corner, so the corners join without doubling a dot. Returns false,
// drawing nothing, when the width is below least_dotted_width or a side
// would hold more than maximum_dots_per_side dots (or a count is not a
// number): the caller then strokes the ring solid.
bool paint_dotted_ring(Painter& painter, Rect ring, double width, Color colour) {
    const double half = width * 0.5;
    // The span the dots' top-left corners run along on each axis: from the
    // stroke's outer corner to its far side less one width.
    const double across = ring.width;
    const double down = ring.height;
    if (across <= 0.0 || down <= 0.0) {
        return true;
    }
    if (!(width >= least_dotted_width)) {
        return false;
    }
    const double pitch = width * 2.0;
    // Counted as doubles and compared before the conversion, so a count
    // past the bound (or not finite) is never converted.
    const double across_dots = std::ceil(across / pitch);
    const double down_dots = std::ceil(down / pitch);
    if (!(across_dots <= maximum_dots_per_side) || !(down_dots <= maximum_dots_per_side)) {
        return false;
    }
    const std::size_t across_count = gui_forms::detail::saturating_cast<std::size_t>(across_dots);
    const std::size_t down_count = gui_forms::detail::saturating_cast<std::size_t>(down_dots);
    const double left = ring.x - half;
    const double top = ring.y - half;
    const double right = left + across;
    const double bottom = top + down;
    paint_dot_run(painter, Point{left, top}, Point{1.0, 0.0}, across_count, width, colour);
    paint_dot_run(painter, Point{right, top}, Point{0.0, 1.0}, down_count, width, colour);
    paint_dot_run(painter, Point{right, bottom}, Point{-1.0, 0.0}, across_count, width, colour);
    paint_dot_run(painter, Point{left, bottom}, Point{0.0, -1.0}, down_count, width, colour);
    return true;
}

// The focus ring: the recipe's authored outline outside the bounds, or the
// house ring inset inside them; dotted when the recipe says so. It follows a
// surface whose corners have `corner_radius`.
void paint_focus_ring(Painter& painter, Rect bounds, const ControlVisualRecipe& recipe, double corner_radius) {
    if (recipe.focus_width <= 0.0 || bounds.width <= 8.0 || bounds.height <= 8.0) {
        return;
    }
    Rect ring{};
    double radius = 0.0;
    if (recipe.authored_focus_outline) {
        const double outset = recipe.focus_offset + recipe.focus_width * 0.5;
        ring = Rect{bounds.x - outset, bounds.y - outset, bounds.width + outset * 2.0, bounds.height + outset * 2.0};
        radius = std::max(0.0, corner_radius + outset);
    } else {
        const double inset = std::max(3.0, recipe.default_width + 1.0);
        ring = Rect{bounds.x + inset, bounds.y + inset, bounds.width - inset * 2.0, bounds.height - inset * 2.0};
        radius = std::max(0.0, corner_radius - inset);
    }
    if (ring.empty()) {
        return;
    }
    if (recipe.dotted_focus && paint_dotted_ring(painter, ring, recipe.focus_width, recipe.focus_ring)) {
        return;
    }
    painter.stroke_rounded_rect(ring, radius, recipe.focus_ring, recipe.focus_width);
}

// The mark has a centre and two axes. Projecting from these axes keeps
// opposing glyphs congruent, including at odd or fractional button sizes.
// The host's rasterizer decides pixel coverage only after placement.
struct DirectionFrame final {
    Point centre{};
    Point forward{};
    Point across{};
    double width{};
    double depth{};

    [[nodiscard]] Point point(double x, double y) const noexcept {
        const Point placed{centre.x + across.x * x + forward.x * y,
                           centre.y + across.y * x + forward.y * y};
        return placed;
    }
};

DirectionFrame direction_frame(Rect bounds, PartMark direction) noexcept {
    const Point centre{bounds.x + bounds.width * 0.5, bounds.y + bounds.height * 0.5};
    switch (direction) {
    case PartMark::arrow_up:
        return {centre, Point{0.0, -1.0}, Point{1.0, 0.0}, bounds.width, bounds.height};
    case PartMark::arrow_down:
    case PartMark::chevron_down:
        return {centre, Point{0.0, 1.0}, Point{1.0, 0.0}, bounds.width, bounds.height};
    case PartMark::arrow_left:
    case PartMark::chevron_left:
        return {centre, Point{-1.0, 0.0}, Point{0.0, 1.0}, bounds.height, bounds.width};
    case PartMark::arrow_right:
    case PartMark::chevron_right:
        return {centre, Point{1.0, 0.0}, Point{0.0, 1.0}, bounds.height, bounds.width};
    default: return {}; // Not a direction mark: no frame, so nothing is drawn.
    }
}

// A seven by four disclosure slot should contain a seven by four mark.
// Fitting its two axes separately also keeps it centred in a square slot.
void fill_arrow(Painter& painter, Rect bounds, PartMark direction, Color color) {
    const DirectionFrame shape = direction_frame(bounds, direction);
    const double width = std::min(shape.width, shape.depth * 1.75);
    if (!(width >= 2.0)) {
        return;
    }
    const double half = width * 0.5;
    const double depth = width / 3.5;
    const std::array<Point, 3> triangle{shape.point(-half, -depth), shape.point(half, -depth),
                                        shape.point(0.0, depth)};
    painter.fill_polygon(triangle, color, PolygonFillRule::nonzero);
}

// Both arms meet in one filled outline. They scale with the slot, so a
// small tree expander and a large navigation key keep the same weight.
void fill_chevron(Painter& painter, Rect bounds, PartMark direction, Color color) {
    const DirectionFrame shape = direction_frame(bounds, direction);
    const double side = std::min(shape.width, shape.depth);
    if (!(side >= 2.0)) {
        return;
    }
    const double half = side * 0.3333333333333333;
    const double t = half * 0.25;
    const double tip = (half + t) * 0.5;
    const std::array<Point, 6> contour{
        shape.point(-half, -tip + t), shape.point(0.0, tip),
        shape.point(half, -tip + t), shape.point(half - t, -tip),
        shape.point(0.0, tip - 2.0 * t), shape.point(-half + t, -tip)};
    painter.fill_polygon(contour, color, PolygonFillRule::nonzero);
}

// The largest square that fits `box`, centred, on whole units.
Rect square_in(Rect box) noexcept {
    const double side = std::floor(std::min(box.width, box.height));
    const Rect square{std::floor(box.x + (box.width - side) * 0.5),
                      std::floor(box.y + (box.height - side) * 0.5), side, side};
    return square;
}

// A ribbon group's dialog launcher: the top-left corner of a small window
// and an arrow leaving it towards the bottom right, in one-unit strokes.
void paint_dialog_launcher(Painter& painter, Rect box, Color ink) {
    const Rect square = square_in(box);
    const double side = square.width;
    if (side < 4.0) {
        return;
    }
    const double corner = side * 0.6;
    const Point origin{square.x + 0.5, square.y + 0.5};
    painter.draw_line(origin, {origin.x + corner, origin.y}, ink, 1.0);
    painter.draw_line(origin, {origin.x, origin.y + corner}, ink, 1.0);
    const Point tip{square.x + side - 0.5, square.y + side - 0.5};
    const double head = side * 0.4;
    painter.draw_line({origin.x + side * 0.3, origin.y + side * 0.3}, tip, ink, 1.0);
    painter.draw_line({tip.x - head, tip.y}, tip, ink, 1.0);
    painter.draw_line({tip.x, tip.y - head}, tip, ink, 1.0);
}

// A gallery's "more" button: a bar across the top third and a solid arrow
// pointing down beneath it.
void paint_more(Painter& painter, Rect box, Color ink) {
    const Rect square = square_in(box);
    const double side = square.width;
    if (side < 4.0) {
        return;
    }
    const double bar = std::max(1.0, std::floor(side / 8.0));
    const double bar_top = std::floor(side * 0.2);
    painter.fill_rect({square.x, square.y + bar_top, side, bar}, ink);
    const double top = bar_top + bar + 1.0;
    fill_arrow(painter, {square.x, square.y + top, side, side - top}, PartMark::arrow_down, ink);
}

// Overflow: a double chevron pointing to where the hidden items went, the
// two chevrons a third of the square apart.
void paint_overflow(Painter& painter, Rect box, Color ink) {
    const Rect square = square_in(box);
    const double side = square.width;
    if (side < 4.0) {
        return;
    }
    const double half = side * 0.25;
    const double middle = square.y + side * 0.5;
    const double gap = side / 3.0;
    const double first_tip = square.x + side * 0.5 - gap * 0.5 + half * 0.5;
    for (std::int32_t chevron = 0; chevron < 2; ++chevron) {
        const double tip = first_tip + gap * static_cast<double>(chevron);
        painter.draw_line({tip - half, middle - half}, {tip, middle}, ink, 1.5);
        painter.draw_line({tip, middle}, {tip - half, middle + half}, ink, 1.5);
    }
}

// A Quick Access Toolbar's customize button: a short bar over an open
// chevron pointing down. It differs from "more" by the open chevron and the
// shorter bar.
void paint_customize(Painter& painter, Rect box, Color ink) {
    const Rect square = square_in(box);
    const double side = square.width;
    if (side < 4.0) {
        return;
    }
    const double bar = std::max(1.0, std::floor(side / 8.0));
    const double inset = std::floor(side * 0.2);
    painter.fill_rect({square.x + inset, square.y + std::floor(side * 0.25), side - inset * 2.0, bar}, ink);
    const double half = side * 0.25;
    const Point middle{square.x + side * 0.5, square.y + side * 0.75};
    painter.draw_line({middle.x - half, middle.y - half * 0.75}, middle, ink, 1.5);
    painter.draw_line(middle, {middle.x + half, middle.y - half * 0.75}, ink, 1.5);
}

// One point of the pin mark, given in the upright pin's frame as fractions
// of `square` (`across` from the left, `down` from the top). Upright, the
// pin stands needle down; lying, the same pin is turned a quarter so that
// the needle points left. Points land on half units so one-unit strokes
// stay crisp.
Point pin_point(Rect square, bool upright, double across, double down) noexcept {
    const double side = square.width;
    double x = square.x + across * side;
    double y = square.y + down * side;
    if (!upright) {
        x = square.x + (1.0 - down) * side;
        y = square.y + across * side;
    }
    const Point point{std::floor(x) + 0.5, std::floor(y) + 0.5};
    return point;
}

// A pushpin: a barrel (three sides of a small block), a collar across its
// open end and a needle beyond the collar. Pinned stands it upright, needle
// down, as a docked panel's caption shows it; unpinned lays it on its side
// with the needle pointing left (owner decision DK-35, J1).
void paint_pin(Painter& painter, Rect box, bool pinned, Color ink) {
    const Rect square = square_in(box);
    if (square.width < 6.0) {
        return;
    }
    const Point barrel_top_left = pin_point(square, pinned, 0.3, 0.05);
    const Point barrel_top_right = pin_point(square, pinned, 0.7, 0.05);
    const Point barrel_bottom_left = pin_point(square, pinned, 0.3, 0.5);
    const Point barrel_bottom_right = pin_point(square, pinned, 0.7, 0.5);
    painter.draw_line(barrel_top_left, barrel_top_right, ink, 1.0);
    painter.draw_line(barrel_top_left, barrel_bottom_left, ink, 1.0);
    painter.draw_line(barrel_top_right, barrel_bottom_right, ink, 1.0);
    const Point collar_start = pin_point(square, pinned, 0.1, 0.5);
    const Point collar_end = pin_point(square, pinned, 0.9, 0.5);
    painter.draw_line(collar_start, collar_end, ink, 1.0);
    const Point needle_start = pin_point(square, pinned, 0.5, 0.5);
    const Point needle_end = pin_point(square, pinned, 0.5, 0.95);
    painter.draw_line(needle_start, needle_end, ink, 1.0);
}

// The part of a dock shape's interior a drop region fills: a half of the
// interior for a side, or the middle half of it each way for tab_into.
Rect dock_shape_fill(Rect interior, DockShapeRegion region) noexcept {
    const double half_width = std::floor(interior.width * 0.5);
    const double half_height = std::floor(interior.height * 0.5);
    Rect filled = interior;
    switch (region) {
    case DockShapeRegion::top:
        filled.height = half_height;
        return filled;
    case DockShapeRegion::bottom:
        filled.y = interior.y + interior.height - half_height;
        filled.height = half_height;
        return filled;
    case DockShapeRegion::left:
        filled.width = half_width;
        return filled;
    case DockShapeRegion::right:
        filled.x = interior.x + interior.width - half_width;
        filled.width = half_width;
        return filled;
    case DockShapeRegion::tab_into:
        filled.x = interior.x + std::floor(interior.width * 0.25);
        filled.y = interior.y + std::floor(interior.height * 0.25);
        filled.width = half_width;
        filled.height = half_height;
        return filled;
    }
    // A region outside the enumeration fills the whole interior.
    return interior;
}

// A docking target's shape (owner decision DK-35, J2): a small window, its
// caption a two-unit bar along the top and its other three edges one-unit
// strokes, with the region a drop there gives the panel filled inside it,
// one unit clear of the edges (dock_shape_fill).
void paint_dock_shape(Painter& painter, Rect box, DockShapeRegion region, Color ink) {
    const Rect square = square_in(box);
    const double side = square.width;
    if (side < 8.0) {
        return;
    }
    painter.fill_rect({square.x, square.y, side, 2.0}, ink);
    const double left = square.x + 0.5;
    const double right = square.x + side - 0.5;
    const double bottom = square.y + side - 0.5;
    painter.draw_line({left, square.y + 2.0}, {left, bottom}, ink, 1.0);
    painter.draw_line({right, square.y + 2.0}, {right, bottom}, ink, 1.0);
    painter.draw_line({left, bottom}, {right, bottom}, ink, 1.0);
    const Rect interior{square.x + 2.0, square.y + 3.0, side - 4.0, side - 5.0};
    const Rect filled = dock_shape_fill(interior, region);
    painter.fill_rect(filled, ink);
}

// The window-state marks share one span: six tenths of the square, centred
// (close's span), so a caption's three buttons draw marks of one size.
Rect window_mark_span(Rect box) noexcept {
    const Rect square = square_in(box);
    const double span = std::floor(square.width * 0.6);
    const double x = std::floor(square.x + (square.width - span) * 0.5);
    const double y = std::floor(square.y + (square.height - span) * 0.5);
    const Rect spanned{x, y, span, span};
    return spanned;
}

// A one-unit outline of `frame` with a two-unit top edge (a window's
// caption), its strokes on whole units.
void paint_window_outline(Painter& painter, Rect frame, Color ink) {
    painter.fill_rect({frame.x, frame.y, frame.width, 2.0}, ink);
    const double left = frame.x + 0.5;
    const double right = frame.x + frame.width - 0.5;
    const double bottom = frame.y + frame.height - 0.5;
    painter.draw_line({left, frame.y + 2.0}, {left, bottom}, ink, 1.0);
    painter.draw_line({right, frame.y + 2.0}, {right, bottom}, ink, 1.0);
    painter.draw_line({left, bottom}, {right, bottom}, ink, 1.0);
}

// Minimize: a one-unit rule across the span, two thirds of the way down.
void paint_minimize(Painter& painter, Rect box, Color ink) {
    const Rect span = window_mark_span(box);
    if (span.width < 4.0) {
        return;
    }
    const double y = std::floor(span.y + span.height * (2.0 / 3.0)) + 0.5;
    painter.draw_line({span.x, y}, {span.x + span.width, y}, ink, 1.0);
}

// Maximize: the span as one window outline.
void paint_maximize(Painter& painter, Rect box, Color ink) {
    const Rect span = window_mark_span(box);
    if (span.width < 5.0) {
        return;
    }
    paint_window_outline(painter, span, ink);
}

// Restore: two window outlines a quarter of the span apart, the front one
// at the lower left; of the back one (a one-unit top) only its top and right
// edges and the stubs of its left and bottom edges beyond the front one
// show.
void paint_restore(Painter& painter, Rect box, Color ink) {
    const Rect span = window_mark_span(box);
    if (span.width < 7.0) {
        return;
    }
    const double offset = std::max(2.0, std::floor(span.width * 0.25));
    const double side = span.width - offset;
    const Rect front{span.x, span.y + offset, side, side};
    const Rect back{span.x + offset, span.y, side, side};
    painter.fill_rect({back.x, back.y, back.width, 1.0}, ink);
    const double back_right = back.x + back.width - 0.5;
    const double back_bottom = back.y + back.height - 0.5;
    painter.draw_line({back_right, back.y + 1.0}, {back_right, back_bottom}, ink, 1.0);
    painter.draw_line({front.x + front.width, back_bottom}, {back_right, back_bottom}, ink, 1.0);
    const double back_left = back.x + 0.5;
    painter.draw_line({back_left, back.y + 1.0}, {back_left, front.y}, ink, 1.0);
    paint_window_outline(painter, front, ink);
}

// A filled disc of `radius` about `centre`.
void fill_disc(Painter& painter, Point centre, double radius, Color ink) {
    if (!(radius > 0.0)) {
        return;
    }
    painter.fill_rounded_rect({centre.x - radius, centre.y - radius, radius * 2.0, radius * 2.0}, radius, ink);
}

// The capsule's marks (see PartMark::ellipsis). Each is laid out on the
// largest square in the box: `centre` is the square's centre and `side` its
// side, and every coordinate is a fraction of `side` from the centre. The
// strokes keep the widths PlaySuite's own painter drew them with, so the
// marks match the shell's glyphs at the capsule's sizes (22 and 34 units).
struct MarkFrame final {
    Point centre;
    double side;
    [[nodiscard]] Point at(double across, double down) const noexcept {
        return {centre.x + side * across, centre.y + side * down};
    }
};

MarkFrame mark_frame(Rect box) noexcept {
    return {{box.x + box.width * 0.5, box.y + box.height * 0.5}, std::min(box.width, box.height)};
}

// Three dots in a row, a seventh of the side across, spaced by 0.22.
void paint_ellipsis(Painter& painter, Rect box, Color ink) {
    const MarkFrame frame = mark_frame(box);
    for (std::int32_t dot = -1; dot <= 1; ++dot) {
        fill_disc(painter, frame.at(0.22 * static_cast<double>(dot), 0.0), frame.side * 0.07, ink);
    }
}

// Two note heads, their stems and the beam joining the stems' tops.
void paint_music(Painter& painter, Rect box, Color ink) {
    const MarkFrame frame = mark_frame(box);
    fill_disc(painter, frame.at(-0.14, 0.2), frame.side * 0.12, ink);
    fill_disc(painter, frame.at(0.2, 0.12), frame.side * 0.12, ink);
    painter.draw_line(frame.at(-0.03, 0.2), frame.at(-0.03, -0.3), ink, 1.8);
    painter.draw_line(frame.at(0.31, 0.12), frame.at(0.31, -0.36), ink, 1.8);
    painter.draw_line(frame.at(-0.03, -0.3), frame.at(0.31, -0.36), ink, 3.0);
}

// A speaker: the magnet's box and the cone opening to the right, and, unless
// it is muted, two waves in front of the cone.
void paint_speaker(Painter& painter, Rect box, Color ink, bool waves) {
    const MarkFrame frame = mark_frame(box);
    const double side = frame.side;
    painter.fill_rect({frame.centre.x - side * 0.32, frame.centre.y - side * 0.1, side * 0.14, side * 0.2}, ink);
    const stx::Array<Point, 4> cone{frame.at(-0.2, -0.1), frame.at(0.02, -0.3), frame.at(0.02, 0.3),
                                    frame.at(-0.2, 0.1)};
    painter.fill_polygon(cone, ink, PolygonFillRule::nonzero);
    if (!waves) {
        return;
    }
    painter.draw_line(frame.at(0.14, -0.12), frame.at(0.2, 0.0), ink, 1.6);
    painter.draw_line(frame.at(0.2, 0.0), frame.at(0.14, 0.12), ink, 1.6);
    painter.draw_line(frame.at(0.24, -0.24), frame.at(0.34, 0.0), ink, 1.6);
    painter.draw_line(frame.at(0.34, 0.0), frame.at(0.24, 0.24), ink, 1.6);
}

// A ball with three speed lines trailing behind it, the middle one shorter.
void paint_motion(Painter& painter, Rect box, Color ink) {
    const MarkFrame frame = mark_frame(box);
    fill_disc(painter, frame.at(0.18, 0.0), frame.side * 0.17, ink);
    painter.draw_line(frame.at(-0.36, -0.16), frame.at(-0.04, -0.16), ink, 1.8);
    painter.draw_line(frame.at(-0.26, 0.0), frame.at(-0.02, 0.0), ink, 1.8);
    painter.draw_line(frame.at(-0.36, 0.16), frame.at(-0.04, 0.16), ink, 1.8);
}

// A cog: eight teeth, one every 45 degrees from the right, around a ring.
void paint_gear(Painter& painter, Rect box, Color ink) {
    const MarkFrame frame = mark_frame(box);
    constexpr double diagonal = 0.70710678118654752;
    constexpr stx::Array<Point, 8> directions{{{1.0, 0.0}, {diagonal, diagonal}, {0.0, 1.0}, {-diagonal, diagonal},
                                               {-1.0, 0.0}, {-diagonal, -diagonal}, {0.0, -1.0},
                                               {diagonal, -diagonal}}};
    for (const Point direction : directions.view()) {
        const Point root = frame.at(direction.x * 0.2, direction.y * 0.2);
        const Point tip = frame.at(direction.x * 0.36, direction.y * 0.36);
        painter.draw_line(root, tip, ink, frame.side * 0.13);
    }
    const double side = frame.side;
    painter.stroke_rounded_rect({frame.centre.x - side * 0.2, frame.centre.y - side * 0.2, side * 0.4, side * 0.4},
                                side * 0.2, ink, side * 0.11);
}

// The capsule's back arrow: two arms of 2.4 units meeting at a point 0.16
// of the side left of centre, their ends 0.12 right of centre and 0.28
// above and below it.
void paint_back(Painter& painter, Rect box, Color ink) {
    const MarkFrame frame = mark_frame(box);
    const Point point = frame.at(-0.16, 0.0);
    painter.draw_line(frame.at(0.12, -0.28), point, ink, 2.4);
    painter.draw_line(point, frame.at(0.12, 0.28), ink, 2.4);
}

// A five-pointed star, point up: ten corners alternating between the outer
// radius (half the side) and the inner (0.19 of the side), every 36 degrees
// from twelve o'clock, moved down so its height is centred.
void paint_star(Painter& painter, Rect box, Color ink, bool hollow) {
    const MarkFrame frame = mark_frame(box);
    // Alternating outer and inner points as fractions of the side.
    constexpr stx::Array<Point, 10> unit{{{0.0, -0.5},
                                          {0.11167919793557, -0.15371322893124},
                                          {0.47552825814758, -0.15450849718747},
                                          {0.18070073809608, 0.05871322893124},
                                          {0.29389262614624, 0.40450849718747},
                                          {0.0, 0.19},
                                          {-0.29389262614624, 0.40450849718747},
                                          {-0.18070073809608, 0.05871322893124},
                                          {-0.47552825814758, -0.15450849718747},
                                          {-0.11167919793557, -0.15371322893124}}};
    constexpr double drop = (0.5 - 0.40450849718747) * 0.5;
    const double stroke = std::min(1.5, frame.side * 0.075);
    const double side = hollow ? frame.side - stroke : frame.side;
    const MarkFrame shape{frame.centre, side};
    stx::Array<Point, 11> corners{};
    stx::Array<Point, 11>::iterator next = corners.begin();
    for (const Point direction : unit.view()) {
        *next = shape.at(direction.x, direction.y + drop);
        ++next;
    }
    if (hollow) {
        *next = corners.at<0U>();
        const StrokeStyle style{.color = ink, .width = stroke, .join = StrokeJoin::round, .cap = StrokeCap::round};
        painter.stroke_polyline(corners, style);
        return;
    }
    const std::span<const Point> points(corners.data(), unit.size());
    painter.fill_polygon(points, ink, PolygonFillRule::nonzero);
}

// The slash of an `_off` mark, from the lower left to the upper right.
void paint_slash(Painter& painter, Rect box, Color ink) {
    const MarkFrame frame = mark_frame(box);
    painter.draw_line(frame.at(-0.34, 0.34), frame.at(0.34, -0.34), ink, 2.4);
}

void paint_mark(Painter& painter, const PartPaint& part, const ControlVisualRecipe& recipe) {
    const Rect box = part.bounds;
    const Color ink = recipe.glyph;
    switch (part.mark) {
    case PartMark::none:
    case PartMark::count:
        // Nothing to draw: no mark, or the count sentinel.
        return;
    case PartMark::check: {
        // Two strokes through fixed fractions of the mark's box: the house
        // check is 12 by 9 units with strokes (1, 5), (4, 8), (11, 1).
        const Point start{box.x + box.width * (1.0 / 12.0), box.y + box.height * (5.0 / 9.0)};
        const Point corner{box.x + box.width * (4.0 / 12.0), box.y + box.height * (8.0 / 9.0)};
        const Point end{box.x + box.width * (11.0 / 12.0), box.y + box.height * (1.0 / 9.0)};
        painter.draw_line(start, corner, ink, 2.0);
        painter.draw_line(corner, end, ink, 2.0);
        return;
    }
    case PartMark::indeterminate:
        painter.fill_rect(box, ink);
        return;
    case PartMark::radio_dot: {
        const double diameter = std::min(box.width, box.height);
        if (part.hollow_mark) {
            const double stroke = std::min(1.5, diameter * 0.085);
            const double inset = stroke * 0.5;
            const Rect ring{box.x + inset, box.y + inset, box.width - stroke, box.height - stroke};
            painter.stroke_rounded_rect(ring, (diameter - stroke) * 0.5, ink, stroke);
        } else {
            painter.fill_rounded_rect(box, diameter * 0.5, ink);
        }
        return;
    }
    case PartMark::toggle_knob:
        painter.fill_rounded_rect(box, std::min(box.width, box.height) * 0.5, recipe.text);
        return;
    case PartMark::arrow_up:
    case PartMark::arrow_down:
    case PartMark::arrow_left:
    case PartMark::arrow_right:
        fill_arrow(painter, box, part.mark, ink);
        return;
    case PartMark::chevron_down:
    case PartMark::chevron_right:
    case PartMark::chevron_left:
        fill_chevron(painter, box, part.mark, ink);
        return;
    case PartMark::close: {
        const double side = std::min(box.width, box.height) * 0.6;
        const Point centre{box.x + box.width * 0.5, box.y + box.height * 0.5};
        const double half = side * 0.5;
        painter.draw_line({centre.x - half, centre.y - half}, {centre.x + half, centre.y + half}, ink, 1.5);
        painter.draw_line({centre.x - half, centre.y + half}, {centre.x + half, centre.y - half}, ink, 1.5);
        return;
    }
    case PartMark::grip_dots: {
        // Two-unit dots on a four-unit pitch, filling the box, at most
        // maximum_grip_dots_per_side across and down (a grip laid out huge
        // keeps that many from its top-left corner). Counted as doubles and
        // bounded before the conversion; a box that is not a number draws
        // none, where the old loop over doubles never ended for a coordinate
        // past 2^53.
        const double across_dots = std::floor((box.width + 1.0) / 4.0);
        const double down_dots = std::floor((box.height + 1.0) / 4.0);
        if (!(across_dots >= 1.0) || !(down_dots >= 1.0)) {
            return;
        }
        const std::int32_t across = static_cast<std::int32_t>(std::min(across_dots, maximum_grip_dots_per_side));
        const std::int32_t down = static_cast<std::int32_t>(std::min(down_dots, maximum_grip_dots_per_side));
        for (std::int32_t row = 0; row < down; ++row) {
            const double y = box.y + 1.0 + 4.0 * static_cast<double>(row);
            for (std::int32_t column = 0; column < across; ++column) {
                const double x = box.x + 1.0 + 4.0 * static_cast<double>(column);
                painter.fill_rect({x, y, 2.0, 2.0}, recipe.muted_text);
            }
        }
        return;
    }
    case PartMark::dialog_launcher:
        paint_dialog_launcher(painter, box, ink);
        return;
    case PartMark::more:
        paint_more(painter, box, ink);
        return;
    case PartMark::overflow:
        paint_overflow(painter, box, ink);
        return;
    case PartMark::customize:
        paint_customize(painter, box, ink);
        return;
    case PartMark::pin:
        paint_pin(painter, box, part.states.contains(AnatomyState::checked), ink);
        return;
    case PartMark::dock_shape:
        paint_dock_shape(painter, box, part.dock_region, ink);
        return;
    case PartMark::pencil: {
        // A two-unit shaft from the lower left towards the upper right, its
        // point a one-unit stroke at the lower left.
        const Rect square = square_in(box);
        const double side = square.width;
        const Point tip{square.x + side * 0.1, square.y + side * 0.9};
        const Point heel{square.x + side * 0.3, square.y + side * 0.7};
        const Point top{square.x + side * 0.9, square.y + side * 0.1};
        painter.draw_line(tip, heel, ink, 1.0);
        painter.draw_line(heel, top, ink, 2.0);
        return;
    }
    case PartMark::asterisk: {
        // Three strokes through the centre: upright and two at 60 degrees.
        const Rect square = square_in(box);
        const double half = square.width * 0.45;
        const Point centre{square.x + square.width * 0.5, square.y + square.height * 0.5};
        const double along = half * 0.866;
        const double across = half * 0.5;
        painter.draw_line({centre.x, centre.y - half}, {centre.x, centre.y + half}, ink, 1.5);
        painter.draw_line({centre.x - along, centre.y - across}, {centre.x + along, centre.y + across}, ink, 1.5);
        painter.draw_line({centre.x - along, centre.y + across}, {centre.x + along, centre.y - across}, ink, 1.5);
        return;
    }
    case PartMark::error: {
        // A one-unit ring holding an exclamation mark: a bar and a dot.
        const Rect square = square_in(box);
        const double side = square.width;
        if (side < 5.0) {
            return;
        }
        const Rect ring{square.x + 0.5, square.y + 0.5, side - 1.0, side - 1.0};
        painter.stroke_rounded_rect(ring, (side - 1.0) * 0.5, ink, 1.0);
        const double bar_x = std::floor(square.x + side * 0.5 - 0.5);
        painter.fill_rect({bar_x, square.y + side * 0.22, 1.5, side * 0.38}, ink);
        painter.fill_rect({bar_x, square.y + side * 0.68, 1.5, 1.5}, ink);
        return;
    }
    case PartMark::search: {
        // A one-unit ring over the upper left two thirds of the square and a
        // one-and-a-half-unit handle from it to the lower right corner.
        const Rect square = square_in(box);
        const double side = square.width;
        if (side < 5.0) {
            return;
        }
        const double lens = side * 0.66;
        const Rect ring{square.x + 0.5, square.y + 0.5, lens - 1.0, lens - 1.0};
        painter.stroke_rounded_rect(ring, (lens - 1.0) * 0.5, ink, 1.0);
        const Point heel{square.x + lens * 0.85, square.y + lens * 0.85};
        const Point end{square.x + side - 0.5, square.y + side - 0.5};
        painter.draw_line(heel, end, ink, 1.5);
        return;
    }
    case PartMark::information: {
        // A one-unit ring holding an `i`: a dot over a bar (error's
        // exclamation mark upside down).
        const Rect square = square_in(box);
        const double side = square.width;
        if (side < 5.0) {
            return;
        }
        const Rect ring{square.x + 0.5, square.y + 0.5, side - 1.0, side - 1.0};
        painter.stroke_rounded_rect(ring, (side - 1.0) * 0.5, ink, 1.0);
        const double bar_x = std::floor(square.x + side * 0.5 - 0.5);
        painter.fill_rect({bar_x, square.y + side * 0.22, 1.5, 1.5}, ink);
        painter.fill_rect({bar_x, square.y + side * 0.40, 1.5, side * 0.38}, ink);
        return;
    }
    case PartMark::warning: {
        // A one-unit triangle, apex up, holding an exclamation mark.
        const Rect square = square_in(box);
        const double side = square.width;
        if (side < 5.0) {
            return;
        }
        const Point apex{square.x + side * 0.5, square.y + 0.5};
        const Point left{square.x + 0.5, square.y + side - 0.5};
        const Point right{square.x + side - 0.5, square.y + side - 0.5};
        painter.draw_line(apex, left, ink, 1.0);
        painter.draw_line(left, right, ink, 1.0);
        painter.draw_line(right, apex, ink, 1.0);
        const double bar_x = std::floor(square.x + side * 0.5 - 0.5);
        painter.fill_rect({bar_x, square.y + side * 0.36, 1.5, side * 0.32}, ink);
        painter.fill_rect({bar_x, square.y + side * 0.76, 1.5, 1.5}, ink);
        return;
    }
    case PartMark::success: {
        // A one-unit ring holding the house check (see `check`), scaled into
        // the ring's middle half.
        const Rect square = square_in(box);
        const double side = square.width;
        if (side < 5.0) {
            return;
        }
        const Rect ring{square.x + 0.5, square.y + 0.5, side - 1.0, side - 1.0};
        painter.stroke_rounded_rect(ring, (side - 1.0) * 0.5, ink, 1.0);
        const Rect inner{square.x + side * 0.25, square.y + side * 0.3, side * 0.5, side * 0.4};
        const Point start{inner.x + inner.width * (1.0 / 12.0), inner.y + inner.height * (5.0 / 9.0)};
        const Point corner{inner.x + inner.width * (4.0 / 12.0), inner.y + inner.height * (8.0 / 9.0)};
        const Point end{inner.x + inner.width * (11.0 / 12.0), inner.y + inner.height * (1.0 / 9.0)};
        painter.draw_line(start, corner, ink, 1.5);
        painter.draw_line(corner, end, ink, 1.5);
        return;
    }
    case PartMark::minimize:
        paint_minimize(painter, box, ink);
        return;
    case PartMark::maximize:
        paint_maximize(painter, box, ink);
        return;
    case PartMark::restore:
        paint_restore(painter, box, ink);
        return;
    case PartMark::ellipsis:
        paint_ellipsis(painter, box, ink);
        return;
    case PartMark::music:
        paint_music(painter, box, ink);
        return;
    case PartMark::music_off:
        paint_music(painter, box, ink);
        paint_slash(painter, box, recipe.muted_text);
        return;
    case PartMark::speaker:
        paint_speaker(painter, box, ink, true);
        return;
    case PartMark::speaker_off:
        paint_speaker(painter, box, ink, false);
        paint_slash(painter, box, recipe.muted_text);
        return;
    case PartMark::motion:
        paint_motion(painter, box, ink);
        return;
    case PartMark::motion_off:
        paint_motion(painter, box, ink);
        paint_slash(painter, box, recipe.muted_text);
        return;
    case PartMark::gear:
        paint_gear(painter, box, ink);
        return;
    case PartMark::back:
        paint_back(painter, box, ink);
        return;
    case PartMark::star:
        paint_star(painter, box, ink, part.hollow_mark);
        return;
    case PartMark::underline: {
        // A one-unit rule whose lower edge is the box's bottom edge.
        const double y = box.y + box.height - 0.5;
        painter.draw_line({box.x, y}, {box.x + box.width, y}, ink, 1.0);
        return;
    }
    }
    // A mark outside the enumeration draws nothing.
    return;
}

// A run and its shadow are one group. Its isolated alpha supplies
// the coverage of the letters, so a contrast reader sees the ink once
// and never mistakes the blurred light below it for another label.
// Display lists retain their own references when a slot is reused.
using TextEffect = std::shared_ptr<const PaintGroupEffect>;
struct GlyphEffects final {
    stxlib::Mutex mutex{};
    std::array<TextEffect, 16> recent{};
    std::size_t next{};
};

struct SameGlyphShadow final {
    const PaintGroupEffect& requested;

    bool operator()(const TextEffect& effect) const noexcept {
        return effect && *effect == requested;
    }
};

using HeldGlyphEffects = detail::ProcessStatic<GlyphEffects>;
static_assert(std::is_trivially_destructible_v<HeldGlyphEffects>);

TextEffect text_effect(const ControlTextShadow& shadow) {
    static const HeldGlyphEffects held{};
    GlyphEffects& cache = held.get();
    const MaterialDropShadow drop{.offset = shadow.offset, .blur_radius = shadow.blur_radius, .color = shadow.color};
    PaintGroupEffect effect{};
    effect.drop_shadow.set(drop);
    effect.shadow_spread = shadow.spread;
    {
        const gui_forms::detail::ProcessLock lock(cache.mutex);
        const std::array<TextEffect, 16>::const_iterator found =
            std::find_if(cache.recent.cbegin(), cache.recent.cend(), SameGlyphShadow{effect});
        if (found != cache.recent.cend()) {
            return *found;
        }
    }
    // Build and retire outside the lock. Two windows may have
    // independently recorded the same new style, which is harmless.
    const TextEffect result = detail::make_library_shared<const PaintGroupEffect>(std::move(effect));
    TextEffect retired{};
    {
        const gui_forms::detail::ProcessLock lock(cache.mutex);
        TextEffect& slot = cache.recent[cache.next];
        retired = std::move(slot);
        slot = result;
        cache.next = (cache.next + 1U) % cache.recent.size();
    }
    return result;
}

void draw_glyphs(Painter& painter, const PartPaint& part, Point origin, Color color) {
    if (part.text_angle != 0.0) {
        painter.draw_rotated_text_utf8(origin, unchecked_view(part.text), part.font, color, part.text_angle);
    } else if (part.orientation != TextOrientation::horizontal) {
        painter.draw_turned_text_utf8(origin, unchecked_view(part.text), part.font, color, part.orientation);
    } else {
        painter.draw_text_utf8(origin, unchecked_view(part.text), part.font, color);
    }
}

void draw_text_run(Painter& painter, const PartPaint& part, Point origin, Rect clip, Color color,
                   const ControlTextShadow* shadow) {
    const bool shadowed = shadow != nullptr && (*shadow).color.alpha != 0U;
    const bool grouped = shadowed && painter.group_support().effects;
    const bool spreading = grouped && (*shadow).spread > 0.0;
    painter.save();
    // For spread(), clip just the ink to the line. The group's
    // effect can feather into the surrounding space within the
    // control's clip. Clipping both would stamp a rectangle at
    // each end of the line. Unexpanded shadows keep their old clip.
    if (!spreading) {
        painter.clip_rect(clip);
    }
    if (grouped) {
        PaintGroup group{};
        group.bounds = clip;
        group.effect = text_effect(*shadow);
        painter.begin_group(group);
        if (spreading) {
            painter.clip_rect(clip);
        }
    } else if (shadowed && (*shadow).blur_radius <= 0.0 && (*shadow).spread <= 0.0) {
        // A direct painter can still displace a sharp copy.
        const Point offset{origin.x + (*shadow).offset.x, origin.y + (*shadow).offset.y};
        draw_glyphs(painter, part, offset, (*shadow).color);
    }
    draw_glyphs(painter, part, origin, color);
    if (grouped) {
        painter.end_group();
    }
    painter.restore();
}

// One line of text in the part's bounds, its line box centred across the
// reading direction and the run aligned along it, clipped to the bounds.
// The origin is the start of the baseline, as Painter::draw_text_utf8 and
// draw_turned_text_utf8 take it. A turned run reads along the bounds'
// height with the glyph tops towards the left (bottom_to_top) or the right
// (top_to_bottom), so its line box is centred across the width.
void paint_text(Painter& painter, const PartPaint& part, Color color, const ControlTextShadow* shadow) {
    if (part.text.empty()) {
        return;
    }
    const Size measured = part.measured_text.present() ? *part.measured_text.value()
                                             : painter.measure_text_utf8(unchecked_view(part.text), part.font);
    const double line_height = std::max(measured.height, part.font.size * 1.2);
    const double ascent = std::max(part.font.size, line_height * 0.82);
    const bool turned = part.orientation != TextOrientation::horizontal;
    const double run_extent = turned ? part.bounds.height : part.bounds.width;
    const double cross_extent = turned ? part.bounds.width : part.bounds.height;
    // Distances along the reading direction from the end reading starts at,
    // and across it from the edge the glyph tops face.
    double along = 0.0;
    // A run aligned at the start stays at the reading start (0).
    if (part.alignment == PartTextAlignment::center) {
        along = (run_extent - measured.width) * 0.5;
    } else if (part.alignment == PartTextAlignment::end) {
        along = run_extent - measured.width;
    }
    const double line_top = (cross_extent - line_height) * 0.5;
    Point origin{part.bounds.x + along, part.bounds.y + line_top + ascent};
    // Horizontal text keeps this origin; a turned run's is turned with it.
    if (part.orientation == TextOrientation::bottom_to_top) {
        origin = {part.bounds.x + line_top + ascent, part.bounds.y + part.bounds.height - along};
    } else if (part.orientation == TextOrientation::top_to_bottom) {
        origin = {part.bounds.x + part.bounds.width - line_top - ascent, part.bounds.y + along};
    }
    draw_text_run(painter, part, origin, part.bounds, color, shadow);
}

// A turned text part (PartPaint::text_angle): the line laid out in the
// bounds as an unturned horizontal line is, then turned about the bounds'
// centre, clipped to the rectangle bounding the turned bounds.
void paint_rotated_text(Painter& painter, const PartPaint& part, Color color, const ControlTextShadow* shadow) {
    if (part.text.empty() || !std::isfinite(part.text_angle)) {
        return;
    }
    const Size measured = part.measured_text.present() ? *part.measured_text.value()
                                             : painter.measure_text_utf8(unchecked_view(part.text), part.font);
    const double line_height = std::max(measured.height, part.font.size * 1.2);
    const double ascent = std::max(part.font.size, line_height * 0.82);
    double along = 0.0;
    if (part.alignment == PartTextAlignment::center) {
        along = (part.bounds.width - measured.width) * 0.5;
    } else if (part.alignment == PartTextAlignment::end) {
        along = part.bounds.width - measured.width;
    }
    const double line_top = (part.bounds.height - line_height) * 0.5;
    // The unturned origin, relative to the bounds' centre; the turn moves it
    // about the centre and draw_rotated_text_utf8 turns the run about it.
    const Point centre{part.bounds.x + part.bounds.width * 0.5, part.bounds.y + part.bounds.height * 0.5};
    const double offset_x = part.bounds.x + along - centre.x;
    const double offset_y = part.bounds.y + line_top + ascent - centre.y;
    // STXlib's turn, the one draw_rotated_text_utf8 draws through (exact at
    // quarter turns), so the turned origin and clip agree with the run.
    const detail::TextTurnEntries turn = detail::text_turn_entries(part.text_angle);
    const double cosine = turn.cosine;
    const double sine = turn.sine;
    const Point origin{centre.x + offset_x * cosine + offset_y * sine, centre.y - offset_x * sine + offset_y * cosine};
    // The turned bounds' corners, as a box whose baseline is the bounds' top
    // edge: its advance the width, reaching the height below.
    const RotatedTextBox box{part.bounds.width, 0.0, part.bounds.height, part.text_angle};
    const Point corner{centre.x - part.bounds.width * 0.5 * cosine - part.bounds.height * 0.5 * sine,
                       centre.y + part.bounds.width * 0.5 * sine - part.bounds.height * 0.5 * cosine};
    const Rect clip = rotated_text_bounds(corner, box);
    draw_text_run(painter, part, origin, clip, color, shadow);
}

// -- the dial and overlay roles (row 2.5; owner option (a)) ---------------------

constexpr double whole_turn = 6.283185307179586476925;

// The circle inscribed in a part's bounds: centred in them, its radius half
// their shorter side.
struct InscribedCircle final {
    Point centre{};
    double radius{};
};

InscribedCircle inscribed_circle(Rect bounds) noexcept {
    InscribedCircle result{};
    result.centre = Point{bounds.x + bounds.width * 0.5, bounds.y + bounds.height * 0.5};
    result.radius = std::min(bounds.width, bounds.height) * 0.5;
    return result;
}

// The point `radius` from `centre` at `angle` radians clockwise from twelve
// o'clock, with the engine's sine and cosine, so that a dial is the same on
// every host.
Point point_at_angle(Point centre, double radius, double angle) noexcept {
    double turned_sine = 0.0;
    double turned_cosine = 0.0;
    stxlib::math::sincos(angle, turned_sine, turned_cosine);
    const Point result{centre.x + radius * turned_sine, centre.y - radius * turned_cosine};
    return result;
}

// A round dot `side` across centred on `centre`.
void fill_round_dot(Painter& painter, Point centre, double side, Color colour) {
    const double half = side * 0.5;
    const Rect dot{centre.x - half, centre.y - half, side, side};
    painter.fill_rounded_rect(dot, half, colour);
}

// The colour a material's face shows at its top (`top`) or bottom: a solid
// fill's colour, or a gradient's first or last stop; transparent where the
// material has no fill.
Color material_face_colour(const SurfaceMaterial& material, bool top) noexcept {
    if (material.fills.empty()) {
        return Color::rgba(0, 0, 0, 0);
    }
    const MaterialFillLayer& fill = material.fills.front();
    if (fill.kind == MaterialFillKind::solid || fill.stops.empty()) {
        return fill.color;
    }
    const Color result = top ? fill.stops.front().color : fill.stops.back().color;
    return result;
}

// An arc: a stroke `recipe.stroke_width` thick along the inscribed circle,
// inset by half the stroke so that it lies inside the bounds. An unselected
// arc (a track, an alarm segment) is stroked in the border's colour, else
// the glyph's; a selected arc (the value) in the face's colour, the plate a
// selected progress fill shows.
//
// One circular arc of `radius` about `centre`, from `start` through `sweep`
// (radians clockwise from twelve o'clock; a negative sweep runs
// anticlockwise, at most a turn either way), stroked `width` wide with butt
// ends: the closed circle from twelve o'clock, trimmed to the arc
// (StrokeStyle::trim; claude/geometry-1), so the core cuts the same
// sub-path for every painter and a whole turn strokes the closed circle
// with no seam. The circle is a borrowed two-verb path: nothing is
// allocated here (a painter's trim reuses its own scratch).
void stroke_circle_arc(Painter& painter, Point centre, double radius, double start, double sweep, Color colour,
                       double width) {
    const stx::Array<PaintPathVerb, 2> verbs{{PaintPathVerb::arc_to, PaintPathVerb::close}};
    const stx::Array<Point, 3> points{{centre, Point{radius, radius}, Point{-90.0, 360.0}}};
    PaintPathView circle{};
    circle.verbs = verbs;
    circle.points = points;
    const double first = sweep < 0.0 ? start + sweep : start;
    const double share = std::min(std::abs(sweep) / whole_turn, 1.0);
    StrokeStyle style{};
    style.color = colour;
    style.width = width;
    style.cap = StrokeCap::butt;
    style.join = StrokeJoin::round;
    style.trim = StrokeTrim{0.0, share, first / whole_turn};
    painter.stroke_path(circle, style);
}

// An arc band: a selected arc (a gauge's reading) in the material's face
// colour, else in the border's colour (else the glyph's).
//
// Forced high contrast (GAPS T1, a design choice): every colour there is
// white on black, so the reading and the track would share one colour. The
// track (an arc neither selected nor invalid) is drawn as the band's
// outline instead, one-unit arcs along both edges joined at the ends, while
// the reading stays a solid band; the difference is shape, not colour. An
// alarm range (invalid) keeps its solid band in the invalid edge colour.
void paint_arc(Painter& painter, const PartPaint& part, const ControlVisualRecipe& recipe,
               ControlVisualContext context) {
    if (!part.arc.present()) {
        return;
    }
    const double width = recipe.stroke_width;
    const double start = (*part.arc.value()).start;
    const double sweep = std::clamp((*part.arc.value()).sweep, -whole_turn, whole_turn);
    if (width <= 0.0 || !std::isfinite(start) || !std::isfinite(sweep) || sweep == 0.0) {
        return;
    }
    const InscribedCircle circle = inscribed_circle(part.bounds);
    const double radius = circle.radius - width * 0.5;
    if (radius <= 0.0) {
        return;
    }
    const bool selected = part.states.contains(AnatomyState::selected);
    Color colour = recipe.glyph;
    if (selected) {
        colour = material_face_colour(recipe.material, false);
    } else if (recipe.material.border.present()) {
        colour = (*recipe.material.border.value()).color;
    }
    const bool invalid = context.surface == ControlSurfaceState::invalid ||
                         part.states.contains(AnatomyState::invalid);
    const bool outlined = context.high_contrast && !selected && !invalid && width > 2.0;
    if (!outlined) {
        stroke_circle_arc(painter, circle.centre, radius, start, sweep, colour, width);
        return;
    }
    constexpr double outline_width = 1.0;
    const double half = (width - outline_width) * 0.5;
    const double outer = radius + half;
    const double inner = radius - half;
    stroke_circle_arc(painter, circle.centre, outer, start, sweep, colour, outline_width);
    if (inner > 0.0) {
        stroke_circle_arc(painter, circle.centre, inner, start, sweep, colour, outline_width);
    }
    const double end = start + sweep;
    const double inner_reach = std::max(0.0, inner);
    painter.draw_line(point_at_angle(circle.centre, inner_reach, start), point_at_angle(circle.centre, outer, start),
                      colour, outline_width);
    painter.draw_line(point_at_angle(circle.centre, inner_reach, end), point_at_angle(circle.centre, outer, end),
                      colour, outline_width);
}

// A needle: from the inscribed circle's centre out to the circle at the
// arc's start, in the glyph's colour. A single contour keeps the
// tapered blade continuous at a fractional angle or scale.
void paint_needle(Painter& painter, const PartPaint& part, const ControlVisualRecipe& recipe) {
    if (!part.arc.present()) {
        return;
    }
    const double width = recipe.stroke_width;
    const double angle = (*part.arc.value()).start;
    if (width <= 0.0 || !std::isfinite(angle)) {
        return;
    }
    const InscribedCircle circle = inscribed_circle(part.bounds);
    if (circle.radius <= 0.0) {
        return;
    }
    const Color colour = recipe.glyph;
    switch (recipe.needle_shape) {
    case NeedleShape::dot: {
        const double reach = std::max(0.0, circle.radius - width * 0.5);
        fill_round_dot(painter, point_at_angle(circle.centre, reach, angle), width, colour);
        return;
    }
    case NeedleShape::line: {
        const Point tip = point_at_angle(circle.centre, circle.radius, angle);
        painter.draw_line(circle.centre, tip, colour, width);
        break;
    }
    case NeedleShape::tapered: {
        const Point tip = point_at_angle(circle.centre, circle.radius, angle);
        const double x = (tip.x - circle.centre.x) / circle.radius;
        const double y = (tip.y - circle.centre.y) / circle.radius;
        const double half = width * 0.5;
        const double end = std::min(0.5, half);
        const std::array<Point, 4> blade{
            Point{circle.centre.x - y * half, circle.centre.y + x * half},
            Point{tip.x - y * end, tip.y + x * end},
            Point{tip.x + y * end, tip.y - x * end},
            Point{circle.centre.x + y * half, circle.centre.y - x * half}};
        painter.fill_polygon(blade, colour, PolygonFillRule::nonzero);
        break;
    }
    default:
        // A shape outside the enumeration, which valid_recipe refuses,
        // draws nothing.
        return;
    }
    fill_round_dot(painter, circle.centre, width * 1.5, colour);
}

// The three corners of a beak in `box` pointing as `mark` names.
struct BeakCorners final {
    Point tip{};
    Point first{};
    Point second{};
};

BeakCorners beak_corners(Rect box, PartMark mark) noexcept {
    const double right = box.x + box.width;
    const double bottom = box.y + box.height;
    const double middle_x = box.x + box.width * 0.5;
    const double middle_y = box.y + box.height * 0.5;
    BeakCorners result{};
    // Geometry, not a vocabulary mapping: up, down and left have their own
    // tips; arrow_right and every mark without a direction point right.
    if (mark == PartMark::arrow_up) {
        result = BeakCorners{{middle_x, box.y}, {box.x, bottom}, {right, bottom}};
    } else if (mark == PartMark::arrow_down) {
        result = BeakCorners{{middle_x, bottom}, {box.x, box.y}, {right, box.y}};
    } else if (mark == PartMark::arrow_left) {
        result = BeakCorners{{box.x, middle_y}, {right, box.y}, {right, bottom}};
    } else {
        result = BeakCorners{{right, middle_y}, {box.x, box.y}, {box.x, bottom}};
    }
    return result;
}

// A beak: a triangle filling the part's bounds, its tip at the middle of
// the edge the arrow mark names and its base along the opposite edge, in
// the colour of the face side it meets (the top for a beak pointing up,
// else the bottom), its two slanted sides in the border's colour. It is
// laid as at most 64 strips across the direction it points. A beak with no
// arrow mark draws nothing.
void paint_beak(Painter& painter, const PartPaint& part, const ControlVisualRecipe& recipe) {
    const Rect box = part.bounds;
    const PartMark mark = part.mark;
    const bool up = mark == PartMark::arrow_up;
    const bool down = mark == PartMark::arrow_down;
    const bool left = mark == PartMark::arrow_left;
    const bool right = mark == PartMark::arrow_right;
    if (!up && !down && !left && !right) {
        return;
    }
    const bool vertical = up || down;
    const Color face = material_face_colour(recipe.material, up);
    const double depth = vertical ? box.height : box.width;
    const double span = vertical ? box.width : box.height;
    const std::size_t strips = static_cast<std::size_t>(std::clamp(std::ceil(depth), 1.0, 64.0));
    const double strip = depth / static_cast<double>(strips);
    for (std::size_t index = 0U; index < strips; ++index) {
        // How far the strip's middle lies from the tip, as a fraction of
        // the depth, and so its half width.
        const double from_tip = (static_cast<double>(index) + 0.5) / static_cast<double>(strips);
        const double half = span * 0.5 * from_tip;
        const double offset = strip * static_cast<double>(index);
        const double across_x = box.x + box.width * 0.5 - half;
        const double across_y = box.y + box.height * 0.5 - half;
        Rect band{};
        if (up) {
            band = Rect{across_x, box.y + offset, half * 2.0, strip};
        }
        if (down) {
            band = Rect{across_x, box.y + box.height - offset - strip, half * 2.0, strip};
        }
        if (left) {
            band = Rect{box.x + offset, across_y, strip, half * 2.0};
        }
        if (right) {
            band = Rect{box.x + box.width - offset - strip, across_y, strip, half * 2.0};
        }
        painter.fill_rect(band, face);
    }
    if (recipe.material.border.absent()) {
        return;
    }
    const Color edge = (*recipe.material.border.value()).color;
    const double edge_width = std::max(1.0, (*recipe.material.border.value()).width);
    const BeakCorners corners = beak_corners(box, mark);
    painter.draw_line(corners.first, corners.tip, edge, edge_width);
    painter.draw_line(corners.second, corners.tip, edge, edge_width);
}

// A fill part's content colour (owner decision W-7): flat, in the part's
// shape, as given; a disabled part's at 45 % of its opacity, as a disabled
// icon is drawn.
// Content colour is drawn exactly as given, disabled or not (T2 GIVEN
// E2-1): a disabled part shows through what surrounds it.
void paint_content_color(Painter& painter, const PartPaint& part, Color color) {
    const double radius = part.corner_radius.present() ? std::max(0.0, *part.corner_radius.value()) : 0.0;
    if (radius > 0.0) {
        painter.fill_rounded_rect(part.bounds, radius, color);
        return;
    }
    painter.fill_rect(part.bounds, color);
}

// Whether `part` paints a ground: a surface role, or an indicator, trace or
// glyph without a mark (paint_part_from_recipe paints those as surfaces too).
bool ground_role(const PartPaint& part) noexcept {
    if (surface_role(part.role)) {
        return true;
    }
    const bool marked = part.mark != PartMark::none;
    const bool pointer_like = part.role == PartRole::indicator || part.role == PartRole::trace ||
                              part.role == PartRole::glyph || part.role == PartRole::marker ||
                              part.role == PartRole::series;
    const bool ground = pointer_like && !marked;
    return ground;
}

// `recipe` with the part's authored colours in place (owner decision T4-1;
// PartPaint::authored_background), for one paint: the background as the
// material's only fill on a ground, and the foreground, unless the part is
// disabled, as the text, the mark ink or the rule's colour by role. An
// important text colour (`important_text`) and an important glyph colour
// (`important_glyph`, for the marks) keep their places.
void apply_authored_colours(const PartPaint& part, bool disabled, bool important_text, bool important_glyph,
                            ControlVisualRecipe& recipe) {
    if (part.authored_background.present() && ground_role(part)) {
        recipe.material.fills.assign(1U, MaterialFillLayer::solid(*part.authored_background.value()));
    }
    if (!part.authored_foreground.present() || disabled) {
        return;
    }
    const Color ink = *part.authored_foreground.value();
    switch (part.role) {
    case PartRole::caption:
    case PartRole::label:
    case PartRole::content:
    case PartRole::caret:
    case PartRole::tick_label:
    case PartRole::legend_entry:
    case PartRole::annotation:
        if (!important_text) {
            recipe.text = ink;
            recipe.muted_text = ink;
        }
        return;
    case PartRole::indicator:
    case PartRole::trace:
    case PartRole::marker:
    case PartRole::series:
    case PartRole::glyph:
    case PartRole::disclosure:
    case PartRole::grip:
    case PartRole::needle:
        if (!important_glyph) {
            recipe.glyph = ink;
        }
        return;
    case PartRole::arc:
        // paint_arc strokes an unselected arc in the border's colour, else
        // the glyph's.
        if (recipe.material.border.present()) {
            (*recipe.material.border.value()).color = ink;
        } else {
            recipe.glyph = ink;
        }
        return;
    case PartRole::keyline:
    case PartRole::divider:
    case PartRole::seam:
    case PartRole::graticule:
    case PartRole::axis:
    case PartRole::tick:
    case PartRole::grid_major:
    case PartRole::grid_minor:
    case PartRole::crosshair:
        // paint_rule draws in the border's colour, else the muted text's.
        if (recipe.material.border.present()) {
            (*recipe.material.border.value()).color = ink;
        } else {
            recipe.muted_text = ink;
        }
        return;
    default:
        // Surfaces, cues, images and the silent roles read no foreground.
        return;
    }
}

} // namespace

bool authored_background_applies(const PartPaint& part) noexcept {
    const bool applies = part.authored_background.present() && ground_role(part);
    return applies;
}

ControlVisualContext detail::part_visual_context_of(const detail::tracker::Record& record,
                                                    AnatomyStateSet states) noexcept {
    const Control& control = detail::ControlTreeAccess::control_of(record);
    VisualInteraction interaction{};
    interaction.hovered = states.contains(AnatomyState::hot);
    interaction.pressed = any_state(states, AnatomyState::pressed, AnatomyState::captured);
    interaction.selected = any_state(states, AnatomyState::selected, AnatomyState::checked) ||
                           any_state(states, AnatomyState::current, AnatomyState::open) ||
                           states.contains(AnatomyState::active_tool);
    interaction.focused = states.contains(AnatomyState::focus_visible);
    interaction.defaulted = states.contains(AnatomyState::preselect);
    ControlVisualContext context = control.visual_context(interaction);
    if (any_state(states, AnatomyState::disabled, AnatomyState::unavailable)) {
        context.surface = ControlSurfaceState::disabled;
    }
    return context;
}

std::string_view part_mark_name(PartMark mark) noexcept {
    switch (mark) {
    case PartMark::none: return "none";
    case PartMark::check: return "check";
    case PartMark::indeterminate: return "indeterminate";
    case PartMark::radio_dot: return "radio_dot";
    case PartMark::toggle_knob: return "toggle_knob";
    case PartMark::arrow_up: return "arrow_up";
    case PartMark::arrow_down: return "arrow_down";
    case PartMark::arrow_left: return "arrow_left";
    case PartMark::arrow_right: return "arrow_right";
    case PartMark::chevron_down: return "chevron_down";
    case PartMark::chevron_right: return "chevron_right";
    case PartMark::chevron_left: return "chevron_left";
    case PartMark::minimize: return "minimize";
    case PartMark::maximize: return "maximize";
    case PartMark::restore: return "restore";
    case PartMark::ellipsis: return "ellipsis";
    case PartMark::music: return "music";
    case PartMark::music_off: return "music_off";
    case PartMark::speaker: return "speaker";
    case PartMark::speaker_off: return "speaker_off";
    case PartMark::motion: return "motion";
    case PartMark::motion_off: return "motion_off";
    case PartMark::gear: return "gear";
    case PartMark::back: return "back";
    case PartMark::star: return "star";
    case PartMark::close: return "close";
    case PartMark::grip_dots: return "grip_dots";
    case PartMark::dialog_launcher: return "dialog_launcher";
    case PartMark::more: return "more";
    case PartMark::overflow: return "overflow";
    case PartMark::customize: return "customize";
    case PartMark::pin: return "pin";
    case PartMark::dock_shape: return "dock_shape";
    case PartMark::underline: return "underline";
    case PartMark::pencil: return "pencil";
    case PartMark::asterisk: return "asterisk";
    case PartMark::error: return "error";
    case PartMark::search: return "search";
    case PartMark::information: return "information";
    case PartMark::warning: return "warning";
    case PartMark::success: return "success";
    case PartMark::count: return {};
    }
    return {};
}

Insets detail::overlay_shadow_outsets_of(const detail::tracker::Record& record) noexcept {
    const Control& control = detail::ControlTreeAccess::control_of(record);
    const ControlVisualContext context = part_visual_context(control, AnatomyStateSet{});
    const Theme& theme = control.effective_theme();
    const Insets result = box_shadow_visual_outsets(theme.overlay_shadow(context.high_contrast));
    return result;
}

bool part_bounds_paintable(Rect bounds) noexcept {
    const bool result = paintable(bounds);
    return result;
}

namespace {

// The strips a pointed face's nose is cut into: each is clipped to the
// nose's height at its leading edge, so the nose is a bounded staircase
// whose outline the edge rules then draw.
constexpr std::size_t pointed_face_strips = 9U;

// The nose length of a pointed part, within its bounds (zero when none).
double pointed_length(const PartPaint& part) noexcept {
    if (!part.point.present() || !surface_role(part.role)) {
        return 0.0;
    }
    const double length = std::clamp(*part.point.value(), 0.0, std::max(0.0, part.bounds.width));
    return length;
}

// A pointed part (PartPaint::point): the whole part drawn once clipped to
// its body and once to each strip of its nose, so whatever draws the part
// (a primitive or the built-in recipe) is cut to the shape; then the nose's
// two edges in the material's border colour. The part is resolved and
// baked once and its drawing repeated under the clips (N91).
void paint_part_clipped(Painter& painter, const Control& control, const PartPaint& part,
                        std::span<const Rect> clips);

void paint_pointed_part(Painter& painter, const Control& control, const PartPaint& part, double length) {
    PartPaint whole = part;
    whole.point.reset();
    const Rect bounds = part.bounds;
    // The shape is laid out with the nose at the right and mirrored about
    // the bounds for a leading nose (point_leading).
    const bool leading = part.point_leading;
    const double shoulder = leading ? bounds.x + length : bounds.x + bounds.width - length;
    // The body, then one clip per strip: pointed_face_strips + 1 in all.
    stxlib::InlineVector<Rect, pointed_face_strips + 1U> clips{};
    const Rect body{bounds.x, bounds.y, bounds.width - length, bounds.height};
    static_cast<void>(clips.push(leading ? horizontally_mirrored(body, bounds) : body));
    for (std::size_t strip = 0U; strip < pointed_face_strips; ++strip) {
        const double left = length * static_cast<double>(strip) / static_cast<double>(pointed_face_strips);
        const double right = length * static_cast<double>(strip + 1U) / static_cast<double>(pointed_face_strips);
        const double inset = bounds.height * 0.5 * left / length;
        const double trailing_shoulder = bounds.x + bounds.width - length;
        const Rect strip_rect{trailing_shoulder + left, bounds.y + inset, right - left, bounds.height - inset * 2.0};
        static_cast<void>(clips.push(leading ? horizontally_mirrored(strip_rect, bounds) : strip_rect));
    }
    paint_part_clipped(painter, control, whole, std::span<const Rect>(clips.begin(), clips.count()));
    const ControlVisualContext context = part_visual_context(control, part.states);
    const ControlVisualRecipe& recipe = control.effective_theme().resolve(part.family, context);
    if (part.frame == PartFrame::none || recipe.material.border.absent()) {
        return;
    }
    const Color edge = (*recipe.material.border.value()).color;
    const double tip_x = leading ? bounds.x + 0.5 : bounds.x + bounds.width - 0.5;
    const Point tip{tip_x, bounds.y + bounds.height * 0.5};
    painter.draw_line({shoulder, bounds.y + 0.5}, tip, edge, 1.0);
    painter.draw_line(tip, {shoulder, bounds.y + bounds.height - 0.5}, edge, 1.0);
}

// The short concave lip at each foot is independent of the tapered edge.
constexpr std::size_t part_profile_strips = 12U;

// Whether `part` carries a profile that draws anything.
bool profiled(const PartPaint& part) noexcept {
    if (!part.profile.present() || part.point.present() || !surface_role(part.role)) {
        return false;
    }
    const PartProfile& profile = *part.profile.value();
    const bool any = profile.taper > 0.0 || profile.flare > 0.0 || profile.edge_shadow > 0.0;
    return any;
}

// One outline for all three operations. The quarter circle is a cubic
// with tangent handles of 4/3 tan(pi/8) radii. Shear the handles and
// end point by the same slope as the straight side. A fractional window
// origin must not split the tab into independently antialiased bands.
struct TrailingEdge final {
    Point crown{};
    Point upper{};
    Point lower{};
    Point shoulder{};
    Point foot{};
};

TrailingEdge trailing_edge(Rect bounds, double taper, double radius, double inset) noexcept {
    constexpr double handle = 0.5522847498307936;
    const double top = bounds.y + inset;
    const double arc = std::max(0.0, radius - inset);
    const double right = bounds.right() - inset;
    const double start = right - taper;
    const double handle_y = top + (1.0 - handle) * arc;
    const double shoulder_y = top + arc;
    TrailingEdge edge{};
    edge.crown = {start - arc + taper * (inset / bounds.height), top};
    edge.upper = {edge.crown.x + handle * arc, top};
    edge.lower = {start + taper * ((handle_y - bounds.y) / bounds.height), handle_y};
    edge.shoulder = {start + taper * ((shoulder_y - bounds.y) / bounds.height), shoulder_y};
    edge.foot = {right, bounds.bottom()};
    return edge;
}

// The face and the cast shadow close on opposite sides of the same
// curve. The painter consumes both arrays before returning.
void clip_to_edge(Painter& painter, const TrailingEdge& edge, double opposite) {
    constexpr stx::Array<PaintPathVerb, 6> verbs{{
        PaintPathVerb::move_to, PaintPathVerb::cubic_to, PaintPathVerb::line_to,
        PaintPathVerb::line_to, PaintPathVerb::line_to, PaintPathVerb::close}};
    const stx::Array<Point, 7> points{{edge.crown, edge.upper, edge.lower, edge.shoulder, edge.foot,
                                      Point{opposite, edge.foot.y}, Point{opposite, edge.crown.y}}};
    const PaintPathView path{verbs, points};
    painter.clip_path(path, PolygonFillRule::nonzero);
}

// The edge shadow, beyond the outline and fading out over `falloff` from
// it. Below the corner rows a linear gradient travels along the normal to
// the leaning side and fades to zero at a horizontal distance of falloff.
// Through the rounded corner the outline lies left of that straight side,
// where the linear gradient is clamped at its full colour: a solid wedge
// that curled in at the top of every tab. There a radial gradient about
// the corner's centre fades the shadow from the curve itself, as the
// straight side's does from the lean. The corner rows end on a whole unit
// below the part's top, so at an integer scale the two gradients meet on a
// pixel boundary and no clip edge is painted twice.
void paint_edge_shadow(Painter& painter, Rect bounds, const TrailingEdge& edge, double taper, double radius,
                       double falloff, Color colour) {
    const double right = bounds.x + bounds.width;
    const double bottom = bounds.y + bounds.height;
    const Color clear = Color::rgba(colour.red, colour.green, colour.blue, 0);
    const double corner_rows = std::min(std::ceil(radius), std::floor(bounds.height));
    const double split = bounds.y + corner_rows;
    const double reach = right + falloff - edge.crown.x;
    if (corner_rows > 0.0) {
        // The corner's circle passes through the shoulder, where the
        // straight side begins, with the outline's radius.
        const Point centre{edge.shoulder.x - radius, edge.shoulder.y};
        const double outer = radius + falloff;
        const stx::Array<GradientStop, 3> stops{
            {GradientStop{0.0, colour}, GradientStop{radius / outer, colour}, GradientStop{1.0, clear}}};
        const Rect corner{edge.crown.x, bounds.y, reach, corner_rows};
        painter.save();
        clip_to_edge(painter, edge, right + falloff);
        painter.clip_rect(corner);
        painter.fill_radial_gradient(corner, centre, Size{outer, outer}, stops);
        painter.restore();
    }
    if (split >= bottom) {
        return;
    }
    const stx::Array<GradientStop, 2> stops{GradientStop{0.0, colour}, GradientStop{1.0, clear}};
    const double length = stxlib::math::hypot(bounds.height, taper);
    const double normal_x = bounds.height / length;
    const double normal_y = -taper / length;
    const double distance = falloff * normal_x;
    const Point start{right - taper, bounds.y};
    const Point end{start.x + distance * normal_x, start.y + distance * normal_y};
    const Rect band{edge.crown.x, split, reach, bottom - split};
    painter.save();
    clip_to_edge(painter, edge, right + falloff);
    painter.clip_rect(band);
    painter.fill_linear_gradient(band, start, end, stops);
    painter.restore();
}

// Shadow first, then the face in a single pass, its outline and
// the optional lower lip.
void paint_profiled_part(Painter& painter, const Control& control, const PartPaint& part) {
    const PartProfile& profile = *part.profile.value();
    PartPaint whole = part;
    whole.profile.reset();
    const Rect bounds = part.bounds;
    const double right = bounds.x + bounds.width;
    const double bottom = bounds.y + bounds.height;
    const double taper = std::clamp(profile.taper, 0.0, std::min(bounds.width, maximum_part_shape));
    const double flare = std::clamp(profile.flare, 0.0, std::min(bounds.height, maximum_part_shape));
    const double falloff = std::clamp(profile.edge_shadow, 0.0, maximum_part_shape);
    const ControlVisualContext context = part_visual_context(control, part.states);
    const Theme& theme = control.effective_theme();
    const SurfaceMaterial& floor = theme.resolve(part.family, context).material;
    double radius = floor.corner_radii.present() ? (*floor.corner_radii.value()).top_right : floor.corner_radius;
    if (part.corner_radius.present()) {
        radius = *part.corner_radius.value();
    } else {
        // The profile and the face must meet at the same corner. A
        // menu family can be square even when the tab above it rounds.
        const ThemeEngine::PartPlan plan = theme.engine().plan(control, whole);
        if (plan.drawing == ThemeEngine::PartDrawing::primitive && plan.resolution.materials_authored) {
            constexpr std::size_t corner = static_cast<std::size_t>(MaterialField::corner_top_right);
            const MaterialDeclaration* const field = plan.resolution.materials[corner];
            if (field != nullptr && !(*field).initial) {
                radius = (*field).number;
                if ((*field).relative) {
                    radius *= std::min(bounds.width, bounds.height);
                }
            }
        }
    }
    const double maximum_radius = std::min({maximum_part_shape, bounds.height, bounds.width - taper});
    radius = std::clamp(radius, 0.0, maximum_radius);
    const TrailingEdge edge = trailing_edge(bounds, taper, radius, 0.0);
    if (falloff > 0.0) {
        paint_edge_shadow(painter, bounds, edge, taper, radius, falloff, profile.edge_shadow_colour);
    }
    if (taper <= 0.0) {
        paint_part(painter, control, whole);
    } else {
        painter.save();
        clip_to_edge(painter, edge, bounds.x);
        paint_part(painter, control, whole);
        painter.restore();
        const Color* const taper_line = profile.taper_colour.value();
        if (taper_line != nullptr && part.frame != PartFrame::none) {
            const double inset = std::min({0.5, bounds.height * 0.5, bounds.width * 0.5});
            const TrailingEdge line = trailing_edge(bounds, taper, radius, inset);
            constexpr stx::Array<PaintPathVerb, 3> verbs{{
                PaintPathVerb::move_to, PaintPathVerb::cubic_to, PaintPathVerb::line_to}};
            const stx::Array<Point, 5> points{{line.crown, line.upper, line.lower, line.shoulder, line.foot}};
            const PaintPathView path{verbs, points};
            StrokeStyle pen{};
            pen.color = *taper_line;
            pen.width = 1.0;
            pen.cap = StrokeCap::butt;
            pen.join = StrokeJoin::round;
            painter.stroke_path(path, pen);
        }
    }
    if (flare <= 0.0) {
        return;
    }
    // The lip: a concave quarter at each bottom corner, flat where it meets
    // what lies below the part.
    const double lip_strip = flare / static_cast<double>(part_profile_strips);
    for (std::size_t strip = 0U; strip < part_profile_strips; ++strip) {
        const double top = bottom - flare + lip_strip * static_cast<double>(strip);
        const double depth = (top + lip_strip * 0.5) - (bottom - flare);
        const double reach = flare - std::sqrt(std::max(0.0, flare * flare - depth * depth));
        if (reach <= 0.0) {
            continue;
        }
        painter.fill_rect({bounds.x - reach, top, reach, lip_strip}, profile.flare_colour);
        painter.fill_rect({right, top, reach, lip_strip}, profile.flare_colour);
    }
}

} // namespace

namespace {

// Whether the built-in recipe fills all of `part`'s bounds opaquely with
// `material`: a surface role painted with the material, square, unpointed,
// and the material opaque (surface_material_opaque).
bool opaque_surface_part(const PartPaint& part, const SurfaceMaterial& material) noexcept {
    // A fill with a content colour paints that colour, not the material.
    const bool content = part.role == PartRole::fill && part.content_color.present();
    if (!surface_role(part.role) || content || part.point.present()) {
        return false;
    }
    if (part.corner_radius.present() && *part.corner_radius.value() != 0.0) {
        return false;
    }
    const bool opaque = surface_material_opaque(material);
    return opaque;
}

} // namespace

bool pointed_face_contains(Rect bounds, double point, Point position) noexcept {
    if (!bounds.contains(position)) {
        return false;
    }
    const double half_height = bounds.height * 0.5;
    if (point <= 0.0 || half_height <= 0.0) {
        return true;
    }
    const double tip = std::min(point, bounds.width);
    const double distance = std::abs(position.y - bounds.y - half_height);
    const double edge = bounds.x + bounds.width - tip * distance / half_height;
    const bool inside = position.x <= edge;
    return inside;
}

bool leading_pointed_face_contains(Rect bounds, double point, Point position) noexcept {
    // The mirror of the trailing face: a point mirrored about the bounds.
    const Point mirrored{bounds.x + bounds.x + bounds.width - position.x, position.y};
    const bool inside = pointed_face_contains(bounds, point, mirrored);
    return inside;
}

namespace {

// The provisional accent (design language §8.5) over a surface part a
// theme rule's primitive drew: the built-in recipe lays it on itself
// (paint_part_with_built_in_recipe), a primitive does not, so a contextual
// tab or plane a theme styles keeps its tint (RB 25). The ramp colour
// carries its own translucency and follows the recipe's corners.
// The accent fill a part's primitive takes, or none.
struct AccentFill final {
    double radius{};
    Color color{};
};

std::optional<AccentFill> primitive_accent_fill(const Control& control, const PartPaint& part) {
    if (part.accent.absent() || !surface_role(part.role) || !paintable(part.bounds)) {
        return std::nullopt;
    }
    const Theme& theme = control.effective_theme();
    const ThemeEngine::PartPlan decided = theme.engine().plan(control, part);
    if (decided.drawing != ThemeEngine::PartDrawing::primitive) {
        return std::nullopt;
    }
    const ControlVisualContext context = part_visual_context(control, part.states);
    const std::string_view part_name = part.key.present() ? (*part.key.value()).part : std::string_view{};
    const ResolvedControlRecipe resolved =
        theme.resolve(control, part.family, context, part.states, part_name, part.control_type);
    AccentFill fill{};
    fill.radius = part_corner_radius(part, resolved.recipe());
    fill.color = theme.accent(*part.accent.value());
    return fill;
}

// Fills the part's accent under each of `clips`, or once without any.
void paint_primitive_accent_clipped(Painter& painter, const Control& control, const PartPaint& part,
                                    const std::span<const Rect> clips) {
    // Resolved once; a part with no accent records nothing, as before.
    const std::optional<AccentFill> fill = primitive_accent_fill(control, part);
    if (!fill) {
        return;
    }
    if (clips.empty()) {
        painter.fill_rounded_rect(part.bounds, (*fill).radius, (*fill).color);
        return;
    }
    for (const Rect clip : clips) {
        painter.save();
        painter.clip_rect(clip);
        painter.fill_rounded_rect(part.bounds, (*fill).radius, (*fill).color);
        painter.restore();
    }
}

} // namespace

namespace {

// Draws a light-plane part's composite at the part's origin, clipped to its
// shape where it has a corner radius.
void draw_light_plane_raster(Painter& painter, const PartPaint& part, const std::shared_ptr<const PartRaster>& raster) {
    const Point origin{part.bounds.x, part.bounds.y};
    if (!part.corner_radius.present()) {
        painter.draw_part_raster(raster, origin, 1.0);
        return;
    }
    painter.save();
    painter.clip_rounded_rect(part.bounds, std::max(0.0, *part.corner_radius.value()));
    painter.draw_part_raster(raster, origin, 1.0);
    painter.restore();
}

// A content surface's frame (PartPaint::live_surface): content, composed
// into the part's bounds as given, once or under each of `clips`.
void paint_live_surface_part(Painter& painter, const PartPaint& part, const std::span<const Rect> clips) {
    if (!paintable(part.bounds)) {
        return;
    }
    if (clips.empty()) {
        painter.draw_live_surface(part.live_surface, part.bounds, 1.0);
        return;
    }
    for (const Rect clip : clips) {
        painter.save();
        painter.clip_rect(clip);
        painter.draw_live_surface(part.live_surface, part.bounds, 1.0);
        painter.restore();
    }
}

// A part with light planes (PartPaint::light_planes): composited by its
// control's kept raster over the part's bounds at the window's scale, and
// drawn once, or under each of `clips`. False, drawing nothing, where the
// recipe draws the part instead: forced high contrast, no bake or kept
// raster, a part outside a surface root or too small for a device pixel,
// or no raster of its size made.
bool paint_light_plane_part(Painter& painter, const Control& control, const PartPaint& part,
                            const std::span<const Rect> clips) {
    const PartLightPlanes& light = (*part.light_planes.value());
    if (!light.planes || !paintable(part.bounds)) {
        return false;
    }
    if (part_visual_context(control, part.states).high_contrast) {
        return false;
    }
    // The composite is the presenter's, kept per control and part in its
    // slot of the record (stage C, 2.7); a control in no surface keeps none.
    detail::RecordingServices* const services = detail::recording_services_of(control);
    if (services == nullptr) {
        return false;
    }
    const double scale = (*services).recording_surface_scale();
    const double device_width = std::round(part.bounds.width * scale);
    const double device_height = std::round(part.bounds.height * scale);
    // Checked before the conversion: PartRaster::create refuses a side past
    // the bound in any case.
    const double largest = static_cast<double>(maximum_part_raster_side);
    if (!(device_width >= 1.0 && device_height >= 1.0 && device_width <= largest && device_height <= largest)) {
        return false;
    }
    const DeviceExtent extent{gui_forms::detail::saturating_cast<std::uint32_t>(device_width),
                              gui_forms::detail::saturating_cast<std::uint32_t>(device_height)};
    const std::string_view part_name = part.key.present() ? (*part.key.value()).part : std::string_view{};
    engine_light::LightPlaneRaster* const kept = (*services).recording_light_raster(control, part_name);
    if (kept == nullptr) {
        return false;
    }
    const std::shared_ptr<const PartRaster> raster =
        (*kept).composite(light.planes, light.down, light.drive, light.settings, extent, DeviceScale{scale});
    if (!raster) {
        return false;
    }
    if (clips.empty()) {
        draw_light_plane_raster(painter, part, raster);
        return true;
    }
    for (const Rect clip : clips) {
        painter.save();
        painter.clip_rect(clip);
        draw_light_plane_raster(painter, part, raster);
        painter.restore();
    }
    return true;
}

// paint_part with what it draws repeated under each of `clips` (N91). A
// pointed or profiled part, which cuts itself by clips of its own, is
// painted whole under each clip.
void paint_part_clipped(Painter& painter, const Control& control, const PartPaint& part,
                        const std::span<const Rect> clips) {
    // A bake carries the part's whole look; where it cannot be shown the
    // part goes on to its recipe.
    if (part.light_planes.present() && paint_light_plane_part(painter, control, part, clips)) {
        return;
    }
    // A content surface's frame is content: no theme, rule or high-contrast
    // recipe draws it.
    if (part.live_surface && part.role == PartRole::image) {
        paint_live_surface_part(painter, part, clips);
        return;
    }
    // Drawn in GUI.Forms' own theme in place of the application's (T4
    // theme variants): colours chosen against the other theme are not
    // applied, the part's own included.
    const bool suspended = control.application_colours_suspended();
    if (suspended && (part.authored_background.present() || part.authored_foreground.present())) {
        PartPaint plain = part;
        plain.authored_background.reset();
        plain.authored_foreground.reset();
        paint_part_clipped(painter, control, plain, clips);
        return;
    }
    const double length = pointed_length(part);
    if (length > 0.0 && paintable(part.bounds)) {
        if (clips.empty()) {
            paint_pointed_part(painter, control, part, length);
            return;
        }
        for (const Rect clip : clips) {
            painter.save();
            painter.clip_rect(clip);
            paint_pointed_part(painter, control, part, length);
            painter.restore();
        }
        return;
    }
    if (profiled(part) && paintable(part.bounds)) {
        if (clips.empty()) {
            paint_profiled_part(painter, control, part);
            return;
        }
        for (const Rect clip : clips) {
            painter.save();
            painter.clip_rect(clip);
            paint_profiled_part(painter, control, part);
            painter.restore();
        }
        return;
    }
    const Theme& theme = control.effective_theme();
    // The control's authored colours (Control::set_back_color and
    // set_fore_color) under the part's own: its own background fills every
    // ground, an inherited one every ground but a well.
    stxlib::Optional<Color> background = part.authored_background;
    if (background.absent() && !suspended) {
        background = control.back_color.read();
    }
    if (background.absent() && !suspended && part.role != PartRole::well) {
        background = control.ambient_back_color();
    }
    stxlib::Optional<Color> foreground = part.authored_foreground;
    if (foreground.absent() && !suspended) {
        foreground = control.ambient_fore_color();
    }
    const bool unchanged = background == part.authored_background && foreground == part.authored_foreground;
    if (unchanged) {
        theme.engine().paint_clipped(painter, control, part, clips);
        paint_primitive_accent_clipped(painter, control, part, clips);
        return;
    }
    PartPaint coloured = part;
    coloured.authored_background = background;
    coloured.authored_foreground = foreground;
    theme.engine().paint_clipped(painter, control, coloured, clips);
    paint_primitive_accent_clipped(painter, control, coloured, clips);
}

} // namespace

namespace {

// `part` drawn inside `inside` (PartPaint::inside): clipped to the inner
// contour of the outer part's material, resolved in the part's family and
// the outer part's states, where a leading corner is rounded; drawn as it
// is otherwise.
void paint_part_inside(Painter& painter, const detail::tracker::Record& record, const PartPaint& part,
                       const PartInside& inside) {
    const Control& control = detail::ControlTreeAccess::control_of(record);
    PartPaint drawn = part;
    drawn.inside.reset();
    const ControlVisualContext context = part_visual_context(control, inside.states);
    const ResolvedControlRecipe outer =
        control.effective_theme().resolve(control, part.family, context, inside.states, inside.part);
    const SurfaceMaterial& surface = outer.recipe().material;
    const double radius = surface.corner_radius;
    const MaterialCornerRadii corners =
        surface.corner_radii.value_or(MaterialCornerRadii{radius, radius, radius, radius});
    if (!(corners.top_left > 0.0 || corners.bottom_left > 0.0)) {
        detail::paint_part_of(painter, record, drawn);
        return;
    }
    const double line = surface.border.present() ? (*surface.border.value()).width : 0.0;
    const Rect bounds = inside.bounds;
    const Rect inner{bounds.x + line, bounds.y + line, std::max(0.0, bounds.width - 2.0 * line),
                     std::max(0.0, bounds.height - 2.0 * line)};
    const PaintCornerRadii clip{std::max(0.0, corners.top_left - line), std::max(0.0, corners.top_right - line),
                                std::max(0.0, corners.bottom_right - line),
                                std::max(0.0, corners.bottom_left - line)};
    // Restored in the body, not by a destructor: a painter's restore may
    // allocate (a recording painter) or refuse an unbalanced save, and a
    // destructor must neither. A throw from the drawing ends the paint.
    painter.save();
    painter.clip_rounded_rect_corners(inner, clip);
    detail::paint_part_of(painter, record, drawn);
    painter.restore();
}

} // namespace

void detail::paint_part_of(Painter& painter, const detail::tracker::Record& record, const PartPaint& part) {
    const PartInside* const inside = part.inside.value();
    if (inside != nullptr) {
        paint_part_inside(painter, record, part, *inside);
        return;
    }
    const Control& control = detail::ControlTreeAccess::control_of(record);
    // In a specification run the part is retained, not painted (stage B):
    // the test is here and never in paint_part_clipped, which the pointed
    // and profiled parts re-enter while presenting.
    if (detail::specified_part_stored(painter, control, part)) {
        return;
    }
    paint_part_clipped(painter, control, part, std::span<const Rect>{});
}

void detail::paint_text_part_at_of(Painter& painter, const detail::tracker::Record& record, PartPaint part,
                                   Point origin, double width) {
    const Control& control = detail::ControlTreeAccess::control_of(record);
    if (part.text.empty()) {
        return;
    }
    // The line box paint_text centres the text in: its height and ascent.
    const Size measured = part.measured_text.present() ? *part.measured_text.value()
                                             : painter.measure_text_utf8(unchecked_view(part.text), part.font);
    const double line_height = std::max(measured.height, part.font.size * 1.2);
    const double ascent = std::max(part.font.size, line_height * 0.82);
    part.alignment = PartTextAlignment::start;
    part.orientation = TextOrientation::horizontal;
    part.bounds = {origin.x, origin.y - ascent, std::max(width, measured.width), line_height};
    part.measured_text.set(measured);
    paint_part(painter, control, part);
}

namespace {

// A stock icon image or icon part (E10): drawn in the recipe's glyph colour,
// baked for the control's window, so dark schemes and high contrast follow.
// An icon part is dimmed while disabled, as an image icon is; an image part
// is content and drawn as given. False, drawing nothing, for any other part.
bool paint_stock_icon_part(Painter& painter, const Control& control, const PartPaint& part,
                           const ControlVisualRecipe& recipe, ControlVisualContext context) {
    if (!is_stock_icon_image(part.image)) {
        return false;
    }
    const bool disabled = context.surface == ControlSurfaceState::disabled;
    const double opacity = disabled ? 0.45 : 1.0;
    if (part.role == PartRole::glyph) {
        detail::paint_stock_glyph(painter, control, part.image, part.bounds, recipe.glyph, opacity);
        return true;
    }
    if (part.role != PartRole::icon && part.role != PartRole::image) {
        return false;
    }
    const double image_opacity = part.role == PartRole::icon ? opacity : 1.0;
    paint_stock_icon(painter, control, part.image, part.bounds, recipe.glyph, image_opacity);
    return true;
}

} // namespace

namespace {

// The window's styled-recipe slot (SurfaceRoot::borrow_engine_paint_recipe),
// lent for one part's paint and returned when it ends; null without a
// window or while lent.
struct LentPaintRecipe final {
    const SurfaceRoot* window{};
    ControlVisualRecipe* slot{};

    explicit LentPaintRecipe(const SurfaceRoot* owner) noexcept
        : window(owner), slot(owner != nullptr ? detail::SurfaceEngineAccess::borrow_paint_recipe(*owner) : nullptr) {}
    LentPaintRecipe(const LentPaintRecipe&) = delete;
    LentPaintRecipe& operator=(const LentPaintRecipe&) = delete;
    LentPaintRecipe(LentPaintRecipe&&) = delete;
    LentPaintRecipe& operator=(LentPaintRecipe&&) = delete;
    ~LentPaintRecipe() {
        if (slot != nullptr) {
            detail::SurfaceEngineAccess::return_paint_recipe(*window);
        }
    }
};

} // namespace

void paint_part_with_built_in_recipe(Painter& painter, const Control& control, const PartPaint& part,
                                     const SurfaceMaterial* resolved_material) {
    if (!paintable(part.bounds)) {
        return;
    }
    const ControlVisualContext context = part_visual_context(control, part.states);
    const Theme& theme = control.effective_theme();
    // The control's recipe fields (T3 P6f) in the part's states: a label
    // part takes the control's text colour, or its own where a rule names
    // the part.
    const std::string_view part_name = part.key.present() ? (*part.key.value()).part : std::string_view{};
    const ResolvedControlRecipe resolved = part.role == PartRole::actuator
        ? detail::actuator_ink(control, part.family, context, part.states, part_name, part.control_type)
        : theme.resolve(control, part.family, context, part.states, part_name, part.control_type);
    const ControlVisualRecipe& recipe = resolved.recipe();
    if (part.role == PartRole::shadow) {
        paint_overlay_shadow(painter, part, recipe, theme.overlay_shadow(context.high_contrast));
        return;
    }
    // The control's own outer focus ring stands down where the window
    // draws the ring over the overlay plane (gui-study item 26): the
    // window's ring is the only outer ring. That ring is the focus part
    // named `focus`, or one painted with no key. An inner cue, a keyed
    // focus part of another name (`row_focus`, `cell_focus`, `tab_focus`,
    // `item_focus` and their kind), shows which item inside the control
    // has focus and still draws, resolved above by its own name: a rule
    // naming it (`::part(row-focus)`) sets its outline fields
    // (engine/theme_rules/focus_cue_parts.hpp) over the family's.
    if (part.role == PartRole::focus && (part_name.empty() || part_name == "focus") &&
        window_draws_focus_ring(control)) {
        return;
    }
    if (part.role == PartRole::focus && context.focused && recipe.focus_width > 0.0) {
        // A focus cue whose sheet sets a focus mark (RecipeField::
        // focus_mark_width) marks the keyboard position with a bar at
        // its leading edge in place of its ring. An explicit outline,
        // dotted focus and forced colours keep the ring.
        const bool marked = recipe.focus_mark_width > 0.0;
        if (marked && !context.high_contrast && !recipe.authored_focus_outline && !recipe.dotted_focus) {
            const double width = std::min(part.bounds.width, recipe.focus_mark_width);
            const bool mirrored = control.effective_layout_direction() == LayoutDirection::right_to_left;
            const double x = mirrored ? part.bounds.right() - width : part.bounds.x;
            const double inset = std::min(recipe.focus_mark_inset, part.bounds.height * recipe.focus_mark_share);
            const Rect mark{x, part.bounds.y + inset, width, part.bounds.height - 2.0 * inset};
            painter.fill_rect(mark, recipe.focus_ring);
            return;
        }
    }
    // Authored colours (owner decision T4-1) stand in a copy of the recipe,
    // made only for a part that carries them, and never in high contrast;
    // so does the engine's resolved material, made only for a part that has
    // one.
    const bool authored = (part.authored_background.present() || part.authored_foreground.present()) && !context.high_contrast;
    const bool resolved_ground = resolved_material != nullptr;
    // A region or a caption is normally transparent. Keep the
    // rule's explicit ground under the text, including on an oversized
    // region whose material is drawn directly instead of from a bake.
    const bool named_ground = part.role == PartRole::caption || part.role == PartRole::region;
    if (resolved_ground && named_ground && !context.high_contrast) {
        paint_surface_material(painter, part.bounds, *resolved_material);
    }
    bool opaque_face = false;
    if (authored || resolved_ground) {
        // The styled recipe goes in the window's slot, whose vectors keep
        // their capacity from the last paint: a repaint copies into them
        // and allocates nothing (retained mode). Without a window, or with
        // the slot lent, into a copy of the part's own.
        const SurfaceRoot* const window = control.attached_surface_root();
        const LentPaintRecipe lent{window};
        ControlVisualRecipe* const slot = lent.slot;
        std::optional<ControlVisualRecipe> own{};
        if (slot != nullptr) {
            *slot = recipe;
        } else {
            own.emplace(recipe);
        }
        ControlVisualRecipe& styled = slot != nullptr ? *slot : *own;
        if (resolved_ground) {
            styled.material = *resolved_material;
        }
        const bool disabled = context.surface == ControlSurfaceState::disabled;
        if (authored) {
            apply_authored_colours(part, disabled, resolved.important_text(), resolved.important_glyph(), styled);
        }
        if (!paint_stock_icon_part(painter, control, part, styled, context)) {
            paint_part_from_recipe(painter, part, styled, context);
        }
        opaque_face = opaque_surface_part(part, styled.material);
    } else {
        if (!paint_stock_icon_part(painter, control, part, recipe, context)) {
            paint_part_from_recipe(painter, part, recipe, context);
        }
        opaque_face = opaque_surface_part(part, recipe.material);
    }
    // An opaque engine face (owner, 2026-11-05): what lies beneath it, a
    // window's backdrop included, need not be painted. The window keeps the
    // cover only when the face was drawn untranslated and unclipped.
    if (opaque_face) {
        // Through the root's presenting services (stage C, 2.7).
        detail::RecordingServices* const services = detail::recording_services_of(control);
        if (services != nullptr) {
            (*services).recording_report_cover(control, painter, part.bounds);
        }
    }
    if (part.accent.absent() || !surface_role(part.role)) {
        return;
    }
    // Provisional accent (design language §8.5): the ramp colour, which
    // carries its own translucency, laid over the part's material in the
    // part's shape. T4 replaces this with the engine's tint.
    const Color tint = theme.accent(*part.accent.value());
    const double radius = part_corner_radius(part, recipe);
    painter.fill_rounded_rect(part.bounds, radius, tint);
}

bool window_draws_focus_ring(const Control& control) noexcept {
    const SurfaceRoot* const window = control.attached_surface_root();
    const bool drawn = window != nullptr && detail::SurfaceEngineAccess::draws_focus_ring(*window);
    return drawn;
}

void paint_part_from_recipe(Painter& painter, const PartPaint& part,
                            const ControlVisualRecipe& recipe, ControlVisualContext context) {
    if (!paintable(part.bounds)) {
        return;
    }
    const bool disabled = context.surface == ControlSurfaceState::disabled;
    switch (part.role) {
    case PartRole::region:
    case PartRole::shadow:
    case PartRole::edge:
    case PartRole::perimeter:
    case PartRole::sheen:
    case PartRole::count:
        // The built-in recipe has no paint of its own for these (a shadow is
        // painted by paint_part_with_built_in_recipe; count is no role).
        return;
    case PartRole::fill:
        if (part.content_color.present()) {
            paint_content_color(painter, part, *part.content_color.value());
            return;
        }
        paint_surface(painter, part, recipe);
        return;
    case PartRole::face:
    case PartRole::well:
    case PartRole::track:
    case PartRole::thumb:
    case PartRole::actuator:
    case PartRole::chip:
    case PartRole::cap:
    case PartRole::activity:
    case PartRole::selection:
    case PartRole::drop:
    case PartRole::validation:
    case PartRole::plot:
    case PartRole::legend:
    case PartRole::color_scale:
    case PartRole::node:
    case PartRole::header:
    case PartRole::port:
    case PartRole::lamp:
    case PartRole::marquee:
        paint_surface(painter, part, recipe);
        return;
    case PartRole::indicator:
    case PartRole::trace:
    case PartRole::marker:
    case PartRole::series:
    case PartRole::glyph:
        if (part.mark == PartMark::none) {
            paint_surface(painter, part, recipe);
        } else {
            paint_mark(painter, part, recipe);
        }
        return;
    case PartRole::keyline:
    case PartRole::divider:
    case PartRole::seam:
    case PartRole::graticule:
    case PartRole::axis:
    case PartRole::tick:
    case PartRole::grid_major:
    case PartRole::grid_minor:
    case PartRole::crosshair:
    case PartRole::link:
        paint_rule(painter, part.bounds, recipe);
        return;
    case PartRole::arc:
        paint_arc(painter, part, recipe, context);
        return;
    case PartRole::needle:
        paint_needle(painter, part, recipe);
        return;
    case PartRole::beak:
        paint_beak(painter, part, recipe);
        return;
    case PartRole::scrim:
        // A scrim is drawn in its colour as given, disabled or not.
        painter.fill_rect(part.bounds, recipe.scrim);
        return;
    case PartRole::grip: {
        PartPaint dots = part;
        dots.mark = PartMark::grip_dots;
        paint_mark(painter, dots, recipe);
        return;
    }
    case PartRole::caption:
    case PartRole::label:
    case PartRole::content:
    case PartRole::tick_label:
    case PartRole::legend_entry:
    case PartRole::annotation:
        // The recipe is resolved in the disabled state, so its text is the
        // theme's own disabled text (owner ruling, 2026-11-02).
        // A secondary text is drawn in the muted ink; disabled text of either
        // tone is the disabled recipe's text.
        {
            const Color ink = part.tone == PartTextTone::secondary && !disabled ? recipe.muted_text : recipe.text;
            const ControlTextShadow* const shadow = context.high_contrast ? nullptr : recipe.text_shadow.value();
            if (part.text_angle != 0.0) {
                paint_rotated_text(painter, part, ink, shadow);
            } else {
                paint_text(painter, part, ink, shadow);
            }
        }
        return;
    case PartRole::icon:
        if (part.image.value != 0U) {
            painter.draw_image(part.image, part.bounds, disabled ? 0.45 : 1.0);
        }
        return;
    case PartRole::image:
        // Content, drawn exactly as given, disabled or not (GIVEN H1-1): a
        // picture the control rendered at the display scale, else an image.
        if (part.raster) {
            painter.draw_part_raster(part.raster, Point{part.bounds.x, part.bounds.y}, 1.0);
        } else if (part.image.value != 0U) {
            painter.draw_image(part.image, part.bounds, 1.0);
        }
        return;
    case PartRole::caret:
        painter.fill_rect({part.bounds.x, part.bounds.y, std::max(1.0, part.bounds.width),
                           part.bounds.height}, recipe.text);
        return;
    case PartRole::disclosure:
        paint_mark(painter, part, recipe);
        return;
    case PartRole::focus:
        if (context.focused) {
            paint_focus_ring(painter, part.bounds, recipe, part_corner_radius(part, recipe));
        }
        return;
    case PartRole::preselect:
        if (context.defaulted) {
            paint_preselect(painter, part.bounds, recipe, part_corner_radius(part, recipe));
        }
        return;
    }
    // A role outside the enumeration paints nothing.
    return;
}

#if GUI_FORMS_CHECKED_BORROWS
namespace {

// The innermost paint scope on this thread, or null outside any paint call.
// Each thread paints its own windows, so the stack is per thread.
thread_local const detail::PaintScope* innermost_paint_scope = nullptr;

} // namespace

detail::PaintScope::PaintScope() noexcept : scope_(), outer_(innermost_paint_scope) {
    innermost_paint_scope = this;
}

detail::PaintScope::~PaintScope() {
    innermost_paint_scope = outer_;
}

BorrowedText detail::PaintScope::lend_text(std::string_view text) const {
    const BorrowedText lent = scope_.lend_text(text);
    return lent;
}

BorrowedText lend_paint_text(std::string_view text GUI_FORMS_LIFETIMEBOUND) {
    const detail::PaintScope* const scope = innermost_paint_scope;
    if (scope == nullptr) {
        // No paint call to tie the text to: an empty stamp, which every
        // check accepts.
        const BorrowedText untracked(text.data(), text.size(), detail::BorrowStamp{});
        return untracked;
    }
    const BorrowedText lent = (*scope).lend_text(text);
    return lent;
}
#endif

} // namespace gui_forms
