// The raster emitters of VectorDrawing (vector_drawing.hpp): emitter 3,
// the drawing as premultiplied BGRA pixels at a size (rasterize, bake), and
// emitter 1, one coverage mask per colour role (role_coverage). Bake work:
// run once per drawing, size and colours, never per frame.
//
// The coverage engine is the stock icon bake's (stock_icon_raster.cpp),
// widened to rectangles and to any affine map: fills sampled on sixteen
// sub-rows per pixel with exact horizontal coverage under their rule.
// A stroke is its outline (vector_stroker.hpp: segments, the join with its
// miter limit, caps, dashes) filled under the nonzero rule, stroked in the
// stroke's own space and mapped after: user space for a scaling stroke, the
// host's (the drawing's intrinsic size, vector-effect: non-scaling-stroke)
// for a non-scaling one.
// Paint is composited source-over in premultiplied floats; an opacity group
// is a layer of its own, composited at its opacity inside its clip; a clip
// is the union of its shapes' coverage times its parent's. A masked group's
// layer is weighted, before it is composited, by its mask: the mask's
// content played onto a layer of its own (its own clips, groups and masks
// drawn as anywhere else, with its real paints even for a role's
// coverage), read by luminance or alpha, times the mask region's coverage.
// Every layer and clip mask covers only the pixels drawn into it (BoxedCells),
// so open groups, masks and clips cost what they show, not a whole picture
// each. Gradients are
// sampled from the drawing's ramp (stx_skia's layout), or from a ramp made
// here when a stop is a role.

#include "gui_forms/resources/vector_drawing/vector_drawing.hpp"

#include "vector_drawing_state.hpp"
#include "vector_stroker.hpp"

#include "gui_forms/types/part_raster/part_raster.hpp"
#include "gui_forms/types/paint_marks/paint_marks.hpp"
#include "stxlib/rounding.hpp"
#include "stxlib/math.hpp"

#include <algorithm>
#include "../../collections/array.hpp"
#include "../../collections/buffer.hpp"
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace gui_forms {
namespace {

constexpr std::size_t fill_sub_rows = 16U;
constexpr double flattening_pixels = 0.2;
constexpr std::size_t maximum_flattened_points = 1U << 20U;
constexpr std::size_t maximum_flattened_contours = 1U << 16U;

struct FillEdge final {
    double x0;
    double y0;
    double x1;
    double y1;
    std::int32_t winding;
};

struct Crossing final {
    double x;
    std::int32_t winding;
};

struct CrossingBefore final {
    bool operator()(const Crossing& left, const Crossing& right) const noexcept { return left.x < right.x; }
};

// A pixel rectangle [left, right) x [top, bottom).
struct PixelBox final {
    std::size_t left{0U};
    std::size_t top{0U};
    std::size_t right{0U};
    std::size_t bottom{0U};
};

bool box_empty(const PixelBox& box) noexcept {
    const bool empty = box.left >= box.right || box.top >= box.bottom;
    return empty;
}

std::size_t box_pixels(const PixelBox& box) noexcept {
    const std::size_t pixels = box_empty(box) ? 0U : (box.right - box.left) * (box.bottom - box.top);
    return pixels;
}

bool box_holds(const PixelBox& box, const std::size_t x, const std::size_t y) noexcept {
    const bool holds = x >= box.left && x < box.right && y >= box.top && y < box.bottom;
    return holds;
}

// Whether `outer` holds every pixel of `inner` (an empty one included).
bool box_contains(const PixelBox& outer, const PixelBox& inner) noexcept {
    if (box_empty(inner)) {
        return true;
    }
    const bool contains = !box_empty(outer) && inner.left >= outer.left && inner.right <= outer.right &&
                          inner.top >= outer.top && inner.bottom <= outer.bottom;
    return contains;
}

PixelBox box_union(const PixelBox& first, const PixelBox& second) noexcept {
    if (box_empty(first)) {
        return second;
    }
    if (box_empty(second)) {
        return first;
    }
    const PixelBox joined{std::min(first.left, second.left), std::min(first.top, second.top),
                          std::max(first.right, second.right), std::max(first.bottom, second.bottom)};
    return joined;
}

// Cells over a pixel box of the picture, `channels` doubles a pixel, zero
// (transparent, or no coverage) outside the box. A group's layer, a mask's
// content and a clip's mask start empty and grow to cover what is drawn
// into them, so each costs what its content can show, not the whole
// picture.
struct BoxedCells final {
    explicit BoxedCells(const std::size_t channel_count) : channels(channel_count) {}
    BoxedCells(const PixelBox& whole, const std::size_t channel_count)
        : box(whole), channels(channel_count), cells(stx::Buffer<double>::rectangle(box_pixels(whole), channel_count)) {}

    PixelBox box{};
    std::size_t channels{4U};
    stx::Buffer<double> cells{0U};
};

// Where pixel (x, y), inside the box, starts in `cells`.
std::size_t boxed_offset(const BoxedCells& cells, const std::size_t x, const std::size_t y) noexcept {
    const std::size_t width = cells.box.right - cells.box.left;
    const std::size_t offset = ((y - cells.box.top) * width + (x - cells.box.left)) * cells.channels;
    return offset;
}

// `cells` grown to hold `wanted` within a `width` x `height` picture, what
// it held kept. A first box is taken as it is; a later growth takes half
// as much again on every side (within the picture), so a layer drawn into
// piece by piece is copied a few times, not once a piece.
void cover(BoxedCells& cells, const PixelBox& wanted, const std::size_t width, const std::size_t height) {
    if (box_contains(cells.box, wanted)) {
        return;
    }
    PixelBox grown = box_union(cells.box, wanted);
    if (!box_empty(cells.box)) {
        const std::size_t across = (grown.right - grown.left) / 2U;
        const std::size_t down = (grown.bottom - grown.top) / 2U;
        grown.left = grown.left > across ? grown.left - across : 0U;
        grown.top = grown.top > down ? grown.top - down : 0U;
        grown.right = std::min(grown.right + across, width);
        grown.bottom = std::min(grown.bottom + down, height);
    }
    BoxedCells larger(grown, cells.channels);
    if (!box_empty(cells.box)) {
        const stx::Buffer<double>::Read from_loan = cells.cells.view();
        const std::span<const double> from = from_loan.unchecked_span();
        const stx::Buffer<double>::Write to_loan = larger.cells.mutable_view();
        const std::span<double> to = to_loan.unchecked_span();
        const std::size_t row = (cells.box.right - cells.box.left) * cells.channels;
        for (std::size_t y = cells.box.top; y < cells.box.bottom; ++y) {
            std::copy_n(from.data() + boxed_offset(cells, cells.box.left, y), row,
                        to.data() + boxed_offset(larger, cells.box.left, y));
        }
    }
    cells = std::move(larger);
}

// A premultiplied colour in [0, 1].
struct Premultiplied final {
    double red{0.0};
    double green{0.0};
    double blue{0.0};
    double alpha{0.0};
};

Premultiplied premultiplied(const Color colour, const double opacity) noexcept {
    const double alpha = static_cast<double>(colour.alpha) / 255.0 * std::clamp(opacity, 0.0, 1.0);
    const Premultiplied result{static_cast<double>(colour.red) / 255.0 * alpha,
                               static_cast<double>(colour.green) / 255.0 * alpha,
                               static_cast<double>(colour.blue) / 255.0 * alpha, alpha};
    return result;
}

Premultiplied unpack(const std::uint32_t word) noexcept {
    const Premultiplied result{static_cast<double>((word >> 16U) & 0xFFU) / 255.0,
                               static_cast<double>((word >> 8U) & 0xFFU) / 255.0,
                               static_cast<double>(word & 0xFFU) / 255.0,
                               static_cast<double>((word >> 24U) & 0xFFU) / 255.0};
    return result;
}

// The most `map` stretches any length: its larger singular value.
double max_stretch(const detail::VectorMap& map) noexcept {
    const double sum = map.a * map.a + map.b * map.b + map.c * map.c + map.d * map.d;
    const double determinant = map.a * map.d - map.b * map.c;
    const double spread = std::sqrt(std::max(sum * sum - 4.0 * determinant * determinant, 0.0));
    return std::sqrt((sum + spread) * 0.5);
}

// The inverse of `map`; false when it has no inverse.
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

double spread_t(const double t, const stx_svg::Spread spread) noexcept {
    double result = t;
    if (spread == stx_svg::Spread::pad) {
        result = std::clamp(t, 0.0, 1.0);
    } else if (spread == stx_svg::Spread::repeat) {
        result = t - std::floor(t);
    } else {
        const double turn = t - 2.0 * std::floor(t / 2.0);
        result = turn > 1.0 ? 2.0 - turn : turn;
    }
    return result;
}

// The colour at `t` of a ramp: stop offsets and ramp_steps + 1 samples a
// span (one sample for a single stop).
Premultiplied ramp_colour(const std::span<const float> offsets, const std::span<const std::uint32_t> samples,
                          const double t) noexcept {
    if (samples.empty()) {
        return Premultiplied{};
    }
    if (offsets.size() < 2U || samples.size() == 1U) {
        return unpack(samples[0]);
    }
    if (t <= static_cast<double>(offsets[0])) {
        return unpack(samples[0]);
    }
    if (t >= static_cast<double>(offsets.back())) {
        return unpack(samples.back());
    }
    std::size_t span = 0U;
    while (span + 2U < offsets.size() && t > static_cast<double>(offsets[span + 1U])) {
        ++span;
    }
    const double low = static_cast<double>(offsets[span]);
    const double high = static_cast<double>(offsets[span + 1U]);
    const double local = high > low ? (t - low) / (high - low) : 1.0;
    const double place = std::clamp(local, 0.0, 1.0) * static_cast<double>(stx_svg::ramp_steps);
    const std::size_t index = std::min(static_cast<std::size_t>(place), static_cast<std::size_t>(stx_svg::ramp_steps) - 1U);
    const double weight = place - static_cast<double>(index);
    const std::size_t base = span * (static_cast<std::size_t>(stx_svg::ramp_steps) + 1U) + index;
    const Premultiplied from = unpack(samples[base]);
    const Premultiplied to = unpack(samples[base + 1U]);
    const Premultiplied result{from.red + (to.red - from.red) * weight, from.green + (to.green - from.green) * weight,
                               from.blue + (to.blue - from.blue) * weight,
                               from.alpha + (to.alpha - from.alpha) * weight};
    return result;
}

// One raster pass over a drawing.
class Rasterizer final {
public:
    Rasterizer(const detail::VectorDrawingState& state, const VectorColours& colours, const std::uint32_t width,
               const std::uint32_t height) noexcept
        : state_(state), drawing_(state.drawing()), colours_(colours), width_(width), height_(height) {}

    // Every draw into `pixels` (premultiplied BGRA). `role`: when not
    // no_index-filtered, only draws painted by that slot, as opaque white
    // (role_coverage); `fixed_only`: only draws not painted by a slot.
    void run(std::span<std::byte> pixels, std::uint32_t role, bool fixed_only);
    // `draws` alone into `pixels`, user space through `frame`, the host's
    // units through `host` (a group baked for the painter emitter).
    void run_draws(std::span<std::byte> pixels, std::span<const stx_svg::Draw> draws, const detail::VectorMap& frame,
                   const detail::VectorMap& host);

private:
    void prepare() {
        const std::size_t area = static_cast<std::size_t>(width_) * height_;
        points_.resize(maximum_flattened_points);
        contours_.resize(maximum_flattened_contours);
        coverage_.assign(area, 0.0);
        row_.assign(width_, 0.0);
        clip_masks_.clear();
        clip_masks_.resize(drawing_.clips().size());
    }

    // `path` flattened within a device tolerance under `device` and mapped
    // by `map` into points_ (map is device for a fill).
    FlattenedPath flatten(std::uint32_t path, const detail::VectorMap& device, const detail::VectorMap& map);
    PixelBox bounds_of(std::span<const Point> points, double reach) const;
    void clear(const PixelBox& box);
    // Coverage of the polygons `points` and `contours` under `rule`.
    PixelBox fill_coverage(std::span<const Point> points, std::span<const FlattenedContour> contours,
                           PolygonFillRule rule);
    PixelBox stroke_coverage(const stx_svg::Draw& draw, const detail::VectorMap& device);
    // The clip's mask (1 channel), built on first use; null for none.
    const BoxedCells* clip_mask(std::uint32_t clip);
    bool paint_at(const stx_svg::Draw& draw, std::size_t x, std::size_t y, Premultiplied& colour) const;
    void prepare_paint(const stx_svg::Draw& draw);
    void composite(const stx_svg::Draw& draw, const PixelBox& box, BoxedCells& layer, std::uint32_t role);
    // `draws` played onto `base` (4 premultiplied floats a pixel), skipping
    // the runs of masks nested in them (begin_mask ... end_mask); `depth`
    // counts the masks whose content is being played.
    void play(std::span<const stx_svg::Draw> draws, BoxedCells& base, std::uint32_t role, bool fixed_only,
              std::size_t depth);
    // `layer` weighted by mask `mask` (played at `depth` + 1).
    void apply_mask(std::uint32_t mask, BoxedCells& layer, std::size_t depth);
    // The base layer, the whole picture, into `pixels` as premultiplied
    // BGRA bytes.
    void write_out(const BoxedCells& base, std::span<std::byte> pixels) const;
    [[nodiscard]] PixelBox picture() const noexcept { return PixelBox{0U, 0U, width_, height_}; }

    const detail::VectorDrawingState& state_;
    const stx_svg::Drawing& drawing_;
    const VectorColours& colours_;
    std::uint32_t width_;
    std::uint32_t height_;
    detail::VectorMap frame_{};
    // The host's units (the drawing's intrinsic size) to the device, for
    // non-scaling strokes.
    detail::VectorMap host_{};
    std::vector<Point> points_{};
    std::vector<FlattenedContour> contours_{};
    std::vector<FillEdge> edges_{};
    std::vector<FillEdge> row_edges_{};
    std::vector<Crossing> crossings_{};
    detail::VectorStroker stroker_{};
    std::vector<Point> outline_{};
    std::vector<double> row_{};
    std::vector<double> coverage_{};
    struct ClipMask final {
        BoxedCells mask{1U};
        bool built{false};
    };
    std::vector<ClipMask> clip_masks_{};
    // What a draw or group with no clip reads its mask cells from: nothing.
    const BoxedCells unclipped_{1U};
    // The current draw's paint, prepared once per draw.
    Premultiplied solid_{};
    bool gradient_{false};
    detail::VectorMap to_gradient_{};
    std::vector<float> ramp_offsets_{};
    std::vector<std::uint32_t> ramp_samples_{};
};

FlattenedPath Rasterizer::flatten(const std::uint32_t path, const detail::VectorMap& device,
                                  const detail::VectorMap& map) {
    const double scale = std::max(max_stretch(device), 1e-6);
    const FlattenedPath flattened =
        flatten_paint_path(state_.path(path), flattening_pixels / scale, points_, contours_);
    for (std::size_t index = 0U; index < flattened.point_count; ++index) {
        points_[index] = detail::vector_apply(map, points_[index]);
    }
    return flattened;
}

PixelBox Rasterizer::bounds_of(const std::span<const Point> points, const double reach) const {
    PixelBox box{};
    if (points.empty()) {
        return box;
    }
    double left = points[0].x;
    double right = points[0].x;
    double top = points[0].y;
    double bottom = points[0].y;
    for (const Point point : points) {
        left = std::min(left, point.x);
        right = std::max(right, point.x);
        top = std::min(top, point.y);
        bottom = std::max(bottom, point.y);
    }
    const double width = static_cast<double>(width_);
    const double height = static_cast<double>(height_);
    box.left = static_cast<std::size_t>(std::clamp(std::floor(left - reach), 0.0, width));
    box.right = static_cast<std::size_t>(std::clamp(std::ceil(right + reach), 0.0, width));
    box.top = static_cast<std::size_t>(std::clamp(std::floor(top - reach), 0.0, height));
    box.bottom = static_cast<std::size_t>(std::clamp(std::ceil(bottom + reach), 0.0, height));
    return box;
}

void Rasterizer::clear(const PixelBox& box) {
    for (std::size_t y = box.top; y < box.bottom; ++y) {
        std::fill(coverage_.begin() + static_cast<std::ptrdiff_t>(y * width_ + box.left),
                  coverage_.begin() + static_cast<std::ptrdiff_t>(y * width_ + box.right), 0.0);
    }
}

PixelBox Rasterizer::fill_coverage(const std::span<const Point> points, const std::span<const FlattenedContour> contours,
                                   const PolygonFillRule rule) {
    const PixelBox box = bounds_of(points, 1.0);
    clear(box);
    edges_.clear();
    std::size_t start = 0U;
    for (const FlattenedContour& contour : contours) {
        const std::size_t end = std::min(contour.end, points.size());
        for (std::size_t index = start; index < end; ++index) {
            const Point from = points[index];
            const Point to = points[index + 1U < end ? index + 1U : start];
            if (from.y == to.y) {
                continue;
            }
            const bool down = to.y > from.y;
            const FillEdge edge = down ? FillEdge{from.x, from.y, to.x, to.y, 1} : FillEdge{to.x, to.y, from.x, from.y, -1};
            edges_.push_back(edge);
        }
        start = end;
    }
    const double weight = 1.0 / static_cast<double>(fill_sub_rows);
    for (std::size_t y = box.top; y < box.bottom; ++y) {
        // The edges this pixel row crosses, so each sub-row scans only them.
        const double row_top = static_cast<double>(y);
        const double row_bottom = row_top + 1.0;
        row_edges_.clear();
        for (const FillEdge& edge : edges_) {
            if (edge.y1 > row_top && edge.y0 < row_bottom) {
                row_edges_.push_back(edge);
            }
        }
        if (row_edges_.empty()) {
            continue;
        }
        std::fill(row_.begin(), row_.end(), 0.0);
        for (std::size_t sub = 0U; sub < fill_sub_rows; ++sub) {
            const double sample_y = row_top + (static_cast<double>(sub) + 0.5) / static_cast<double>(fill_sub_rows);
            crossings_.clear();
            for (const FillEdge& edge : row_edges_) {
                if (sample_y < edge.y0 || sample_y >= edge.y1) {
                    continue;
                }
                const double x = edge.x0 + (sample_y - edge.y0) * (edge.x1 - edge.x0) / (edge.y1 - edge.y0);
                crossings_.push_back(Crossing{x, edge.winding});
            }
            std::sort(crossings_.begin(), crossings_.end(), CrossingBefore{});
            std::int32_t winding = 0;
            for (std::size_t index = 0U; index + 1U < crossings_.size(); ++index) {
                winding += crossings_[index].winding;
                const bool inside = rule == PolygonFillRule::even_odd ? (winding & 1) != 0 : winding != 0;
                if (!inside) {
                    continue;
                }
                const double side = static_cast<double>(width_);
                const double left = std::clamp(crossings_[index].x, 0.0, side);
                const double right = std::clamp(crossings_[index + 1U].x, 0.0, side);
                if (right <= left) {
                    continue;
                }
                const std::size_t first = static_cast<std::size_t>(left);
                const std::size_t last = std::min(static_cast<std::size_t>(right), row_.size() - 1U);
                if (first == last) {
                    row_[first] += (right - left) * weight;
                    continue;
                }
                row_[first] += (static_cast<double>(first) + 1.0 - left) * weight;
                for (std::size_t pixel = first + 1U; pixel < last; ++pixel) {
                    row_[pixel] += weight;
                }
                row_[last] += (right - static_cast<double>(last)) * weight;
            }
        }
        for (std::size_t x = box.left; x < box.right; ++x) {
            coverage_[y * width_ + x] = std::min(1.0, row_[x]);
        }
    }
    return box;
}

// A stroke's coverage: its outline, stroked in its own space and mapped to
// the device, filled nonzero. A scaling stroke's space is user space (its
// width scales with the draw's map, a skew skews it); a non-scaling
// stroke's is the host's, the drawing's intrinsic size (its width is in the
// host's units, scaled only by the output's size over the intrinsic size).
PixelBox Rasterizer::stroke_coverage(const stx_svg::Draw& draw, const detail::VectorMap& device) {
    const stx_svg::Stroke& stroke = drawing_.strokes()[draw.stroke];
    detail::VectorMap to_stroke{};
    detail::VectorMap from_stroke = device;
    if (stroke.non_scaling != 0U) {
        detail::VectorMap inverse{};
        if (!inverted(host_, inverse)) {
            return PixelBox{};
        }
        to_stroke = detail::vector_multiply(inverse, device);
        from_stroke = host_;
    }
    const FlattenedPath flattened = flatten(draw.path, device, to_stroke);
    stx::Array<double, stx_svg::maximum_dashes> dashes{};
    if (stroke.dash_count > dashes.size()) {
        return PixelBox{};
    }
    stx::View<double>::Iterator destination = dashes.begin();
    for (std::size_t index = 0U; index < stroke.dash_count; ++index) {
        *destination = static_cast<double>(stroke.dashes[index]);
        ++destination;
    }
    detail::VectorStrokeShape shape{};
    shape.half_width = static_cast<double>(stroke.width) * 0.5;
    shape.join = stroke.join;
    shape.miter_limit = static_cast<double>(stroke.miter_limit);
    shape.cap = stroke.cap;
    shape.dashes = std::span<const double>(dashes.data(), stroke.dash_count);
    shape.dash_offset = static_cast<double>(stroke.dash_offset);
    shape.tolerance = flattening_pixels / std::max(max_stretch(from_stroke), 1e-6);
    shape.device_pixel = 1.0 / std::max(max_stretch(from_stroke), 1e-6);
    stroker_.stroke(std::span<const Point>(points_.data(), flattened.point_count),
                    std::span<const FlattenedContour>(contours_.data(), flattened.contour_count), shape);
    const std::span<const Point> outline = stroker_.points();
    outline_.resize(outline.size());
    for (std::size_t index = 0U; index < outline.size(); ++index) {
        outline_[index] = detail::vector_apply(from_stroke, outline[index]);
    }
    const PixelBox box = fill_coverage(outline_, stroker_.contours(), PolygonFillRule::nonzero);
    // A sub-pixel dash pattern, stroked solid: its coverage at the duty,
    // within [0, 1].
    const double scale = stroker_.coverage_scale();
    if (scale < 1.0) {
        for (std::size_t y = box.top; y < box.bottom; ++y) {
            for (std::size_t x = box.left; x < box.right; ++x) {
                coverage_[y * width_ + x] *= scale;
            }
        }
    }
    return box;
}

const BoxedCells* Rasterizer::clip_mask(const std::uint32_t clip) {
    if (clip == stx_svg::no_index || clip >= clip_masks_.size()) {
        return nullptr;
    }
    if (clip_masks_[clip].built) {
        return &clip_masks_[clip].mask;
    }
    const stx_svg::Clip& record = drawing_.clips()[clip];
    // The parent first: clip_masks_ is sized once, so the pointer to its
    // record stays valid while this one is built.
    const BoxedCells* const parent = clip_mask(record.parent);
    BoxedCells built(1U);
    for (std::uint32_t index = 0U; index < record.shape_count; ++index) {
        const stx_svg::ClipShape& shape = drawing_.clip_shapes()[record.first_shape + index];
        const detail::VectorMap map = detail::vector_multiply(frame_, detail::vector_map_of(drawing_.maps()[shape.map]));
        const FlattenedPath flattened = flatten(shape.path, map, map);
        const PolygonFillRule rule = shape.rule == stx_svg::FillRule::even_odd ? PolygonFillRule::even_odd
                                                                               : PolygonFillRule::nonzero;
        const PixelBox box = fill_coverage(std::span<const Point>(points_.data(), flattened.point_count),
                                           std::span<const FlattenedContour>(contours_.data(), flattened.contour_count),
                                           rule);
        cover(built, box, width_, height_);
        if (box_empty(box)) {
            continue;
        }
        const stx::Buffer<double>::Write cells_loan = built.cells.mutable_view();
        const std::span<double> cells = cells_loan.unchecked_span();
        for (std::size_t y = box.top; y < box.bottom; ++y) {
            for (std::size_t x = box.left; x < box.right; ++x) {
                double& cell = cells[boxed_offset(built, x, y)];
                cell = std::max(cell, coverage_[y * width_ + x]);
            }
        }
    }
    if (parent != nullptr && !box_empty(built.box)) {
        const stx::Buffer<double>::Write cells_loan = built.cells.mutable_view();
        const std::span<double> cells = cells_loan.unchecked_span();
        const stx::Buffer<double>::Read parent_loan = (*parent).cells.view();
        const std::span<const double> parent_cells = parent_loan.unchecked_span();
        for (std::size_t y = built.box.top; y < built.box.bottom; ++y) {
            for (std::size_t x = built.box.left; x < built.box.right; ++x) {
                const double kept =
                    box_holds((*parent).box, x, y) ? parent_cells[boxed_offset(*parent, x, y)] : 0.0;
                cells[boxed_offset(built, x, y)] *= kept;
            }
        }
    }
    // A clip of no shapes covers nothing: everything clipped away.
    clip_masks_[clip].mask = std::move(built);
    clip_masks_[clip].built = true;
    return &clip_masks_[clip].mask;
}

void Rasterizer::prepare_paint(const stx_svg::Draw& draw) {
    const stx_svg::Paint& paint = drawing_.paints()[draw.paint];
    gradient_ = paint.kind == stx_svg::PaintKind::gradient;
    if (!gradient_) {
        Color colour{paint.colour.red, paint.colour.green, paint.colour.blue, paint.colour.alpha};
        if (paint.kind == stx_svg::PaintKind::slot) {
            colour = detail::vector_slot_colour(drawing_, paint.slot, colours_);
        }
        solid_ = premultiplied(colour, static_cast<double>(draw.opacity));
        return;
    }
    const detail::VectorMap draw_map = detail::vector_map_of(drawing_.maps()[draw.map]);
    const detail::VectorMap to_device =
        detail::vector_multiply(frame_, detail::vector_multiply(draw_map, detail::vector_map_of(paint.map)));
    if (!inverted(to_device, to_gradient_)) {
        gradient_ = false;
        solid_ = Premultiplied{};
        return;
    }
    const std::span<const stx_svg::Stop> stops = drawing_.gradient_stops(paint.gradient);
    ramp_offsets_.clear();
    for (const stx_svg::Stop& stop : stops) {
        ramp_offsets_.push_back(stop.offset);
    }
    const std::span<const std::uint32_t> ready = drawing_.gradient_samples(paint.gradient);
    if (!ready.empty()) {
        ramp_samples_.assign(ready.begin(), ready.end());
    } else {
        // A role among the stops: the ramp of the stops' colours now.
        std::vector<stx_svg::Colour> colours;
        for (const stx_svg::Stop& stop : stops) {
            stx_svg::Colour colour = stop.colour;
            if (stop.slot != stx_svg::no_index) {
                const Color filled = detail::vector_slot_colour(drawing_, stop.slot, colours_);
                const double scaled = static_cast<double>(static_cast<float>(filled.alpha) * stop.opacity);
                const std::int64_t alpha = stxlib::round_to_i64_saturated(scaled);
                const std::int64_t bounded = std::clamp(alpha, std::int64_t{0}, std::int64_t{255});
                colour = stx_svg::Colour{filled.red, filled.green, filled.blue, static_cast<std::uint8_t>(bounded)};
            }
            colours.push_back(colour);
        }
        ramp_samples_.assign(stx_svg::ramp_sample_count(colours.size()), 0U);
        const stx_svg::Gradient& gradient = drawing_.gradients()[paint.gradient];
        if (!stx_svg::sample_ramp(colours, gradient.interpolation, ramp_samples_)) {
            ramp_samples_.clear();
        }
    }
    solid_ = Premultiplied{0.0, 0.0, 0.0, std::clamp(static_cast<double>(draw.opacity), 0.0, 1.0)};
}

bool Rasterizer::paint_at(const stx_svg::Draw& draw, const std::size_t x, const std::size_t y,
                          Premultiplied& colour) const {
    if (!gradient_) {
        colour = solid_;
        return true;
    }
    const stx_svg::Paint& paint = drawing_.paints()[draw.paint];
    const stx_svg::Gradient& gradient = drawing_.gradients()[paint.gradient];
    const Point p = detail::vector_apply(to_gradient_, Point{static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5});
    double t = 0.0;
    if (gradient.kind == stx_svg::GradientKind::linear) {
        const double x1 = static_cast<double>(gradient.x1);
        const double y1 = static_cast<double>(gradient.y1);
        const double dx = static_cast<double>(gradient.x2) - x1;
        const double dy = static_cast<double>(gradient.y2) - y1;
        const double length_squared = dx * dx + dy * dy;
        t = length_squared > 0.0 ? ((p.x - x1) * dx + (p.y - y1) * dy) / length_squared : 1.0;
    } else {
        // Two-point conical: the largest t whose circle, centred at
        // f + t (c - f) with radius fr + t (r - fr), passes through p; a
        // focus outside the circle is moved just inside it (SVG 1.1 13.2.3).
        const double cx = static_cast<double>(gradient.cx);
        const double cy = static_cast<double>(gradient.cy);
        double fx = static_cast<double>(gradient.fx);
        double fy = static_cast<double>(gradient.fy);
        const double r = static_cast<double>(gradient.r);
        const double offset_x = fx - cx;
        const double offset_y = fy - cy;
        const double distance = stxlib::math::hypot(offset_x, offset_y);
        if (distance > r * 0.99 && distance > 0.0) {
            fx = cx + offset_x * (r * 0.99 / distance);
            fy = cy + offset_y * (r * 0.99 / distance);
        }
        const double fr = static_cast<double>(gradient.fr);
        const double cdx = cx - fx;
        const double cdy = cy - fy;
        const double dr = r - fr;
        const double pdx = p.x - fx;
        const double pdy = p.y - fy;
        const double a = cdx * cdx + cdy * cdy - dr * dr;
        const double b = pdx * cdx + pdy * cdy + fr * dr;
        const double c = pdx * pdx + pdy * pdy - fr * fr;
        if (std::fabs(a) < 1e-12) {
            if (std::fabs(b) < 1e-12) {
                return false;
            }
            t = c / (2.0 * b);
        } else {
            const double discriminant = b * b - a * c;
            if (discriminant < 0.0) {
                return false;
            }
            const double root = std::sqrt(discriminant);
            t = (b + root) / a;
            if (fr + t * dr < 0.0) {
                t = (b - root) / a;
            }
        }
        if (fr + t * dr < 0.0) {
            return false;
        }
    }
    t = spread_t(t, gradient.spread);
    const Premultiplied sampled = ramp_colour(ramp_offsets_, ramp_samples_, t);
    const double opacity = solid_.alpha;
    colour = Premultiplied{sampled.red * opacity, sampled.green * opacity, sampled.blue * opacity,
                           sampled.alpha * opacity};
    return true;
}

void Rasterizer::composite(const stx_svg::Draw& draw, const PixelBox& box, BoxedCells& layer,
                           const std::uint32_t role) {
    const BoxedCells* const mask = clip_mask(draw.clip);
    const bool coverage_only = role != stx_svg::no_index;
    if (!coverage_only) {
        prepare_paint(draw);
    }
    if (box_empty(box)) {
        return;
    }
    cover(layer, box, width_, height_);
    // The coverage, the mask and the width read once, so the per-pixel loop
    // keeps them in registers.
    const double* const coverage = coverage_.data();
    const BoxedCells& clip_cells = mask != nullptr ? *mask : unclipped_;
    const stx::Buffer<double>::Read mask_loan = clip_cells.cells.view();
    const std::span<const double> mask_cells = mask_loan.unchecked_span();
    const stx::Buffer<double>::Write layer_loan = layer.cells.mutable_view();
    const std::span<double> cells = layer_loan.unchecked_span();
    const std::size_t width = width_;
    for (std::size_t y = box.top; y < box.bottom; ++y) {
        for (std::size_t x = box.left; x < box.right; ++x) {
            const std::size_t cell = y * width + x;
            double covered = coverage[cell];
            if (mask != nullptr) {
                covered *= box_holds((*mask).box, x, y) ? mask_cells[boxed_offset(*mask, x, y)] : 0.0;
            }
            if (covered <= 0.0) {
                continue;
            }
            Premultiplied colour{1.0, 1.0, 1.0, 1.0};
            if (!coverage_only && !paint_at(draw, x, y, colour)) {
                continue;
            }
            const double alpha = colour.alpha * covered;
            if (alpha <= 0.0) {
                continue;
            }
            double* const pixel = cells.data() + boxed_offset(layer, x, y);
            const double keep = 1.0 - alpha;
            pixel[0] = colour.red * covered + pixel[0] * keep;
            pixel[1] = colour.green * covered + pixel[1] * keep;
            pixel[2] = colour.blue * covered + pixel[2] * keep;
            pixel[3] = alpha + pixel[3] * keep;
        }
    }
}

void Rasterizer::apply_mask(const std::uint32_t mask, BoxedCells& layer, const std::size_t depth) {
    if (mask >= drawing_.masks().size() || depth >= stx_svg::maximum_mask_nesting) {
        return;
    }
    // The content on a layer of its own, as large as what it draws.
    BoxedCells drawn(4U);
    play(drawing_.mask_content(mask), drawn, stx_svg::no_index, false, depth + 1U);
    const stx_svg::Mask& record = drawing_.masks()[mask];
    // The region's coverage, a quadrilateral through its map, read from the
    // coverage storage within its box (0 outside it).
    bool regioned = false;
    PixelBox region{};
    if (record.has_region != 0U && record.region_map < drawing_.maps().size()) {
        const detail::VectorMap map =
            detail::vector_multiply(frame_, detail::vector_map_of(drawing_.maps()[record.region_map]));
        const stx_svg::Box& box = record.region;
        const double left = static_cast<double>(box.left);
        const double top = static_cast<double>(box.top);
        const double right = static_cast<double>(box.right);
        const double bottom = static_cast<double>(box.bottom);
        const stx::Array<Point, 4> corners{detail::vector_apply(map, Point{left, top}),
                                           detail::vector_apply(map, Point{right, top}),
                                           detail::vector_apply(map, Point{right, bottom}),
                                           detail::vector_apply(map, Point{left, bottom})};
        const stx::Array<FlattenedContour, 1> contour{FlattenedContour{4U, true}};
        region = fill_coverage(corners, contour, PolygonFillRule::nonzero);
        regioned = true;
    }
    if (box_empty(layer.box)) {
        return;
    }
    const bool luminance = record.mode == stx_svg::MaskMode::luminance;
    const stx::Buffer<double>::Read drawn_loan = drawn.cells.view();
    const std::span<const double> content_cells = drawn_loan.unchecked_span();
    const stx::Buffer<double>::Write layer_loan = layer.cells.mutable_view();
    const std::span<double> cells = layer_loan.unchecked_span();
    // Outside the layer's box the layer is transparent, which any weight
    // leaves so.
    for (std::size_t y = layer.box.top; y < layer.box.bottom; ++y) {
        for (std::size_t x = layer.box.left; x < layer.box.right; ++x) {
            double read = 0.0;
            if (box_holds(drawn.box, x, y)) {
                const double* const content = content_cells.data() + boxed_offset(drawn, x, y);
                read = luminance ? 0.2126 * content[0] + 0.7152 * content[1] + 0.0722 * content[2] : content[3];
            }
            double weight = std::clamp(read, 0.0, 1.0);
            if (regioned) {
                weight *= box_holds(region, x, y) ? coverage_[y * width_ + x] : 0.0;
            }
            double* const pixel = cells.data() + boxed_offset(layer, x, y);
            for (std::size_t channel = 0U; channel < 4U; ++channel) {
                pixel[channel] *= weight;
            }
        }
    }
}

void Rasterizer::play(const std::span<const stx_svg::Draw> draws, BoxedCells& base, const std::uint32_t role,
                      const bool fixed_only, const std::size_t depth) {
    // The layers of the open groups, above `base`, each as large as what is
    // drawn into it.
    std::vector<BoxedCells> layers;
    std::vector<const stx_svg::Draw*> groups;
    std::size_t nested = 0U;
    for (const stx_svg::Draw& draw : draws) {
        if (draw.kind == stx_svg::DrawKind::begin_mask) {
            ++nested;
            continue;
        }
        if (draw.kind == stx_svg::DrawKind::end_mask) {
            if (nested != 0U) {
                --nested;
            }
            continue;
        }
        if (nested != 0U) {
            continue;
        }
        if (draw.kind == stx_svg::DrawKind::begin_group) {
            layers.emplace_back(4U);
            groups.push_back(&draw);
            continue;
        }
        if (draw.kind == stx_svg::DrawKind::end_group) {
            if (groups.empty() || layers.empty()) {
                continue;
            }
            const stx_svg::Draw& group = *groups.back();
            BoxedCells& top = layers.back();
            if (group.mask != stx_svg::no_index) {
                apply_mask(group.mask, top, depth);
            }
            BoxedCells& below = layers.size() >= 2U ? *std::next(layers.rbegin()) : base;
            const BoxedCells* const mask = clip_mask(group.clip);
            if (!box_empty(top.box)) {
                cover(below, top.box, width_, height_);
                const stx::Buffer<double>::Read top_loan = top.cells.view();
                const std::span<const double> top_cells = top_loan.unchecked_span();
                const stx::Buffer<double>::Write below_loan = below.cells.mutable_view();
                const std::span<double> below_cells = below_loan.unchecked_span();
                // The mask's cells read once, so the per-cell loop keeps them in registers.
                const BoxedCells& clip_cells = mask != nullptr ? *mask : unclipped_;
                const stx::Buffer<double>::Read mask_loan = clip_cells.cells.view();
                const std::span<const double> mask_cells = mask_loan.unchecked_span();
                const double opacity = role != stx_svg::no_index ? 1.0 : static_cast<double>(group.opacity);
                for (std::size_t y = top.box.top; y < top.box.bottom; ++y) {
                    for (std::size_t x = top.box.left; x < top.box.right; ++x) {
                        double weight = opacity;
                        if (mask != nullptr) {
                            weight *= box_holds((*mask).box, x, y) ? mask_cells[boxed_offset(*mask, x, y)] : 0.0;
                        }
                        const double* const source = top_cells.data() + boxed_offset(top, x, y);
                        double* const target = below_cells.data() + boxed_offset(below, x, y);
                        const double alpha = source[3] * weight;
                        if (alpha <= 0.0) {
                            continue;
                        }
                        const double keep = 1.0 - alpha;
                        for (std::size_t channel = 0U; channel < 3U; ++channel) {
                            target[channel] = source[channel] * weight + target[channel] * keep;
                        }
                        target[3] = alpha + target[3] * keep;
                    }
                }
            }
            layers.pop_back();
            groups.pop_back();
            continue;
        }
        const stx_svg::Paint& paint = drawing_.paints()[draw.paint];
        const bool slotted = paint.kind == stx_svg::PaintKind::slot;
        if (role != stx_svg::no_index && (!slotted || paint.slot != role)) {
            continue;
        }
        if (fixed_only && slotted) {
            continue;
        }
        // The clip first: building its mask reuses the coverage and point
        // storage the draw is about to fill.
        static_cast<void>(clip_mask(draw.clip));
        const detail::VectorMap map = detail::vector_multiply(frame_, detail::vector_map_of(drawing_.maps()[draw.map]));
        PixelBox box{};
        if (draw.kind == stx_svg::DrawKind::fill) {
            const FlattenedPath flattened = flatten(draw.path, map, map);
            const PolygonFillRule rule = draw.rule == stx_svg::FillRule::even_odd ? PolygonFillRule::even_odd
                                                                                  : PolygonFillRule::nonzero;
            box = fill_coverage(std::span<const Point>(points_.data(), flattened.point_count),
                                std::span<const FlattenedContour>(contours_.data(), flattened.contour_count), rule);
        } else {
            box = stroke_coverage(draw, map);
        }
        composite(draw, box, layers.empty() ? base : layers.back(), role);
    }
}

void Rasterizer::write_out(const BoxedCells& base, const std::span<std::byte> pixels) const {
    const std::size_t area = static_cast<std::size_t>(width_) * height_;
    const stx::Buffer<double>::Read base_loan = base.cells.view();
    const std::span<const double> cells = base_loan.unchecked_span();
    for (std::size_t cell = 0U; cell < area; ++cell) {
        const double* const source = cells.data() + cell * 4U;
        const double alpha = std::clamp(source[3], 0.0, 1.0);
        std::byte* const pixel = pixels.data() + cell * 4U;
        pixel[0] = static_cast<std::byte>(stxlib::round_to_i64_saturated(std::clamp(source[2], 0.0, alpha) * 255.0));
        pixel[1] = static_cast<std::byte>(stxlib::round_to_i64_saturated(std::clamp(source[1], 0.0, alpha) * 255.0));
        pixel[2] = static_cast<std::byte>(stxlib::round_to_i64_saturated(std::clamp(source[0], 0.0, alpha) * 255.0));
        pixel[3] = static_cast<std::byte>(stxlib::round_to_i64_saturated(alpha * 255.0));
    }
}

void Rasterizer::run(const std::span<std::byte> pixels, const std::uint32_t role, const bool fixed_only) {
    prepare();
    frame_ = detail::vector_frame_map(drawing_.frame(), Rect{0.0, 0.0, static_cast<double>(width_),
                                                             static_cast<double>(height_)});
    const stx_svg::Frame& frame = drawing_.frame();
    const bool boxed = frame.has_view_box != 0U;
    const double box_width = boxed ? static_cast<double>(frame.view_box.right - frame.view_box.left) : 0.0;
    const double box_height = boxed ? static_cast<double>(frame.view_box.bottom - frame.view_box.top) : 0.0;
    const double host_width = frame.width > 0.0F ? static_cast<double>(frame.width) : box_width;
    const double host_height = frame.height > 0.0F ? static_cast<double>(frame.height) : box_height;
    host_ = detail::VectorMap{};
    host_.a = host_width > 0.0 ? static_cast<double>(width_) / host_width : 1.0;
    host_.d = host_height > 0.0 ? static_cast<double>(height_) / host_height : 1.0;
    // The base is the whole picture: write_out reads every pixel of it.
    BoxedCells base(picture(), 4U);
    play(drawing_.draws(), base, role, fixed_only, 0U);
    write_out(base, pixels);
}

void Rasterizer::run_draws(const std::span<std::byte> pixels, const std::span<const stx_svg::Draw> draws,
                           const detail::VectorMap& frame, const detail::VectorMap& host) {
    prepare();
    frame_ = frame;
    host_ = host;
    BoxedCells base(picture(), 4U);
    play(draws, base, stx_svg::no_index, false, 0U);
    write_out(base, pixels);
}

bool valid_extent(const std::uint32_t width, const std::uint32_t height) noexcept {
    const bool valid = width != 0U && height != 0U && width <= maximum_vector_raster_side &&
                       height <= maximum_vector_raster_side;
    return valid;
}

} // namespace

namespace detail {

std::shared_ptr<const PartRaster> vector_bake_draws(const VectorDrawingState& state, const std::size_t first,
                                                    const std::size_t last, const VectorMap& frame,
                                                    const VectorMap& host, const DeviceExtent extent,
                                                    const DeviceScale scale, const VectorColours& colours) {
    const std::span<const stx_svg::Draw> draws = state.drawing().draws();
    if (!valid_extent(extent.width, extent.height) || first > last || last >= draws.size()) {
        return nullptr;
    }
    std::shared_ptr<PartRaster> raster = PartRaster::create(extent, scale);
    if (!raster) {
        return nullptr;
    }
    const PartRasterView view = (*raster).view();
    // PartRaster owns tightly packed BGRA rows. Validate that contract
    // before publishing directly into the new raster.
    const std::size_t row = static_cast<std::size_t>(extent.width) * 4U;
    if (view.row_bytes != row || view.pixels.size() / row < extent.height) {
        return nullptr;
    }
    const std::span<std::byte> pixels = std::as_writable_bytes(view.pixels.first(row * extent.height));
    Rasterizer rasterizer(state, colours, extent.width, extent.height);
    rasterizer.run_draws(pixels, draws.subspan(first, last - first + 1U), frame, host);
    (*raster).record_opacity();
    std::shared_ptr<const PartRaster> shared = std::move(raster);
    return shared;
}

} // namespace detail

bool VectorDrawing::rasterize(const std::uint32_t width, const std::uint32_t height, const VectorColours& colours,
                              const std::span<std::byte> pixels) const {
    if (!valid_extent(width, height)) {
        return false;
    }
    const std::size_t bytes = static_cast<std::size_t>(width) * height * 4U;
    if (pixels.size() < bytes) {
        return false;
    }
    Rasterizer rasterizer(*state_, colours, width, height);
    rasterizer.run(pixels.first(bytes), stx_svg::no_index, false);
    return true;
}

std::shared_ptr<const PartRaster> VectorDrawing::bake(const DeviceExtent extent, const DeviceScale scale,
                                                      const VectorColours& colours) const {
    if (!valid_extent(extent.width, extent.height)) {
        return nullptr;
    }
    std::shared_ptr<PartRaster> raster = PartRaster::create(extent, scale);
    if (!raster) {
        return nullptr;
    }
    const PartRasterView view = (*raster).view();
    // PartRaster owns tightly packed BGRA rows. Validate that contract
    // before publishing directly into the new raster.
    const std::size_t row = static_cast<std::size_t>(extent.width) * 4U;
    if (view.row_bytes != row || view.pixels.size() / row < extent.height) {
        return nullptr;
    }
    const std::span<std::byte> pixels = std::as_writable_bytes(view.pixels.first(row * extent.height));
    if (!rasterize(extent.width, extent.height, colours, pixels)) {
        return nullptr;
    }
    (*raster).record_opacity();
    std::shared_ptr<const PartRaster> shared = std::move(raster);
    return shared;
}

std::vector<VectorRoleCoverage> VectorDrawing::role_coverage(const std::uint32_t width, const std::uint32_t height,
                                                             std::vector<std::byte>& fixed) const {
    std::vector<VectorRoleCoverage> roles;
    fixed.clear();
    if (!valid_extent(width, height)) {
        return roles;
    }
    const stx_svg::Drawing& drawing = (*state_).drawing();
    const std::size_t area = static_cast<std::size_t>(width) * height;
    stx::Buffer<std::byte> scratch_storage = stx::Buffer<std::byte>::rectangle(area, 4U);
    const stx::Buffer<std::byte>::Write scratch_storage_loan = scratch_storage.mutable_view();
    const std::span<std::byte> scratch = scratch_storage_loan.unchecked_span();
    const VectorColours colours{};
    for (std::uint32_t slot = 0U; slot < drawing.slots().size(); ++slot) {
        Rasterizer rasterizer(*state_, colours, width, height);
        rasterizer.run(scratch, slot, false);
        VectorRoleCoverage role{};
        role.role = std::string(drawing.slot_name(slot));
        role.coverage.resize(area);
        std::span<const std::byte> remaining = scratch;
        for (std::uint8_t& alpha : role.coverage) {
            alpha = std::to_integer<std::uint8_t>(remaining[3]);
            remaining = remaining.subspan(4);
        }
        roles.push_back(std::move(role));
    }
    bool any_fixed = false;
    for (const stx_svg::Draw& draw : drawing.draws()) {
        const bool painted = draw.kind == stx_svg::DrawKind::fill || draw.kind == stx_svg::DrawKind::stroke;
        if (painted && drawing.paints()[draw.paint].kind != stx_svg::PaintKind::slot) {
            any_fixed = true;
        }
    }
    if (any_fixed) {
        fixed.assign(area * 4U, std::byte{0});
        Rasterizer rasterizer(*state_, colours, width, height);
        rasterizer.run(fixed, stx_svg::no_index, true);
    }
    return roles;
}

} // namespace gui_forms
