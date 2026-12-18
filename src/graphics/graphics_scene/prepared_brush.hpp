#pragma once

#include "../paint/paint_kernels.hpp"
#include "../stroke/stroke_outline.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/graphics/graphics_scene/graphics_scene.hpp"
#include <stxlib/math.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

namespace gui_forms::graphics::detail {

// A cell's immutable coverage outlives any one palette or occurrence.
struct InkCell final {
    std::size_t width{};
    std::size_t height{};
    std::size_t required{};
    stxlib::Vector<InkSample> samples{};
};

struct PathSource final {
    stxlib::Vector<PaintPathVerb> verbs{};
    stxlib::Vector<Point> points{};
};

[[nodiscard]] inline bool invert(GraphicsTransform map, GraphicsTransform& inverse) noexcept {
    const double determinant = map.xx * map.yy - map.xy * map.yx;
    if (!std::isfinite(determinant) || std::abs(determinant) < 1e-18) {
        return false;
    }
    inverse = {map.yy / determinant,
               -map.yx / determinant,
               -map.xy / determinant,
               map.xx / determinant,
               (map.xy * map.dy - map.yy * map.dx) / determinant,
               (map.yx * map.dx - map.xx * map.dy) / determinant};
    return inverse.finite();
}

// Only tiles touched by the edge strip own samples. The empty interior
// needs one integer per tile. An index, never a pointer, survives growth.
struct EdgeSample final {
    float distance{std::numeric_limits<float>::max()};
    float along{};
    float across{};
    float slope_x{};
    float slope_y{};
};

class EdgeStrip final {
    static constexpr std::int32_t side = 8;
    static constexpr std::size_t maximum_tiles = 32768U;
    PixelBox bounds_{};
    std::size_t columns_{};
    stxlib::Vector<std::uint32_t> tiles_{};
    stxlib::Vector<EdgeSample> samples_{};

    [[nodiscard]] std::size_t tile(std::int32_t x, std::int32_t y) const noexcept {
        const std::size_t row = static_cast<std::size_t>(y - bounds_.top) / side;
        return row * columns_ + static_cast<std::size_t>(x - bounds_.left) / side;
    }
    [[nodiscard]] std::size_t offset(std::int32_t x, std::int32_t y) const noexcept {
        return static_cast<std::size_t>((y - bounds_.top) % side * side + (x - bounds_.left) % side);
    }

public:
    [[nodiscard]] bool begin(PixelBox box) noexcept {
        bounds_ = box;
        samples_.clear();
        tiles_.clear();
        if (box.empty()) {
            return true;
        }
        const std::size_t width = static_cast<std::size_t>(static_cast<std::int64_t>(box.right) - box.left);
        const std::size_t height = static_cast<std::size_t>(static_cast<std::int64_t>(box.bottom) - box.top);
        columns_ = (width + side - 1U) / side;
        const std::size_t rows = (height + side - 1U) / side;
        if (columns_ > 1048576U / rows) {
            return false;
        }
        const std::size_t tile_count = rows * columns_;
        if (tiles_.resize(tile_count).failed()) {
            return false;
        }
        std::fill_n(tiles_.begin(), tiles_.count(), 0U);
        return true;
    }

    [[nodiscard]] const EdgeSample* find(std::int32_t x, std::int32_t y) const noexcept {
        if (tiles_.empty() || x < bounds_.left || y < bounds_.top || x >= bounds_.right || y >= bounds_.bottom) {
            return nullptr;
        }
        const std::uint32_t base = tiles_[tile(x, y)];
        // index: a non-zero tile is 1 + the start of its side * side samples, and offset < side * side.
        return base == 0U ? nullptr : &samples_[base - 1U + offset(x, y)];
    }

    // Visit a clipped ribbon, never the bounding rectangle of a diagonal.
    // First edge wins exact ties. Length and side use the centreline's
    // coordinates. Slopes use device pixels, so a change of light only
    // needs a dot product, never a new nearest-edge search.
    [[nodiscard]] bool segment(Point a, Point b, double start, double length, double reach, double half,
                               double profile_width, double normal_scale) noexcept {
        const double dx = b.x - a.x;
        const double dy = b.y - a.y;
        const double extent = stxlib::math::hypot(dx, dy);
        if (!(extent > 1e-12) || !std::isfinite(extent) || bounds_.empty()) {
            return true;
        }
        const double tx = dx / extent;
        const double ty = dy / extent;
        const double limit = reach + 1.0;
        const double box_left = static_cast<double>(bounds_.left);
        const double box_top = static_cast<double>(bounds_.top);
        const double box_right = static_cast<double>(bounds_.right);
        const double box_bottom = static_cast<double>(bounds_.bottom);
        const std::int32_t top =
            static_cast<std::int32_t>(std::clamp(std::floor(std::min(a.y, b.y) - limit), box_top, box_bottom));
        const std::int32_t end =
            static_cast<std::int32_t>(std::clamp(std::ceil(std::max(a.y, b.y) + limit), box_top, box_bottom));
        for (std::int32_t y = top; y < end; ++y) {
            const double py = static_cast<double>(y) + 0.5 - a.y;
            double left = std::min(a.x, b.x) - limit;
            double right = std::max(a.x, b.x) + limit;
            if (std::abs(ty) > 1e-12) {
                const double centre = a.x + py * tx / ty;
                const double span = limit / std::abs(ty);
                left = std::max(left, centre - span);
                right = std::min(right, centre + span);
            }
            const std::int32_t first = static_cast<std::int32_t>(std::clamp(std::floor(left), box_left, box_right));
            const std::int32_t last = static_cast<std::int32_t>(std::clamp(std::ceil(right), box_left, box_right));
            for (std::int32_t x = first; x < last;) {
                const std::size_t cell = tile(x, y);
                if (tiles_[cell] == 0U) {
                    const std::size_t base = samples_.count();
                    constexpr std::size_t tile_samples = static_cast<std::size_t>(side) * static_cast<std::size_t>(side);
                    if (base >= maximum_tiles * tile_samples) {
                        return false;
                    }
                    const std::size_t grown = base + tile_samples;
                    if (samples_.resize(grown).failed()) {
                        return false;
                    }
                    tiles_[cell] = static_cast<std::uint32_t>(base + 1U);
                }
                const std::int32_t stop = std::min(last, x + side - (x - bounds_.left) % side);
                const std::size_t base = tiles_[cell] - 1U + offset(x, y);
                // index: the tile's side * side samples start at tiles_[cell] - 1U, and offset(x, y) is inside them.
                EdgeSample* const row = samples_.begin() + base;
                const std::int32_t origin = x;
                for (; x < stop; ++x) {
                    const double px = static_cast<double>(x) + 0.5 - a.x;
                    const double t = std::clamp(px * tx + py * ty, 0.0, extent);
                    const double rx = px - t * tx;
                    const double ry = py - t * ty;
                    const double d = std::sqrt(rx * rx + ry * ry);
                    // index: origin <= x < stop, which ends at the tile's right edge, so the row stays in its tile.
                    EdgeSample& sample = row[x - origin];
                    if (d >= static_cast<double>(sample.distance) || d > limit) {
                        continue;
                    }
                    const double across = py * tx - px * ty;
                    sample.distance = static_cast<float>(d);
                    sample.along = static_cast<float>(start + (t / extent) * length);
                    // At a round join the closest point is an endpoint.
                    // Use radius there so both bands turn together.
                    const double signed_radius = std::copysign(d, across);
                    sample.across = static_cast<float>(signed_radius / normal_scale);
                    if (profile_width > 0.0) {
                        const double depth = half > 0.0 ? half * std::abs(normal_scale) - d : d;
                        const double u = std::clamp(depth / profile_width, 0.0, 1.0);
                        const double slope =
                            (half > 0.0 ? -1.0 : 1.0) * 6.0 * u * (1.0 - u) / (profile_width * std::max(d, 1e-12));
                        sample.slope_x = static_cast<float>(rx * slope);
                        sample.slope_y = static_cast<float>(ry * slope);
                    }
                }
            }
        }
        return true;
    }
};

struct BrushSettings final {
    BrushPlacement placement{};
    PenPattern pen{};
    EdgeProfile edge{};
    std::shared_ptr<const InkCell> cell{};
    std::array<PremultipliedPixel, 256> colors{};
    std::size_t color_count{};
};

// Optional, limited to small static artwork. Store the original weights
// (one span per touched row) so a recolour has exactly the same rounding
// as a cold render. Large artwork can still stream through the band path.
class CoverageCache final : public CoverageSink {
    struct Row final {
        std::int32_t y{};
        std::int32_t x{};
        std::size_t offset{};
        std::size_t count{};
    };
    stxlib::Vector<Row> rows_{};
    stxlib::Vector<float> weights_{};
    bool ready_{};

public:
    [[nodiscard]] bool ready() const noexcept { return ready_; }
    void mark_ready() noexcept { ready_ = true; }
    void reset() noexcept {
        ready_ = false;
        rows_.clear();
        weights_.clear();
    }
    [[nodiscard]] bool prepare(PixelBox box) noexcept {
        reset();
        if (box.empty()) {
            return false;
        }
        const std::int64_t width = static_cast<std::int64_t>(box.right) - box.left;
        const std::int64_t height = static_cast<std::int64_t>(box.bottom) - box.top;
        if (height > 4096 || width > 4096 || width * height > 1048576) {
            return false;
        }
        return rows_.reserve(static_cast<std::size_t>(height)).succeeded() &&
               weights_.reserve(static_cast<std::size_t>(width * height)).succeeded();
    }
    void row(std::int32_t y, std::int32_t x, std::span<const float> values) noexcept override {
        const Row record{y, x, weights_.count(), values.size()};
        // prepare reserved the complete bounding rectangle.
        static_cast<void>(weights_.append_copies(stxlib::View<float>(values.data(), values.size())));
        static_cast<void>(rows_.push_copy(record));
    }
    void replay(PixelBox clip, CoverageSink& sink) const noexcept {
        for (const Row& stored : rows_) {
            if (stored.y < clip.top) {
                continue;
            }
            if (stored.y >= clip.bottom) {
                break;
            }
            const std::int32_t first = std::max(clip.left, stored.x);
            const std::int32_t end = std::min(clip.right, stored.x + static_cast<std::int32_t>(stored.count));
            if (end > first) {
                const std::size_t start = stored.offset + static_cast<std::size_t>(first - stored.x);
                // index: stored.x <= first < end <= stored.x + count, inside the row's weights from stored.offset.
                const std::span<const float> values(weights_.begin() + start, static_cast<std::size_t>(end - first));
                sink.row(stored.y, first, values);
            }
        }
    }
};

struct PreparedBrush final : LibraryAllocated {
    BrushSettings settings{};
    GraphicsTransform coordinates{};
    EdgeStrip strip{};
    CoverageCache coverage{};
    stxlib::Vector<Point> line{};
    stxlib::Vector<FlattenedContour> contours{};
    bool geometry_dirty{true};
    bool have_strip{};
    bool mapped{true};

    [[nodiscard]] bool uses_line() const noexcept {
        return settings.pen.band_count != 0U || settings.placement.space == BrushSpace::stroke;
    }
};

[[nodiscard]] inline bool valid_placement(BrushPlacement placement, bool stroke) noexcept {
    GraphicsTransform inverse{};
    if (!placement.transform.finite() || !invert(placement.transform, inverse)) {
        return false;
    }
    switch (placement.space) {
    case BrushSpace::local:
    case BrushSpace::surface:
    case BrushSpace::drawing:
        return true;
    case BrushSpace::stroke:
        return stroke;
    default:
        return false;
    }
}

[[nodiscard]] inline bool valid_pen(const PenPattern& pen) noexcept {
    StrokeStyle style{};
    style.dash_count = pen.dash_count;
    style.dashes = pen.dashes;
    style.dash_phase = pen.phase;
    if (pen.band_count > pen.bands.size() || !valid_stroke_style(style)) {
        return false;
    }
    double previous = 0.0;
    for (std::size_t i = 0; i < pen.band_count; ++i) {
        const PenBand& band = pen.bands[i];
        if (!(band.from >= previous && band.to > band.from && band.to <= 1.0)) {
            return false;
        }
        previous = band.to;
    }
    return true;
}

} // namespace gui_forms::graphics::detail
