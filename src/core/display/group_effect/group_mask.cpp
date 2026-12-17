// A paint group's vector mask drawn to weights: see group_mask.hpp.

#include "../../collections/array.hpp"
#include "group_mask.hpp"

#include "stxlib/math.hpp"
#include "stxlib/rounding.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace gui_forms::detail {
namespace {

constexpr std::size_t fill_sub_rows = 16U;
// The flattening tolerance, in device pixels.
constexpr double flattening_pixels = 0.2;
constexpr std::size_t first_point_capacity = std::size_t{1} << 12U;
constexpr std::size_t maximum_flattened_points = std::size_t{1} << 20U;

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

struct Premultiplied final {
    double red{0.0};
    double green{0.0};
    double blue{0.0};
    double alpha{0.0};
};

Premultiplied unpack(const std::uint32_t word) noexcept {
    const Premultiplied result{static_cast<double>((word >> 16U) & 0xFFU) / 255.0,
                               static_cast<double>((word >> 8U) & 0xFFU) / 255.0,
                               static_cast<double>(word & 0xFFU) / 255.0,
                               static_cast<double>((word >> 24U) & 0xFFU) / 255.0};
    return result;
}

// second after first.
PaintTransform composed(const PaintTransform& second, const PaintTransform& first) noexcept {
    PaintTransform result{};
    result.xx = second.xx * first.xx + second.xy * first.yx;
    result.yx = second.yx * first.xx + second.yy * first.yx;
    result.xy = second.xx * first.xy + second.xy * first.yy;
    result.yy = second.yx * first.xy + second.yy * first.yy;
    result.dx = second.xx * first.dx + second.xy * first.dy + second.dx;
    result.dy = second.yx * first.dx + second.yy * first.dy + second.dy;
    return result;
}

bool inverted(const PaintTransform& map, PaintTransform& inverse) noexcept {
    const double determinant = map.xx * map.yy - map.xy * map.yx;
    if (!(std::fabs(determinant) > 1e-12)) {
        return false;
    }
    inverse.xx = map.yy / determinant;
    inverse.yx = -map.yx / determinant;
    inverse.xy = -map.xy / determinant;
    inverse.yy = map.xx / determinant;
    inverse.dx = -(inverse.xx * map.dx + inverse.xy * map.dy);
    inverse.dy = -(inverse.yx * map.dx + inverse.yy * map.dy);
    return true;
}

// The most `map` stretches any length: its larger singular value.
double max_stretch(const PaintTransform& map) noexcept {
    const double sum = map.xx * map.xx + map.yx * map.yx + map.xy * map.xy + map.yy * map.yy;
    const double determinant = map.xx * map.yy - map.xy * map.yx;
    const double spread = std::sqrt(std::max(sum * sum - 4.0 * determinant * determinant, 0.0));
    return std::sqrt((sum + spread) * 0.5);
}

double spread_t(const double t, const GradientSpreadMode spread) noexcept {
    double result = t;
    if (spread == GradientSpreadMode::pad) {
        result = std::clamp(t, 0.0, 1.0);
    } else if (spread == GradientSpreadMode::repeat) {
        result = t - std::floor(t);
    } else {
        const double turn = t - 2.0 * std::floor(t / 2.0);
        result = turn > 1.0 ? 2.0 - turn : turn;
    }
    return result;
}

// The colour at `t` of a prepared ramp (valid_prepared_gradient_ramp).
Premultiplied ramp_colour(const PreparedGradientRamp& ramp, const double t) noexcept {
    const std::span<const float> offsets = ramp.offsets;
    const std::span<const std::uint32_t> samples = ramp.samples;
    if (samples.empty()) {
        return Premultiplied{};
    }
    if (offsets.size() < 2U || samples.size() == 1U) {
        return unpack(samples[0]);
    }
    if (t <= static_cast<double>(offsets[0])) {
        return unpack(samples[0]);
    }
    if (t >= static_cast<double>(offsets[offsets.size() - 1U])) {
        return unpack(samples[samples.size() - 1U]);
    }
    std::size_t span = 0U;
    while (span + 2U < offsets.size() && t > static_cast<double>(offsets[span + 1U])) {
        ++span;
    }
    const double low = static_cast<double>(offsets[span]);
    const double high = static_cast<double>(offsets[span + 1U]);
    const double local = high > low ? (t - low) / (high - low) : 1.0;
    const double place = std::clamp(local, 0.0, 1.0) * static_cast<double>(gradient_ramp_steps);
    const std::size_t index =
        std::min(static_cast<std::size_t>(place), static_cast<std::size_t>(gradient_ramp_steps) - 1U);
    const double weight = place - static_cast<double>(index);
    const std::size_t base = span * (static_cast<std::size_t>(gradient_ramp_steps) + 1U) + index;
    if (base + 1U >= samples.size()) {
        return unpack(samples[samples.size() - 1U]);
    }
    const Premultiplied from = unpack(samples[base]);
    const Premultiplied to = unpack(samples[base + 1U]);
    const Premultiplied result{from.red + (to.red - from.red) * weight, from.green + (to.green - from.green) * weight,
                               from.blue + (to.blue - from.blue) * weight,
                               from.alpha + (to.alpha - from.alpha) * weight};
    return result;
}

// The gradient position of `p` (in the gradient's own space); false where
// the gradient paints nothing (outside a focal cone).
bool gradient_position(const PaintGroupMaskGradient& gradient, const Point p, double& t) noexcept {
    if (gradient.kind == PreparedGradientKind::linear) {
        const double dx = gradient.end.x - gradient.start.x;
        const double dy = gradient.end.y - gradient.start.y;
        const double length_squared = dx * dx + dy * dy;
        t = length_squared > 0.0 ? ((p.x - gradient.start.x) * dx + (p.y - gradient.start.y) * dy) / length_squared
                                 : 1.0;
        return true;
    }
    // In units of the radii, about the centre: the end ellipse is the unit
    // circle.
    const double px = (p.x - gradient.start.x) / gradient.radii.width;
    const double py = (p.y - gradient.start.y) / gradient.radii.height;
    if (gradient.kind == PreparedGradientKind::radial) {
        t = stxlib::math::hypot(px, py);
        return true;
    }
    // Two-point conical: the largest t whose circle, centred at
    // f + t (0 - f) with radius fr + t (1 - fr), passes through p.
    const double fx = (gradient.focus.x - gradient.start.x) / gradient.radii.width;
    const double fy = (gradient.focus.y - gradient.start.y) / gradient.radii.height;
    const double fr = gradient.focus_radius;
    const double cdx = -fx;
    const double cdy = -fy;
    const double dr = 1.0 - fr;
    const double pdx = px - fx;
    const double pdy = py - fy;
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
    return fr + t * dr >= 0.0;
}

class MaskRaster final {
public:
    MaskRaster(GroupMaskWork& work, const std::uint32_t width, const std::uint32_t height,
               const PaintTransform& to_device) noexcept
        : work_(work), width_(width), height_(height), to_device_(to_device) {}

    void draw(const PaintGroupMask& mask);

private:
    // The coverage of `shape` (through `map` to the device) into
    // work_.coverage over the box it returns, cleared there first.
    PixelBox shape_coverage(const PaintGroupMaskShape& shape, const PaintTransform& map);
    PixelBox polygon_coverage(std::span<const Point> points, std::span<const FlattenedContour> contours,
                              PolygonFillRule rule);
    PixelBox bounds_of(std::span<const Point> points) const noexcept;
    void paint_shape(const PaintGroupMaskShape& shape, const PaintTransform& map, const PixelBox& box);
    void weigh_clip(const PaintGroupMaskClip& clip, const PaintTransform& map);
    void weigh_region(const PaintGroupMask& mask);

    GroupMaskWork& work_;
    std::uint32_t width_;
    std::uint32_t height_;
    PaintTransform to_device_;
    std::vector<FillEdge> edges_{};
    std::vector<FillEdge> row_edges_{};
    std::vector<Crossing> crossings_{};
    // The weight so far, one a pixel, from 0 to 1.
    std::vector<float> weight_{};
};

PixelBox MaskRaster::bounds_of(const std::span<const Point> points) const noexcept {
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
    box.left = static_cast<std::size_t>(std::clamp(std::floor(left - 1.0), 0.0, width));
    box.right = static_cast<std::size_t>(std::clamp(std::ceil(right + 1.0), 0.0, width));
    box.top = static_cast<std::size_t>(std::clamp(std::floor(top - 1.0), 0.0, height));
    box.bottom = static_cast<std::size_t>(std::clamp(std::ceil(bottom + 1.0), 0.0, height));
    return box;
}

PixelBox MaskRaster::polygon_coverage(const std::span<const Point> points,
                                      const std::span<const FlattenedContour> contours, const PolygonFillRule rule) {
    const PixelBox box = bounds_of(points);
    std::vector<float>& coverage = work_.coverage;
    std::vector<float>& row = work_.row;
    for (std::size_t y = box.top; y < box.bottom; ++y) {
        const std::size_t base = y * width_;
        std::fill(coverage.begin() + static_cast<std::ptrdiff_t>(base + box.left),
                  coverage.begin() + static_cast<std::ptrdiff_t>(base + box.right), 0.0F);
    }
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
    const double side = static_cast<double>(width_);
    for (std::size_t y = box.top; y < box.bottom; ++y) {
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
        std::fill(row.begin(), row.end(), 0.0F);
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
                const double left = std::clamp(crossings_[index].x, 0.0, side);
                const double right = std::clamp(crossings_[index + 1U].x, 0.0, side);
                if (right <= left) {
                    continue;
                }
                const std::size_t first = static_cast<std::size_t>(left);
                const std::size_t last = std::min(static_cast<std::size_t>(right), row.size() - 1U);
                if (first == last) {
                    row[first] += static_cast<float>((right - left) * weight);
                    continue;
                }
                row[first] += static_cast<float>((static_cast<double>(first) + 1.0 - left) * weight);
                for (std::size_t pixel = first + 1U; pixel < last; ++pixel) {
                    row[pixel] += static_cast<float>(weight);
                }
                row[last] += static_cast<float>((right - static_cast<double>(last)) * weight);
            }
        }
        const std::size_t base = y * width_;
        for (std::size_t x = box.left; x < box.right; ++x) {
            coverage[base + x] = std::min(1.0F, row[x]);
        }
    }
    return box;
}

PixelBox MaskRaster::shape_coverage(const PaintGroupMaskShape& shape, const PaintTransform& map) {
    const PaintTransform to_device = composed(map, shape.map);
    const double tolerance = flattening_pixels / std::max(max_stretch(to_device), 1e-9);
    FlattenedPath flattened{};
    for (std::size_t capacity = first_point_capacity; capacity <= maximum_flattened_points; capacity *= 4U) {
        if (work_.points.size() < capacity) {
            work_.points.resize(capacity);
        }
        if (work_.contours.size() < capacity / 8U) {
            work_.contours.resize(capacity / 8U);
        }
        flattened = flatten_paint_path(shape.path.path, tolerance, work_.points, work_.contours);
        if (!flattened.truncated) {
            break;
        }
    }
    for (std::size_t index = 0U; index < flattened.point_count; ++index) {
        work_.points[index] = transform_paint_point(to_device, work_.points[index]);
    }
    const PixelBox box =
        polygon_coverage(std::span<const Point>(work_.points.data(), flattened.point_count),
                         std::span<const FlattenedContour>(work_.contours.data(), flattened.contour_count), shape.rule);
    return box;
}

void MaskRaster::paint_shape(const PaintGroupMaskShape& shape, const PaintTransform& map, const PixelBox& box) {
    const double opacity = std::clamp(shape.opacity, 0.0, 1.0);
    const PaintGroupMaskGradient& gradient = shape.gradient;
    const bool graded = static_cast<bool>(gradient.ramp.owner);
    PaintTransform to_gradient{};
    if (graded && !inverted(composed(composed(map, shape.map), gradient.map), to_gradient)) {
        return;
    }
    const double alpha = static_cast<double>(shape.colour.alpha) / 255.0 * opacity;
    const Premultiplied solid{static_cast<double>(shape.colour.red) / 255.0 * alpha,
                              static_cast<double>(shape.colour.green) / 255.0 * alpha,
                              static_cast<double>(shape.colour.blue) / 255.0 * alpha, alpha};
    for (std::size_t y = box.top; y < box.bottom; ++y) {
        for (std::size_t x = box.left; x < box.right; ++x) {
            const std::size_t cell = y * width_ + x;
            const double covered = static_cast<double>(work_.coverage[cell]);
            if (covered <= 0.0) {
                continue;
            }
            Premultiplied colour = solid;
            if (graded) {
                const Point at = transform_paint_point(
                    to_gradient, Point{static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5});
                double t = 0.0;
                if (!gradient_position(gradient, at, t)) {
                    continue;
                }
                const Premultiplied sampled = ramp_colour(gradient.ramp, spread_t(t, gradient.spread));
                colour = Premultiplied{sampled.red * opacity, sampled.green * opacity, sampled.blue * opacity,
                                       sampled.alpha * opacity};
            }
            const double source_alpha = colour.alpha * covered;
            if (source_alpha <= 0.0) {
                continue;
            }
            float* const pixel = work_.layer.data() + cell * 4U;
            const double keep = 1.0 - source_alpha;
            pixel[0] = static_cast<float>(colour.red * covered + static_cast<double>(pixel[0]) * keep);
            pixel[1] = static_cast<float>(colour.green * covered + static_cast<double>(pixel[1]) * keep);
            pixel[2] = static_cast<float>(colour.blue * covered + static_cast<double>(pixel[2]) * keep);
            pixel[3] = static_cast<float>(source_alpha + static_cast<double>(pixel[3]) * keep);
        }
    }
}

void MaskRaster::weigh_clip(const PaintGroupMaskClip& clip, const PaintTransform& map) {
    const std::size_t area = static_cast<std::size_t>(width_) * height_;
    std::vector<float>& united = work_.clip;
    std::fill(united.begin(), united.begin() + static_cast<std::ptrdiff_t>(area), 0.0F);
    for (const PaintGroupMaskShape& shape : clip.shapes) {
        const PixelBox box = shape_coverage(shape, map);
        for (std::size_t y = box.top; y < box.bottom; ++y) {
            for (std::size_t x = box.left; x < box.right; ++x) {
                const std::size_t cell = y * width_ + x;
                united[cell] = std::max(united[cell], work_.coverage[cell]);
            }
        }
    }
    for (std::size_t cell = 0U; cell < area; ++cell) {
        weight_[cell] *= united[cell];
    }
}

void MaskRaster::weigh_region(const PaintGroupMask& mask) {
    const PaintTransform to_device = composed(to_device_, mask.map);
    std::array<Point, 4> corners{};
    for (std::size_t index = 0U; index < corners.size(); ++index) {
        corners[index] = transform_paint_point(to_device, mask.region[index]);
    }
    const stx::Array<FlattenedContour, 1> contour{FlattenedContour{4U, true}};
    const PixelBox box = polygon_coverage(corners, contour, PolygonFillRule::nonzero);
    for (std::size_t y = 0U; y < height_; ++y) {
        const bool row_inside = y >= box.top && y < box.bottom;
        for (std::size_t x = 0U; x < width_; ++x) {
            const std::size_t cell = y * width_ + x;
            const bool inside = row_inside && x >= box.left && x < box.right;
            weight_[cell] *= inside ? work_.coverage[cell] : 0.0F;
        }
    }
}

void MaskRaster::draw(const PaintGroupMask& mask) {
    const std::size_t area = static_cast<std::size_t>(width_) * height_;
    work_.coverage.assign(area, 0.0F);
    work_.row.assign(width_, 0.0F);
    weight_.assign(area, 1.0F);
    const PaintTransform map = composed(to_device_, mask.map);
    if (mask.mode != PaintGroupMaskMode::coverage) {
        work_.layer.assign(area * 4U, 0.0F);
        for (const PaintGroupMaskShape& shape : mask.shapes) {
            const PixelBox box = shape_coverage(shape, map);
            paint_shape(shape, map, box);
        }
        const bool luminance = mask.mode == PaintGroupMaskMode::luminance;
        for (std::size_t cell = 0U; cell < area; ++cell) {
            const float* const pixel = work_.layer.data() + cell * 4U;
            const double red = static_cast<double>(pixel[0]);
            const double green = static_cast<double>(pixel[1]);
            const double blue = static_cast<double>(pixel[2]);
            const double read =
                luminance ? 0.2126 * red + 0.7152 * green + 0.0722 * blue : static_cast<double>(pixel[3]);
            weight_[cell] = static_cast<float>(std::clamp(read, 0.0, 1.0));
        }
    }
    if (!mask.clips.empty()) {
        work_.clip.assign(area, 0.0F);
    }
    for (const PaintGroupMaskClip& clip : mask.clips) {
        weigh_clip(clip, map);
    }
    if (mask.has_region) {
        weigh_region(mask);
    }
    work_.weights.resize(area);
    for (std::size_t cell = 0U; cell < area; ++cell) {
        const float weight = std::clamp(weight_[cell], 0.0F, 1.0F);
        const double scaled = static_cast<double>(weight * 255.0F);
        work_.weights[cell] = static_cast<std::uint8_t>(stxlib::round_to_i64_saturated(scaled));
    }
}

} // namespace

bool draw_group_mask(const std::shared_ptr<const PaintGroupMask>& mask, const std::uint32_t width,
                     const std::uint32_t height, const GroupMaskFrame frame, GroupMaskWork& work) {
    const bool reusable = work.mask && work.mask == mask && work.width == width && work.height == height &&
                          work.frame == frame && !work.weights.empty();
    if (reusable) {
        return true;
    }
    work.mask.reset();
    work.weights.clear();
    const std::size_t area = static_cast<std::size_t>(width) * height;
    const bool placed = std::isfinite(frame.left) && std::isfinite(frame.top) && std::isfinite(frame.scale_x) &&
                        std::isfinite(frame.scale_y) && frame.scale_x > 0.0 && frame.scale_y > 0.0;
    if (!mask || !placed || area == 0U || area > maximum_group_mask_pixels || !valid_paint_group_mask(*mask)) {
        return false;
    }
    const PaintTransform to_device{frame.scale_x, 0.0, 0.0, frame.scale_y, frame.left, frame.top};
    MaskRaster raster(work, width, height, to_device);
    raster.draw(*mask);
    work.mask = mask;
    work.width = width;
    work.height = height;
    work.frame = frame;
    return true;
}

} // namespace gui_forms::detail
