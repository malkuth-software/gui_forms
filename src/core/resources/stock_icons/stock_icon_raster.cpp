// Rasterizing stock icon vectors into coverage, and colouring coverage into
// a part raster (stock_icons.hpp: rasterize_stock_icon, bake_stock_icon).
// Bake work, run once per icon, size and scale; never per frame.
#include "gui_forms/types/part_raster/part_raster.hpp"
#include "stxlib/math.hpp"
#include "gui_forms/resources/stock_icons/stock_icons.hpp"
#include "stock_icon_cache.hpp"
#include "../vector_drawing/vector_stroker.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace gui_forms {
namespace {

// The sub-rows each pixel row of a fill is sampled on.
constexpr std::size_t fill_sub_rows = 16U;
// The flattening tolerance, in device pixels.
constexpr double flattening_pixels = 0.2;
// The flattened storage one bake reuses for every layer: an icon flattened
// past it is drawn from its start (flatten_paint_path's truncation).
constexpr std::size_t maximum_flattened_points = 32768U;
constexpr std::size_t maximum_flattened_contours = 1024U;
constexpr std::uint32_t maximum_icon_side = 4096U;

// One edge of a fill in pixel coordinates, y0 below y1, with its winding.
struct FillEdge final {
    double x0;
    double y0;
    double x1;
    double y1;
    std::int32_t winding;
};

// Where a sub-row crosses an edge.
struct Crossing final {
    double x;
    std::int32_t winding;
};

struct CrossingBefore final {
    bool operator()(const Crossing& left, const Crossing& right) const noexcept { return left.x < right.x; }
};

// The storage one bake reuses across layers and rows.
struct BakeStorage final {
    std::vector<Point> points;
    std::vector<FlattenedContour> contours;
    std::vector<FillEdge> edges;
    std::vector<Crossing> crossings;
    std::vector<double> row;
    std::vector<double> layer;
    detail::VectorStroker stroker;
};

// Adds the span [left, right) of one sub-row to `row`, each pixel by the
// part of it the span covers, divided by the sub-row count.
void add_span(std::vector<double>& row, double left, double right) {
    const double side = static_cast<double>(row.size());
    left = std::clamp(left, 0.0, side);
    right = std::clamp(right, 0.0, side);
    if (right <= left) {
        return;
    }
    const double weight = 1.0 / static_cast<double>(fill_sub_rows);
    const std::size_t first = static_cast<std::size_t>(left);
    const std::size_t last = std::min(static_cast<std::size_t>(right), row.size() - 1U);
    if (first == last) {
        row[first] += (right - left) * weight;
        return;
    }
    row[first] += (static_cast<double>(first) + 1.0 - left) * weight;
    for (std::size_t pixel = first + 1U; pixel < last; ++pixel) row[pixel] += weight;
    row[last] += (right - static_cast<double>(last)) * weight;
}

// The flattened path of `path` in pixel coordinates (the grid scaled by
// `factor`), into the storage's points and contours.
FlattenedPath flatten_scaled(PaintPathView path, double factor, BakeStorage& storage) {
    const FlattenedPath flattened =
        flatten_paint_path(path, flattening_pixels / factor, storage.points, storage.contours);
    for (std::size_t index = 0U; index < flattened.point_count; ++index) {
        storage.points[index].x *= factor;
        storage.points[index].y *= factor;
    }
    return flattened;
}

// Fills `storage.layer` (side * side) with the coverage of the polygons
// `points` and `contours` filled by `rule`: every contour closed, sampled on
// sub-rows.
void fill_polygons(std::span<const Point> points, std::span<const FlattenedContour> contours, PolygonFillRule rule,
                   std::uint32_t side, BakeStorage& storage) {
    storage.edges.clear();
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
            storage.edges.push_back(edge);
        }
        start = end;
    }
    for (std::uint32_t y = 0U; y < side; ++y) {
        std::fill(storage.row.begin(), storage.row.end(), 0.0);
        for (std::size_t sub = 0U; sub < fill_sub_rows; ++sub) {
            const double sample_y =
                static_cast<double>(y) + (static_cast<double>(sub) + 0.5) / static_cast<double>(fill_sub_rows);
            storage.crossings.clear();
            for (const FillEdge& edge : storage.edges) {
                if (sample_y < edge.y0 || sample_y >= edge.y1) {
                    continue;
                }
                const double x = edge.x0 + (sample_y - edge.y0) * (edge.x1 - edge.x0) / (edge.y1 - edge.y0);
                storage.crossings.push_back(Crossing{x, edge.winding});
            }
            std::sort(storage.crossings.begin(), storage.crossings.end(), CrossingBefore{});
            std::int32_t winding = 0;
            for (std::size_t index = 0U; index + 1U < storage.crossings.size(); ++index) {
                winding += storage.crossings[index].winding;
                const bool inside = rule == PolygonFillRule::even_odd ? (winding & 1) != 0 : winding != 0;
                if (inside) add_span(storage.row, storage.crossings[index].x, storage.crossings[index + 1U].x);
            }
        }
        const std::size_t row_start = static_cast<std::size_t>(y) * side;
        for (std::uint32_t x = 0U; x < side; ++x) {
            storage.layer[row_start + x] = std::min(1.0, storage.row[x]);
        }
    }
}

// Fills `storage.layer` with the coverage of the flattened path stroked
// `half_width` pixels either side: its outline (vector_stroker.hpp: the
// layer's join within its miter limit, its cap at open ends) filled under
// the nonzero rule.
void stroke_coverage(const FlattenedPath& flattened, const StockIconLayer& layer, double half_width,
                     std::uint32_t side, BakeStorage& storage) {
    detail::VectorStrokeShape shape{};
    shape.half_width = half_width;
    shape.join = layer.join == StrokeJoin::miter   ? stx_svg::LineJoin::miter
                 : layer.join == StrokeJoin::round ? stx_svg::LineJoin::round
                                                   : stx_svg::LineJoin::bevel;
    shape.miter_limit = layer.miter_limit;
    shape.cap = layer.cap == StrokeCap::butt    ? stx_svg::LineCap::butt
                : layer.cap == StrokeCap::round ? stx_svg::LineCap::round
                                                : stx_svg::LineCap::square;
    shape.tolerance = flattening_pixels;
    storage.stroker.stroke(std::span<const Point>(storage.points.data(), flattened.point_count),
                           std::span<const FlattenedContour>(storage.contours.data(), flattened.contour_count),
                           shape);
    // The outline stays in the stroker, which fill_polygons does not touch.
    fill_polygons(storage.stroker.points(), storage.stroker.contours(), PolygonFillRule::nonzero, side, storage);
}

} // namespace

bool rasterize_stock_icon(const StockIconVectors& vectors, std::uint32_t side, std::span<std::uint8_t> coverage) {
    const std::size_t area = static_cast<std::size_t>(side) * side;
    if (side == 0U || side > maximum_icon_side || coverage.size() < area) return false;
    BakeStorage storage;
    storage.points.resize(maximum_flattened_points);
    storage.contours.resize(maximum_flattened_contours);
    storage.row.assign(side, 0.0);
    storage.layer.assign(area, 0.0);
    std::vector<double> total(area, 0.0);
    const double factor = static_cast<double>(side) / vectors.grid();
    for (std::size_t index = 0U; index < vectors.layer_count(); ++index) {
        const StockIconLayer& layer = vectors.layer(index);
        const FlattenedPath flattened = flatten_scaled(vectors.layer_path(index), factor, storage);
        switch (layer.paint) {
        case StockIconPaint::fill_nonzero:
            fill_polygons(std::span<const Point>(storage.points.data(), flattened.point_count),
                          std::span<const FlattenedContour>(storage.contours.data(), flattened.contour_count),
                          PolygonFillRule::nonzero, side, storage);
            break;
        case StockIconPaint::fill_even_odd:
            fill_polygons(std::span<const Point>(storage.points.data(), flattened.point_count),
                          std::span<const FlattenedContour>(storage.contours.data(), flattened.contour_count),
                          PolygonFillRule::even_odd, side, storage);
            break;
        case StockIconPaint::stroke:
            stroke_coverage(flattened, layer, layer.stroke_width * factor * 0.5, side, storage);
            break;
        default:
            // Fallback: StockIconVectors::create refuses an unknown paint, so
            // none reaches here; such a layer would draw nothing.
            std::fill(storage.layer.begin(), storage.layer.end(), 0.0);
            break;
        }
        // One colour painted over itself: source-over of the coverages.
        for (std::size_t cell = 0U; cell < area; ++cell) {
            total[cell] = total[cell] + storage.layer[cell] * (1.0 - total[cell]);
        }
    }
    for (std::size_t cell = 0U; cell < area; ++cell) {
        coverage[cell] = static_cast<std::uint8_t>(std::lround(std::clamp(total[cell], 0.0, 1.0) * 255.0));
    }
    return true;
}

std::shared_ptr<const PartRaster> detail::coloured_stock_icon(std::span<const std::uint8_t> coverage,
                                                              std::uint32_t side, DeviceScale scale, Color colour) {
    const std::size_t area = static_cast<std::size_t>(side) * side;
    if (side == 0U || side > maximum_icon_side || coverage.size() < area) {
        return nullptr;
    }
    std::shared_ptr<PartRaster> raster = PartRaster::create(DeviceExtent{side, side}, scale);
    if (!raster) {
        return nullptr;
    }
    const PartRasterView view = (*raster).view();
    for (std::size_t cell = 0U; cell < area; ++cell) {
        // Premultiplied BGRA: alpha is the colour's alpha times the coverage,
        // each channel the colour's times that alpha.
        const std::uint32_t alpha = (static_cast<std::uint32_t>(colour.alpha) * coverage[cell] + 127U) / 255U;
        std::uint8_t* const pixel = view.pixels.data() + cell * part_raster_bytes_per_pixel;
        pixel[0] = static_cast<std::uint8_t>((static_cast<std::uint32_t>(colour.blue) * alpha + 127U) / 255U);
        pixel[1] = static_cast<std::uint8_t>((static_cast<std::uint32_t>(colour.green) * alpha + 127U) / 255U);
        pixel[2] = static_cast<std::uint8_t>((static_cast<std::uint32_t>(colour.red) * alpha + 127U) / 255U);
        pixel[3] = static_cast<std::uint8_t>(alpha);
    }
    (*raster).record_opacity();
    std::shared_ptr<const PartRaster> shared = std::move(raster);
    return shared;
}

std::shared_ptr<const PartRaster> bake_stock_icon(const StockIconVectors& vectors, std::uint32_t side,
                                                  DeviceScale scale, Color colour) {
    if (side == 0U || side > maximum_icon_side) return nullptr;
    std::vector<std::uint8_t> coverage(static_cast<std::size_t>(side) * side);
    if (!rasterize_stock_icon(vectors, side, coverage)) return nullptr;
    const std::shared_ptr<const PartRaster> raster = detail::coloured_stock_icon(coverage, side, scale, colour);
    return raster;
}

} // namespace gui_forms
