// VectorDrawing (include/gui_forms/resources/vector_drawing/vector_drawing.hpp):
// reading, the drawing's facts, and emitter 2, the drawing through a
// Painter. The raster emitters are vector_raster.cpp.

#include "gui_forms/resources/vector_drawing/vector_drawing.hpp"

#include "vector_drawing_state.hpp"

#include "stx_svg/pack.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/types/painter/painter.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <utility>

namespace gui_forms {

namespace detail {

PaintPathView VectorDrawingState::path(const std::uint32_t index) const noexcept {
    const std::span<const stx_svg::Path> paths = drawing().paths();
    if (index >= paths.size()) return PaintPathView{};
    const stx_svg::Path& path = paths[index];
    const PaintPathView view{std::span<const PaintPathVerb>(verbs.data() + path.first_verb, path.verb_count),
                             std::span<const Point>(points.data() + path.first_point, path.point_count)};
    return view;
}

std::shared_ptr<const VectorDrawing> VectorDrawingAccess::make(stx_svg::OwnedDrawing owned) {
    std::shared_ptr<VectorDrawingState> state = make_library_shared<VectorDrawingState>();
    (*state).owned = std::move(owned);
    const stx_svg::Drawing& drawing = (*state).drawing();
    // The verbs carry PaintPathVerb's values (stx_svg::Verb is laid out so);
    // the points widen to doubles once, here.
    (*state).verbs.reserve(drawing.verbs().size());
    for (const stx_svg::Verb verb : drawing.verbs()) {
        (*state).verbs.push_back(static_cast<PaintPathVerb>(static_cast<std::uint8_t>(verb)));
    }
    (*state).points.reserve(drawing.points().size());
    for (const stx_svg::Point& point : drawing.points()) {
        (*state).points.push_back(Point{static_cast<double>(point.x), static_cast<double>(point.y)});
    }
    std::shared_ptr<const VectorDrawingState> shared = std::move(state);
    std::shared_ptr<const VectorDrawing> made(new VectorDrawing(std::move(shared)));
    return made;
}

VectorMap vector_map_of(const stx_svg::Map& map) noexcept {
    const VectorMap result{map.a, map.b, map.c, map.d, map.e, map.f};
    return result;
}

VectorMap vector_multiply(const VectorMap& second, const VectorMap& first) noexcept {
    VectorMap result{};
    result.a = second.a * first.a + second.c * first.b;
    result.b = second.b * first.a + second.d * first.b;
    result.c = second.a * first.c + second.c * first.d;
    result.d = second.b * first.c + second.d * first.d;
    result.e = second.a * first.e + second.c * first.f + second.e;
    result.f = second.b * first.e + second.d * first.f + second.f;
    return result;
}

Point vector_apply(const VectorMap& map, const Point point) noexcept {
    const Point result{map.a * point.x + map.c * point.y + map.e, map.b * point.x + map.d * point.y + map.f};
    return result;
}

double vector_area_scale(const VectorMap& map) noexcept {
    const double scale = std::sqrt(std::fabs(map.a * map.d - map.b * map.c));
    return scale;
}

VectorMap vector_frame_map(const stx_svg::Frame& frame, const Rect destination) noexcept {
    const stx_svg::Map fitted =
        stx_svg::frame_map(frame, static_cast<float>(destination.width), static_cast<float>(destination.height));
    VectorMap map = vector_map_of(fitted);
    map.e += destination.x;
    map.f += destination.y;
    return map;
}

Color vector_slot_colour(const stx_svg::Drawing& drawing, const std::uint32_t slot,
                         const VectorColours& colours) noexcept {
    const std::span<const stx_svg::Slot> slots = drawing.slots();
    if (slot >= slots.size()) return Color{0U, 0U, 0U, 0U};
    const std::string_view name = drawing.slot_name(slot);
    for (const VectorSlotColour& given : colours.slots) {
        if (given.name == name) return given.color;
    }
    if (slots[slot].current_colour != 0U) return colours.current_color;
    const stx_svg::Colour fallback = slots[slot].fallback;
    const Color colour{fallback.red, fallback.green, fallback.blue, fallback.alpha};
    return colour;
}

} // namespace detail

namespace {

std::string read_failure_text(const stx_svg::ReadFailure& failure) {
    std::string text(stx_svg::read_error_name(failure.error));
    if (failure.error == stx_svg::ReadError::xml) {
        text += " at " + std::to_string(failure.line) + ":" + std::to_string(failure.column);
    }
    return text;
}

Color with_opacity(const Color colour, const double opacity) noexcept {
    Color result = colour;
    result.alpha = static_cast<std::uint8_t>(std::lround(std::clamp(opacity, 0.0, 1.0) * colour.alpha));
    return result;
}

StrokeCap cap_of(const stx_svg::LineCap cap) noexcept {
    StrokeCap result = StrokeCap::butt;
    if (cap == stx_svg::LineCap::round) result = StrokeCap::round;
    if (cap == stx_svg::LineCap::square) result = StrokeCap::square;
    return result;
}

StrokeJoin join_of(const stx_svg::LineJoin join) noexcept {
    StrokeJoin result = StrokeJoin::miter;
    if (join == stx_svg::LineJoin::round) result = StrokeJoin::round;
    if (join == stx_svg::LineJoin::bevel) result = StrokeJoin::bevel;
    return result;
}

PolygonFillRule rule_of(const stx_svg::FillRule rule) noexcept {
    const PolygonFillRule result = rule == stx_svg::FillRule::even_odd ? PolygonFillRule::even_odd
                                                                       : PolygonFillRule::nonzero;
    return result;
}

GradientSpreadMode spread_of(const stx_svg::Spread spread) noexcept {
    GradientSpreadMode result = GradientSpreadMode::pad;
    if (spread == stx_svg::Spread::repeat) result = GradientSpreadMode::repeat;
    if (spread == stx_svg::Spread::reflect) result = GradientSpreadMode::reflect;
    return result;
}

// Plays a drawing through a painter (emitter 2). Geometry goes to the
// painter in the drawing's user space (each draw's map applied to its
// points here); the frame map is the one transform group around it all.
class PainterPlayer final {
public:
    PainterPlayer(const detail::VectorDrawingState& state, Painter& painter, const VectorColours& colours) noexcept
        : state_(state), drawing_(state.drawing()), painter_(painter), colours_(colours) {}

    void play(Rect destination);

private:
    // `path` through `map` into the player's storage.
    PaintPathView mapped(std::uint32_t path, const detail::VectorMap& map, std::vector<PaintPathVerb>& verbs,
                         std::vector<Point>& points) const;
    void clip_to(std::uint32_t clip);
    void draw_item(const stx_svg::Draw& item);
    void gradient_fill(const stx_svg::Draw& item, PaintPathView path, const detail::VectorMap& map);
    Color paint_colour(const stx_svg::Paint& paint, double opacity) const;

    const detail::VectorDrawingState& state_;
    const stx_svg::Drawing& drawing_;
    Painter& painter_;
    const VectorColours& colours_;
    std::vector<PaintPathVerb> verbs_{};
    std::vector<Point> points_{};
    std::vector<PaintPathVerb> clip_verbs_{};
    std::vector<Point> clip_points_{};
};

PaintPathView PainterPlayer::mapped(const std::uint32_t path, const detail::VectorMap& map,
                                    std::vector<PaintPathVerb>& verbs, std::vector<Point>& points) const {
    const PaintPathView source = state_.path(path);
    verbs.assign(source.verbs.begin(), source.verbs.end());
    points.clear();
    points.reserve(source.points.size());
    for (const Point& point : source.points) points.push_back(detail::vector_apply(map, point));
    const PaintPathView view{verbs, points};
    return view;
}

void PainterPlayer::clip_to(const std::uint32_t clip) {
    // A clip and its parents, each its shapes' union as one path (their
    // contours together, nonzero) in user space.
    std::uint32_t current = clip;
    for (std::size_t depth = 0U; depth < 4U && current != stx_svg::no_index; ++depth) {
        const stx_svg::Clip& record = drawing_.clips()[current];
        clip_verbs_.clear();
        clip_points_.clear();
        for (std::uint32_t index = 0U; index < record.shape_count; ++index) {
            const stx_svg::ClipShape& shape = drawing_.clip_shapes()[record.first_shape + index];
            const detail::VectorMap map = detail::vector_map_of(drawing_.maps()[shape.map]);
            const PaintPathView source = state_.path(shape.path);
            clip_verbs_.insert(clip_verbs_.end(), source.verbs.begin(), source.verbs.end());
            for (const Point& point : source.points) clip_points_.push_back(detail::vector_apply(map, point));
        }
        // No shapes clip everything away: an empty path is refused, which
        // clip_path answers by clipping everything.
        const PaintPathView path{clip_verbs_, clip_points_};
        painter_.clip_path(path, PolygonFillRule::nonzero);
        current = record.parent;
    }
}

Color PainterPlayer::paint_colour(const stx_svg::Paint& paint, const double opacity) const {
    Color colour{paint.colour.red, paint.colour.green, paint.colour.blue, paint.colour.alpha};
    if (paint.kind == stx_svg::PaintKind::slot) colour = detail::vector_slot_colour(drawing_, paint.slot, colours_);
    if (paint.kind == stx_svg::PaintKind::gradient) {
        // A gradient stroke is drawn in its stops' mean colour.
        const std::span<const stx_svg::Stop> stops = drawing_.gradient_stops(paint.gradient);
        std::array<double, 4> sum{};
        for (const stx_svg::Stop& stop : stops) {
            Color stop_colour{stop.colour.red, stop.colour.green, stop.colour.blue, stop.colour.alpha};
            if (stop.slot != stx_svg::no_index) {
                stop_colour = with_opacity(detail::vector_slot_colour(drawing_, stop.slot, colours_), stop.opacity);
            }
            sum[0] += stop_colour.red;
            sum[1] += stop_colour.green;
            sum[2] += stop_colour.blue;
            sum[3] += stop_colour.alpha;
        }
        const double count = stops.empty() ? 1.0 : static_cast<double>(stops.size());
        colour = Color{static_cast<std::uint8_t>(std::lround(sum[0] / count)),
                       static_cast<std::uint8_t>(std::lround(sum[1] / count)),
                       static_cast<std::uint8_t>(std::lround(sum[2] / count)),
                       static_cast<std::uint8_t>(std::lround(sum[3] / count))};
    }
    const Color result = with_opacity(colour, opacity);
    return result;
}

void PainterPlayer::gradient_fill(const stx_svg::Draw& item, const PaintPathView path, const detail::VectorMap& map) {
    const stx_svg::Paint& paint = drawing_.paints()[item.paint];
    const stx_svg::Gradient& gradient = drawing_.gradients()[paint.gradient];
    const detail::VectorMap to_user = detail::vector_multiply(map, detail::vector_map_of(paint.map));
    const std::span<const stx_svg::Stop> stops = drawing_.gradient_stops(paint.gradient);
    std::vector<GradientStop> painted;
    const std::size_t count = std::min(stops.size(), maximum_gradient_stops);
    for (std::size_t index = 0U; index < count; ++index) {
        const stx_svg::Stop& stop = stops[index];
        Color colour{stop.colour.red, stop.colour.green, stop.colour.blue, stop.colour.alpha};
        if (stop.slot != stx_svg::no_index) {
            colour = with_opacity(detail::vector_slot_colour(drawing_, stop.slot, colours_), stop.opacity);
        }
        painted.push_back(GradientStop{static_cast<double>(stop.offset), with_opacity(colour, item.opacity)});
    }
    if (painted.size() == 1U) painted.push_back(GradientStop{1.0, painted[0].color});
    const Rect bounds = paint_path_bounds(path);
    painter_.save();
    painter_.clip_path(path, rule_of(item.rule));
    const GradientSpreadMode spread = spread_of(gradient.spread);
    if (gradient.kind == stx_svg::GradientKind::linear) {
        const Point start = detail::vector_apply(to_user, Point{gradient.x1, gradient.y1});
        const Point end = detail::vector_apply(to_user, Point{gradient.x2, gradient.y2});
        painter_.fill_linear_gradient_spread(bounds, start, end, painted, spread);
    } else {
        const Point centre = detail::vector_apply(to_user, Point{gradient.cx, gradient.cy});
        const Point focus = detail::vector_apply(to_user, Point{gradient.fx, gradient.fy});
        // The radius along each axis: the map's columns' lengths (exact
        // without rotation or skew).
        const double rx = std::hypot(to_user.a, to_user.b) * gradient.r;
        const double ry = std::hypot(to_user.c, to_user.d) * gradient.r;
        const Size radii{rx, ry};
        if (focus == centre || !focus_inside_ellipse(centre, radii, focus)) {
            painter_.fill_radial_gradient_spread(bounds, centre, radii, painted, spread);
        } else {
            painter_.fill_focal_radial_gradient(bounds, centre, radii, focus, painted, spread);
        }
    }
    painter_.restore();
}

void PainterPlayer::draw_item(const stx_svg::Draw& item) {
    const detail::VectorMap map = detail::vector_map_of(drawing_.maps()[item.map]);
    const PaintPathView path = mapped(item.path, map, verbs_, points_);
    const stx_svg::Paint& paint = drawing_.paints()[item.paint];
    const bool clipped = item.clip != stx_svg::no_index;
    if (clipped) {
        painter_.save();
        clip_to(item.clip);
    }
    if (item.kind == stx_svg::DrawKind::fill) {
        if (paint.kind == stx_svg::PaintKind::gradient) {
            gradient_fill(item, path, map);
        } else {
            painter_.fill_path(path, paint_colour(paint, item.opacity), rule_of(item.rule));
        }
    } else {
        const stx_svg::Stroke& stroke = drawing_.strokes()[item.stroke];
        const double scale = stroke.non_scaling != 0U ? 1.0 : detail::vector_area_scale(map);
        StrokeStyle style{};
        style.color = paint_colour(paint, item.opacity);
        style.width = static_cast<double>(stroke.width) * scale;
        style.join = join_of(stroke.join);
        style.miter_limit = stroke.miter_limit;
        style.cap = cap_of(stroke.cap);
        style.dash_count = std::min<std::size_t>(stroke.dash_count, maximum_dash_intervals);
        for (std::size_t index = 0U; index < style.dash_count; ++index) {
            style.dashes[index] = static_cast<double>(stroke.dashes[index]) * scale;
        }
        style.dash_phase = static_cast<double>(stroke.dash_offset) * scale;
        painter_.stroke_path(path, style);
    }
    if (clipped) painter_.restore();
}

void PainterPlayer::play(const Rect destination) {
    const stx_svg::Frame& frame = drawing_.frame();
    const detail::VectorMap fitted = detail::vector_frame_map(frame, destination);
    PaintTransformGroup group{};
    group.transform = PaintTransform{fitted.a, fitted.b, fitted.c, fitted.d, fitted.e, fitted.f};
    if (frame.has_view_box != 0U) {
        group.bounds = Rect{frame.view_box.left, frame.view_box.top, frame.view_box.right - frame.view_box.left,
                            frame.view_box.bottom - frame.view_box.top};
    } else {
        group.bounds = Rect{0.0, 0.0, frame.width, frame.height};
    }
    painter_.begin_transform(group);
    // Each begin_group's clip, to restore at its end_group.
    std::vector<bool> clipped_groups;
    for (const stx_svg::Draw& step : drawing_.draws()) {
        switch (step.kind) {
        case stx_svg::DrawKind::begin_group: {
            const bool clipped = step.clip != stx_svg::no_index;
            if (clipped) {
                painter_.save();
                clip_to(step.clip);
            }
            PaintGroup paint_group{};
            const bool boxed = step.box.left <= step.box.right;
            paint_group.bounds = boxed ? Rect{step.box.left, step.box.top, step.box.right - step.box.left,
                                              step.box.bottom - step.box.top}
                                       : group.bounds;
            paint_group.opacity = step.opacity;
            paint_group.isolated = true;
            painter_.begin_group(paint_group);
            clipped_groups.push_back(clipped);
            break;
        }
        case stx_svg::DrawKind::end_group:
            painter_.end_group();
            if (!clipped_groups.empty()) {
                if (clipped_groups.back()) painter_.restore();
                clipped_groups.pop_back();
            }
            break;
        case stx_svg::DrawKind::fill:
        case stx_svg::DrawKind::stroke: draw_item(step); break;
        default: break;
        }
    }
    painter_.end_transform();
}

} // namespace

VectorDrawing::VectorDrawing(std::shared_ptr<const detail::VectorDrawingState> state) noexcept
    : state_(std::move(state)) {}

VectorReadResult VectorDrawing::read(const std::span<const std::byte> svg, const bool icon) {
    VectorReadResult result{};
    const std::span<const char> text(reinterpret_cast<const char*>(svg.data()), svg.size());
    const stx_svg::Limits limits = icon ? stx_svg::icon_limits() : stx_svg::Limits{};
    stx_svg::OwnedDrawing owned = stx_svg::read_drawing(text, limits);
    if (!owned.succeeded()) {
        result.error = read_failure_text(owned.failure());
        return result;
    }
    result.drawing = detail::VectorDrawingAccess::make(std::move(owned));
    return result;
}

struct VectorPack::State final {
    stx_svg::Pack pack{};
};

VectorPack::VectorPack(std::shared_ptr<const State> state) noexcept : state_(std::move(state)) {}

std::shared_ptr<const VectorPack> VectorPack::open(const std::span<const std::byte> bytes) {
    stx_svg::OpenError error{};
    stx_svg::Pack pack = stx_svg::Pack::open(bytes, error);
    if (!pack.valid()) return nullptr;
    std::shared_ptr<State> state = make_library_shared<State>();
    (*state).pack = pack;
    std::shared_ptr<const State> shared = std::move(state);
    std::shared_ptr<const VectorPack> made(new VectorPack(std::move(shared)));
    return made;
}

std::size_t VectorPack::size() const noexcept {
    return (*state_).pack.count();
}

std::string_view VectorPack::name(const std::size_t index) const noexcept {
    if (index >= (*state_).pack.count()) return {};
    return (*state_).pack.name(index);
}

std::shared_ptr<const VectorDrawing> VectorPack::drawing(const std::string_view name) const {
    const stx_svg::Pack& pack = (*state_).pack;
    const std::size_t index = pack.find(name);
    if (index >= pack.count()) return nullptr;
    stx_svg::OpenError error{};
    stx_svg::OwnedDrawing owned = stx_svg::OwnedDrawing::adopt(pack.drawing(index).bytes(), error);
    if (!owned.succeeded()) return nullptr;
    return detail::VectorDrawingAccess::make(std::move(owned));
}

Size VectorDrawing::intrinsic_size() const noexcept {
    const stx_svg::Frame& frame = (*state_).drawing().frame();
    const Size size{frame.width, frame.height};
    return size;
}

std::vector<std::string> VectorDrawing::slot_names() const {
    std::vector<std::string> names;
    const stx_svg::Drawing& drawing = (*state_).drawing();
    for (std::uint32_t index = 0U; index < drawing.slots().size(); ++index) {
        names.emplace_back(drawing.slot_name(index));
    }
    return names;
}

bool VectorDrawing::skipped_content() const noexcept {
    const bool skipped = !(*state_).drawing().diagnostics().clean();
    return skipped;
}

std::string VectorDrawing::skipped_summary() const {
    std::string summary;
    const stx_svg::Diagnostics& diagnostics = (*state_).drawing().diagnostics();
    for (std::size_t kind = 0U; kind < stx_svg::skipped_kinds; ++kind) {
        if (diagnostics.counts[kind] == 0U) continue;
        if (!summary.empty()) summary += ", ";
        summary += std::string(stx_svg::skipped_name(static_cast<stx_svg::Skipped>(kind)));
        summary += " x" + std::to_string(diagnostics.counts[kind]);
    }
    return summary;
}

bool VectorDrawing::has_text() const noexcept {
    const bool text = (*state_).drawing().diagnostics().count(stx_svg::Skipped::text) != 0U;
    return text;
}

bool VectorDrawing::has_images() const noexcept {
    const bool images = (*state_).drawing().diagnostics().count(stx_svg::Skipped::image) != 0U;
    return images;
}

bool VectorDrawing::has_filters() const noexcept {
    const stx_svg::Diagnostics& diagnostics = (*state_).drawing().diagnostics();
    const bool filters = diagnostics.count(stx_svg::Skipped::filter) != 0U ||
                         diagnostics.count(stx_svg::Skipped::mask) != 0U;
    return filters;
}

std::size_t VectorDrawing::draw_count() const noexcept {
    const std::size_t count = (*state_).drawing().draws().size();
    return count;
}

void VectorDrawing::paint(Painter& painter, const Rect destination, const VectorColours& colours) const {
    PainterPlayer player(*state_, painter, colours);
    player.play(destination);
}

} // namespace gui_forms
