#include <stxlib/require.hpp>
// The window outer band (owner, 2026-11-08; the active border study,
// section 2.2, and the owner's answers of 2026-11-07). See
// gui_forms/presentation/band/window_band.hpp for the contract.
//
// The main sequence: Window::declare_band, set_band_appearance and
// report_native_window_state record what the application and host ask; every
// change, and every change of what the band depends on (theme, scale,
// presentation, occlusion), goes through SurfaceRoot::refresh_band, which
// resolves the reserved width and the drawn colour and applies the one
// consequence each needs: a layout for a new reserved width, damage of the
// four strips for a new colour. paint_band draws the strips last in each
// paint; band_flash_due drives a flash or a cycle.

#include "../../collections/array.hpp"
#include "surface_root_band_shared.hpp"
#include "../focus_ring/focus_ring_glints.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"

#include "gui_forms/control/active_border/active_border.hpp"
#include "gui_forms/host/services/host_services.hpp"
#include "gui_forms/surface_material/material_fill_layer/material_fill_layer.hpp"
#include "gui_forms/surface_material/painting/surface_material_painting.hpp"
#include "gui_forms/surface_material/types/surface_material_types.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/diagnostics/invalidation_overlay/invalidation_overlay.hpp"
#include "gui_forms/paint_framebuffer.hpp"
#include "gui_forms/types/damage_region/damage_region.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "stxlib/rounding.hpp"
#include "../../display/chunk/display_chunk.hpp"
#include "../../display/paint_list/direct_emission.hpp"
#include "../../display/recording_painter/recording_painter.hpp"
#include "../../failure/fail_fast.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <numbers>
#include <optional>
#include <stxlib/inline_vector.hpp>
#include <stxlib/optional.hpp>
#include <span>
#include <stdexcept>
#include <utility>

namespace gui_forms {

// The flash wake's target: the window whose band changes phase.
struct SurfaceRoot::BandFlashWake final {
    SurfaceRoot* root{};

    void operator()(FrameTime now) const { (*root).band_flash_due(now); }
};

namespace {

// The width a band takes when neither the window nor its theme gives one.
constexpr double default_band_width = 1.0;

constexpr Color transparent_colour = Color::rgba(0, 0, 0, 0);

// A flash's half period at `frequency` cycles a second. The limiter
// (limited_band_motion) moves only at minimum_active_border_frequency or
// faster; the bound is applied again before the conversion, so the half
// period is at most 30 seconds and always within the clock's ticks
// (A-gf-core-16-F1).
FrameInterval band_flash_half_period(double frequency) noexcept {
    const double bounded = frequency >= minimum_active_border_frequency ? frequency : minimum_active_border_frequency;
    const std::chrono::duration<double> seconds(0.5 / bounded);
    const FrameInterval interval = std::chrono::ceil<FrameInterval>(seconds);
    return interval;
}

// The interval between a cycle's frames.
FrameInterval band_cycle_interval() noexcept {
    const std::chrono::duration<double> seconds(1.0 / band_cycling_frames_per_second);
    const FrameInterval interval = std::chrono::ceil<FrameInterval>(seconds);
    return interval;
}

// The first frame after `now` of a cycle or sweep that began at `start`,
// on its own grid of band_cycle_interval: a wake taken early (inside a
// refresh another motion shares) or late keeps the band's rate, where
// now + interval would drift by each wake's offset.
FrameTime next_band_step(FrameTime start, FrameTime now) noexcept {
    const FrameInterval step = band_cycle_interval();
    if (step <= FrameInterval::zero() || now < start) {
        return now + step;
    }
    const FrameInterval::rep taken = (now - start) / step;
    const FrameTime next = start + step * (taken + 1);
    return next;
}

bool uniform_edges(const Insets& widths) noexcept {
    const bool uniform = widths.left == widths.top && widths.top == widths.right && widths.right == widths.bottom;
    return uniform;
}

// Each edge of `asked` snapped at `scale`; an edge of 0 stays 0.
Insets snapped_band_edges(const Insets& asked, double scale) noexcept {
    const Insets snapped{snapped_band_width(std::min(asked.left, maximum_band_width), scale),
                         snapped_band_width(std::min(asked.top, maximum_band_width), scale),
                         snapped_band_width(std::min(asked.right, maximum_band_width), scale),
                         snapped_band_width(std::min(asked.bottom, maximum_band_width), scale)};
    return snapped;
}

// Each edge that has a width widened to `minimum`.
Insets widened_band_edges(const Insets& asked, double minimum) noexcept {
    Insets widened = asked;
    if (widened.left > 0.0) {
        widened.left = std::max(widened.left, minimum);
    }
    if (widened.top > 0.0) {
        widened.top = std::max(widened.top, minimum);
    }
    if (widened.right > 0.0) {
        widened.right = std::max(widened.right, minimum);
    }
    if (widened.bottom > 0.0) {
        widened.bottom = std::max(widened.bottom, minimum);
    }
    return widened;
}

// The four strips of a band `widths` wide inside a client area of
// `client`: top and bottom full width, left and right between them. A
// strip is empty on an edge without width and on an axis the band covers.
std::array<Rect, 4> band_strips(Size client, const Insets& widths) noexcept {
    const double top = std::min(widths.top, client.height);
    const double bottom = std::min(widths.bottom, client.height);
    const double down = std::max(client.height - widths.top - widths.bottom, 0.0);
    const std::array<Rect, 4> strips{
        Rect{0.0, 0.0, client.width, top},
        Rect{0.0, std::max(client.height - widths.bottom, 0.0), client.width, bottom},
        Rect{0.0, widths.top, std::min(widths.left, client.width), down},
        Rect{std::max(client.width - widths.right, 0.0), widths.top, std::min(widths.right, client.width), down},
    };
    return strips;
}

// The lit colour a role names, while the application gives none.
Color role_colour(WindowBandColourRole role, const BandDeclaration& themed, const ControlVisualRecipe& recipe,
                  const BasicControlStyle& style) noexcept {
    switch (role) {
    case WindowBandColourRole::theme: return themed.lit_colour.value_or(recipe.focus_ring);
    case WindowBandColourRole::focus: return recipe.focus_ring;
    case WindowBandColourRole::accent: return style.accent;
    case WindowBandColourRole::accent_light: return style.accent_light;
    case WindowBandColourRole::text: return style.text;
    case WindowBandColourRole::border: return style.border;
    }
    // A role outside the enumeration (refused on input) takes the theme's.
    return themed.lit_colour.value_or(recipe.focus_ring);
}

// The motion the engine limiter allows (resolve_active_border, the control
// border's: the red flash rule, rest under suppressed motion) for a band
// asked to flash or cycle between `lit` and `rest` at `frequency`, further
// lowered to maximum_band_frequency.
ActiveBorderPose limited_band_motion(Color lit, Color rest, ActiveBorderMotion motion, double frequency,
                                     bool suppressed) noexcept {
    ActiveBorder asked{};
    asked.colour.set(lit);
    asked.alternate.set(rest);
    asked.motion = motion;
    asked.frequency = frequency;
    ActiveBorderConditions conditions{};
    conditions.rest = suppressed;
    ActiveBorderPose pose = resolve_active_border(asked, conditions);
    pose.frequency = std::min(pose.frequency, maximum_band_frequency);
    return pose;
}

// What the band resolves to now (SurfaceRoot::refresh_band).
struct ResolvedBand final {
    Insets reserved{};
    Color rest{transparent_colour};
    Color lit{transparent_colour};
    detail::BandMotion motion{detail::BandMotion::still};
    [[nodiscard]] bool flashing() const noexcept { return motion == detail::BandMotion::flashing; }
    [[nodiscard]] bool cycling() const noexcept { return motion == detail::BandMotion::cycling; }
    [[nodiscard]] bool moving() const noexcept { return motion == detail::BandMotion::moving; }
    double frequency{};
    bool textured{};
    WindowBandState drawn_state{WindowBandState::rest};
};

bool moving_state(WindowBandState state) noexcept {
    const bool moving = state == WindowBandState::sweeping;
    return moving;
}

// The band's centre line as a path: the rectangle `rect` with each corner
// rounded by its radius in `radii` (0 keeps it square), clockwise from the
// end of the top-left corner, closed. Sized for its largest case: a move,
// four corners and a close; an arc takes three points.
struct BandOutline final {
    stx::Array<PaintPathVerb, 6> verbs{};
    stx::Array<Point, 13> points{};
    std::size_t verb_count{};
    std::size_t point_count{};

    // One move, exactly four line/arc choices and one close. A corner
    // contributes at most three points, hence 1 + 4 * 3 slots suffice.
    void append(PaintPathVerb verb) {
        stx::View<PaintPathVerb> cursor = verbs.mutable_view();
        STXLIB_REQUIRE(cursor.take(verb_count).has_value(), "band outline verb count");
        PaintPathVerb* const slot = cursor.peek();
        STXLIB_REQUIRE(slot != nullptr, "band outline verb capacity");
        *slot = verb;
        ++verb_count;
    }
    void append(Point point) {
        stx::View<Point> cursor = points.mutable_view();
        STXLIB_REQUIRE(cursor.take(point_count).has_value(), "band outline point count");
        Point* const slot = cursor.peek();
        STXLIB_REQUIRE(slot != nullptr, "band outline point capacity");
        *slot = point;
        ++point_count;
    }

    [[nodiscard]] PaintPathView view() const& noexcept {
        const PaintPathView path{std::span<const PaintPathVerb>(verbs.data(), verb_count),
                                 std::span<const Point>(points.data(), point_count)};
        return path;
    }
    PaintPathView view() const&& = delete;
};

// Appends a corner of the outline: a straight line to `corner` for a
// radius of 0, else a quarter arc about `centre` from `start_degrees`
// (clockwise, y down, from +x).
void append_outline_corner(BandOutline& outline, Point corner, Point centre, double radius, double start_degrees) {
    if (radius <= 0.0) {
        outline.append(PaintPathVerb::line_to);
        outline.append(corner);
        return;
    }
    outline.append(PaintPathVerb::arc_to);
    outline.append(centre);
    outline.append(Point{radius, radius});
    outline.append(Point{start_degrees, 90.0});
}

void fill_band_outline(Rect rect, PaintCornerRadii radii, BandOutline& outline) {
    const double right = rect.x + rect.width;
    const double bottom = rect.y + rect.height;
    outline.verb_count = 0U;
    outline.point_count = 0U;
    outline.append(PaintPathVerb::move_to);
    outline.append(Point{rect.x + radii.top_left, rect.y});
    append_outline_corner(outline, Point{right, rect.y}, Point{right - radii.top_right, rect.y + radii.top_right},
                          radii.top_right, -90.0);
    append_outline_corner(outline, Point{right, bottom},
                          Point{right - radii.bottom_right, bottom - radii.bottom_right}, radii.bottom_right, 0.0);
    append_outline_corner(outline, Point{rect.x, bottom}, Point{rect.x + radii.bottom_left, bottom - radii.bottom_left},
                          radii.bottom_left, 90.0);
    append_outline_corner(outline, Point{rect.x, rect.y}, Point{rect.x + radii.top_left, rect.y + radii.top_left},
                          radii.top_left, 180.0);
    outline.append(PaintPathVerb::close);
}

// The radii of the band's centre line, half the band's `width` in from the
// client area's edge: the host's radius less that half on each rounded
// corner (the top ones stay square below a title bar), no more than half
// the line's shorter side; all 0 when the corners are not rounded.
PaintCornerRadii band_centre_radii(const WindowCornerReport& corners, double width, Size line) noexcept {
    PaintCornerRadii radii{};
    if (corners.shape != WindowCornerShape::rounded || corners.radius <= 0.0) {
        return radii;
    }
    const double limit = std::max(std::min(line.width, line.height) * 0.5, 0.0);
    const double radius = std::min(std::max(corners.radius - width * 0.5, 0.0), limit);
    radii.bottom_right = radius;
    radii.bottom_left = radius;
    if (!corners.top_square) {
        radii.top_left = radius;
        radii.top_right = radius;
    }
    return radii;
}

// The band outline (fill_band_outline's path) as its eight pieces in
// order: the top, right, bottom and left straight runs, each followed by
// its clockwise corner. A straight piece runs from `from` to `to`; a
// corner's `box` is its arc's square. `length` is each piece's, `total`
// the outline's.
struct OutlinePiece final {
    double length{};
    Point from{};
    Point to{};
    Rect box{};
    bool corner{};
};
struct OutlinePieces final {
    std::array<OutlinePiece, 8> pieces{};
    double total{};
};

constexpr std::size_t maximum_glint_areas = 16U;
using GlintAreas = stxlib::InlineVector<Rect, maximum_glint_areas>;

OutlinePiece straight_piece(Point from, Point to) noexcept {
    OutlinePiece piece{};
    piece.from = from;
    piece.to = to;
    piece.length = std::abs(to.x - from.x) + std::abs(to.y - from.y);
    return piece;
}

OutlinePiece corner_piece(Point centre, double radius) noexcept {
    OutlinePiece piece{};
    piece.corner = true;
    piece.length = radius * std::numbers::pi * 0.5;
    piece.box = Rect{centre.x - radius, centre.y - radius, radius * 2.0, radius * 2.0};
    return piece;
}

OutlinePieces outline_pieces(Rect line, PaintCornerRadii radii) noexcept {
    const double right = line.x + line.width;
    const double bottom = line.y + line.height;
    OutlinePieces outline{};
    outline.pieces = {
        straight_piece(Point{line.x + radii.top_left, line.y}, Point{right - radii.top_right, line.y}),
        corner_piece(Point{right - radii.top_right, line.y + radii.top_right}, radii.top_right),
        straight_piece(Point{right, line.y + radii.top_right}, Point{right, bottom - radii.bottom_right}),
        corner_piece(Point{right - radii.bottom_right, bottom - radii.bottom_right}, radii.bottom_right),
        straight_piece(Point{right - radii.bottom_right, bottom}, Point{line.x + radii.bottom_left, bottom}),
        corner_piece(Point{line.x + radii.bottom_left, bottom - radii.bottom_left}, radii.bottom_left),
        straight_piece(Point{line.x, bottom - radii.bottom_left}, Point{line.x, line.y + radii.top_left}),
        corner_piece(Point{line.x + radii.top_left, line.y + radii.top_left}, radii.top_left),
    };
    for (const OutlinePiece& piece : outline.pieces) {
        outline.total += piece.length;
    }
    return outline;
}

// The point `distance` along the straight `piece` from its start.
Point along_piece(const OutlinePiece& piece, double distance) noexcept {
    const double share = piece.length > 0.0 ? distance / piece.length : 0.0;
    const Point point{piece.from.x + (piece.to.x - piece.from.x) * share,
                      piece.from.y + (piece.to.y - piece.from.y) * share};
    return point;
}

// Appends to `covered` (a push past maximum_glint_areas refuses) the
// rectangles the outline's part between fractions `from` and `to` (from <=
// to, both in [0, 1]) covers, each grown by `pad`: a straight run's
// covered stretch, a corner's whole square.
void add_outline_span(const OutlinePieces& outline, double from, double to, double pad,
                      GlintAreas& covered) noexcept {
    const double first = from * outline.total;
    const double last = to * outline.total;
    double reached = 0.0;
    for (const OutlinePiece& piece : outline.pieces) {
        const double begins = reached;
        const double ends = reached + piece.length;
        reached = ends;
        const double low = std::max(first, begins);
        const double high = std::min(last, ends);
        if (high < low || piece.length <= 0.0) {
            continue;
        }
        Rect area = piece.box;
        if (!piece.corner) {
            const Point start = along_piece(piece, low - begins);
            const Point end = along_piece(piece, high - begins);
            area = Rect{std::min(start.x, end.x), std::min(start.y, end.y), std::abs(end.x - start.x),
                        std::abs(end.y - start.y)};
        }
        const Rect grown{area.x - pad, area.y - pad, area.width + pad * 2.0, area.height + pad * 2.0};
        static_cast<void>(covered.push(grown));
    }
}

bool any_radius(PaintCornerRadii radii) noexcept {
    const bool any = radii.top_left > 0.0 || radii.top_right > 0.0 || radii.bottom_right > 0.0 ||
                     radii.bottom_left > 0.0;
    return any;
}

// `from` moved `share` of the way to `to`, channel by channel.
Color mixed_colour(Color from, Color to, double share) noexcept {
    const double keep = 1.0 - share;
    const Color colour{
        static_cast<std::uint8_t>(stxlib::round_to_i64_saturated(from.red * keep + to.red * share)),
        static_cast<std::uint8_t>(stxlib::round_to_i64_saturated(from.green * keep + to.green * share)),
        static_cast<std::uint8_t>(stxlib::round_to_i64_saturated(from.blue * keep + to.blue * share)),
        static_cast<std::uint8_t>(stxlib::round_to_i64_saturated(from.alpha * keep + to.alpha * share))};
    return colour;
}

// A stroke of the band's outline (or of its rounded centre line) as a
// shape item: its geometry from the path, its bounds the path's grown by
// the stroke's width (round joins and caps reach half of it).
void emit_band_stroke(detail::PaintListWriter& writer, const detail::PaintPlacement& placement, PaintPathView path,
                      const StrokeStyle& style) {
    detail::ShapePayload shape{};
    shape.geometry.outline = detail::PaintOutline::path;
    shape.geometry.verbs.assign(path.verbs.begin(), path.verbs.end());
    shape.geometry.points.assign(path.points.begin(), path.points.end());
    const Rect outline = paint_path_bounds(path);
    shape.geometry.rect = outline;
    shape.stroked = true;
    shape.stroke = style;
    const Rect bounds{outline.x - style.width, outline.y - style.width, outline.width + 2.0 * style.width,
                      outline.height + 2.0 * style.width};
    static_cast<void>(writer.emit_shape(placement, bounds, std::move(shape)));
}

Color with_alpha_share(Color colour, double share) noexcept {
    const double alpha = std::clamp(static_cast<double>(colour.alpha) * share, 0.0, 255.0);
    Color shaded = colour;
    shaded.alpha = static_cast<std::uint8_t>(stxlib::round_to_i64_saturated(alpha));
    return shaded;
}

// The band's pattern as items: paint_band_pattern's strokes, in its order,
// from the band's rest and lit colours, whether it moves and its phase.
void write_band_pattern(detail::PaintListWriter& writer, const detail::PaintPlacement& placement, PaintPathView outline,
                        double width, Color rest, Color lit, bool moving, double motion_phase) {
    StrokeStyle base{};
    base.width = width;
    base.join = StrokeJoin::round;
    if (!moving) {
        base.color = mixed_colour(rest, lit, band_still_tint);
        if (base.color.alpha != 0U) {
            emit_band_stroke(writer, placement, outline, base);
        }
        return;
    }
    if (rest.alpha != 0U) {
        base.color = rest;
        emit_band_stroke(writer, placement, outline, base);
    }
    constexpr stx::Array<double, 3> lengths{1.0, 2.0 / 3.0, 1.0 / 3.0};
    constexpr std::array<double, 3> shares{0.35, 0.6, 1.0};
    StrokeStyle glint = base;
    glint.cap = StrokeCap::round;
    std::size_t next_lengths_position = 0;
    for (const double& lengths_item : lengths.view()) {
        const std::size_t layer = next_lengths_position;
        ++next_lengths_position;
        const double length = band_glint_fraction * lengths_item;
        glint.color = with_alpha_share(lit, shares[layer]);
        glint.trim = StrokeTrim{0.0, length, motion_phase - length};
        emit_band_stroke(writer, placement, outline, glint);
    }
}

} // namespace

double snapped_band_width(double width, double scale) noexcept {
    if (!std::isfinite(width) || width <= 0.0 || !std::isfinite(scale) || scale <= 0.0) {
        return 0.0;
    }
    const double device = std::max(std::round(width * scale), 1.0);
    const double snapped = device / scale;
    return snapped;
}

// --- The surface side -------------------------------------------------------

Rect SurfaceRoot::content_rect() const noexcept {
    const Insets& band = band_.reserved;
    const double width = std::max(client_extent_.width() - band.left - band.right, 0.0);
    const double height = std::max(client_extent_.height() - band.top - band.bottom, 0.0);
    const Rect content{band.left, band.top, width, height};
    return content;
}

bool SurfaceRoot::band_contains(Point position) const noexcept {
    if (!any_edge(band_.reserved)) {
        return false;
    }
    const Rect client{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    const bool in_client = client.contains(position);
    const bool in_content = content_rect().contains(position);
    return in_client && !in_content;
}

std::array<Rect, 4> SurfaceRoot::band_reach_strips(Insets widths) const noexcept {
    // A rounded band's corners reach in by their radius: the corner squares
    // are taken whole.
    Insets reach = widths;
    if (band_.corners.shape == WindowCornerShape::rounded) {
        const double radius = band_.corners.radius;
        reach = Insets{std::max(widths.left, radius), std::max(widths.top, radius), std::max(widths.right, radius),
                       std::max(widths.bottom, radius)};
    }
    const std::array<Rect, 4> strips = band_strips(client_extent_.size(), reach);
    return strips;
}

void SurfaceRoot::damage_band_strips(Insets widths) {
    // Every change of what the strips draw passes here: the rendered strips
    // are stale.
    ++band_generation_;
    if (!any_edge(widths)) {
        return;
    }
    const std::array<Rect, 4> strips = band_reach_strips(widths);
    damage_band_areas(strips);
}

void SurfaceRoot::damage_band_glint(const double from_phase, const double to_phase) {
    ++band_generation_;
    const Insets& widths = band_.reserved;
    if (!any_edge(widths)) {
        return;
    }
    // The glint lies behind its head over band_glint_fraction of the
    // outline: from the old tail to the new head, forward.
    double advance = to_phase - from_phase;
    advance = advance - std::floor(advance);
    const double span = advance + band_glint_fraction;
    if (!(span < 1.0)) {
        damage_band_strips(widths);
        return;
    }
    const double width = widths.left;
    const double half = width * 0.5;
    const Rect line{half, half, std::max(client_extent_.width() - width, 0.0),
                    std::max(client_extent_.height() - width, 0.0)};
    const PaintCornerRadii radii = band_centre_radii(band_.corners, width, Size{line.width, line.height});
    const OutlinePieces pieces = outline_pieces(line, radii);
    // Half the stroke, its round caps and a device pixel of anti-aliasing
    // either side (at the scale's smallest, a whole logical unit).
    const double pad = half + 1.0 + (scale_ > 0.0 ? 1.0 / scale_ : 1.0);
    double start = to_phase - span;
    start = start - std::floor(start);
    GlintAreas covered{};
    add_outline_span(pieces, start, std::min(start + span, 1.0), pad, covered);
    if (start + span > 1.0) {
        add_outline_span(pieces, 0.0, start + span - 1.0, pad, covered);
    }
    // Each covered piece cut to the strips it lies in: only band pixels.
    const std::array<Rect, 4> strips = band_reach_strips(widths);
    stxlib::InlineVector<Rect, maximum_glint_areas * 4U> areas{};
    for (const Rect& piece : covered) {
        for (const Rect& strip : strips) {
            const Rect area = Rect::intersection(piece, strip);
            if (!area.empty()) {
                static_cast<void>(areas.push(area));
            }
        }
    }
    damage_band_areas(std::span<const Rect>(areas.begin(), areas.count()));
}

void SurfaceRoot::damage_band_areas(const std::span<const Rect> areas) {
    if (band_composed_at_present()) {
        // Composed at present time (owner ruling, 2026-12-04): nothing is
        // painted; the host presents the areas again from its raster.
        for (const Rect& area : areas) {
            if (!area.empty()) {
                band_presentation_.add(area);
            }
        }
        request_paint_wake();
        return;
    }
    for (const Rect& area : areas) {
        if (!area.empty()) {
            add_damage(area, PaintPlane::overlay);
        }
    }
    touch_paint();
}

void SurfaceRoot::refresh_band() {
    // What the strips draw may change here (a texture, the corners): the
    // strips rendered for present time are stale.
    ++band_generation_;
    const Window* const window = root_ ? (*root_).attached_window() : nullptr;
    if (window == nullptr || theme_ == nullptr) {
        return;
    }
    ResolvedBand resolved{};
    const bool hidden = band_.full_screen && band_.options.full_screen == WindowBandFullScreen::hides;
    if (band_.declared && !hidden) {
        const BandDeclaration themed = (*theme_).window_band(*window);
        ControlVisualContext context;
        context.high_contrast = presentation_settings().high_contrast;
        context.dark = presentation_settings().colour_scheme == ColourScheme::dark;
        context.host_high_contrast = shown_host_high_contrast();
        const ControlVisualRecipe& recipe = (*theme_).resolve(ControlVisualRole::window, context);
        Insets asked{};
        if (band_.options.edges.present()) {
            const WindowBandEdges& edges = (*band_.options.edges.value());
            asked = Insets{edges.left, edges.top, edges.right, edges.bottom};
        } else {
            double uniform = default_band_width;
            const double* const themed_width = themed.width.value();
            if (themed_width != nullptr && *themed_width > 0.0) {
                uniform = *themed_width;
            }
            if (band_.options.width > 0.0) {
                uniform = band_.options.width;
            }
            asked = Insets{uniform, uniform, uniform, uniform};
        }
        const WindowBandAppearance& appearance = band_.appearance;
        if (context.high_contrast) {
            // The high-contrast palette: its focus colour, solid, at least
            // its focus width, never moving and never textured.
            asked = widened_band_edges(asked, recipe.focus_width);
            resolved.lit = recipe.focus_ring;
        } else {
            const BasicControlStyle& style = (*theme_).basic_style();
            resolved.rest = appearance.rest_colour.value_or(themed.rest_colour.value_or(transparent_colour));
            resolved.lit =
                appearance.lit_colour.value_or(role_colour(appearance.lit_role, themed, recipe, style));
            const bool theme_flash = themed.effect == stxlib::Optional<BandEffect>::of(BandEffect::flash);
            const bool asked_flash = appearance.state == WindowBandState::flashing ||
                                     (appearance.state == WindowBandState::lit && theme_flash);
            const bool asked_cycle = appearance.state == WindowBandState::cycling;
            if (asked_flash || asked_cycle) {
                // The engine limiter: reduced motion, ambient motion off and
                // an occluded window still the band at its lit pose; a
                // saturated red never flashes; at most
                // maximum_band_frequency cycles a second.
                const ActiveBorderMotion motion = asked_cycle ? ActiveBorderMotion::cycling : ActiveBorderMotion::flashing;
                const ActiveBorderPose pose = limited_band_motion(resolved.lit, resolved.rest, motion,
                                                                  appearance.frequency,
                                                                  motion_clock_.ambient_suppressed());
                resolved.motion = pose.motion == ActiveBorderMotion::flashing  ? detail::BandMotion::flashing
                                  : pose.motion == ActiveBorderMotion::cycling ? detail::BandMotion::cycling
                                                                               : detail::BandMotion::still;
                if (resolved.flashing() || resolved.cycling()) {
                    resolved.frequency = pose.frequency;
                }
            }
            resolved.textured = appearance.texture.present();
            resolved.drawn_state = appearance.state == WindowBandState::rest ? WindowBandState::rest
                                                                             : WindowBandState::lit;
            if (moving_state(appearance.state)) {
                // A march or a sweep: drawn as one stroke along the outline,
                // so one width on every edge and no texture; it moves at
                // most maximum_band_frequency cycles a second and stands
                // still where the limiter rests motion.
                const double frequency = std::min(appearance.frequency, maximum_band_frequency);
                const bool patterned = uniform_edges(asked) && !resolved.textured;
                if (patterned) {
                    resolved.drawn_state = appearance.state;
                }
                const bool moves = patterned && !motion_clock_.ambient_suppressed() &&
                                   frequency >= minimum_active_border_frequency;
                resolved.motion = moves ? detail::BandMotion::moving : detail::BandMotion::still;
                if (resolved.moving()) {
                    resolved.frequency = frequency;
                }
            }
        }
        resolved.reserved = snapped_band_edges(asked, scale_);
        if (!any_edge(resolved.reserved)) {
            resolved.textured = false;
            if (resolved.moving()) {
                resolved.motion = detail::BandMotion::still;
            }
        }
    }

    const bool was_cycling = band_.cycling();
    const bool was_moving = band_.moving();
    const bool pattern_changed = band_.drawn_state != resolved.drawn_state;
    if (resolved.moving() && !(was_moving && band_.frequency == resolved.frequency)) {
        // A march or sweep starts, or changes speed, from where it stands.
        const std::chrono::duration<double> into(band_.motion_phase / resolved.frequency);
        band_.motion_start = motion_clock_.now() - std::chrono::duration_cast<FrameInterval>(into);
    }
    if (!resolved.flashing()) {
        band_.lit_phase = true;
    }
    Color drawn = resolved.lit;
    if (band_.appearance.state == WindowBandState::rest) {
        drawn = resolved.rest;
    }
    if (resolved.flashing() && !band_.lit_phase) {
        drawn = resolved.rest;
    }
    if (resolved.cycling() && was_cycling && band_.frequency == resolved.frequency) {
        // A running cycle keeps its phase.
        const std::chrono::duration<double> elapsed = motion_clock_.now() - band_.cycle_start;
        ActiveBorderPose pose{};
        pose.lit = resolved.lit;
        pose.alternate = resolved.rest;
        pose.motion = ActiveBorderMotion::cycling;
        pose.frequency = resolved.frequency;
        drawn = active_border_colour_at(pose, elapsed.count());
    } else if (resolved.cycling()) {
        // A cycle starts lit, now.
        band_.cycle_start = motion_clock_.now();
    }
    if (!any_edge(resolved.reserved)) {
        drawn = transparent_colour;
    }

    const Insets previous_widths = band_.reserved;
    const Color previous_drawn = band_.drawn;
    const Color previous_rest = band_.rest;
    const bool previous_textured = band_.textured;
    band_.rest = resolved.rest;
    band_.lit = resolved.lit;
    band_.drawn = drawn;
    band_.motion = resolved.motion;
    band_.drawn_state = resolved.drawn_state;
    band_.frequency = resolved.frequency;
    band_.textured = resolved.textured;
    if (!(resolved.reserved == previous_widths)) {
        // A new reservation: the root's slot moves, everything is placed
        // again, and the whole client area repaints (set_chrome_insets).
        settle_dirty();
        const Rect old_slot = root_slot();
        band_.reserved = resolved.reserved;
        const Rect new_slot = root_slot();
        add_damage_all_planes({0.0, 0.0, client_extent_.width(), client_extent_.height()});
        mark_child_layout_slot(*root_);
        mark_resized_measure(*root_, old_slot.width != new_slot.width, old_slot.height != new_slot.height);
        touch_paint();
    } else if (!(drawn == previous_drawn) || previous_textured != resolved.textured || pattern_changed ||
               !(band_.rest == previous_rest)) {
        damage_band_strips(band_.reserved);
    }

    if (!band_.flashing() && !band_.cycling() && !band_.moving()) {
        band_.flash_wake.disconnect();
        return;
    }
    // A motion that changed kind waits a whole step of the new kind.
    if (band_.cycling() != was_cycling || band_.moving() != was_moving) {
        band_.flash_wake.disconnect();
    }
    if (band_.flash_wake.connected()) {
        return;
    }
    const FrameInterval step =
        band_.cycling() || band_.moving() ? band_cycle_interval() : band_flash_half_period(band_.frequency);
    const FrameTime next = motion_clock_.now() + step;
    // The band's motion is ambient: it never holds the window from
    // settling (next_settling_wake), whatever runs it.
    band_.flash_wake = request_ambient_wake(next, BandFlashWake{this});
}

void SurfaceRoot::band_flash_due(FrameTime now) {
    band_.flash_wake.disconnect();
    if ((!band_.flashing() && !band_.cycling() && !band_.moving()) || !any_edge(band_.reserved)) {
        return;
    }
    if (band_.moving()) {
        // The pattern's place on the motion clock: a fraction of a cycle.
        const std::chrono::duration<double> elapsed = now - band_.motion_start;
        const double cycles = elapsed.count() * band_.frequency;
        const double previous_phase = band_.motion_phase;
        band_.motion_phase = cycles - std::floor(cycles);
        ++band_.motion_frames;
        // Only the glint moves: its old and new place are drawn again, not
        // the whole band (the rest colour under the rest is unchanged).
        damage_band_glint(previous_phase, band_.motion_phase);
        band_.flash_wake = request_ambient_wake(next_band_step(band_.motion_start, now), BandFlashWake{this});
        return;
    }
    if (band_.cycling()) {
        ActiveBorderPose pose{};
        pose.lit = band_.lit;
        pose.alternate = band_.rest;
        pose.motion = ActiveBorderMotion::cycling;
        pose.frequency = band_.frequency;
        const std::chrono::duration<double> elapsed = now - band_.cycle_start;
        const Color drawn = active_border_colour_at(pose, elapsed.count());
        ++band_.cycle_frames;
        if (!(drawn == band_.drawn)) {
            band_.drawn = drawn;
            damage_band_strips(band_.reserved);
        }
        band_.flash_wake = request_ambient_wake(next_band_step(band_.cycle_start, now), BandFlashWake{this});
        return;
    }
    band_.lit_phase = !band_.lit_phase;
    ++band_.flash_changes;
    band_.drawn = band_.lit_phase ? band_.lit : band_.rest;
    damage_band_strips(band_.reserved);
    // The next change half a period after this one; refresh_band keeps it,
    // or disconnects it when the flash was stilled meanwhile.
    band_.flash_wake = request_ambient_wake(now + band_flash_half_period(band_.frequency), BandFlashWake{this});
    refresh_band();
}

void SurfaceRoot::paint_band(Painter& candidate, std::span<const Rect> painted) {
    const Insets& widths = band_.reserved;
    const bool coloured = band_.drawn.alpha != 0U;
    if (!any_edge(widths) || (!coloured && !band_.textured)) {
        return;
    }
    const Rect client{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    // One stroke along the outline (rounded where the host rounds the
    // window, the pattern of a march or a sweep) needs one width on every
    // side; a band of differing edges or a texture draws square strips.
    const double width = widths.left;
    const double half = width * 0.5;
    const Rect line{client.x + half, client.y + half, std::max(client.width - width, 0.0),
                    std::max(client.height - width, 0.0)};
    const PaintCornerRadii radii = band_centre_radii(band_.corners, width, Size{line.width, line.height});
    const bool stroked = uniform_edges(widths) && !band_.textured;
    const bool patterned = stroked && moving_state(band_.drawn_state);
    const bool rounded = stroked && any_radius(radii);
    BandOutline outline{};
    if (patterned) {
        fill_band_outline(line, radii, outline);
    }
    const std::array<Rect, 4> strips = band_strips(client_extent_.size(), widths);
    const Rect content = content_rect();
    std::optional<SurfaceMaterial> texture{};
    if (band_.textured && band_.appearance.texture.present()) {
        texture = band_texture_material((*band_.appearance.texture.value()));
    }
    for (const Rect& rectangle : painted) {
        // A painted rectangle wholly inside the content draws no band.
        if (content.contains(rectangle)) {
            continue;
        }
        candidate.save();
        candidate.clip_rect(rectangle);
        if (patterned) {
            paint_band_pattern(candidate, outline.view(), width);
        } else if (rounded) {
            // One stroke along the window's rounded outline: centred half
            // the width in, its radii as much smaller.
            candidate.stroke_rounded_rect_corners(line, radii, band_.drawn, width);
        } else {
            for (const Rect& strip : strips) {
                const Rect touched = Rect::intersection(strip, rectangle);
                if (touched.empty()) {
                    continue;
                }
                // The texture beneath, the colour over it.
                if (texture) {
                    paint_surface_material(candidate, strip, *texture);
                }
                if (coloured) {
                    candidate.fill_rect(strip, band_.drawn);
                }
            }
        }
        candidate.restore();
    }
}

// The band as items (drawing sub-plan 9): what paint_band draws, written to
// a window chunk's list with no recorder: its strips as fills, its rounded
// stroke and its pattern as stroked shapes. A textured band paints a
// material through the recorder: null, and emit_band records it.
std::shared_ptr<const detail::DisplayChunk> SurfaceRoot::band_items_chunk(const std::span<const Rect> painted) {
    const Insets& widths = band_.reserved;
    if (band_.textured) {
        return std::shared_ptr<const detail::DisplayChunk>{};
    }
    const bool coloured = band_.drawn.alpha != 0U;
    const double scale = window_recording_scale();
    const Rect client{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    detail::PaintList list;
    if (any_edge(widths) && coloured) {
        detail::PaintListWriter writer(list, PaintPlane::overlay);
        const double width = widths.left;
        const double half = width * 0.5;
        const Rect line{client.x + half, client.y + half, std::max(client.width - width, 0.0),
                        std::max(client.height - width, 0.0)};
        const PaintCornerRadii radii = band_centre_radii(band_.corners, width, Size{line.width, line.height});
        const bool stroked = uniform_edges(widths);
        const bool patterned = stroked && moving_state(band_.drawn_state);
        const bool rounded = stroked && any_radius(radii);
        BandOutline outline{};
        if (patterned) {
            fill_band_outline(line, radii, outline);
        }
        const std::array<Rect, 4> strips = band_strips(client_extent_.size(), widths);
        const Rect content = content_rect();
        for (const Rect& rectangle : painted) {
            if (content.contains(rectangle)) {
                continue;
            }
            const detail::PaintPlacement placement = detail::picture_placement(scale, Point{}, true, rectangle);
            if (patterned) {
                write_band_pattern(writer, placement, outline.view(), width, band_.rest, band_.lit, band_.moving(),
                                   band_.motion_phase);
            } else if (rounded) {
                // One stroke along the window's rounded outline, as
                // stroke_rounded_rect_corners draws it.
                detail::ShapePayload shape{};
                shape.geometry.outline = detail::PaintOutline::rounded_rect;
                shape.geometry.rect = line;
                shape.geometry.radii = radii;
                shape.stroked = true;
                shape.stroke.color = band_.drawn;
                shape.stroke.width = width;
                const Rect bounds{line.x - width, line.y - width, line.width + 2.0 * width, line.height + 2.0 * width};
                static_cast<void>(writer.emit_shape(placement, bounds, std::move(shape)));
            } else {
                for (const Rect& strip : strips) {
                    const Rect touched = Rect::intersection(strip, rectangle);
                    if (touched.empty()) {
                        continue;
                    }
                    static_cast<void>(writer.emit_fill(placement, strip, band_.drawn));
                }
            }
        }
        static_cast<void>(writer.finish());
    }
    const std::optional<Rect> extent = detail::paint_list_logical_extent(list, scale);
    std::shared_ptr<detail::DisplayChunk> chunk = gui_forms::detail::make_library_shared<detail::DisplayChunk>(
        frame_.cycle.display_generation(), PaintPlane::overlay, client, detail::DisplayCommandList{},
        std::nullopt, false, extent, 0U, false, false);
    (*chunk).writable_paint_list() = std::move(list);
    return chunk;
}

void SurfaceRoot::paint_band_pattern(Painter& candidate, PaintPathView outline, double width) {
    // The rest colour under the whole outline, then the lit pattern over it.
    StrokeStyle base{};
    base.width = width;
    base.join = StrokeJoin::round;
    if (!band_.moving()) {
        // Motion stilled (reduced motion, ambient motion off, occluded):
        // a tint change in place of the glint.
        base.color = mixed_colour(band_.rest, band_.lit, band_still_tint);
        if (base.color.alpha != 0U) {
            candidate.stroke_path(outline, base);
        }
        return;
    }
    if (band_.rest.alpha != 0U) {
        base.color = band_.rest;
        candidate.stroke_path(outline, base);
    }
    // A glint whose head runs one lap a cycle, fading over three layers
    // behind it: the whole glint faint, its front two thirds stronger, its
    // front third full.
    constexpr stx::Array<double, 3> lengths{1.0, 2.0 / 3.0, 1.0 / 3.0};
    constexpr std::array<double, 3> shares{0.35, 0.6, 1.0};
    StrokeStyle glint = base;
    glint.cap = StrokeCap::round;
    std::size_t next_lengths_position = 0;
    for (const double& lengths_item : lengths.view()) {
        const std::size_t layer = next_lengths_position;
        ++next_lengths_position;
        const double length = band_glint_fraction * lengths_item;
        glint.color = with_alpha_share(band_.lit, shares[layer]);
        glint.trim = StrokeTrim{0.0, length, band_.motion_phase - length};
        candidate.stroke_path(outline, glint);
    }
}

// The band composed at present time (owner ruling, 2026-12-04): the paint
// leaves it out (paint_rectangles_in_frame), each change of it keeps its
// strips for the host instead of damaging them, and the host composes the
// strips, rendered once a change through the framebuffer painter, over a
// copy of its raster as it presents. The focus ring is composed there too,
// over the band.

namespace {

// A focus ring's reach of at most this many device pixels is one piece: a
// key's ring is not worth cutting up.
constexpr std::int64_t whole_focus_ring_pixels = 16384;

// Premultiplied source over, one byte: d = s + d(1 - sa), rounded.
std::uint8_t source_over(std::uint8_t source, std::uint8_t destination, std::uint8_t source_alpha) noexcept {
    const std::uint32_t kept = (static_cast<std::uint32_t>(destination) * (255U - source_alpha) + 127U) / 255U;
    const std::uint32_t sum = static_cast<std::uint32_t>(source) + kept;
    return static_cast<std::uint8_t>(std::min(sum, 255U));
}

bool device_empty(const DevicePixelRect& rect) noexcept {
    return rect.right <= rect.left || rect.bottom <= rect.top;
}

DevicePixelRect device_intersection(const DevicePixelRect& first, const DevicePixelRect& second) noexcept {
    DevicePixelRect result{std::max(first.left, second.left), std::max(first.top, second.top),
                           std::min(first.right, second.right), std::min(first.bottom, second.bottom)};
    if (result.right < result.left) {
        result.right = result.left;
    }
    if (result.bottom < result.top) {
        result.bottom = result.top;
    }
    return result;
}

// A logical length in whole device pixels, outward, within [0, limit].
std::int32_t device_extent(double logical, double scale, std::int32_t limit) noexcept {
    const double device = std::ceil(logical * scale - 1.0e-6);
    if (!std::isfinite(device) || device <= 0.0) {
        return 0;
    }
    if (device >= static_cast<double>(limit)) {
        return limit;
    }
    return gui_forms::detail::saturating_cast<std::int32_t>(device);
}

// `rect` (logical) in whole device pixels at `scale`, outward.
DevicePixelRect device_outward(const Rect rect, const double scale) noexcept {
    const DevicePixelRect device{gui_forms::detail::saturating_cast<std::int32_t>(std::floor(rect.x * scale)),
                                 gui_forms::detail::saturating_cast<std::int32_t>(std::floor(rect.y * scale)),
                                 gui_forms::detail::saturating_cast<std::int32_t>(std::ceil(rect.right() * scale)),
                                 gui_forms::detail::saturating_cast<std::int32_t>(std::ceil(rect.bottom() * scale))};
    return device;
}

// Composes the part `area` (frame device pixels) of a kept framebuffer
// lying at `device` source-over onto `target`, whose pixel (0, 0) is the
// frame's (`origin_x`, `origin_y`). `area` lies in `device` and in `target`.
void compose_kept_pixels(PaintFramebuffer& kept, const DevicePixelRect& device, const DevicePixelRect& area,
                         const InvalidationOverlayTarget& target, const std::int32_t origin_x,
                         const std::int32_t origin_y) {
    const BorrowedMutableSpan<std::byte> source = kept.pixels();
    const std::size_t source_row = kept.row_bytes();
    for (std::int32_t y = area.top; y < area.bottom; ++y) {
        // index: area is the device rectangle clipped, so the row lies in the kept framebuffer.
        const std::byte* from = source.data() + static_cast<std::size_t>(y - device.top) * source_row +
                                static_cast<std::size_t>(area.left - device.left) * 4U;
        // index: area lies in the clip, which lies in the target.
        std::byte* to = target.pixels.data() + static_cast<std::size_t>(y - origin_y) * target.row_bytes +
                        static_cast<std::size_t>(area.left - origin_x) * 4U;
        for (std::int32_t x = area.left; x < area.right; ++x) {
            const std::uint8_t alpha = std::to_integer<std::uint8_t>(from[3]);
            if (alpha == 255U) {
                std::copy(from, from + 4, to);
            } else if (alpha != 0U) {
                for (std::size_t channel = 0; channel < 4U; ++channel) {
                    to[channel] = std::byte{source_over(std::to_integer<std::uint8_t>(from[channel]),
                                                        std::to_integer<std::uint8_t>(to[channel]), alpha)};
                }
            }
            from += 4;
            to += 4;
        }
    }
}

} // namespace

bool SurfaceRoot::band_composed_at_present() const noexcept {
    const bool composed = band_presented_requested_ && framebuffer_painter_ != nullptr;
    return composed;
}

bool SurfaceRoot::band_presented() const noexcept {
    if (!band_composed_at_present() || !any_edge(band_.reserved)) {
        return false;
    }
    // As paint_band: a band of no colour and no texture draws nothing.
    const bool draws = band_.drawn.alpha != 0U || band_.textured;
    return draws;
}

bool SurfaceRoot::composes_at_present() const noexcept {
    const bool composes = band_presented() || (focus_ring_.shown && band_composed_at_present());
    return composes;
}

SurfaceRoot::PresentAreas SurfaceRoot::present_areas(const double scale, const std::uint32_t width,
                                        const std::uint32_t height) const noexcept {
    PresentAreas areas{};
    const std::array<DevicePixelRect, 4> strips = band_device_strips(scale, width, height);
    for (const DevicePixelRect& strip : strips) {
        if (!device_empty(strip)) {
            static_cast<void>(areas.push(strip));
        }
    }
    const DevicePixelRect frame{0, 0, static_cast<std::int32_t>(std::min<std::uint32_t>(width, 1U << 20U)),
                                static_cast<std::int32_t>(std::min<std::uint32_t>(height, 1U << 20U))};
    const detail::FocusRingPieces pieces = focus_ring_pieces(frame, scale);
    for (const detail::FocusRingPiece& piece : pieces) {
        static_cast<void>(areas.push(piece.device));
    }
    return areas;
}

void SurfaceRoot::repaint_band_strips() {
    for (std::unique_ptr<PaintFramebuffer>& strip : band_strip_framebuffers_) {
        strip.reset();
    }
    band_strips_generation_ = 0U;
    release_focus_ring_splash();
    // The focus ring moves into or out of the raster with the band.
    focus_ring_changed_.clear();
    focus_ring_.gold_share = 1.0;
    if (focus_ring_.shown) {
        add_damage(focus_ring_reach(), PaintPlane::overlay);
        touch_paint();
    }
    band_presentation_.clear();
    ++band_generation_;
    if (!any_edge(band_.reserved)) {
        return;
    }
    const std::array<Rect, 4> strips = band_reach_strips(band_.reserved);
    for (const Rect& strip : strips) {
        if (!strip.empty()) {
            add_damage(strip, PaintPlane::overlay);
        }
    }
    touch_paint();
}

void SurfaceRoot::set_band_presented(const bool presented) {
    require_root_thread("set_band_presented");
    if (band_presented_requested_ == presented) {
        return;
    }
    const bool composed_before = band_composed_at_present();
    band_presented_requested_ = presented;
    if (composed_before != band_composed_at_present()) {
        repaint_band_strips();
    }
}

DamageRegion SurfaceRoot::take_band_presentation() {
    require_root_thread("take_band_presentation");
    DamageRegion taken = std::move(band_presentation_);
    band_presentation_.clear();
    for (const Rect& area : focus_ring_changed_.rectangles()) {
        taken.add(area);
    }
    focus_ring_changed_.clear();
    note_draw_band(taken);
    // A wake asked only for the band is answered by this take.
    acknowledge_paint_wake_if_damage_drained();
    return taken;
}

std::array<DevicePixelRect, 4> SurfaceRoot::band_device_strips(const double scale, const std::uint32_t width,
                                                               const std::uint32_t height) const noexcept {
    std::array<DevicePixelRect, 4> devices{};
    if (!band_presented() || !(scale > 0.0) || !std::isfinite(scale) || width == 0U || height == 0U) {
        return devices;
    }
    // The client in device pixels, within the frame.
    const std::int32_t frame_width = static_cast<std::int32_t>(std::min<std::uint32_t>(width, 1U << 20U));
    const std::int32_t frame_height = static_cast<std::int32_t>(std::min<std::uint32_t>(height, 1U << 20U));
    const std::int32_t client_width = device_extent(client_extent_.width(), scale, frame_width);
    const std::int32_t client_height = device_extent(client_extent_.height(), scale, frame_height);
    // The reach on each side, widened to whole pixels: the four strips meet
    // without overlapping, so no pixel is composed twice.
    const std::array<Rect, 4> logical = band_reach_strips(band_.reserved);
    const std::int32_t top = device_extent(logical[0].height, scale, client_height);
    const std::int32_t bottom = std::min(device_extent(logical[1].height, scale, client_height), client_height - top);
    const std::int32_t left = device_extent(logical[2].width, scale, client_width);
    const std::int32_t right = std::min(device_extent(logical[3].width, scale, client_width), client_width - left);
    devices[0] = DevicePixelRect{0, 0, client_width, top};
    devices[1] = DevicePixelRect{0, client_height - bottom, client_width, client_height};
    devices[2] = DevicePixelRect{0, top, left, client_height - bottom};
    devices[3] = DevicePixelRect{client_width - right, top, client_width, client_height - bottom};
    for (DevicePixelRect& device : devices) {
        if (device_empty(device)) {
            device = DevicePixelRect{};
        }
    }
    return devices;
}

bool SurfaceRoot::render_band_strips(const std::array<DevicePixelRect, 4>& devices, const double scale) {
    if (framebuffer_painter_ == nullptr) {
        return false;
    }
    if (band_strips_generation_ == band_generation_ && band_strips_scale_ == scale && band_strip_devices_ == devices) {
        return true;
    }
    band_strips_generation_ = 0U;
    for (std::size_t index = 0; index < devices.size(); ++index) {
        const DevicePixelRect& device = devices[index];
        std::unique_ptr<PaintFramebuffer>& framebuffer = band_strip_framebuffers_[index];
        if (device_empty(device)) {
            framebuffer.reset();
            continue;
        }
        const std::uint32_t width = static_cast<std::uint32_t>(device.right - device.left);
        const std::uint32_t height = static_cast<std::uint32_t>(device.bottom - device.top);
        // A quarter pixel short of the extent, as the backplane replay asks,
        // so the framebuffer's rounding up gives the extent exactly.
        const Size logical{(static_cast<double>(width) - 0.25) / scale, (static_cast<double>(height) - 0.25) / scale};
        const bool reusable = framebuffer && band_strips_scale_ == scale && (*framebuffer).width() == width &&
                              (*framebuffer).height() == height;
        if (!reusable) {
            framebuffer = (*framebuffer_painter_).create_framebuffer(logical, scale);
        }
        if (!framebuffer || (*framebuffer).width() != width || (*framebuffer).height() != height ||
            (*framebuffer).row_bytes() < static_cast<std::size_t>(width) * 4U) {
            framebuffer.reset();
            return false;
        }
        const BorrowedMutableSpan<std::byte> pixels = (*framebuffer).pixels();
        if (pixels.size() < (*framebuffer).row_bytes() * height) {
            framebuffer.reset();
            return false;
        }
        // Clear, then the band over nothing: the strip holds the band alone.
        std::fill(pixels.begin(), pixels.end(), std::byte{0});
        if (!(*framebuffer).begin(image_resources(), Rect{0.0, 0.0, logical.width, logical.height})) {
            framebuffer.reset();
            return false;
        }
        const Rect strip{static_cast<double>(device.left) / scale, static_cast<double>(device.top) / scale,
                         static_cast<double>(width) / scale, static_cast<double>(height) / scale};
        Painter& painter = (*framebuffer).painter();
        painter.save();
        painter.translate(Point{-strip.x, -strip.y});
        const stx::Array<Rect, 1> painted{strip};
        paint_band(painter, painted);
        painter.restore();
        (*framebuffer).end();
        keep_offscreen_live_frames(*framebuffer);
    }
    band_strip_devices_ = devices;
    band_strips_scale_ = scale;
    band_strips_generation_ = band_generation_;
    return true;
}

void SurfaceRoot::compose_band(const InvalidationOverlayTarget& target, const double scale, const DevicePixelRect clip) {
    require_root_thread("compose_band");
    if (target.width == 0U || target.height == 0U || target.row_bytes < static_cast<std::size_t>(target.width) * 4U ||
        target.pixels.size() < target.row_bytes * target.height) {
        return;
    }
    const DevicePixelRect frame{0, 0, static_cast<std::int32_t>(std::min<std::uint32_t>(target.width, 1U << 20U)),
                                static_cast<std::int32_t>(std::min<std::uint32_t>(target.height, 1U << 20U))};
    const DevicePixelRect bounded = device_intersection(clip, frame);
    compose_band_onto(target, 0, 0, target.width, target.height, scale, bounded);
}

void SurfaceRoot::compose_band_region(const InvalidationOverlayTarget& region, const DevicePixelRect placed,
                                      const std::uint32_t frame_width, const std::uint32_t frame_height,
                                      const double scale) {
    require_root_thread("compose_band_region");
    if (frame_width == 0U || frame_height == 0U || device_empty(placed)) {
        return;
    }
    const DevicePixelRect frame{0, 0, static_cast<std::int32_t>(std::min<std::uint32_t>(frame_width, 1U << 20U)),
                                static_cast<std::int32_t>(std::min<std::uint32_t>(frame_height, 1U << 20U))};
    const DevicePixelRect bounded = device_intersection(placed, frame);
    if (device_empty(bounded) || bounded.left != placed.left || bounded.top != placed.top) {
        return;
    }
    // The region must hold every row and column of `placed` it is said to.
    const std::uint32_t columns = static_cast<std::uint32_t>(bounded.right - bounded.left);
    const std::uint32_t rows = static_cast<std::uint32_t>(bounded.bottom - bounded.top);
    if (region.width < columns || region.height < rows ||
        region.row_bytes < static_cast<std::size_t>(region.width) * 4U ||
        region.pixels.size() < region.row_bytes * region.height) {
        return;
    }
    compose_band_onto(region, placed.left, placed.top, frame_width, frame_height, scale, bounded);
}

void SurfaceRoot::compose_band_onto(const InvalidationOverlayTarget& target, const std::int32_t origin_x,
                                    const std::int32_t origin_y, const std::uint32_t frame_width,
                                    const std::uint32_t frame_height, const double scale,
                                    const DevicePixelRect clip) {
    const std::array<DevicePixelRect, 4> devices = band_device_strips(scale, frame_width, frame_height);
    bool any = false;
    for (const DevicePixelRect& device : devices) {
        any = any || !device_empty(device_intersection(device, clip));
    }
    if (any && render_band_strips(devices, scale)) {
        for (std::size_t index = 0; index < devices.size(); ++index) {
            const DevicePixelRect area = device_intersection(devices[index], clip);
            const std::unique_ptr<PaintFramebuffer>& framebuffer = band_strip_framebuffers_[index];
            if (!device_empty(area) && framebuffer) {
                compose_kept_pixels(*framebuffer, devices[index], area, target, origin_x, origin_y);
            }
        }
    }
    const DevicePixelRect frame{0, 0, static_cast<std::int32_t>(std::min<std::uint32_t>(frame_width, 1U << 20U)),
                                static_cast<std::int32_t>(std::min<std::uint32_t>(frame_height, 1U << 20U))};
    compose_focus_ring(target, origin_x, origin_y, frame, scale, clip);
}

// The focus ring as a splash on top of everything the window shows (owner
// ruling, 2026-12-15), the band included. It is composed here and nowhere
// else. Its outline is cut into pieces that cover the stroke and little of
// the control inside it, those the gold glints reach apart from the still
// blue: a step of the pulse renders and presents the glints' pieces alone.

detail::FocusRingPieces SurfaceRoot::focus_ring_pieces(const DevicePixelRect frame,
                                                       const double scale) const noexcept {
    detail::FocusRingPieces pieces{};
    if (!focus_ring_.shown || !band_composed_at_present() || !(scale > 0.0) || !std::isfinite(scale)) {
        return pieces;
    }
    const DevicePixelRect reach = device_outward(focus_ring_reach(), scale);
    const DevicePixelRect shown = device_intersection(reach, frame);
    if (device_empty(shown)) {
        return pieces;
    }
    const std::int64_t pixels = static_cast<std::int64_t>(shown.right - shown.left) * (shown.bottom - shown.top);
    if (pixels <= whole_focus_ring_pixels) {
        static_cast<void>(pieces.push(detail::FocusRingPiece{shown, !focus_ring_.solid}));
        return pieces;
    }
    // How far in from the reach's edge the stroke comes along a straight
    // run, with a pixel for anti-aliasing, and where a corner turns.
    const double inward = focus_ring_.width * 1.5;
    const std::int32_t across = reach.right - reach.left;
    const std::int32_t down = reach.bottom - reach.top;
    const std::int32_t edge = device_extent(inward, scale, 1 << 20) + 1;
    const std::int32_t corner = device_extent(inward + focus_ring_.radius, scale, 1 << 20) + 1;
    const std::int32_t top = reach.top + std::min(corner, down);
    const std::int32_t bottom = std::max(reach.bottom - corner, top);
    const std::int32_t left = reach.left + std::min(edge, across);
    const std::int32_t right = std::max(reach.right - edge, left);
    // The rectangles the glints cover, with half the stroke, their round
    // caps and a device pixel either side.
    GlintAreas covered{};
    if (!focus_ring_.solid) {
        PaintCornerRadii radii{};
        radii.top_left = focus_ring_.radius;
        radii.top_right = focus_ring_.radius;
        radii.bottom_right = focus_ring_.radius;
        radii.bottom_left = focus_ring_.radius;
        const OutlinePieces outline = outline_pieces(focus_ring_.line, radii);
        const double pad = focus_ring_.width + 1.0 / scale;
        for (const double& centre : detail::focus_ring_glint_centres.view()) {
            const double from = centre - detail::focus_ring_glint_fraction * 0.5;
            const double to = centre + detail::focus_ring_glint_fraction * 0.5;
            add_outline_span(outline, std::max(from, 0.0), to, pad, covered);
            if (from < 0.0) {
                add_outline_span(outline, 1.0 + from, 1.0, pad, covered);
            }
        }
    }
    // The top and bottom runs with their corners, then the sides between.
    const std::array<DevicePixelRect, 4> runs{DevicePixelRect{reach.left, reach.top, reach.right, top},
                                              DevicePixelRect{reach.left, bottom, reach.right, reach.bottom},
                                              DevicePixelRect{reach.left, top, left, bottom},
                                              DevicePixelRect{right, top, reach.right, bottom}};
    std::size_t index = 0U;
    for (const DevicePixelRect& run : runs) {
        const bool level = index < 2U;
        ++index;
        const std::int32_t begin = level ? run.left : run.top;
        const std::int32_t end = level ? run.right : run.bottom;
        // A glint lies on a corner, so its part of a run touches one end:
        // the run is a glint's part, the still blue, a glint's part.
        std::int32_t lead = begin;
        std::int32_t tail = end;
        for (const Rect& glint : covered) {
            const DevicePixelRect part = device_intersection(device_outward(glint, scale), run);
            if (device_empty(part)) {
                continue;
            }
            const std::int32_t first = level ? part.left : part.top;
            const std::int32_t last = level ? part.right : part.bottom;
            if (first - begin <= end - last) {
                lead = std::max(lead, last);
            } else {
                tail = std::min(tail, first);
            }
        }
        if (lead > tail) {
            lead = end;
            tail = end;
        }
        const std::array<std::int32_t, 4> marks{begin, lead, tail, end};
        for (std::size_t part = 0U; part < 3U; ++part) {
            const std::int32_t from = marks[part];
            // index: part runs below 3, and there are 4 marks.
            const std::int32_t to = marks[part + 1U];
            const DevicePixelRect device = level ? DevicePixelRect{from, run.top, to, run.bottom}
                                                 : DevicePixelRect{run.left, from, run.right, to};
            const DevicePixelRect seen = device_intersection(device, frame);
            if (!device_empty(seen)) {
                static_cast<void>(pieces.push(detail::FocusRingPiece{seen, part != 1U}));
            }
        }
    }
    return pieces;
}

void SurfaceRoot::add_focus_ring_areas(const bool glints_only, DamageRegion& areas) const {
    constexpr std::int32_t unbounded = 1 << 20;
    const DevicePixelRect frame{0, 0, device_extent(client_extent_.width(), scale_, unbounded),
                                device_extent(client_extent_.height(), scale_, unbounded)};
    const detail::FocusRingPieces pieces = focus_ring_pieces(frame, scale_);
    for (const detail::FocusRingPiece& piece : pieces) {
        if (glints_only && !piece.glint) {
            continue;
        }
        // A quarter pixel inside each edge: grown outward to whole pixels,
        // the area is the piece again and never its neighbour.
        const double width = static_cast<double>(piece.device.right - piece.device.left);
        const double height = static_cast<double>(piece.device.bottom - piece.device.top);
        areas.add(Rect{(static_cast<double>(piece.device.left) + 0.25) / scale_,
                       (static_cast<double>(piece.device.top) + 0.25) / scale_, (width - 0.5) / scale_,
                       (height - 0.5) / scale_});
    }
}

void SurfaceRoot::release_focus_ring_splash() noexcept {
    for (detail::FocusRingSplashPiece& piece : focus_ring_splash_pieces_) {
        piece = detail::FocusRingSplashPiece{};
    }
    focus_ring_splash_ = false;
}

bool SurfaceRoot::render_focus_ring_piece(detail::FocusRingSplashPiece& kept, const detail::FocusRingPiece& piece,
                                          const double scale) {
    const std::uint64_t gold = piece.glint ? focus_ring_gold_generation_ : 0U;
    if (kept.pixels && kept.device == piece.device && kept.generation == focus_ring_generation_ &&
        kept.gold_generation == gold) {
        return true;
    }
    const std::uint32_t width = static_cast<std::uint32_t>(piece.device.right - piece.device.left);
    const std::uint32_t height = static_cast<std::uint32_t>(piece.device.bottom - piece.device.top);
    // A quarter pixel short of the extent, as render_band_strips asks.
    const Size logical{(static_cast<double>(width) - 0.25) / scale, (static_cast<double>(height) - 0.25) / scale};
    if (!kept.pixels || (*kept.pixels).width() != width || (*kept.pixels).height() != height) {
        kept.pixels = (*framebuffer_painter_).create_framebuffer(logical, scale);
    }
    if (!kept.pixels || (*kept.pixels).width() != width || (*kept.pixels).height() != height ||
        (*kept.pixels).row_bytes() < static_cast<std::size_t>(width) * 4U) {
        kept.pixels.reset();
        return false;
    }
    const BorrowedMutableSpan<std::byte> pixels = (*kept.pixels).pixels();
    if (pixels.size() < (*kept.pixels).row_bytes() * height) {
        kept.pixels.reset();
        return false;
    }
    // Clear, then the ring over nothing: the piece holds the ring alone.
    std::fill(pixels.begin(), pixels.end(), std::byte{0});
    if (!(*kept.pixels).begin(image_resources(), Rect{0.0, 0.0, logical.width, logical.height})) {
        kept.pixels.reset();
        return false;
    }
    const Rect area{static_cast<double>(piece.device.left) / scale, static_cast<double>(piece.device.top) / scale,
                    static_cast<double>(width) / scale, static_cast<double>(height) / scale};
    Painter& painter = (*kept.pixels).painter();
    painter.save();
    painter.translate(Point{-area.x, -area.y});
    const stx::Array<Rect, 1> painted{area};
    paint_focus_ring(painter, painted, area);
    painter.restore();
    (*kept.pixels).end();
    keep_offscreen_live_frames(*kept.pixels);
    kept.device = piece.device;
    kept.generation = focus_ring_generation_;
    kept.gold_generation = gold;
    return true;
}

void SurfaceRoot::compose_focus_ring(const InvalidationOverlayTarget& target, const std::int32_t origin_x,
                                     const std::int32_t origin_y, const DevicePixelRect frame, const double scale,
                                     const DevicePixelRect clip) {
    const detail::FocusRingPieces pieces = focus_ring_pieces(frame, scale);
    if (pieces.empty() || framebuffer_painter_ == nullptr) {
        return;
    }
    const bool reusable = focus_ring_splash_ && focus_ring_splash_scale_ == scale &&
                          focus_ring_splash_painter_ == framebuffer_painter_;
    if (!reusable) {
        release_focus_ring_splash();
        focus_ring_splash_ = true;
        focus_ring_splash_scale_ = scale;
        focus_ring_splash_painter_ = framebuffer_painter_;
    }
    // The pieces never overlap one another: no pixel is composed twice.
    std::size_t index = 0U;
    for (const detail::FocusRingPiece& piece : pieces) {
        detail::FocusRingSplashPiece& kept = focus_ring_splash_pieces_[index];
        ++index;
        const DevicePixelRect area = device_intersection(piece.device, clip);
        if (!device_empty(area) && render_focus_ring_piece(kept, piece, scale)) {
            compose_kept_pixels(*kept.pixels, piece.device, area, target, origin_x, origin_y);
        }
    }
}

} // namespace gui_forms
