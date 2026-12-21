// VectorDrawing (include/gui_forms/resources/vector_drawing/vector_drawing.hpp):
// reading, the drawing's facts, and emitter 2, the drawing through a
// Painter. The raster emitters are vector_raster.cpp.

#include "../../collections/array.hpp"
#include "../../collections/vector.hpp"
#include "gui_forms/resources/vector_drawing/vector_drawing.hpp"

#include "vector_drawing_state.hpp"
#include "vector_stroker.hpp"
#include "svg_outliner.hpp"

#include "stx_svg/pack.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/types/part_raster/part_raster.hpp"
#include "gui_forms/surface_material/paint_group_effect/paint_group_effect.hpp"
#include "gui_forms/types/painter/painter.hpp"
#include "stxlib/rounding.hpp"
#include "stxlib/math.hpp"
#include "stxlib/casts.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <string>
#include <vector>
#include <utility>

namespace gui_forms {

namespace {

// stx_svg's float coordinates as GUI.Forms' double ones (exact widenings).
[[nodiscard]] Point point_of(const float x, const float y) noexcept {
    return Point{static_cast<double>(x), static_cast<double>(y)};
}

// A box's edges as a Rect; the extent is taken in float, as the box
// spells it, and then widened.
[[nodiscard]] Rect rect_of(const stx_svg::Box& box) noexcept {
    return Rect{static_cast<double>(box.left), static_cast<double>(box.top), static_cast<double>(box.right - box.left),
                static_cast<double>(box.bottom - box.top)};
}

} // namespace

namespace detail {

PaintPathView VectorDrawingState::path(const std::uint32_t index) const noexcept {
    const std::span<const stx_svg::Path> paths = drawing().paths();
    if (index >= paths.size()) {
        return PaintPathView{};
    }
    const stx_svg::Path& path = paths[index];
    const PaintPathView view{std::span<const PaintPathVerb>(verbs.data() + path.first_verb, path.verb_count),
                             std::span<const Point>(points.data() + path.first_point, path.point_count)};
    return view;
}

std::span<const float> VectorDrawingState::gradient_offsets(const std::uint32_t index) const noexcept {
    const std::span<const stx_svg::Gradient> gradients = drawing().gradients();
    if (index >= gradients.size()) {
        return {};
    }
    const stx_svg::Gradient& gradient = gradients[index];
    if (gradient.first_stop > stop_offsets.size() || gradient.stop_count > stop_offsets.size() - gradient.first_stop) {
        return {};
    }
    const std::span<const float> offsets(stop_offsets.data() + gradient.first_stop, gradient.stop_count);
    return offsets;
}

std::shared_ptr<const VectorDrawing> VectorDrawingAccess::make(stx_svg::OwnedDrawing owned, bool text_present) {
    std::shared_ptr<VectorDrawingState> state = make_library_shared<VectorDrawingState>();
    (*state).owned = std::move(owned);
    (*state).text_present = text_present;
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
    // A pack's recorded boxes are finite but need not bound its points.
    // Compute from the validated paths, at most once per import. A flat
    // solid picture needs no bounds table or per-paint geometry scan.
    for (const stx_svg::Draw& step : drawing.draws()) {
        if (step.kind != stx_svg::DrawKind::fill && step.kind != stx_svg::DrawKind::stroke) { continue; }
        const stx_svg::Map& m = drawing.maps()[step.map];
        if (m.a == 1 && m.b == 0 && m.c == 0 && m.d == 1 && m.e == 0 && m.f == 0 &&
            drawing.paints()[step.paint].kind != stx_svg::PaintKind::gradient) { continue; }
        if ((*state).bounds.resize(drawing.paths().size()).failed()) { throw std::bad_alloc(); }
        for (std::size_t i = 0; i < drawing.paths().size(); ++i) {
            (*state).bounds[i] = paint_path_bounds((*state).path(static_cast<std::uint32_t>(i)));
        }
        break;
    }
    (*state).stop_offsets.reserve(drawing.stops().size());
    for (const stx_svg::Stop& stop : drawing.stops()) {
        (*state).stop_offsets.push_back(stop.offset);
    }
    std::shared_ptr<const VectorDrawingState> shared = std::move(state);
    std::shared_ptr<const VectorDrawing> made(new VectorDrawing(std::move(shared)));
    return made;
}

VectorMap vector_map_of(const stx_svg::Map& map) noexcept {
    const VectorMap result{static_cast<double>(map.a), static_cast<double>(map.b), static_cast<double>(map.c),
                           static_cast<double>(map.d), static_cast<double>(map.e), static_cast<double>(map.f)};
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
    if (slot >= slots.size()) {
        return Color{0U, 0U, 0U, 0U};
    }
    const std::string_view name = drawing.slot_name(slot);
    for (const VectorSlotColour& given : colours.slots) {
        if (given.name == name) {
            return given.color;
        }
    }
    if (slots[slot].current_colour != 0U) {
        return colours.current_color;
    }
    const stx_svg::Colour fallback = slots[slot].fallback;
    const Color colour{fallback.red, fallback.green, fallback.blue, fallback.alpha};
    return colour;
}

} // namespace detail

namespace {

std::string read_failure_text(const stx_svg::ReadFailure& failure) {
    std::string text(stx_svg::read_error_name(failure.error));
    if (failure.error == stx_svg::ReadError::xml) {
        text += " at " + std::to_string(static_cast<std::uint32_t>(failure.line)) + ":" +
                std::to_string(static_cast<std::uint32_t>(failure.column));
    }
    return text;
}

Color with_opacity(const Color colour, const double opacity) noexcept {
    Color result = colour;
    result.alpha =
        static_cast<std::uint8_t>(stxlib::round_to_i64_saturated(std::clamp(opacity, 0.0, 1.0) * colour.alpha));
    return result;
}

StrokeCap cap_of(const stx_svg::LineCap cap) noexcept {
    StrokeCap result = StrokeCap::butt;
    if (cap == stx_svg::LineCap::round) {
        result = StrokeCap::round;
    }
    if (cap == stx_svg::LineCap::square) {
        result = StrokeCap::square;
    }
    return result;
}

StrokeJoin join_of(const stx_svg::LineJoin join) noexcept {
    StrokeJoin result = StrokeJoin::miter;
    if (join == stx_svg::LineJoin::round) {
        result = StrokeJoin::round;
    }
    if (join == stx_svg::LineJoin::bevel) {
        result = StrokeJoin::bevel;
    }
    return result;
}

PolygonFillRule rule_of(const stx_svg::FillRule rule) noexcept {
    const PolygonFillRule result = rule == stx_svg::FillRule::even_odd ? PolygonFillRule::even_odd
                                                                       : PolygonFillRule::nonzero;
    return result;
}

GradientSpreadMode spread_of(const stx_svg::Spread spread) noexcept {
    GradientSpreadMode result = GradientSpreadMode::pad;
    if (spread == stx_svg::Spread::repeat) {
        result = GradientSpreadMode::repeat;
    }
    if (spread == stx_svg::Spread::reflect) {
        result = GradientSpreadMode::reflect;
    }
    return result;
}

PaintTransform transform_of(const detail::VectorMap& map) noexcept {
    const PaintTransform transform{map.a, map.b, map.c, map.d, map.e, map.f};
    return transform;
}

bool identity_map(const detail::VectorMap& map) noexcept {
    const bool identity = map.a == 1.0 && map.b == 0.0 && map.c == 0.0 && map.d == 1.0 && map.e == 0.0 && map.f == 0.0;
    return identity;
}

// Whether `map` keeps angles and lengths' ratios (a rotation, a uniform
// scale, a reflection, a translation): a stroke drawn through it is the
// stroke of the mapped path, so the painter's own stroke serves.
bool similarity(const detail::VectorMap& map) noexcept {
    const double column_x = map.a * map.a + map.b * map.b;
    const double column_y = map.c * map.c + map.d * map.d;
    const double skew = map.a * map.c + map.b * map.d;
    const double size = std::max(column_x, column_y);
    const bool similar = size > 0.0 && std::fabs(column_x - column_y) <= size * 1e-9 && std::fabs(skew) <= size * 1e-9;
    return similar;
}

// The most `map` stretches any length: its larger singular value.
double max_stretch(const detail::VectorMap& map) noexcept {
    const double sum = map.a * map.a + map.b * map.b + map.c * map.c + map.d * map.d;
    const double determinant = map.a * map.d - map.b * map.c;
    const double spread = std::sqrt(std::max(sum * sum - 4.0 * determinant * determinant, 0.0));
    return std::sqrt((sum + spread) * 0.5);
}

bool inverted(const detail::VectorMap& map, detail::VectorMap& inverse) noexcept {
    const double determinant = map.a * map.d - map.b * map.c;
    if (!(std::fabs(determinant) > 1e-12)) {
        return false;
    }
    inverse.a = map.d / determinant;
    inverse.b = -map.b / determinant;
    inverse.c = -map.c / determinant;
    inverse.d = map.a / determinant;
    inverse.e = -(inverse.a * map.e + inverse.c * map.f);
    inverse.f = -(inverse.b * map.e + inverse.d * map.f);
    return true;
}

// The rectangle bounding `rect`'s corners through `map`.
Rect mapped_rect(const detail::VectorMap& map, const Rect rect) noexcept {
    const stx::Array<Point, 4> corners{Point{rect.x, rect.y}, Point{rect.x + rect.width, rect.y},
                                       Point{rect.x, rect.y + rect.height},
                                       Point{rect.x + rect.width, rect.y + rect.height}};
    double left = 0.0;
    double top = 0.0;
    double right = 0.0;
    double bottom = 0.0;
    std::size_t next_corners_position = 0;
    for (const Point& corners_item : corners.view()) {
        const std::size_t index = next_corners_position;
        ++next_corners_position;
        const Point point = detail::vector_apply(map, corners_item);
        left = index == 0U ? point.x : std::min(left, point.x);
        right = index == 0U ? point.x : std::max(right, point.x);
        top = index == 0U ? point.y : std::min(top, point.y);
        bottom = index == 0U ? point.y : std::max(bottom, point.y);
    }
    const Rect result{left, top, right - left, bottom - top};
    return result;
}

Rect grown(const Rect rect, const double reach) noexcept {
    const Rect result{rect.x - reach, rect.y - reach, rect.width + 2.0 * reach, rect.height + 2.0 * reach};
    return result;
}

bool rects_meet(const Rect first, const Rect second) noexcept {
    const bool meet = first.x < second.x + second.width && second.x < first.x + first.width &&
                      first.y < second.y + second.height && second.y < first.y + first.height;
    return meet;
}

// The overlap of two rectangles; empty (zero size) when they do not meet.
Rect intersected(const Rect first, const Rect second) noexcept {
    const double left = std::max(first.x, second.x);
    const double top = std::max(first.y, second.y);
    const double right = std::min(first.x + first.width, second.x + second.width);
    const double bottom = std::min(first.y + first.height, second.y + second.height);
    if (!(right > left && bottom > top)) {
        return Rect{left, top, 0.0, 0.0};
    }
    const Rect result{left, top, right - left, bottom - top};
    return result;
}

Rect united(const Rect first, const Rect second) noexcept {
    const double left = std::min(first.x, second.x);
    const double top = std::min(first.y, second.y);
    const double right = std::max(first.x + first.width, second.x + second.width);
    const double bottom = std::max(first.y + first.height, second.y + second.height);
    const Rect result{left, top, right - left, bottom - top};
    return result;
}

bool empty_rect(const Rect rect) noexcept {
    const bool empty = !(rect.width > 0.0 && rect.height > 0.0);
    return empty;
}

// The map from user space to a group's bounds-local units.
PaintTransform bounds_local(const Rect bounds) noexcept {
    const PaintTransform map{1.0, 0.0, 0.0, 1.0, -bounds.x, -bounds.y};
    return map;
}

bool same_colours(const VectorColours& first, const VectorColours& second) noexcept {
    if (!(first.current_color == second.current_color) || first.slots.size() != second.slots.size()) {
        return false;
    }
    for (std::size_t index = 0U; index < first.slots.size(); ++index) {
        const bool same = first.slots[index].name == second.slots[index].name &&
                          first.slots[index].color == second.slots[index].color;
        if (!same) {
            return false;
        }
    }
    return true;
}

// A stroke's outline kept for a mask shape (SharedPaintPath's owner).
struct HeldOutline final {
    std::vector<PaintPathVerb> verbs{};
    std::vector<Point> points{};
};

// A ramp sampled while the drawing is played: a gradient with a role among
// its stops, or one drawn at an opacity below 1 (the drawing's own samples
// are for full opacity). Owned by the recording that keeps it.
struct PlayedRamp final {
    std::vector<float> offsets{};
    std::vector<std::uint32_t> samples{};
};

// `word` (premultiplied BGRA) times `opacity`.
std::uint32_t faded_word(const std::uint32_t word, const double opacity) noexcept {
    std::uint32_t result = 0U;
    for (std::uint32_t shift = 0U; shift < 32U; shift += 8U) {
        const double channel = static_cast<double>((word >> shift) & 0xFFU) * opacity;
        const std::int64_t rounded = stxlib::round_to_i64_saturated(channel);
        const std::uint32_t faded = static_cast<std::uint32_t>(std::clamp(rounded, std::int64_t{0}, std::int64_t{255}));
        result |= faded << shift;
    }
    return result;
}

// The most shapes of one clip compared pairwise for overlap.
constexpr std::uint32_t maximum_split_clip_shapes = 16U;
// The flattening tolerance of strokes drawn as outlines, in the painter's
// units: a quarter of paint_path_flattening_tolerance, finer than any
// device pixel up to scale 4.
constexpr double outline_tolerance = paint_path_flattening_tolerance * 0.25;
constexpr std::size_t maximum_outline_points = std::size_t{1} << 20U;

// Plays a drawing through a painter (emitter 2). Each draw's geometry is
// the drawing's own shared path (SharedPaintPath), drawn inside a
// transform group of the draw's map, so a recording keeps one path for
// every instance and every present; the frame map is the one transform
// group around it all. A gradient carries the drawing's prepared ramp
// (PreparedGradientFill) and is filled in its own space inside a transform
// group of its map, so a radial gradient under a skew is the skewed
// ellipse it is. A stroke the painter cannot draw as the stroke of the
// mapped path (a gradient stroke, a non-scaling stroke, a stroke under a
// map that is not a similarity) is drawn as its outline
// (vector_stroker.hpp), filled, or clipped to and filled with its gradient.
// A clip of one shape keeps its own rule; a clip of several shapes whose
// bounds do not meet draws the item once per shape, each under its own
// rule, which is the union exactly. An item under overlapping clip shapes
// (at any level of its clip's chain, past the one level drawn shape by
// shape) is drawn in a group whose vector mask (PaintGroupMask, coverage
// mode) holds the whole chain, each level the union of its shapes under
// their own rules: exact on a painter that isolates groups; one that
// cannot draws the item within the clip's bounds and counts the refusal.
// A masked group (SVG mask) is a group whose vector mask holds the mask's
// content as shapes (strokes as their outlines), read by luminance or
// alpha, its region, and the group's own clip chain (folded in, so that
// no path clip stands around the group); a group whose own clip has
// overlapping shapes folds it into a coverage mask likewise.
// Never a wrong picture silently: where the painter would not draw such a
// group as given (it cannot isolate, the group is past
// maximum_paint_group_depth, it would skip the effect: Painter::
// group_support) or the mask cannot say it (a mask content's own clips,
// masks or opacity groups; a mask past its shape cap), the group is baked
// by the raster emitter at the painter's raster scale and drawn as a part
// raster over its bounds, kept in the drawing's state while unchanged
// (VectorPaintReport::raster_fallbacks). Only a painter that composites
// no rasters gets the group as above (VectorPaintReport::unexpressed).
class PainterPlayer final {
public:
    PainterPlayer(std::shared_ptr<const detail::VectorDrawingState> owner, Painter& painter,
                  const VectorColours& colours) noexcept
        : owner_(std::move(owner)), state_(*owner_), drawing_(state_.drawing()), painter_(painter),
          colours_(colours) {}

    void play(Rect destination);
    [[nodiscard]] VectorPaintReport report() const noexcept { return report_; }

private:
    [[nodiscard]] SharedPaintPath shared_path(std::uint32_t path) const noexcept;
    // `path` through `map` into `verbs` and `points` (a clip shape's: a clip
    // cannot sit inside a transform group, whose end would undo it).
    PaintPathView mapped(std::uint32_t path, const detail::VectorMap& map, std::vector<PaintPathVerb>& verbs,
                         std::vector<Point>& points) const;
    [[nodiscard]] std::uint32_t split_level(std::uint32_t clip);
    void clip_to(std::uint32_t clip, std::uint32_t split, std::uint32_t shape);
    void draw_item(const stx_svg::Draw& item, std::size_t index);
    void draw_once(const stx_svg::Draw& item);
    // The item (draw `index`) in a group masked by its clip chain
    // (overlapping shapes).
    void draw_masked(const stx_svg::Draw& item, std::size_t index);
    // A coverage mask of `clip`'s chain over `bounds`.
    [[nodiscard]] std::shared_ptr<const PaintGroupMask> clip_coverage_mask(std::uint32_t clip, Rect bounds) const;
    // Whether mask `index`'s content can be said as shapes: no clips,
    // masks or groups below full opacity inside it.
    [[nodiscard]] bool mask_expressible(std::uint32_t index) const noexcept;
    // The end_group closing the begin_group at `first`.
    [[nodiscard]] std::size_t group_end(std::size_t first) const noexcept;
    // Draws [first, last] baked by the raster emitter over `bounds` (user
    // space) as a part raster; false when the painter composites no
    // rasters or the bake is refused (the caller then draws them itself).
    bool bake_fallback(std::size_t first, std::size_t last, Rect bounds);
    // The host's units (the drawing's intrinsic size) in the frame's
    // destination coordinates: non-scaling strokes' space.
    [[nodiscard]] detail::VectorMap host_map() const noexcept;
    // Whether `clip`'s chain draws exactly through path clips, its level
    // `split` drawn shape by shape.
    [[nodiscard]] bool clip_exact(std::uint32_t clip, std::uint32_t split) const noexcept;
    // The bounds of `clip`'s chain in user space: each level's shapes'
    // bounds united, the levels' intersected; empty when it shows nothing.
    [[nodiscard]] Rect clip_chain_bounds(std::uint32_t clip);
    // `clip`'s chain as clips of `mask`, one a level.
    void add_clip_chain(std::uint32_t clip, PaintGroupMask& mask) const;
    // Mask `index` (with the group's clip chain from `clip`) over `bounds`.
    [[nodiscard]] std::shared_ptr<const PaintGroupMask> svg_mask(std::uint32_t index, std::uint32_t clip,
                                                                 Rect bounds);
    // A mask content's fill or stroke as a shape of `mask`, at `opacity`
    // (its groups' opacities).
    void add_content(const stx_svg::Draw& item, double opacity, PaintGroupMask& mask);
    // The gradient's geometry in its own space into `fill` (kind, start,
    // end, radii, focus, focus radius); false for a radial gradient of no
    // radius.
    [[nodiscard]] bool gradient_geometry(const stx_svg::Gradient& gradient, PreparedGradientFill& fill) const noexcept;
    // The paint's gradient ramp at `opacity` (and its plain stops into
    // stops_): borrowed from the drawing where it has samples and the
    // opacity is 1, else sampled now and owned by the ramp.
    [[nodiscard]] PreparedGradientRamp prepared_ramp(const stx_svg::Paint& paint, double opacity);
    // A gradient over `region` (in the coordinates in force) under the clip
    // in force; `to_space` maps the gradient's space into those
    // coordinates.
    void paint_gradient(const stx_svg::Draw& item, const detail::VectorMap& to_space, Rect region);
    // The stroke's outline into outline_verbs_ and outline_points_, in the
    // frame's content coordinates; false when it is empty.
    bool stroke_outline(const stx_svg::Draw& item, const detail::VectorMap& map);
    [[nodiscard]] Color paint_colour(const stx_svg::Paint& paint, double opacity) const;

    std::shared_ptr<const detail::VectorDrawingState> owner_;
    const detail::VectorDrawingState& state_;
    const stx_svg::Drawing& drawing_;
    Painter& painter_;
    const VectorColours& colours_;
    Rect destination_{};
    detail::VectorMap frame_{};
    std::vector<PaintPathVerb> clip_verbs_{};
    std::vector<Point> clip_points_{};
    std::vector<Point> flat_points_{};
    std::vector<FlattenedContour> flat_contours_{};
    detail::VectorStroker stroker_{};
    std::vector<PaintPathVerb> outline_verbs_{};
    std::vector<Point> outline_points_{};
    std::vector<GradientStop> stops_{};
    std::vector<stx_svg::Colour> ramp_colours_{};
    VectorPaintReport report_{};
};

SharedPaintPath PainterPlayer::shared_path(const std::uint32_t path) const noexcept {
    const SharedPaintPath shared{owner_, state_.path(path)};
    return shared;
}

PaintPathView PainterPlayer::mapped(const std::uint32_t path, const detail::VectorMap& map,
                                    std::vector<PaintPathVerb>& verbs, std::vector<Point>& points) const {
    const PaintPathView source = state_.path(path);
    verbs.insert(verbs.end(), source.verbs.begin(), source.verbs.end());
    for (const Point& point : source.points) {
        points.push_back(detail::vector_apply(map, point));
    }
    const PaintPathView view{verbs, points};
    return view;
}

// The level of `clip`'s chain whose shapes are drawn one at a time: the
// first of several shapes whose bounds meet none of the others'; no_index
// when there is none.
std::uint32_t PainterPlayer::split_level(const std::uint32_t clip) {
    std::uint32_t current = clip;
    for (std::size_t depth = 0U; depth < drawing_.clips().size() && current != stx_svg::no_index; ++depth) {
        const stx_svg::Clip& record = drawing_.clips()[current];
        const bool several = record.shape_count > 1U && record.shape_count <= maximum_split_clip_shapes;
        if (several) {
            std::array<Rect, maximum_split_clip_shapes> bounds{};
            for (std::uint32_t index = 0U; index < record.shape_count; ++index) {
                const stx_svg::ClipShape& shape = drawing_.clip_shapes()[record.first_shape + index];
                clip_verbs_.clear();
                clip_points_.clear();
                const detail::VectorMap map = detail::vector_map_of(drawing_.maps()[shape.map]);
                bounds[index] = paint_path_bounds(mapped(shape.path, map, clip_verbs_, clip_points_));
            }
            bool apart = true;
            for (std::uint32_t first = 0U; first < record.shape_count; ++first) {
                for (std::uint32_t second = first + 1U; second < record.shape_count; ++second) {
                    if (rects_meet(bounds[first], bounds[second])) {
                        apart = false;
                    }
                }
            }
            if (apart) {
                return current;
            }
        }
        current = record.parent;
    }
    return stx_svg::no_index;
}

void PainterPlayer::clip_to(const std::uint32_t clip, const std::uint32_t split, const std::uint32_t shape) {
    // A clip and its parents, each narrowing the clip in force, in user
    // space: one shape under its own rule; the split level's one shape
    // `shape`; several shapes that meet as one nonzero path.
    std::uint32_t current = clip;
    for (std::size_t depth = 0U; depth < drawing_.clips().size() && current != stx_svg::no_index; ++depth) {
        const stx_svg::Clip& record = drawing_.clips()[current];
        clip_verbs_.clear();
        clip_points_.clear();
        const bool one = record.shape_count == 1U || current == split;
        PolygonFillRule rule = PolygonFillRule::nonzero;
        if (one && record.shape_count != 0U) {
            const std::uint32_t chosen = current == split ? shape : 0U;
            const stx_svg::ClipShape& only = drawing_.clip_shapes()[record.first_shape + chosen];
            static_cast<void>(mapped(only.path, detail::vector_map_of(drawing_.maps()[only.map]), clip_verbs_,
                                     clip_points_));
            rule = rule_of(only.rule);
        } else {
            for (std::uint32_t index = 0U; index < record.shape_count; ++index) {
                const stx_svg::ClipShape& each = drawing_.clip_shapes()[record.first_shape + index];
                static_cast<void>(mapped(each.path, detail::vector_map_of(drawing_.maps()[each.map]), clip_verbs_,
                                         clip_points_));
            }
        }
        // No shapes clip everything away: an empty path is refused, which
        // clip_path answers by clipping everything.
        const PaintPathView path{clip_verbs_, clip_points_};
        painter_.clip_path(path, rule);
        current = record.parent;
    }
}

Color PainterPlayer::paint_colour(const stx_svg::Paint& paint, const double opacity) const {
    Color colour{paint.colour.red, paint.colour.green, paint.colour.blue, paint.colour.alpha};
    if (paint.kind == stx_svg::PaintKind::slot) {
        colour = detail::vector_slot_colour(drawing_, paint.slot, colours_);
    }
    const Color result = with_opacity(colour, opacity);
    return result;
}

PreparedGradientRamp PainterPlayer::prepared_ramp(const stx_svg::Paint& paint, const double opacity) {
    const stx_svg::Gradient& gradient = drawing_.gradients()[paint.gradient];
    const std::span<const stx_svg::Stop> stops = drawing_.gradient_stops(paint.gradient);
    // The stops as plain stops, for painters that draw from them.
    stops_.clear();
    ramp_colours_.clear();
    for (const stx_svg::Stop& stop : stops) {
        Color colour{stop.colour.red, stop.colour.green, stop.colour.blue, stop.colour.alpha};
        if (stop.slot != stx_svg::no_index) {
            colour = with_opacity(detail::vector_slot_colour(drawing_, stop.slot, colours_),
                                  static_cast<double>(stop.opacity));
        }
        ramp_colours_.push_back(stx_svg::Colour{colour.red, colour.green, colour.blue, colour.alpha});
        if (stops_.size() < maximum_gradient_stops) {
            stops_.push_back(GradientStop{static_cast<double>(stop.offset), with_opacity(colour, opacity)});
        }
    }
    if (stops_.size() == 1U) {
        stops_.push_back(GradientStop{1.0, stops_[0].color});
    }
    // The ramp: the drawing's own samples where it has them and the draw is
    // opaque, borrowed from the drawing; otherwise sampled now, once per
    // play, and owned by what records it.
    PreparedGradientRamp ramp{};
    const std::span<const std::uint32_t> ready = drawing_.gradient_samples(paint.gradient);
    if (!ready.empty() && opacity >= 1.0) {
        ramp = PreparedGradientRamp{owner_, state_.gradient_offsets(paint.gradient), ready};
        return ramp;
    }
    std::shared_ptr<PlayedRamp> played = detail::make_library_shared<PlayedRamp>();
    const std::span<const float> offsets = state_.gradient_offsets(paint.gradient);
    (*played).offsets.assign(offsets.begin(), offsets.end());
    (*played).samples.assign(stx_svg::ramp_sample_count(ramp_colours_.size()), 0U);
    if (stx_svg::sample_ramp(ramp_colours_, gradient.interpolation, (*played).samples)) {
        for (std::uint32_t& word : (*played).samples) {
            word = faded_word(word, opacity);
        }
        const std::span<const float> played_offsets((*played).offsets.data(), (*played).offsets.size());
        const std::span<const std::uint32_t> played_samples((*played).samples.data(), (*played).samples.size());
        std::shared_ptr<const PlayedRamp> kept = std::move(played);
        ramp = PreparedGradientRamp{std::move(kept), played_offsets, played_samples};
    }
    return ramp;
}

bool PainterPlayer::gradient_geometry(const stx_svg::Gradient& gradient, PreparedGradientFill& fill) const noexcept {
    if (gradient.kind == stx_svg::GradientKind::linear) {
        fill.kind = PreparedGradientKind::linear;
        fill.start = point_of(gradient.x1, gradient.y1);
        fill.end = point_of(gradient.x2, gradient.y2);
        return true;
    }
    // In the gradient's own space the ellipse is a circle. A focus on or
    // outside it moves just inside (SVG 1.1 section 13.2.3), as the
    // raster does. The focal radius (SVG 2 fr) goes as a fraction of r;
    // the painter's form needs the focal circle inside the end circle,
    // so a larger one is held just inside (the raster draws the open
    // cone exactly).
    const Point centre = point_of(gradient.cx, gradient.cy);
    const double radius = static_cast<double>(gradient.r);
    if (!(radius > 0.0)) {
        return false;
    }
    Point focus = point_of(gradient.fx, gradient.fy);
    double distance = stxlib::math::hypot(focus.x - centre.x, focus.y - centre.y);
    if (distance > radius * 0.99 && distance > 0.0) {
        focus = Point{centre.x + (focus.x - centre.x) * (radius * 0.99 / distance),
                      centre.y + (focus.y - centre.y) * (radius * 0.99 / distance)};
        distance = radius * 0.99;
    }
    const double room = 0.99 - distance / radius;
    const double focus_radius = std::clamp(static_cast<double>(gradient.fr) / radius, 0.0, std::max(0.0, room));
    const bool focal = distance > 0.0 || focus_radius > 0.0;
    fill.kind = focal ? PreparedGradientKind::focal : PreparedGradientKind::radial;
    fill.start = centre;
    fill.radii = Size{radius, radius};
    fill.focus = focus;
    fill.focus_radius = focal ? focus_radius : 0.0;
    return true;
}

void PainterPlayer::paint_gradient(const stx_svg::Draw& item, const detail::VectorMap& to_space, const Rect region) {
    const stx_svg::Paint& paint = drawing_.paints()[item.paint];
    const stx_svg::Gradient& gradient = drawing_.gradients()[paint.gradient];
    detail::VectorMap from_space{};
    if (!inverted(to_space, from_space)) {
        return;
    }
    if (drawing_.gradient_stops(paint.gradient).empty()) {
        return;
    }
    const double opacity = std::clamp(static_cast<double>(item.opacity), 0.0, 1.0);
    PreparedGradientFill fill{};
    fill.ramp = prepared_ramp(paint, opacity);
    fill.rect = mapped_rect(from_space, region);
    fill.spread = spread_of(gradient.spread);
    fill.stops = std::span<const GradientStop>(stops_.data(), stops_.size());
    if (!gradient_geometry(gradient, fill)) {
        return;
    }
    const bool transformed = !identity_map(to_space);
    if (transformed) {
        painter_.begin_transform(PaintTransformGroup{fill.rect, transform_of(to_space)});
    }
    painter_.fill_prepared_gradient(fill);
    if (transformed) {
        painter_.end_transform();
    }
}

detail::VectorMap PainterPlayer::host_map() const noexcept {
    const stx_svg::Frame& frame = drawing_.frame();
    const bool boxed = frame.has_view_box != 0U;
    const double box_width = boxed ? static_cast<double>(frame.view_box.right - frame.view_box.left) : 0.0;
    const double box_height = boxed ? static_cast<double>(frame.view_box.bottom - frame.view_box.top) : 0.0;
    const double host_width = frame.width > 0.0F ? static_cast<double>(frame.width) : box_width;
    const double host_height = frame.height > 0.0F ? static_cast<double>(frame.height) : box_height;
    detail::VectorMap host{};
    host.a = host_width > 0.0 ? destination_.width / host_width : 1.0;
    host.d = host_height > 0.0 ? destination_.height / host_height : 1.0;
    host.e = destination_.x;
    host.f = destination_.y;
    return host;
}

bool PainterPlayer::stroke_outline(const stx_svg::Draw& item, const detail::VectorMap& map) {
    const stx_svg::Stroke& stroke = drawing_.strokes()[item.stroke];
    // The stroke's space: the path's own for a scaling stroke, the host's
    // (the drawing's intrinsic size over the destination) for a non-scaling
    // one. `to_stroke` takes the path there, `to_content` the outline into
    // the frame's content coordinates.
    detail::VectorMap to_stroke{};
    detail::VectorMap to_content = map;
    if (stroke.non_scaling != 0U) {
        const detail::VectorMap host = host_map();
        detail::VectorMap host_inverse{};
        detail::VectorMap frame_inverse{};
        if (!inverted(host, host_inverse) || !inverted(frame_, frame_inverse)) {
            return false;
        }
        to_stroke = detail::vector_multiply(host_inverse, detail::vector_multiply(frame_, map));
        to_content = detail::vector_multiply(frame_inverse, host);
    }
    const detail::VectorMap path_to_device = detail::vector_multiply(frame_, map);
    const detail::VectorMap stroke_to_device = detail::vector_multiply(frame_, to_content);
    const PaintPathView path = state_.path(item.path);
    const double tolerance = outline_tolerance / std::max(max_stretch(path_to_device), 1e-9);
    FlattenedPath flattened{};
    for (std::size_t capacity = 4096U; capacity <= maximum_outline_points; capacity *= 4U) {
        flat_points_.resize(capacity);
        flat_contours_.resize(std::max<std::size_t>(capacity / 8U, 256U));
        flattened = flatten_paint_path(path, tolerance, flat_points_, flat_contours_);
        if (!flattened.truncated) {
            break;
        }
    }
    for (std::size_t index = 0U; index < flattened.point_count; ++index) {
        flat_points_[index] = detail::vector_apply(to_stroke, flat_points_[index]);
    }
    std::array<double, stx_svg::maximum_dashes> dashes{};
    for (std::size_t index = 0U; index < stroke.dash_count; ++index) {
        dashes[index] = static_cast<double>(stroke.dashes[index]);
    }
    detail::VectorStrokeShape shape{};
    shape.half_width = static_cast<double>(stroke.width) * 0.5;
    shape.join = stroke.join;
    shape.miter_limit = static_cast<double>(stroke.miter_limit);
    shape.cap = stroke.cap;
    shape.dashes = std::span<const double>(dashes.data(), stroke.dash_count);
    shape.dash_offset = static_cast<double>(stroke.dash_offset);
    shape.tolerance = outline_tolerance / std::max(max_stretch(stroke_to_device), 1e-9);
    shape.device_pixel = 1.0 / std::max(max_stretch(stroke_to_device), 1e-9);
    stroker_.stroke(std::span<const Point>(flat_points_.data(), flattened.point_count),
                    std::span<const FlattenedContour>(flat_contours_.data(), flattened.contour_count), shape);
    stroker_.outline_path(outline_verbs_, outline_points_);
    for (Point& point : outline_points_) {
        point = detail::vector_apply(to_content, point);
    }
    return !outline_verbs_.empty();
}

void PainterPlayer::draw_once(const stx_svg::Draw& item) {
    const detail::VectorMap map = detail::vector_map_of(drawing_.maps()[item.map]);
    const stx_svg::Paint& paint = drawing_.paints()[item.paint];
    const bool gradient = paint.kind == stx_svg::PaintKind::gradient;
    const SharedPaintPath path = shared_path(item.path);
    const bool transformed = !identity_map(map);
    if (item.kind == stx_svg::DrawKind::fill) {
        const Rect bounds = transformed || gradient ? state_.bounds[item.path] : Rect{};
        if (transformed) {
            painter_.begin_transform(PaintTransformGroup{bounds, transform_of(map)});
        }
        if (gradient) {
            painter_.save();
            painter_.clip_shared_path(path, rule_of(item.rule));
            paint_gradient(item, detail::vector_map_of(paint.map), bounds);
            painter_.restore();
        } else {
            painter_.fill_shared_path(path, paint_colour(paint, static_cast<double>(item.opacity)), rule_of(item.rule));
        }
        if (transformed) {
            painter_.end_transform();
        }
        return;
    }
    const stx_svg::Stroke& stroke = drawing_.strokes()[item.stroke];
    const bool native = !gradient && stroke.non_scaling == 0U && similarity(detail::vector_multiply(frame_, map));
    if (native) {
        // The painter's stroke, in the path's own space under its map: the
        // width, joins, caps and dashes all scale with it, as SVG's do.
        StrokeStyle style{};
        style.color = paint_colour(paint, static_cast<double>(item.opacity));
        style.width = static_cast<double>(stroke.width);
        style.join = join_of(stroke.join);
        style.miter_limit = static_cast<double>(stroke.miter_limit);
        style.cap = cap_of(stroke.cap);
        style.dash_count = std::min<std::size_t>(stroke.dash_count, maximum_dash_intervals);
        for (std::size_t index = 0U; index < style.dash_count; ++index) {
            style.dashes[index] = static_cast<double>(stroke.dashes[index]);
        }
        style.dash_phase = static_cast<double>(stroke.dash_offset);
        if (transformed) {
            const double reach = style.width * 0.5 * std::max(static_cast<double>(stroke.miter_limit), 1.5) + 1.0;
            const Rect bounds = grown(state_.bounds[item.path], reach);
            painter_.begin_transform(PaintTransformGroup{bounds, transform_of(map)});
        }
        painter_.stroke_shared_path(path, style);
        if (transformed) {
            painter_.end_transform();
        }
        return;
    }
    if (!stroke_outline(item, map)) {
        return;
    }
    const PaintPathView outline{outline_verbs_, outline_points_};
    // A sub-pixel dash pattern was stroked solid: drawn at its duty.
    stx_svg::Draw shown = item;
    shown.opacity = static_cast<float>(static_cast<double>(item.opacity) * stroker_.coverage_scale());
    if (!gradient) {
        painter_.fill_path(outline, paint_colour(paint, static_cast<double>(shown.opacity)), PolygonFillRule::nonzero);
        return;
    }
    painter_.save();
    painter_.clip_path(outline, PolygonFillRule::nonzero);
    paint_gradient(shown, detail::vector_multiply(map, detail::vector_map_of(paint.map)), paint_path_bounds(outline));
    painter_.restore();
}

bool PainterPlayer::clip_exact(const std::uint32_t clip, const std::uint32_t split) const noexcept {
    std::uint32_t current = clip;
    for (std::size_t depth = 0U; depth < drawing_.clips().size() && current != stx_svg::no_index; ++depth) {
        const stx_svg::Clip& record = drawing_.clips()[current];
        if (record.shape_count > 1U && current != split) {
            return false;
        }
        current = record.parent;
    }
    return true;
}

Rect PainterPlayer::clip_chain_bounds(const std::uint32_t clip) {
    Rect bounds{};
    bool first_level = true;
    std::uint32_t current = clip;
    for (std::size_t depth = 0U; depth < drawing_.clips().size() && current != stx_svg::no_index; ++depth) {
        const stx_svg::Clip& record = drawing_.clips()[current];
        Rect level{};
        for (std::uint32_t index = 0U; index < record.shape_count; ++index) {
            const stx_svg::ClipShape& shape = drawing_.clip_shapes()[record.first_shape + index];
            clip_verbs_.clear();
            clip_points_.clear();
            const detail::VectorMap map = detail::vector_map_of(drawing_.maps()[shape.map]);
            const Rect shape_bounds = paint_path_bounds(mapped(shape.path, map, clip_verbs_, clip_points_));
            level = index == 0U ? shape_bounds : united(level, shape_bounds);
        }
        if (record.shape_count == 0U || empty_rect(level)) {
            return Rect{};
        }
        bounds = first_level ? level : intersected(bounds, level);
        if (empty_rect(bounds)) {
            return Rect{};
        }
        first_level = false;
        current = record.parent;
    }
    return bounds;
}

void PainterPlayer::add_clip_chain(const std::uint32_t clip, PaintGroupMask& mask) const {
    std::uint32_t current = clip;
    for (std::size_t depth = 0U; depth < drawing_.clips().size() && current != stx_svg::no_index; ++depth) {
        const stx_svg::Clip& record = drawing_.clips()[current];
        PaintGroupMaskClip level{};
        for (std::uint32_t index = 0U; index < record.shape_count; ++index) {
            const stx_svg::ClipShape& shape = drawing_.clip_shapes()[record.first_shape + index];
            PaintGroupMaskShape each{};
            each.path = shared_path(shape.path);
            each.map = transform_of(detail::vector_map_of(drawing_.maps()[shape.map]));
            each.rule = rule_of(shape.rule);
            level.shapes.push_back(std::move(each));
        }
        mask.clips.push_back(std::move(level));
        current = record.parent;
    }
}

std::shared_ptr<const PaintGroupMask> PainterPlayer::clip_coverage_mask(const std::uint32_t clip,
                                                                        const Rect bounds) const {
    std::shared_ptr<PaintGroupMask> mask = detail::make_library_shared<PaintGroupMask>();
    (*mask).mode = PaintGroupMaskMode::coverage;
    (*mask).map = bounds_local(bounds);
    add_clip_chain(clip, *mask);
    std::shared_ptr<const PaintGroupMask> kept = std::move(mask);
    return kept;
}

bool PainterPlayer::mask_expressible(const std::uint32_t index) const noexcept {
    for (const stx_svg::Draw& item : drawing_.mask_content(index)) {
        if (item.kind == stx_svg::DrawKind::begin_mask || item.mask != stx_svg::no_index) {
            return false;
        }
        if (item.clip != stx_svg::no_index) {
            return false;
        }
        if (item.kind == stx_svg::DrawKind::begin_group && item.opacity < 1.0F) {
            return false;
        }
    }
    return true;
}

std::size_t PainterPlayer::group_end(const std::size_t first) const noexcept {
    const std::span<const stx_svg::Draw> draws = drawing_.draws();
    std::size_t depth = 0U;
    for (std::size_t index = first; index < draws.size(); ++index) {
        if (draws[index].kind == stx_svg::DrawKind::begin_group) {
            ++depth;
        }
        if (draws[index].kind == stx_svg::DrawKind::end_group) {
            if (depth != 0U) {
                --depth;
            }
            if (depth == 0U) {
                return index;
            }
        }
    }
    return draws.empty() ? 0U : draws.size() - 1U;
}

bool PainterPlayer::bake_fallback(const std::size_t first, const std::size_t last, const Rect bounds) {
    const PaintGroupSupport support = painter_.group_support();
    const double scale = support.raster_scale;
    if (!(scale > 0.0) || !std::isfinite(scale)) {
        return false;
    }
    if (empty_rect(bounds)) {
        ++report_.raster_fallbacks;
        return true;
    }
    // The bounds at the raster scale through the frame (a scale and a
    // translation), whole pixels covering them.
    const double across = stxlib::math::hypot(frame_.a, frame_.b) * scale;
    const double down = stxlib::math::hypot(frame_.c, frame_.d) * scale;
    const double width = std::ceil(bounds.width * across - 1e-9);
    const double height = std::ceil(bounds.height * down - 1e-9);
    if (!(width >= 1.0 && height >= 1.0)) {
        ++report_.raster_fallbacks;
        return true;
    }
    const double side = static_cast<double>(maximum_vector_raster_side);
    if (width > side || height > side) {
        return false;
    }
    const DeviceExtent extent{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
    // User space onto the extent: the bounds stretched over it exactly.
    detail::VectorMap bake{};
    bake.a = width / bounds.width;
    bake.d = height / bounds.height;
    bake.e = -bounds.x * bake.a;
    bake.f = -bounds.y * bake.d;
    // The host's units reach the extent through the destination's
    // coordinates, then user space.
    detail::VectorMap frame_inverse{};
    if (!inverted(frame_, frame_inverse)) {
        return false;
    }
    const detail::VectorMap host = detail::vector_multiply(bake, detail::vector_multiply(frame_inverse, host_map()));
    std::shared_ptr<const PartRaster> raster{};
    {
        const stxlib::ScopedLock hold(state_.fallback_lock);
        for (const detail::VectorFallbackRaster& kept : state_.fallbacks) {
            const bool same = kept.first == first && kept.last == last && kept.bounds == bounds &&
                              kept.extent == extent && kept.scale == scale && same_colours(kept.colours, colours_);
            if (same) {
                raster = kept.raster;
            }
        }
    }
    if (!raster) {
        raster = detail::vector_bake_draws(state_, first, last, bake, host, extent, DeviceScale{scale}, colours_);
        if (!raster) {
            return false;
        }
        const stxlib::ScopedLock hold(state_.fallback_lock);
        if (state_.fallbacks.size() >= detail::maximum_vector_fallback_rasters) {
            state_.fallbacks.erase(state_.fallbacks.begin());
        }
        state_.fallbacks.push_back(detail::VectorFallbackRaster{first, last, bounds, extent, scale, colours_, raster});
    }
    painter_.draw_part_raster_scaled(raster, bounds);
    ++report_.raster_fallbacks;
    return true;
}

void PainterPlayer::draw_masked(const stx_svg::Draw& item, const std::size_t index) {
    const Rect bounds = clip_chain_bounds(item.clip);
    if (empty_rect(bounds)) {
        return;
    }
    const std::shared_ptr<const PaintGroupMask> mask = clip_coverage_mask(item.clip, bounds);
    if (!painter_.group_support().effects || !valid_paint_group_mask(*mask)) {
        if (bake_fallback(index, index, bounds)) {
            return;
        }
        ++report_.unexpressed;
    }
    std::shared_ptr<PaintGroupEffect> effect = detail::make_library_shared<PaintGroupEffect>();
    (*effect).vector_mask = mask;
    PaintGroup group{};
    group.bounds = bounds;
    group.isolated = true;
    group.effect = std::move(effect);
    painter_.begin_group(group);
    draw_once(item);
    painter_.end_group();
}

void PainterPlayer::add_content(const stx_svg::Draw& item, const double opacity, PaintGroupMask& mask) {
    const stx_svg::Paint& paint = drawing_.paints()[item.paint];
    const detail::VectorMap map = detail::vector_map_of(drawing_.maps()[item.map]);
    PaintGroupMaskShape shape{};
    shape.opacity = opacity * std::clamp(static_cast<double>(item.opacity), 0.0, 1.0);
    detail::VectorMap gradient_to_shape = detail::vector_map_of(paint.map);
    if (item.kind == stx_svg::DrawKind::fill) {
        shape.path = shared_path(item.path);
        shape.map = transform_of(map);
        shape.rule = rule_of(item.rule);
    } else {
        // The outline, in user space: the shape's map is the identity, and
        // the gradient's space reaches it through the draw's map.
        if (!stroke_outline(item, map)) {
            return;
        }
        // A sub-pixel dash pattern was stroked solid: drawn at its duty.
        shape.opacity = shape.opacity * stroker_.coverage_scale();
        std::shared_ptr<HeldOutline> held = detail::make_library_shared<HeldOutline>();
        (*held).verbs = outline_verbs_;
        (*held).points = outline_points_;
        const PaintPathView view{std::span<const PaintPathVerb>((*held).verbs.data(), (*held).verbs.size()),
                                 std::span<const Point>((*held).points.data(), (*held).points.size())};
        std::shared_ptr<const HeldOutline> kept = std::move(held);
        shape.path = SharedPaintPath{std::move(kept), view};
        shape.rule = PolygonFillRule::nonzero;
        gradient_to_shape = detail::vector_multiply(map, gradient_to_shape);
    }
    if (paint.kind == stx_svg::PaintKind::gradient) {
        const stx_svg::Gradient& gradient = drawing_.gradients()[paint.gradient];
        if (drawing_.gradient_stops(paint.gradient).empty()) {
            return;
        }
        PreparedGradientFill fill{};
        if (!gradient_geometry(gradient, fill)) {
            return;
        }
        PaintGroupMaskGradient& graded = shape.gradient;
        graded.kind = fill.kind;
        graded.start = fill.start;
        graded.end = fill.end;
        graded.radii = fill.radii;
        graded.focus = fill.focus;
        graded.focus_radius = fill.focus_radius;
        graded.spread = spread_of(gradient.spread);
        graded.ramp = prepared_ramp(paint, 1.0);
        graded.map = transform_of(gradient_to_shape);
        if (!graded.ramp.owner) {
            return;
        }
    } else {
        shape.colour = paint_colour(paint, 1.0);
    }
    mask.shapes.push_back(std::move(shape));
}

std::shared_ptr<const PaintGroupMask> PainterPlayer::svg_mask(const std::uint32_t index, const std::uint32_t clip,
                                                              const Rect bounds) {
    const stx_svg::Mask& record = drawing_.masks()[index];
    std::shared_ptr<PaintGroupMask> mask = detail::make_library_shared<PaintGroupMask>();
    (*mask).mode = record.mode == stx_svg::MaskMode::alpha ? PaintGroupMaskMode::alpha : PaintGroupMaskMode::luminance;
    (*mask).map = bounds_local(bounds);
    if (record.has_region != 0U && record.region_map < drawing_.maps().size()) {
        const detail::VectorMap map = detail::vector_map_of(drawing_.maps()[record.region_map]);
        const stx_svg::Box& box = record.region;
        (*mask).region = std::array<Point, 4>{detail::vector_apply(map, point_of(box.left, box.top)),
                                              detail::vector_apply(map, point_of(box.right, box.top)),
                                              detail::vector_apply(map, point_of(box.right, box.bottom)),
                                              detail::vector_apply(map, point_of(box.left, box.bottom))};
        (*mask).has_region = true;
    }
    if (clip != stx_svg::no_index) {
        add_clip_chain(clip, *mask);
    }
    // The content in order: its groups' opacities multiplied into their
    // shapes; nested masks' runs (begin_mask ... end_mask) skipped.
    stx::Vector<double> opacities;
    double opacity = 1.0;
    std::size_t nested = 0U;
    for (const stx_svg::Draw& item : drawing_.mask_content(index)) {
        if (item.kind == stx_svg::DrawKind::begin_mask) {
            ++nested;
            continue;
        }
        if (item.kind == stx_svg::DrawKind::end_mask) {
            if (nested != 0U) {
                --nested;
            }
            continue;
        }
        if (nested != 0U) {
            continue;
        }
        if (item.kind == stx_svg::DrawKind::begin_group) {
            opacities.append_or_throw(opacity);
            opacity *= std::clamp(static_cast<double>(item.opacity), 0.0, 1.0);
            continue;
        }
        if (item.kind == stx_svg::DrawKind::end_group) {
            if (!opacities.empty()) {
                opacity = opacities.take_last();
            }
            continue;
        }
        add_content(item, opacity, *mask);
    }
    std::shared_ptr<const PaintGroupMask> kept = std::move(mask);
    return kept;
}

void PainterPlayer::draw_item(const stx_svg::Draw& item, const std::size_t index) {
    if (item.clip == stx_svg::no_index) {
        draw_once(item);
        return;
    }
    const std::uint32_t split = split_level(item.clip);
    if (!clip_exact(item.clip, split)) {
        draw_masked(item, index);
        return;
    }
    const std::uint32_t shapes = split == stx_svg::no_index ? 1U : drawing_.clips()[split].shape_count;
    for (std::uint32_t shape = 0U; shape < shapes; ++shape) {
        painter_.save();
        clip_to(item.clip, split, shape);
        draw_once(item);
        painter_.restore();
    }
}

void PainterPlayer::play(const Rect destination) {
    const stx_svg::Frame& frame = drawing_.frame();
    destination_ = destination;
    frame_ = detail::vector_frame_map(frame, destination);
    PaintTransformGroup group{};
    group.transform = transform_of(frame_);
    if (frame.has_view_box != 0U) {
        group.bounds = rect_of(frame.view_box);
    } else {
        group.bounds = Rect{0.0, 0.0, static_cast<double>(frame.width), static_cast<double>(frame.height)};
    }
    painter_.begin_transform(group);
    // Each begin_group's clip, to restore at its end_group. A group's clip
    // of several shapes is joined into one nonzero path: its content cannot
    // be drawn once per shape.
    std::vector<bool> clipped_groups;
    const std::span<const stx_svg::Draw> draws = drawing_.draws();
    for (std::size_t index = 0U; index < draws.size(); ++index) {
        const stx_svg::Draw& step = draws[index];
        switch (step.kind) {
        case stx_svg::DrawKind::begin_group: {
            // A masked group's clip, or a clip of overlapping shapes, goes
            // into the group's vector mask: a path clip around the group
            // would keep a painter from isolating it.
            const bool masked = step.mask < drawing_.masks().size();
            const bool clip_overlaps = step.clip != stx_svg::no_index && !clip_exact(step.clip, stx_svg::no_index);
            const bool folded = masked || clip_overlaps;
            const bool clipped = step.clip != stx_svg::no_index && !folded;
            PaintGroup paint_group{};
            const bool boxed = step.box.left <= step.box.right;
            paint_group.bounds = boxed ? rect_of(step.box) : group.bounds;
            paint_group.opacity = static_cast<double>(step.opacity);
            paint_group.isolated = true;
            if (masked) {
                const stx_svg::Mask& record = drawing_.masks()[step.mask];
                if (record.has_region != 0U && record.region_map < drawing_.maps().size()) {
                    const detail::VectorMap region_map = detail::vector_map_of(drawing_.maps()[record.region_map]);
                    const stx_svg::Box& box = record.region;
                    const Rect region = rect_of(box);
                    paint_group.bounds = intersected(paint_group.bounds, mapped_rect(region_map, region));
                }
            }
            if (folded && step.clip != stx_svg::no_index) {
                paint_group.bounds = intersected(paint_group.bounds, clip_chain_bounds(step.clip));
            }
            std::shared_ptr<const PaintGroupMask> mask{};
            if (masked) {
                mask = svg_mask(step.mask, step.clip, paint_group.bounds);
            } else if (clip_overlaps) {
                mask = clip_coverage_mask(step.clip, paint_group.bounds);
            }
            // Where the painter would not draw the group as given, or its
            // mask cannot say the drawing's, the raster emitter bakes it.
            const bool needs_isolation = folded || step.opacity < 1.0F;
            const bool sayable = (!masked || mask_expressible(step.mask)) && (!mask || valid_paint_group_mask(*mask));
            if (needs_isolation && (!painter_.group_support().effects || !sayable)) {
                const std::size_t end = group_end(index);
                if (bake_fallback(index, end, paint_group.bounds)) {
                    index = end;
                    break;
                }
                ++report_.unexpressed;
            }
            if (clipped) {
                painter_.save();
                clip_to(step.clip, stx_svg::no_index, 0U);
            }
            if (mask) {
                std::shared_ptr<PaintGroupEffect> effect = detail::make_library_shared<PaintGroupEffect>();
                (*effect).vector_mask = std::move(mask);
                paint_group.effect = std::move(effect);
            }
            painter_.begin_group(paint_group);
            clipped_groups.push_back(clipped);
            break;
        }
        case stx_svg::DrawKind::end_group:
            painter_.end_group();
            if (!clipped_groups.empty()) {
                if (clipped_groups.back()) {
                    painter_.restore();
                }
                clipped_groups.pop_back();
            }
            break;
        case stx_svg::DrawKind::fill:
        case stx_svg::DrawKind::stroke: draw_item(step, index); break;
        case stx_svg::DrawKind::begin_mask:
        case stx_svg::DrawKind::end_mask:
            // Mask brackets are in mask_draws(), drawn through svg_mask; draws() holds none.
            break;
        default:
            // A kind outside the enumeration draws nothing.
            break;
        }
    }
    painter_.end_transform();
}

} // namespace

VectorDrawing::VectorDrawing(std::shared_ptr<const detail::VectorDrawingState> state) noexcept
    : state_(std::move(state)) {}

namespace {

VectorReadResult import_svg(const std::span<const std::byte> svg, const std::string_view element,
                            const VectorReadOptions& options) {
    VectorReadResult result{};
    const std::span<const char> text(stxlib::byte_view<const char>(svg.data()), svg.size());
    const stx_svg::Limits limits = options.icon ? stx_svg::icon_limits() : stx_svg::Limits{};
    detail::SvgOutliner outliner(options.text, options.font);
    stx_svg::TextSource* const source = options.text == VectorText::skipped ? nullptr : &outliner;
    stx_svg::OwnedDrawing owned = stx_svg::read_drawing(text, limits, stx_svg::ReadOptions{source, element});
    if (!owned.succeeded()) {
        result.error = read_failure_text(owned.failure());
        return result;
    }
    result.drawing = detail::VectorDrawingAccess::make(std::move(owned), outliner.seen());
    return result;
}

} // namespace

VectorReadResult VectorDrawing::read(const std::span<const std::byte> svg, const std::string_view element,
                                     const VectorReadOptions& options) {
    return import_svg(svg, element, options);
}

VectorReadResult VectorDrawing::read(const std::span<const std::byte> svg, const bool icon) {
    VectorReadOptions options{};
    options.text = icon ? VectorText::skipped : VectorText::bundled;
    options.icon = icon;
    return import_svg(svg, {}, options);
}

VectorReadResult VectorDrawing::read_item(const std::span<const std::byte> svg, const std::string_view element,
                                          const std::span<const std::byte> font, const bool icon) {
    VectorReadOptions options{};
    if (!font.empty()) {
        options.text = VectorText::supplied;
    } else {
        options.text = icon ? VectorText::skipped : VectorText::bundled;
    }
    options.font = font;
    options.icon = icon;
    return import_svg(svg, element, options);
}

struct VectorDocument::State final {
    // The file and a supplied face, copied in; `options.font` is left empty
    // and each read points it at `font`.
    stxlib::Vector<std::byte> source{};
    stxlib::Vector<std::byte> font{};
    VectorReadOptions options{};
    std::shared_ptr<const VectorDrawing> drawing{};
};

VectorDocument::VectorDocument(std::shared_ptr<const State> state) noexcept : state_(std::move(state)) {}

namespace {

// `bytes` copied into `copy`; false (copy empty) when storage is refused.
bool copy_bytes(const std::span<const std::byte> bytes, stxlib::Vector<std::byte>& copy) noexcept {
    if (bytes.empty()) {
        return true;
    }
    if (copy.resize(bytes.size()).failed()) {
        return false;
    }
    std::memcpy(copy.mutable_view().data(), bytes.data(), bytes.size());
    return true;
}

} // namespace

VectorDocumentResult VectorDocument::open(const std::span<const std::byte> svg, const VectorReadOptions& options) {
    VectorDocumentResult result{};
    // The read bounds the file (stx_svg's input limit) before it is copied.
    VectorReadResult whole = import_svg(svg, {}, options);
    if (!whole.drawing) {
        result.error = std::move(whole.error);
        return result;
    }
    std::shared_ptr<State> state = detail::make_library_shared<State>();
    if (!copy_bytes(svg, (*state).source) || !copy_bytes(options.font, (*state).font)) {
        result.error = "out_of_memory";
        return result;
    }
    (*state).options = options;
    (*state).options.font = {};
    (*state).drawing = std::move(whole.drawing);
    std::shared_ptr<const State> shared = std::move(state);
    result.document = std::shared_ptr<const VectorDocument>(new VectorDocument(std::move(shared)));
    return result;
}

const std::shared_ptr<const VectorDrawing>& VectorDocument::drawing() const noexcept {
    return (*state_).drawing;
}

VectorReadResult VectorDocument::item(const std::string_view element) const {
    const State& state = *state_;
    if (element.empty()) {
        VectorReadResult whole{};
        whole.drawing = state.drawing;
        return whole;
    }
    VectorReadOptions options = state.options;
    options.font = std::span<const std::byte>(state.font.view().data(), state.font.count());
    const std::span<const std::byte> source(state.source.view().data(), state.source.count());
    return import_svg(source, element, options);
}

struct VectorPack::State final {
    stx_svg::Pack pack{};
};

VectorPack::VectorPack(std::shared_ptr<const State> state) noexcept : state_(std::move(state)) {}

std::shared_ptr<const VectorPack> VectorPack::open(const std::span<const std::byte> bytes) {
    stx_svg::OpenError error{};
    stx_svg::Pack pack = stx_svg::Pack::open(bytes, error);
    if (!pack.valid()) {
        return nullptr;
    }
    std::shared_ptr<State> state = detail::make_library_shared<State>();
    (*state).pack = pack;
    std::shared_ptr<const State> shared = std::move(state);
    std::shared_ptr<const VectorPack> made(new VectorPack(std::move(shared)));
    return made;
}

std::size_t VectorPack::size() const noexcept {
    return (*state_).pack.count();
}

std::string_view VectorPack::name(const std::size_t index) const noexcept {
    if (index >= (*state_).pack.count()) {
        return {};
    }
    return (*state_).pack.name(index);
}

std::shared_ptr<const VectorDrawing> VectorPack::drawing(const std::string_view name) const {
    const stx_svg::Pack& pack = (*state_).pack;
    const std::size_t index = pack.find(name);
    if (index >= pack.count()) {
        return nullptr;
    }
    stx_svg::OpenError error{};
    stx_svg::OwnedDrawing owned = stx_svg::OwnedDrawing::adopt(pack.drawing(index).bytes(), error);
    if (!owned.succeeded()) {
        return nullptr;
    }
    return detail::VectorDrawingAccess::make(std::move(owned));
}

Size VectorDrawing::intrinsic_size() const noexcept {
    const stx_svg::Frame& frame = (*state_).drawing().frame();
    const Size size{static_cast<double>(frame.width), static_cast<double>(frame.height)};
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
        if (diagnostics.counts[kind] == 0U) {
            continue;
        }
        if (!summary.empty()) {
            summary += ", ";
        }
        summary += std::string(stx_svg::skipped_name(static_cast<stx_svg::Skipped>(kind)));
        summary += " x" + std::to_string(static_cast<std::uint32_t>(diagnostics.counts[kind]));
    }
    return summary;
}

bool VectorDrawing::has_text() const noexcept {
    const bool text = (*state_).text_present || (*state_).drawing().diagnostics().count(stx_svg::Skipped::text) != 0U;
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

namespace {

// An axis-aligned box in the drawing's intrinsic units: empty while left >
// right; `everything` for no clip.
struct ContentBox final {
    double left{std::numeric_limits<double>::infinity()};
    double top{std::numeric_limits<double>::infinity()};
    double right{-std::numeric_limits<double>::infinity()};
    double bottom{-std::numeric_limits<double>::infinity()};
};

ContentBox everything() noexcept {
    const double infinite = std::numeric_limits<double>::infinity();
    const ContentBox box{-infinite, -infinite, infinite, infinite};
    return box;
}

void include_point(ContentBox& box, const Point point) noexcept {
    box.left = std::min(box.left, point.x);
    box.top = std::min(box.top, point.y);
    box.right = std::max(box.right, point.x);
    box.bottom = std::max(box.bottom, point.y);
}

void include_box(ContentBox& box, const ContentBox& other) noexcept {
    box.left = std::min(box.left, other.left);
    box.top = std::min(box.top, other.top);
    box.right = std::max(box.right, other.right);
    box.bottom = std::max(box.bottom, other.bottom);
}

ContentBox meet(const ContentBox& first, const ContentBox& second) noexcept {
    const ContentBox box{std::max(first.left, second.left), std::max(first.top, second.top),
                         std::min(first.right, second.right), std::min(first.bottom, second.bottom)};
    return box;
}

// content_bounds' measure: each fill's flattened curves and each stroke's
// outline (VectorStroker, as the raster emitter strokes), in the intrinsic
// units, cut by the clips over them (each clip the box of its shapes, and
// its parent's). The groups' clips nest on `clips_`.
class ContentMeasure final {
public:
    explicit ContentMeasure(const detail::VectorDrawingState& state)
        : state_(state), drawing_(state.drawing()) {
        const stx_svg::Frame& frame = drawing_.frame();
        frame_ = detail::vector_frame_map(
            frame, Rect{0.0, 0.0, static_cast<double>(frame.width), static_cast<double>(frame.height)});
    }

    [[nodiscard]] ContentBox measure() {
        ContentBox painted{};
        clips_.clear();
        clips_.push_back(everything());
        for (const stx_svg::Draw& draw : drawing_.draws()) {
            switch (draw.kind) {
            case stx_svg::DrawKind::begin_group: {
                const ContentBox inside = meet(clips_.back(), clip_box(draw.clip));
                clips_.push_back(inside);
                break;
            }
            case stx_svg::DrawKind::end_group:
                if (clips_.size() > 1U) {
                    clips_.pop_back();
                }
                break;
            case stx_svg::DrawKind::fill:
            case stx_svg::DrawKind::stroke: {
                const ContentBox shape = draw.kind == stx_svg::DrawKind::fill ? fill_box(draw.path, draw.map)
                                                                                : stroke_box(draw);
                include_box(painted, meet(meet(shape, clips_.back()), clip_box(draw.clip)));
                break;
            }
            case stx_svg::DrawKind::begin_mask:
            case stx_svg::DrawKind::end_mask:
                // Masks are in mask_draws(); draws() holds none.
                break;
            default:
                // A kind outside the enumeration paints nothing.
                break;
            }
        }
        return painted;
    }

private:
    // `path` flattened within outline_tolerance in the intrinsic units
    // under `to_units`, each point then mapped by `map`, into flat_points_.
    FlattenedPath flatten(const std::uint32_t path, const detail::VectorMap& to_units,
                          const detail::VectorMap& map) {
        const double tolerance = outline_tolerance / std::max(max_stretch(to_units), 1e-9);
        FlattenedPath flattened{};
        for (std::size_t capacity = 1024U; capacity <= maximum_outline_points; capacity *= 4U) {
            flat_points_.resize(capacity);
            flat_contours_.resize(std::max<std::size_t>(capacity / 8U, 256U));
            flattened = flatten_paint_path(state_.path(path), tolerance, flat_points_, flat_contours_);
            if (!flattened.truncated) {
                break;
            }
        }
        for (std::size_t index = 0U; index < flattened.point_count; ++index) {
            flat_points_[index] = detail::vector_apply(map, flat_points_[index]);
        }
        return flattened;
    }

    // A path's area through draw map `map_index`: its flattened curves.
    ContentBox fill_box(const std::uint32_t path, const std::uint32_t map_index) {
        const detail::VectorMap to_units =
            detail::vector_multiply(frame_, detail::vector_map_of(drawing_.maps()[map_index]));
        const FlattenedPath flattened = flatten(path, to_units, to_units);
        ContentBox box{};
        for (std::size_t index = 0U; index < flattened.point_count; ++index) {
            include_point(box, flat_points_[index]);
        }
        return box;
    }

    // A stroke's outline: stroked in its own space (user space, or the
    // intrinsic units for a non-scaling stroke) and mapped into the units.
    ContentBox stroke_box(const stx_svg::Draw& draw) {
        const stx_svg::Stroke& stroke = drawing_.strokes()[draw.stroke];
        const detail::VectorMap to_units =
            detail::vector_multiply(frame_, detail::vector_map_of(drawing_.maps()[draw.map]));
        const bool non_scaling = stroke.non_scaling != 0U;
        const detail::VectorMap identity{};
        const detail::VectorMap to_stroke = non_scaling ? to_units : identity;
        const detail::VectorMap from_stroke = non_scaling ? identity : to_units;
        const FlattenedPath flattened = flatten(draw.path, to_units, to_stroke);
        std::array<double, stx_svg::maximum_dashes> dashes{};
        const std::size_t dash_count = std::min<std::size_t>(stroke.dash_count, dashes.size());
        for (std::size_t index = 0U; index < dash_count; ++index) {
            dashes[index] = static_cast<double>(stroke.dashes[index]);
        }
        detail::VectorStrokeShape shape{};
        shape.half_width = static_cast<double>(stroke.width) * 0.5;
        shape.join = stroke.join;
        shape.miter_limit = static_cast<double>(stroke.miter_limit);
        shape.cap = stroke.cap;
        shape.dashes = std::span<const double>(dashes.data(), dash_count);
        shape.dash_offset = static_cast<double>(stroke.dash_offset);
        shape.tolerance = outline_tolerance / std::max(max_stretch(from_stroke), 1e-9);
        shape.device_pixel = 1.0 / std::max(max_stretch(from_stroke), 1e-9);
        stroker_.stroke(std::span<const Point>(flat_points_.data(), flattened.point_count),
                        std::span<const FlattenedContour>(flat_contours_.data(), flattened.contour_count), shape);
        ContentBox box{};
        for (const Point point : stroker_.points()) {
            include_point(box, detail::vector_apply(from_stroke, point));
        }
        return box;
    }

    // What clip `clip` lets through: its shapes' box, cut by its parents'.
    // The chain is walked at most once per clip (a parent is an earlier
    // clip, so a damaged chain still ends).
    ContentBox clip_box(const std::uint32_t clip) {
        ContentBox through = everything();
        const std::span<const stx_svg::Clip> clips = drawing_.clips();
        std::uint32_t at = clip;
        for (std::size_t steps = 0U; at != stx_svg::no_index && at < clips.size() && steps < clips.size(); ++steps) {
            const stx_svg::Clip& record = clips[at];
            ContentBox shapes{};
            const std::span<const stx_svg::ClipShape> all = drawing_.clip_shapes();
            for (std::uint32_t offset = 0U; offset < record.shape_count; ++offset) {
                const std::size_t position = static_cast<std::size_t>(record.first_shape) + offset;
                if (position >= all.size()) {
                    break;
                }
                include_box(shapes, fill_box(all[position].path, all[position].map));
            }
            through = meet(through, shapes);
            at = record.parent;
        }
        return through;
    }

    const detail::VectorDrawingState& state_;
    const stx_svg::Drawing& drawing_;
    // User space to the intrinsic units.
    detail::VectorMap frame_{};
    std::vector<ContentBox> clips_{};
    std::vector<Point> flat_points_{};
    std::vector<FlattenedContour> flat_contours_{};
    detail::VectorStroker stroker_{};
};

} // namespace

Rect VectorDrawing::content_bounds() const {
    ContentMeasure measure(*state_);
    const ContentBox box = measure.measure();
    if (!(box.left <= box.right && box.top <= box.bottom) || !std::isfinite(box.left) || !std::isfinite(box.top) ||
        !std::isfinite(box.right) || !std::isfinite(box.bottom)) {
        return Rect{};
    }
    // Whole units, so a raster cut at the box keeps the drawing's pixel
    // phase, and a pixel the edge's coverage touches stays inside.
    const double left = std::floor(box.left);
    const double top = std::floor(box.top);
    const double right = std::ceil(box.right);
    const double bottom = std::ceil(box.bottom);
    const Rect bounds{left, top, std::max(right - left, 1.0), std::max(bottom - top, 1.0)};
    return bounds;
}

bool VectorDrawing::same_picture(const VectorDrawing& other) const noexcept {
    if (state_ == other.state_) {
        return true;
    }
    const std::span<const std::byte> mine = (*state_).drawing().bytes();
    const std::span<const std::byte> theirs = (*other.state_).drawing().bytes();
    const bool same = (*state_).text_present == (*other.state_).text_present && mine.size() == theirs.size() &&
                      (mine.empty() || std::memcmp(mine.data(), theirs.data(), mine.size()) == 0);
    return same;
}

VectorPaintReport VectorDrawing::paint(Painter& painter, const Rect destination, const VectorColours& colours) const {
    PainterPlayer player(state_, painter, colours);
    player.play(destination);
    return player.report();
}

} // namespace gui_forms
