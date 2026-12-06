// The raster emitters of VectorDrawing (vector_drawing.hpp): emitter 3,
// the drawing as premultiplied BGRA pixels at a size (rasterize, bake), and
// emitter 1, one coverage mask per colour role (role_coverage). Bake work:
// run once per drawing, size and colours, never per frame.
//
// The coverage engine is the stock icon bake's (stock_icon_raster.cpp),
// widened to rectangles and to any affine map: fills sampled on sixteen
// sub-rows per pixel with exact horizontal coverage under their rule;
// strokes covered by the distance to the flattened path (round joins,
// butt, round or square caps, dashes walked along the flattened path).
// Paint is composited source-over in premultiplied floats; an opacity group
// is a layer of its own, composited at its opacity inside its clip; a clip
// is the union of its shapes' coverage times its parent's. Gradients are
// sampled from the drawing's ramp (stx_skia's layout), or from a ramp made
// here when a stop is a role.

#include "gui_forms/resources/vector_drawing/vector_drawing.hpp"

#include "vector_drawing_state.hpp"

#include "gui_forms/engine/part_raster/part_raster.hpp"
#include "stxlib/math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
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

// The inverse of `map`; false when it has no inverse.
bool inverted(const detail::VectorMap& map, detail::VectorMap& inverse) noexcept {
    const double determinant = map.a * map.d - map.b * map.c;
    if (!(std::fabs(determinant) > 1e-12)) return false;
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
    if (samples.empty()) return Premultiplied{};
    if (offsets.size() < 2U || samples.size() == 1U) return unpack(samples[0]);
    if (t <= static_cast<double>(offsets[0])) return unpack(samples[0]);
    if (t >= static_cast<double>(offsets[offsets.size() - 1U])) return unpack(samples[samples.size() - 1U]);
    std::size_t span = 0U;
    while (span + 2U < offsets.size() && t > static_cast<double>(offsets[span + 1U])) ++span;
    const double low = offsets[span];
    const double high = offsets[span + 1U];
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

private:
    void prepare() {
        const std::size_t area = static_cast<std::size_t>(width_) * height_;
        points_.resize(maximum_flattened_points);
        contours_.resize(maximum_flattened_contours);
        coverage_.assign(area, 0.0);
        row_.assign(width_, 0.0);
        clip_masks_.assign(drawing_.clips().size(), std::vector<double>());
    }

    FlattenedPath flatten(std::uint32_t path, const detail::VectorMap& map);
    PixelBox bounds_of(const FlattenedPath& flattened, double reach) const;
    void clear(const PixelBox& box);
    PixelBox fill_coverage(const FlattenedPath& flattened, PolygonFillRule rule);
    PixelBox stroke_coverage(const FlattenedPath& flattened, double half_width, stx_svg::LineCap cap,
                    std::span<const double> dashes, double dash_offset);
    void stroke_segment(Point from, Point to, double half_width, bool flat_start, bool flat_end);
    const std::vector<double>* clip_mask(std::uint32_t clip);
    bool paint_at(const stx_svg::Draw& draw, std::size_t x, std::size_t y, Premultiplied& colour) const;
    void prepare_paint(const stx_svg::Draw& draw);
    void composite(const stx_svg::Draw& draw, const PixelBox& box, std::vector<double>& layer, std::uint32_t role);

    const detail::VectorDrawingState& state_;
    const stx_svg::Drawing& drawing_;
    const VectorColours& colours_;
    std::uint32_t width_;
    std::uint32_t height_;
    detail::VectorMap frame_{};
    std::vector<Point> points_{};
    std::vector<FlattenedContour> contours_{};
    std::vector<FillEdge> edges_{};
    std::vector<Crossing> crossings_{};
    std::vector<double> row_{};
    std::vector<double> coverage_{};
    std::vector<std::vector<double>> clip_masks_{};
    // The current draw's paint, prepared once per draw.
    Premultiplied solid_{};
    bool gradient_{false};
    detail::VectorMap to_gradient_{};
    std::vector<float> ramp_offsets_{};
    std::vector<std::uint32_t> ramp_samples_{};
};

FlattenedPath Rasterizer::flatten(const std::uint32_t path, const detail::VectorMap& map) {
    const double scale = std::max(detail::vector_area_scale(map), 1e-6);
    const FlattenedPath flattened =
        flatten_paint_path(state_.path(path), flattening_pixels / scale, points_, contours_);
    for (std::size_t index = 0U; index < flattened.point_count; ++index) {
        points_[index] = detail::vector_apply(map, points_[index]);
    }
    return flattened;
}

PixelBox Rasterizer::bounds_of(const FlattenedPath& flattened, const double reach) const {
    PixelBox box{};
    if (flattened.point_count == 0U) return box;
    double left = points_[0].x;
    double right = points_[0].x;
    double top = points_[0].y;
    double bottom = points_[0].y;
    for (std::size_t index = 1U; index < flattened.point_count; ++index) {
        left = std::min(left, points_[index].x);
        right = std::max(right, points_[index].x);
        top = std::min(top, points_[index].y);
        bottom = std::max(bottom, points_[index].y);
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

PixelBox Rasterizer::fill_coverage(const FlattenedPath& flattened, const PolygonFillRule rule) {
    const PixelBox box = bounds_of(flattened, 1.0);
    edges_.clear();
    std::size_t start = 0U;
    for (std::size_t contour = 0U; contour < flattened.contour_count; ++contour) {
        const std::size_t end = contours_[contour].end;
        for (std::size_t index = start; index < end; ++index) {
            const Point from = points_[index];
            const Point to = points_[index + 1U < end ? index + 1U : start];
            if (from.y == to.y) continue;
            const bool down = to.y > from.y;
            const FillEdge edge = down ? FillEdge{from.x, from.y, to.x, to.y, 1} : FillEdge{to.x, to.y, from.x, from.y, -1};
            edges_.push_back(edge);
        }
        start = end;
    }
    const double weight = 1.0 / static_cast<double>(fill_sub_rows);
    for (std::size_t y = box.top; y < box.bottom; ++y) {
        std::fill(row_.begin(), row_.end(), 0.0);
        for (std::size_t sub = 0U; sub < fill_sub_rows; ++sub) {
            const double sample_y =
                static_cast<double>(y) + (static_cast<double>(sub) + 0.5) / static_cast<double>(fill_sub_rows);
            crossings_.clear();
            for (const FillEdge& edge : edges_) {
                if (sample_y < edge.y0 || sample_y >= edge.y1) continue;
                const double x = edge.x0 + (sample_y - edge.y0) * (edge.x1 - edge.x0) / (edge.y1 - edge.y0);
                crossings_.push_back(Crossing{x, edge.winding});
            }
            std::sort(crossings_.begin(), crossings_.end(), CrossingBefore{});
            std::int32_t winding = 0;
            for (std::size_t index = 0U; index + 1U < crossings_.size(); ++index) {
                winding += crossings_[index].winding;
                const bool inside = rule == PolygonFillRule::even_odd ? (winding & 1) != 0 : winding != 0;
                if (!inside) continue;
                const double side = static_cast<double>(width_);
                const double left = std::clamp(crossings_[index].x, 0.0, side);
                const double right = std::clamp(crossings_[index + 1U].x, 0.0, side);
                if (right <= left) continue;
                const std::size_t first = static_cast<std::size_t>(left);
                const std::size_t last = std::min(static_cast<std::size_t>(right), row_.size() - 1U);
                if (first == last) {
                    row_[first] += (right - left) * weight;
                    continue;
                }
                row_[first] += (static_cast<double>(first) + 1.0 - left) * weight;
                for (std::size_t pixel = first + 1U; pixel < last; ++pixel) row_[pixel] += weight;
                row_[last] += (right - static_cast<double>(last)) * weight;
            }
        }
        for (std::size_t x = box.left; x < box.right; ++x) coverage_[y * width_ + x] = std::min(1.0, row_[x]);
    }
    return box;
}

void Rasterizer::stroke_segment(Point from, Point to, const double half_width, const bool flat_start,
                                const bool flat_end) {
    const double reach = half_width + 1.0;
    const double width = static_cast<double>(width_);
    const double height = static_cast<double>(height_);
    const std::size_t left = static_cast<std::size_t>(std::clamp(std::floor(std::min(from.x, to.x) - reach), 0.0, width));
    const std::size_t right = static_cast<std::size_t>(std::clamp(std::ceil(std::max(from.x, to.x) + reach), 0.0, width));
    const std::size_t top = static_cast<std::size_t>(std::clamp(std::floor(std::min(from.y, to.y) - reach), 0.0, height));
    const std::size_t bottom =
        static_cast<std::size_t>(std::clamp(std::ceil(std::max(from.y, to.y) + reach), 0.0, height));
    const double dx = to.x - from.x;
    const double dy = to.y - from.y;
    const double length_squared = dx * dx + dy * dy;
    const double length = std::sqrt(length_squared);
    for (std::size_t y = top; y < bottom; ++y) {
        for (std::size_t x = left; x < right; ++x) {
            const Point pixel{static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5};
            double covered = 0.0;
            if (length_squared == 0.0) {
                if (!flat_start && !flat_end) {
                    covered = std::clamp(half_width + 0.5 - stxlib::math::hypot(pixel.x - from.x, pixel.y - from.y),
                                         0.0, 1.0);
                }
            } else {
                const double along = ((pixel.x - from.x) * dx + (pixel.y - from.y) * dy) / length;
                const double t = std::clamp(along / length, 0.0, 1.0);
                const Point nearest{from.x + dx * t, from.y + dy * t};
                covered = std::clamp(half_width + 0.5 - stxlib::math::hypot(pixel.x - nearest.x, pixel.y - nearest.y),
                                     0.0, 1.0);
                if (flat_start) covered *= std::clamp(along + 0.5, 0.0, 1.0);
                if (flat_end) covered *= std::clamp(length - along + 0.5, 0.0, 1.0);
            }
            double& cell = coverage_[y * width_ + x];
            cell = std::max(cell, covered);
        }
    }
}

PixelBox Rasterizer::stroke_coverage(const FlattenedPath& flattened, const double half_width, const stx_svg::LineCap cap,
                            const std::span<const double> dashes, const double dash_offset) {
    const PixelBox box = bounds_of(flattened, half_width * 4.0 + 2.0);
    clear(box);
    double pattern = 0.0;
    for (const double dash : dashes) pattern += dash;
    const bool dashed = !dashes.empty() && pattern > 0.0;
    std::size_t start = 0U;
    for (std::size_t contour = 0U; contour < flattened.contour_count; ++contour) {
        const std::size_t end = contours_[contour].end;
        const bool closed = contours_[contour].closed;
        const bool flat_ends = (!closed || dashed) && cap != stx_svg::LineCap::round;
        // The dash state at the contour's start.
        double phase = dashed ? dash_offset - pattern * std::floor(dash_offset / pattern) : 0.0;
        std::size_t dash = 0U;
        while (dashed && phase >= dashes[dash]) {
            phase -= dashes[dash];
            dash = (dash + 1U) % dashes.size();
        }
        const std::size_t segments = closed ? end - start : (end > start ? end - start - 1U : 0U);
        for (std::size_t step = 0U; step < segments; ++step) {
            const std::size_t index = start + step;
            Point from = points_[index];
            Point to = points_[index + 1U < end ? index + 1U : start];
            const bool first = step == 0U && !closed;
            const bool last = step + 1U == segments && !closed;
            if (!dashed) {
                if (cap == stx_svg::LineCap::square && (first || last)) {
                    const double length = stxlib::math::hypot(to.x - from.x, to.y - from.y);
                    if (length > 0.0) {
                        const double ux = (to.x - from.x) / length * half_width;
                        const double uy = (to.y - from.y) / length * half_width;
                        if (first) from = Point{from.x - ux, from.y - uy};
                        if (last) to = Point{to.x + ux, to.y + uy};
                    }
                }
                stroke_segment(from, to, half_width, flat_ends && first, flat_ends && last);
                continue;
            }
            // Dashes: the "on" pieces of this segment, each capped.
            const double length = stxlib::math::hypot(to.x - from.x, to.y - from.y);
            double at = 0.0;
            while (at < length) {
                const double remaining = dashes[dash] - phase;
                const double piece = std::min(remaining, length - at);
                if ((dash % 2U) == 0U && piece > 0.0) {
                    const double t0 = at / length;
                    const double t1 = (at + piece) / length;
                    const Point a{from.x + (to.x - from.x) * t0, from.y + (to.y - from.y) * t0};
                    const Point b{from.x + (to.x - from.x) * t1, from.y + (to.y - from.y) * t1};
                    stroke_segment(a, b, half_width, flat_ends, flat_ends);
                }
                at += piece;
                phase += piece;
                if (phase >= dashes[dash]) {
                    phase = 0.0;
                    dash = (dash + 1U) % dashes.size();
                }
            }
        }
        start = end;
    }
    return box;
}

const std::vector<double>* Rasterizer::clip_mask(const std::uint32_t clip) {
    if (clip == stx_svg::no_index || clip >= clip_masks_.size()) return nullptr;
    std::vector<double>& mask = clip_masks_[clip];
    if (!mask.empty()) return &mask;
    const stx_svg::Clip& record = drawing_.clips()[clip];
    const std::vector<double>* const parent = clip_mask(record.parent);
    const std::size_t area = static_cast<std::size_t>(width_) * height_;
    std::vector<double> built(area, 0.0);
    for (std::uint32_t index = 0U; index < record.shape_count; ++index) {
        const stx_svg::ClipShape& shape = drawing_.clip_shapes()[record.first_shape + index];
        const detail::VectorMap map = detail::vector_multiply(frame_, detail::vector_map_of(drawing_.maps()[shape.map]));
        const FlattenedPath flattened = flatten(shape.path, map);
        const PixelBox box = bounds_of(flattened, 1.0);
        clear(box);
        const PolygonFillRule rule = shape.rule == stx_svg::FillRule::even_odd ? PolygonFillRule::even_odd
                                                                               : PolygonFillRule::nonzero;
        static_cast<void>(fill_coverage(flattened, rule));
        for (std::size_t y = box.top; y < box.bottom; ++y) {
            for (std::size_t x = box.left; x < box.right; ++x) {
                const std::size_t cell = y * width_ + x;
                built[cell] = std::max(built[cell], coverage_[cell]);
            }
        }
    }
    if (parent != nullptr) {
        for (std::size_t cell = 0U; cell < area; ++cell) built[cell] *= (*parent)[cell];
    }
    // A clip of no shapes is all zero: everything clipped away. Kept
    // non-empty so it is built once.
    mask = std::move(built);
    if (mask.empty()) mask.assign(1U, 0.0);
    return &mask;
}

void Rasterizer::prepare_paint(const stx_svg::Draw& draw) {
    const stx_svg::Paint& paint = drawing_.paints()[draw.paint];
    gradient_ = paint.kind == stx_svg::PaintKind::gradient;
    if (!gradient_) {
        Color colour{paint.colour.red, paint.colour.green, paint.colour.blue, paint.colour.alpha};
        if (paint.kind == stx_svg::PaintKind::slot) colour = detail::vector_slot_colour(drawing_, paint.slot, colours_);
        solid_ = premultiplied(colour, draw.opacity);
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
    for (const stx_svg::Stop& stop : stops) ramp_offsets_.push_back(stop.offset);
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
                colour = stx_svg::Colour{filled.red, filled.green, filled.blue,
                                         static_cast<std::uint8_t>(std::clamp(
                                             std::lround(static_cast<float>(filled.alpha) * stop.opacity), 0L, 255L))};
            }
            colours.push_back(colour);
        }
        ramp_samples_.assign(stx_svg::ramp_sample_count(colours.size()), 0U);
        const stx_svg::Gradient& gradient = drawing_.gradients()[paint.gradient];
        if (!stx_svg::sample_ramp(colours, gradient.interpolation, ramp_samples_)) ramp_samples_.clear();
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
        const double dx = gradient.x2 - gradient.x1;
        const double dy = gradient.y2 - gradient.y1;
        const double length_squared = dx * dx + dy * dy;
        t = length_squared > 0.0 ? ((p.x - gradient.x1) * dx + (p.y - gradient.y1) * dy) / length_squared : 1.0;
    } else {
        // Two-point conical: the largest t whose circle, centred at
        // f + t (c - f) with radius fr + t (r - fr), passes through p; a
        // focus outside the circle is moved just inside it (SVG 1.1 13.2.3).
        double fx = gradient.fx;
        double fy = gradient.fy;
        const double r = gradient.r;
        const double offset_x = fx - gradient.cx;
        const double offset_y = fy - gradient.cy;
        const double distance = stxlib::math::hypot(offset_x, offset_y);
        if (distance > r * 0.99 && distance > 0.0) {
            fx = gradient.cx + offset_x * (r * 0.99 / distance);
            fy = gradient.cy + offset_y * (r * 0.99 / distance);
        }
        const double fr = gradient.fr;
        const double cdx = gradient.cx - fx;
        const double cdy = gradient.cy - fy;
        const double dr = r - fr;
        const double pdx = p.x - fx;
        const double pdy = p.y - fy;
        const double a = cdx * cdx + cdy * cdy - dr * dr;
        const double b = pdx * cdx + pdy * cdy + fr * dr;
        const double c = pdx * pdx + pdy * pdy - fr * fr;
        if (std::fabs(a) < 1e-12) {
            if (std::fabs(b) < 1e-12) return false;
            t = c / (2.0 * b);
        } else {
            const double discriminant = b * b - a * c;
            if (discriminant < 0.0) return false;
            const double root = std::sqrt(discriminant);
            t = (b + root) / a;
            if (fr + t * dr < 0.0) t = (b - root) / a;
        }
        if (fr + t * dr < 0.0) return false;
    }
    t = spread_t(t, gradient.spread);
    const Premultiplied sampled = ramp_colour(ramp_offsets_, ramp_samples_, t);
    const double opacity = solid_.alpha;
    colour = Premultiplied{sampled.red * opacity, sampled.green * opacity, sampled.blue * opacity,
                           sampled.alpha * opacity};
    return true;
}

void Rasterizer::composite(const stx_svg::Draw& draw, const PixelBox& box, std::vector<double>& layer,
                           const std::uint32_t role) {
    const std::vector<double>* const mask = clip_mask(draw.clip);
    const bool coverage_only = role != stx_svg::no_index;
    if (!coverage_only) prepare_paint(draw);
    for (std::size_t y = box.top; y < box.bottom; ++y) {
        for (std::size_t x = box.left; x < box.right; ++x) {
            const std::size_t cell = y * width_ + x;
            double covered = coverage_[cell];
            if (mask != nullptr) covered *= (*mask).size() > cell ? (*mask)[cell] : 0.0;
            if (covered <= 0.0) continue;
            Premultiplied colour{1.0, 1.0, 1.0, 1.0};
            if (!coverage_only && !paint_at(draw, x, y, colour)) continue;
            const double alpha = colour.alpha * covered;
            if (alpha <= 0.0) continue;
            double* const pixel = layer.data() + cell * 4U;
            const double keep = 1.0 - alpha;
            pixel[0] = colour.red * covered + pixel[0] * keep;
            pixel[1] = colour.green * covered + pixel[1] * keep;
            pixel[2] = colour.blue * covered + pixel[2] * keep;
            pixel[3] = alpha + pixel[3] * keep;
        }
    }
}

void Rasterizer::run(const std::span<std::byte> pixels, const std::uint32_t role, const bool fixed_only) {
    prepare();
    const std::size_t area = static_cast<std::size_t>(width_) * height_;
    frame_ = detail::vector_frame_map(drawing_.frame(), Rect{0.0, 0.0, static_cast<double>(width_),
                                                             static_cast<double>(height_)});
    // The layer stack: the base, then one per open group.
    std::vector<std::vector<double>> layers;
    std::vector<const stx_svg::Draw*> groups;
    layers.emplace_back(area * 4U, 0.0);
    for (const stx_svg::Draw& draw : drawing_.draws()) {
        if (draw.kind == stx_svg::DrawKind::begin_group) {
            layers.emplace_back(area * 4U, 0.0);
            groups.push_back(&draw);
            continue;
        }
        if (draw.kind == stx_svg::DrawKind::end_group) {
            if (groups.empty() || layers.size() < 2U) continue;
            const stx_svg::Draw& group = *groups.back();
            const std::vector<double>* const mask = clip_mask(group.clip);
            const double opacity = role != stx_svg::no_index ? 1.0 : static_cast<double>(group.opacity);
            std::vector<double>& top = layers[layers.size() - 1U];
            std::vector<double>& below = layers[layers.size() - 2U];
            for (std::size_t cell = 0U; cell < area; ++cell) {
                double weight = opacity;
                if (mask != nullptr) weight *= (*mask).size() > cell ? (*mask)[cell] : 0.0;
                const double* const source = top.data() + cell * 4U;
                double* const target = below.data() + cell * 4U;
                const double alpha = source[3] * weight;
                if (alpha <= 0.0) continue;
                const double keep = 1.0 - alpha;
                for (std::size_t channel = 0U; channel < 3U; ++channel) {
                    target[channel] = source[channel] * weight + target[channel] * keep;
                }
                target[3] = alpha + target[3] * keep;
            }
            layers.pop_back();
            groups.pop_back();
            continue;
        }
        const stx_svg::Paint& paint = drawing_.paints()[draw.paint];
        const bool slotted = paint.kind == stx_svg::PaintKind::slot;
        if (role != stx_svg::no_index && (!slotted || paint.slot != role)) continue;
        if (fixed_only && slotted) continue;
        // The clip first: building its mask reuses the coverage and point
        // storage the draw is about to fill.
        static_cast<void>(clip_mask(draw.clip));
        const detail::VectorMap map = detail::vector_multiply(frame_, detail::vector_map_of(drawing_.maps()[draw.map]));
        const FlattenedPath flattened = flatten(draw.path, map);
        PixelBox box{};
        if (draw.kind == stx_svg::DrawKind::fill) {
            box = bounds_of(flattened, 1.0);
            clear(box);
            const PolygonFillRule rule = draw.rule == stx_svg::FillRule::even_odd ? PolygonFillRule::even_odd
                                                                                  : PolygonFillRule::nonzero;
            box = fill_coverage(flattened, rule);
        } else {
            const stx_svg::Stroke& stroke = drawing_.strokes()[draw.stroke];
            const double scale = stroke.non_scaling != 0U ? detail::vector_area_scale(frame_)
                                                          : detail::vector_area_scale(map);
            std::array<double, stx_svg::maximum_dashes> dashes{};
            for (std::size_t index = 0U; index < stroke.dash_count; ++index) {
                dashes[index] = static_cast<double>(stroke.dashes[index]) * scale;
            }
            box = stroke_coverage(flattened, static_cast<double>(stroke.width) * scale * 0.5, stroke.cap,
                               std::span<const double>(dashes.data(), stroke.dash_count),
                               static_cast<double>(stroke.dash_offset) * scale);
        }
        composite(draw, box, layers.back(), role);
    }
    const std::vector<double>& base = layers.front();
    for (std::size_t cell = 0U; cell < area; ++cell) {
        const double* const source = base.data() + cell * 4U;
        const double alpha = std::clamp(source[3], 0.0, 1.0);
        std::byte* const pixel = pixels.data() + cell * 4U;
        pixel[0] = static_cast<std::byte>(std::lround(std::clamp(source[2], 0.0, alpha) * 255.0));
        pixel[1] = static_cast<std::byte>(std::lround(std::clamp(source[1], 0.0, alpha) * 255.0));
        pixel[2] = static_cast<std::byte>(std::lround(std::clamp(source[0], 0.0, alpha) * 255.0));
        pixel[3] = static_cast<std::byte>(std::lround(alpha * 255.0));
    }
}

bool valid_extent(const std::uint32_t width, const std::uint32_t height) noexcept {
    const bool valid = width != 0U && height != 0U && width <= maximum_vector_raster_side &&
                       height <= maximum_vector_raster_side;
    return valid;
}

} // namespace

bool VectorDrawing::rasterize(const std::uint32_t width, const std::uint32_t height, const VectorColours& colours,
                              const std::span<std::byte> pixels) const {
    if (!valid_extent(width, height)) return false;
    const std::size_t bytes = static_cast<std::size_t>(width) * height * 4U;
    if (pixels.size() < bytes) return false;
    Rasterizer rasterizer(*state_, colours, width, height);
    rasterizer.run(pixels.first(bytes), stx_svg::no_index, false);
    return true;
}

std::shared_ptr<const PartRaster> VectorDrawing::bake(const DeviceExtent extent, const DeviceScale scale,
                                                      const VectorColours& colours) const {
    if (!valid_extent(extent.width, extent.height)) return nullptr;
    std::shared_ptr<PartRaster> raster = PartRaster::create(extent, scale);
    if (!raster) return nullptr;
    const PartRasterView view = (*raster).view();
    const std::size_t row = static_cast<std::size_t>(extent.width) * 4U;
    std::vector<std::byte> pixels(row * extent.height);
    if (!rasterize(extent.width, extent.height, colours, pixels)) return nullptr;
    if (view.row_bytes < row || view.pixels.size() < view.row_bytes * (extent.height - 1U) + row) return nullptr;
    for (std::size_t y = 0U; y < extent.height; ++y) {
        std::memcpy(view.pixels.data() + y * view.row_bytes, pixels.data() + y * row, row);
    }
    (*raster).record_opacity();
    std::shared_ptr<const PartRaster> shared = std::move(raster);
    return shared;
}

std::vector<VectorRoleCoverage> VectorDrawing::role_coverage(const std::uint32_t width, const std::uint32_t height,
                                                             std::vector<std::byte>& fixed) const {
    std::vector<VectorRoleCoverage> roles;
    fixed.clear();
    if (!valid_extent(width, height)) return roles;
    const stx_svg::Drawing& drawing = (*state_).drawing();
    const std::size_t area = static_cast<std::size_t>(width) * height;
    std::vector<std::byte> scratch(area * 4U);
    const VectorColours colours{};
    for (std::uint32_t slot = 0U; slot < drawing.slots().size(); ++slot) {
        Rasterizer rasterizer(*state_, colours, width, height);
        rasterizer.run(scratch, slot, false);
        VectorRoleCoverage role{};
        role.role = std::string(drawing.slot_name(slot));
        role.coverage.resize(area);
        for (std::size_t cell = 0U; cell < area; ++cell) {
            role.coverage[cell] = std::to_integer<std::uint8_t>(scratch[cell * 4U + 3U]);
        }
        roles.push_back(std::move(role));
    }
    bool any_fixed = false;
    for (const stx_svg::Draw& draw : drawing.draws()) {
        const bool painted = draw.kind == stx_svg::DrawKind::fill || draw.kind == stx_svg::DrawKind::stroke;
        if (painted && drawing.paints()[draw.paint].kind != stx_svg::PaintKind::slot) any_fixed = true;
    }
    if (any_fixed) {
        fixed.assign(area * 4U, std::byte{0});
        Rasterizer rasterizer(*state_, colours, width, height);
        rasterizer.run(fixed, stx_svg::no_index, true);
    }
    return roles;
}

} // namespace gui_forms
