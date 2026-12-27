// The accumulation rasterizer (coverage_raster.hpp).
//
// A line piece inside one row, running from x_top to x_bottom over a height
// h (signed by direction, +down), covers of pixel c the part right of it.
// With A(c) the mean over the piece of clamp(c + 1 - x, 0, 1), pixel c's
// coverage changes by h * A(c); the cells hold the differences
// h * (A(c) - A(c - 1)), so a running sum along the row rebuilds h * A(c)
// for every pixel right of the piece at once. A(c) is exact: the mean of a
// clamp over a linear argument is a difference of the clamp's integral G.

#include "coverage_raster.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"

#include <stxlib/inline_vector.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace gui_forms::graphics::detail {
namespace {

constexpr double box_limit = 1073741824.0;

// The integral of clamp(u, 0, 1) from 0 to u.
[[nodiscard]] double clamp_integral(double u) noexcept {
    if (u <= 0.0) {
        return 0.0;
    }
    if (u >= 1.0) {
        return u - 0.5;
    }
    return 0.5 * u * u;
}

// The mean of clamp(u, 0, 1) for u running linearly from `low` to `high`.
[[nodiscard]] double mean_clamp(double low, double high) noexcept {
    const double extent = high - low;
    if (extent < 1e-9) {
        const double middle = 0.5 * (low + high);
        return std::clamp(middle, 0.0, 1.0);
    }
    const double mean = (clamp_integral(high) - clamp_integral(low)) / extent;
    return mean;
}

[[nodiscard]] std::int32_t clamped_int(double value) noexcept {
    const double bounded = std::clamp(value, -box_limit, box_limit);
    return static_cast<std::int32_t>(bounded);
}

} // namespace

PixelBox intersect_boxes(PixelBox first, PixelBox second) noexcept {
    const PixelBox both{std::max(first.left, second.left), std::max(first.top, second.top),
                        std::min(first.right, second.right), std::min(first.bottom, second.bottom)};
    return both;
}

PixelBox box_around(Rect rect) noexcept {
    if (!(rect.width > 0.0) || !(rect.height > 0.0)) {
        return PixelBox{};
    }
    const PixelBox box{clamped_int(std::floor(rect.x)), clamped_int(std::floor(rect.y)),
                       clamped_int(std::ceil(rect.x + rect.width)), clamped_int(std::ceil(rect.y + rect.height))};
    return box;
}

Rect rect_of(PixelBox box) noexcept {
    if (box.empty()) {
        return Rect{};
    }
    const Rect rect{static_cast<double>(box.left), static_cast<double>(box.top),
                    static_cast<double>(box.right - box.left), static_cast<double>(box.bottom - box.top)};
    return rect;
}

bool CoverageRaster::begin(PixelBox box) noexcept {
    box_ = box;
    width_ = box.empty() ? 0 : box.right - box.left;
    rows_ = box.empty() ? 0 : std::min(box.bottom - box.top, band_rows);
    const std::size_t stride = static_cast<std::size_t>(width_) + 2U;
    const std::size_t cells = stride * static_cast<std::size_t>(rows_);
    // Cells are kept zero between bands (resolve clears what it read), so
    // growth only adds zeros.
    if (cells_.count() < cells && cells_.resize(cells).failed()) {
        return false;
    }
    const std::size_t rows = static_cast<std::size_t>(rows_);
    if (first_touched_.count() < rows && first_touched_.resize(rows).failed()) {
        return false;
    }
    if (last_touched_.count() < rows && last_touched_.resize(rows).failed()) {
        return false;
    }
    if (coverage_.count() < stride && coverage_.resize(stride).failed()) {
        return false;
    }
    // Views and the untouched mark taken once: each store into a row's mark
    // could alias width_ or the vectors' storage pointers, which would then
    // be loaded again per row.
    const std::int32_t untouched_first = width_ + 1;
    const stxlib::MutableView<std::int32_t> firsts = first_touched_.mutable_view();
    const stxlib::MutableView<std::int32_t> lasts = last_touched_.mutable_view();
    for (std::size_t row = 0U; row < rows; ++row) {
        firsts[row] = untouched_first;
        lasts[row] = -1;
    }
    return true;
}

void CoverageRaster::add_row_piece(std::int32_t row, double x_top, double x_bottom, double height) noexcept {
    const double low = std::min(x_top, x_bottom);
    const double high = std::max(x_top, x_bottom);
    // A NaN end (an edge whose slope is not finite) converts to column 0, so
    // the cells written stay within the row.
    const std::int32_t first = gui_forms::detail::saturating_cast<std::int32_t>(std::floor(low));
    const std::int32_t last =
        std::min(gui_forms::detail::saturating_cast<std::int32_t>(std::ceil(high)), width_ + 1);
    const std::size_t stride = static_cast<std::size_t>(width_) + 2U;
    // index: row is clipped to [0, rows_) by add_line; cells_ holds rows_ * stride.
    float* const cells = cells_.begin() + static_cast<std::size_t>(row) * stride;
    // The two outer cells hold the shoulders of the linear ramp.
    // In its interior the integral is affine, with constant first
    // difference 1 / extent. Preserve the original arithmetic on both
    // sides of each transition (including subpixel and vertical edges).
    double previous = 0.0;
    const std::int32_t left_end = std::min(last + 1, first + 2);
    for (std::int32_t column = first; column < left_end; ++column) {
        const double right = static_cast<double>(column) + 1.0;
        const double covered = mean_clamp(right - high, right - low);
        cells[column] += static_cast<float>(height * (covered - previous));
        previous = covered;
    }
    const std::int32_t right_begin = std::max(left_end, last - 1);
    if (right_begin > left_end) {
        const double extent = high - low;
        const float delta = static_cast<float>(height / extent);
        for (std::int32_t column = left_end; column < right_begin; ++column) {
            cells[column] += delta;
        }
        const double right = static_cast<double>(right_begin);
        previous = mean_clamp(right - high, right - low);
    }
    for (std::int32_t column = right_begin; column <= last; ++column) {
        const double right = static_cast<double>(column) + 1.0;
        const double covered = mean_clamp(right - high, right - low);
        cells[column] += static_cast<float>(height * (covered - previous));
        previous = covered;
    }
    const std::size_t at = static_cast<std::size_t>(row);
    first_touched_[at] = std::min(first_touched_[at], first);
    last_touched_[at] = std::max(last_touched_[at], last);
}

void CoverageRaster::add_clamped_line(double x0, double y0, double x1, double y1) noexcept {
    // Band-local, x within [0, width]: rows from the top end to the bottom.
    if (y0 == y1) {
        return;
    }
    const double direction = y0 < y1 ? 1.0 : -1.0;
    const double top_y = std::min(y0, y1);
    const double bottom_y = std::max(y0, y1);
    const double top_x = y0 < y1 ? x0 : x1;
    const double bottom_x = y0 < y1 ? x1 : x0;
    const double slope = (bottom_x - top_x) / (bottom_y - top_y);
    const std::int32_t first_row = std::max(0, static_cast<std::int32_t>(std::floor(std::max(top_y, 0.0))));
    const std::int32_t end_row =
        std::min(rows_, static_cast<std::int32_t>(std::ceil(std::min(bottom_y, static_cast<double>(rows_)))));
    for (std::int32_t row = first_row; row < end_row; ++row) {
        const double from_y = std::max(top_y, static_cast<double>(row));
        const double to_y = std::min(bottom_y, static_cast<double>(row) + 1.0);
        if (!(to_y > from_y)) {
            continue;
        }
        const double from_x = std::clamp(top_x + (from_y - top_y) * slope, 0.0, static_cast<double>(width_));
        const double to_x = std::clamp(top_x + (to_y - top_y) * slope, 0.0, static_cast<double>(width_));
        add_row_piece(row, from_x, to_x, (to_y - from_y) * direction);
    }
}

void CoverageRaster::add_line(Point from, Point to) noexcept {
    if (rows_ == 0 || !std::isfinite(from.x) || !std::isfinite(from.y) || !std::isfinite(to.x) ||
        !std::isfinite(to.y)) {
        return;
    }
    const double x0 = from.x - static_cast<double>(box_.left);
    const double y0 = from.y - static_cast<double>(box_.top);
    const double x1 = to.x - static_cast<double>(box_.left);
    const double y1 = to.y - static_cast<double>(box_.top);
    const double rows = static_cast<double>(rows_);
    if ((y0 <= 0.0 && y1 <= 0.0) || (y0 >= rows && y1 >= rows) || y0 == y1) {
        return;
    }
    // Split where the line crosses the band's left and right edges, so each
    // piece is wholly left of, inside or right of the band before x is
    // clamped (a clamped crossing piece would bend the edge).
    const double width = static_cast<double>(width_);
    if (x0 >= 0.0 && x1 >= 0.0 && x0 <= width && x1 <= width) {
        add_clamped_line(x0, y0, x1, y1);
        return;
    }
    // The cuts along the line, 0 and 1 its ends, at most four.
    stxlib::InlineVector<double, 4> cuts{};
    static_cast<void>(cuts.push(0.0));
    const double run = x1 - x0;
    if (run != 0.0) {
        const double at_left = (0.0 - x0) / run;
        const double at_right = (width - x0) / run;
        if (at_left > 0.0 && at_left < 1.0) {
            static_cast<void>(cuts.push(at_left));
        }
        if (at_right > 0.0 && at_right < 1.0) {
            static_cast<void>(cuts.push(at_right));
        }
    }
    static_cast<void>(cuts.push(1.0));
    std::sort(cuts.begin(), cuts.end());
    const stxlib::View<double> sorted = cuts.view();
    // Each piece runs from one cut to the next.
    bool first_cut = true;
    double from_t = 0.0;
    for (std::size_t cut = 0U; cut < sorted.count(); ++cut) {
        const double to_t = sorted[cut];
        if (!first_cut && to_t > from_t) {
            const double piece_x0 = x0 + run * from_t;
            const double piece_y0 = y0 + (y1 - y0) * from_t;
            const double piece_x1 = x0 + run * to_t;
            const double piece_y1 = y0 + (y1 - y0) * to_t;
            add_clamped_line(piece_x0, piece_y0, piece_x1, piece_y1);
        }
        first_cut = false;
        from_t = to_t;
    }
}

void CoverageRaster::add_polygon(std::span<const Point> points) noexcept {
    if (points.size() < 3U) {
        return;
    }
    for (std::size_t index = 0U; index < points.size(); ++index) {
        const Point to = points[(index + 1U) % points.size()];
        add_line(points[index], to);
    }
}

void CoverageRaster::resolve(PolygonFillRule rule, CoverageSink& sink, PixelBox clip) noexcept {
    const std::size_t stride = static_cast<std::size_t>(width_) + 2U;
    // The row buffer is borrowed once: a float stored into it could alias
    // the vector's storage pointer, which would be loaded again per column.
    // Nothing below grows it.
    const stxlib::MutableView<float> folded = coverage_.mutable_view();
    for (std::int32_t row = 0; row < rows_; ++row) {
        const std::size_t at = static_cast<std::size_t>(row);
        const std::int32_t first = first_touched_[at];
        const std::int32_t last = last_touched_[at];
        if (last < first) {
            continue;
        }
        // index: at < rows_, the loop's test; cells_ holds rows_ * stride.
        float* const cells = cells_.begin() + at * stride;
        // Past the last touched cell the sum stays constant; a closed outline
        // brings it back to zero there, an outline running off the band's
        // right edge does too, as its cells lie past the width.
        const std::int32_t end = std::min(width_, last + 1);
        float sum = 0.0F;
        std::int32_t written = 0;
        for (std::int32_t column = first; column < end; ++column) {
            sum += cells[column];
            float covered = std::fabs(sum);
            if (rule == PolygonFillRule::even_odd) {
                covered = std::fmod(covered, 2.0F);
                covered = covered > 1.0F ? 2.0F - covered : covered;
            }
            folded[static_cast<std::size_t>(written)] = std::min(covered, 1.0F);
            ++written;
        }
        for (std::int32_t column = first; column <= std::min(last, width_ + 1); ++column) {
            cells[column] = 0.0F;
        }
        const std::int32_t begin_x = box_.left + first;
        const std::int32_t left = std::max(begin_x, clip.left);
        const std::int32_t right = std::min(begin_x + written, clip.right);
        if (right > left) {
            // index: begin_x <= left < right <= begin_x + written, inside the written values.
            const std::span<const float> coverage(folded.data() + (left - begin_x),
                                                  static_cast<std::size_t>(right - left));
            sink.row(box_.top + row, left, coverage);
        }
    }
}

} // namespace gui_forms::graphics::detail
