// PlotView's candlestick, radar and Sankey series (plot_series_chart_marks.hpp).

#include "gui_forms/controls/plot_series_chart_marks.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <utility>

namespace gui_forms {
namespace {

[[nodiscard]] Color with_alpha(Color color, std::uint8_t alpha) noexcept {
    const Color made{color.red, color.green, color.blue, alpha};
    return made;
}

// Device points of data points, in place.
void to_device(std::span<Point> points, const plots::PlotTransform& transform) noexcept {
    for (Point& point : points) {
        point = transform.to_device(point.x, point.y);
    }
}

} // namespace

// -- candlestick -------------------------------------------------------------------------

void PlotCandlestickSeries::set_candles(std::span<const plots::Candle> candles, double body_width) {
    if (!std::isfinite(body_width) || !(body_width > 0.0)) {
        throw std::invalid_argument("a candlestick body width must be positive");
    }
    for (const plots::Candle& candle : candles) {
        if (!plots::valid_candle(candle)) {
            throw std::invalid_argument("a candle must be finite with low <= open, close <= high");
        }
    }
    std::vector<plots::Candle> copy(candles.begin(), candles.end());
    std::vector<Rect> rects(candles.size() * 2U);
    std::vector<Color> colors(candles.size() * 2U);
    candles_ = std::move(copy);
    rects_ = std::move(rects);
    colors_ = std::move(colors);
    body_width_ = body_width;
}

void PlotCandlestickSeries::set_colors(Color rising, Color falling) noexcept {
    rising_ = rising;
    falling_ = falling;
}

PlotCustomExtent PlotCandlestickSeries::extent() const {
    PlotCustomExtent result{};
    if (candles_.empty()) {
        return result;
    }
    double left = candles_[0].x;
    double right = candles_[0].x;
    double low = candles_[0].low;
    double high = candles_[0].high;
    for (const plots::Candle& candle : candles_) {
        left = std::min(left, candle.x);
        right = std::max(right, candle.x);
        low = std::min(low, candle.low);
        high = std::max(high, candle.high);
    }
    const double half = body_width_ * 0.5;
    result.x = plots::PlotRange{left - half, right + half};
    result.y = high > low ? plots::PlotRange{low, high} : plots::PlotRange{low - 0.5, high + 0.5};
    return result;
}

plots::MarkStatistics PlotCandlestickSeries::paint(Painter& painter, const plots::PlotTransform& transform,
                                                   plots::SeriesMarkPainter&, Color) {
    plots::MarkStatistics statistics{};
    statistics.points_in = candles_.size();
    // Wicks first, then bodies over them: two rectangles per candle in one
    // batch, wicks in the first half.
    const std::size_t count = candles_.size();
    // The members and the transform are read once: a colour's bytes stored
    // into colors_ could alias any of them, so read in the loops they would
    // be loaded again per candle.
    const std::span<const plots::Candle> listed(candles_);
    const std::span<Rect> rects(rects_);
    const std::span<Color> colors(colors_);
    const double body_width = body_width_;
    const Color rising = rising_;
    const Color falling = falling_;
    const plots::PlotTransform mapping = transform;
    std::size_t wicks = 0U;
    for (std::size_t index = 0U; index < count; ++index) {
        const plots::CandleMarks marks = plots::candle_marks(listed[index], body_width, 1.0, mapping);
        if (!marks.drawn) {
            continue;
        }
        const Color color = marks.rising ? rising : falling;
        rects[wicks] = marks.wick;
        colors[wicks] = color;
        // index: rects_ and colors_ hold 2 * count (set_candles); wicks <= index < count.
        rects[count + wicks] = marks.body;
        // index: as the line above.
        colors[count + wicks] = color;
        ++wicks;
    }
    statistics.points_drawn = wicks;
    if (wicks == 0U) {
        return statistics;
    }
    // Close the gap so wicks and bodies sit in one contiguous run.
    for (std::size_t index = 0U; index < wicks; ++index) {
        // index: index < wicks <= count, within the 2 * count rects_ and colors_.
        rects[wicks + index] = rects[count + index];
        // index: as the line above.
        colors[wicks + index] = colors[count + index];
    }
    painter.fill_rects_each(std::span<const Rect>(rects.data(), wicks * 2U),
                            std::span<const Color>(colors.data(), wicks * 2U));
    return statistics;
}

plots::PickResult PlotCandlestickSeries::pick(Point device, const plots::PlotTransform& transform) const {
    plots::PickResult result{};
    for (std::size_t index = 0U; index < candles_.size(); ++index) {
        const plots::CandleMarks marks = plots::candle_marks(candles_[index], body_width_, 1.0, transform);
        if (!marks.drawn || device.x < marks.body.x || device.x > marks.body.x + marks.body.width) {
            continue;
        }
        const double centre = marks.body.x + marks.body.width * 0.5;
        const double distance = std::fabs(device.x - centre);
        if (distance < result.distance) {
            result.found = true;
            result.element = plots::ElementIndex{index};
            result.x = candles_[index].x;
            result.y = candles_[index].close;
            result.device = Point{centre, transform.to_device(candles_[index].x, candles_[index].close).y};
            result.distance = distance;
        }
    }
    return result;
}

// -- radar ---------------------------------------------------------------------------------

void PlotRadarSeries::set_polygons(const plots::RadarFrame& frame, std::span<const double> values) {
    if (!plots::valid_radar_frame(frame) || values.size() % frame.axes != 0U) {
        throw std::invalid_argument("radar values come in rows of frame.axes, three or more axes");
    }
    std::vector<double> copy(values.begin(), values.end());
    std::vector<Point> points(frame.axes + 1U);
    std::vector<PaintSegment> spokes(frame.axes * 5U);
    values_ = std::move(copy);
    points_ = std::move(points);
    spokes_ = std::move(spokes);
    frame_ = frame;
}

void PlotRadarSeries::set_style(std::uint8_t fill_alpha, double outline_width) noexcept {
    fill_alpha_ = fill_alpha;
    outline_width_ = std::isfinite(outline_width) && outline_width > 0.0 ? outline_width : 1.0;
}

PlotCustomExtent PlotRadarSeries::extent() const {
    PlotCustomExtent result{};
    if (values_.empty()) {
        return result;
    }
    result.x = plots::PlotRange{-1.05, 1.05};
    result.y = plots::PlotRange{-1.05, 1.05};
    return result;
}

plots::MarkStatistics PlotRadarSeries::paint(Painter& painter, const plots::PlotTransform& transform,
                                             plots::SeriesMarkPainter&, Color color) {
    plots::MarkStatistics statistics{};
    if (values_.empty()) {
        return statistics;
    }
    const std::size_t axes = frame_.axes;
    // A frame of no axes draws nothing (and divides nothing below).
    if (axes == 0U) {
        return statistics;
    }
    // The web: spokes and four rings, in the colour faintly.
    std::size_t written = 0U;
    for (std::size_t axis = 0U; axis < axes; ++axis) {
        const Point tip = plots::radar_point(frame_, axis, frame_.maximum);
        spokes_[written] = PaintSegment{transform.to_device(0.0, 0.0), transform.to_device(tip.x, tip.y)};
        ++written;
        for (std::size_t ring = 1U; ring <= 4U; ++ring) {
            const double level = frame_.minimum + (frame_.maximum - frame_.minimum) * static_cast<double>(ring) / 4.0;
            const Point from = plots::radar_point(frame_, axis, level);
            const Point to = plots::radar_point(frame_, axis + 1U, level);
            spokes_[written] = PaintSegment{transform.to_device(from.x, from.y), transform.to_device(to.x, to.y)};
            ++written;
        }
    }
    StrokeStyle web{};
    web.color = with_alpha(color, 70U);
    web.width = 1.0;
    painter.stroke_segments(std::span<const PaintSegment>(spokes_.data(), written), web);
    StrokeStyle outline{};
    outline.color = color;
    outline.width = outline_width_;
    outline.join = StrokeJoin::round;
    const std::size_t polygons = values_.size() / axes;
    statistics.points_in = values_.size();
    for (std::size_t polygon = 0U; polygon < polygons; ++polygon) {
        // index: polygon < values_.size() / axes, so the row's axes values lie inside values_.
        const std::span<const double> row(values_.data() + polygon * axes, axes);
        const std::size_t count = plots::radar_polygon(frame_, row, std::span<Point>(points_.data(), axes));
        if (count == 0U) {
            continue;
        }
        to_device(std::span<Point>(points_.data(), count), transform);
        points_[count] = points_[0];
        painter.fill_polygon(std::span<const Point>(points_.data(), count), with_alpha(color, fill_alpha_),
                             PolygonFillRule::nonzero);
        painter.stroke_polyline(std::span<const Point>(points_.data(), count + 1U), outline);
        statistics.points_drawn = statistics.points_drawn + count;
    }
    return statistics;
}

// -- Sankey --------------------------------------------------------------------------------

void PlotSankeySeries::set_flows(std::span<const std::size_t> columns, std::span<const plots::SankeyLink> links,
                                 const plots::SankeyLayoutOptions& options) {
    std::vector<Rect> nodes(columns.size());
    std::vector<plots::SankeyBand> bands(links.size());
    std::vector<std::size_t> order(plots::sankey_order_size(columns, links));
    const plots::SankeyCheck laid = plots::sankey_layout(columns, links, options, nodes, bands, order);
    if (laid != plots::SankeyCheck::ok) {
        throw std::invalid_argument("Sankey links must join nodes in increasing columns with positive values");
    }
    std::vector<plots::SankeyLink> copy(links.begin(), links.end());
    std::vector<Point> outline(2U * (band_steps + 1U));
    std::vector<Rect> rects(columns.size());
    std::vector<Color> colors(columns.size());
    links_ = std::move(copy);
    options_ = options;
    nodes_ = std::move(nodes);
    bands_ = std::move(bands);
    outline_ = std::move(outline);
    rects_ = std::move(rects);
    colors_ = std::move(colors);
}

void PlotSankeySeries::set_colors(std::span<const Color> node_colors, std::uint8_t band_alpha) {
    std::vector<Color> copy(node_colors.begin(), node_colors.end());
    node_colors_ = std::move(copy);
    band_alpha_ = band_alpha;
}

PlotCustomExtent PlotSankeySeries::extent() const {
    PlotCustomExtent result{};
    if (nodes_.empty()) {
        return result;
    }
    const Rect area = options_.area;
    result.x = plots::PlotRange{area.x, area.x + area.width};
    result.y = plots::PlotRange{area.y, area.y + area.height};
    return result;
}

plots::MarkStatistics PlotSankeySeries::paint(Painter& painter, const plots::PlotTransform& transform,
                                              plots::SeriesMarkPainter&, Color color) {
    plots::MarkStatistics statistics{};
    statistics.points_in = nodes_.size() + bands_.size();
    for (const plots::SankeyBand& band : bands_) {
        const std::size_t count = plots::sankey_band_outline(band, band_steps, outline_);
        if (count == 0U) {
            continue;
        }
        to_device(std::span<Point>(outline_.data(), count), transform);
        const std::size_t source = links_[band.link].source;
        const Color base = node_colors_.empty() ? color : node_colors_[source % node_colors_.size()];
        painter.fill_polygon(std::span<const Point>(outline_.data(), count), with_alpha(base, band_alpha_),
                             PolygonFillRule::nonzero);
        statistics.points_drawn = statistics.points_drawn + 1U;
    }
    for (std::size_t node = 0U; node < nodes_.size(); ++node) {
        const Rect box = nodes_[node];
        const Point first = transform.to_device(box.x, box.y);
        const Point second = transform.to_device(box.x + box.width, box.y + box.height);
        rects_[node] = Rect{std::min(first.x, second.x), std::min(first.y, second.y), std::fabs(second.x - first.x),
                            std::fabs(second.y - first.y)};
        colors_[node] = node_colors_.empty() ? color : node_colors_[node % node_colors_.size()];
    }
    painter.fill_rects_each(std::span<const Rect>(rects_.data(), nodes_.size()),
                            std::span<const Color>(colors_.data(), nodes_.size()));
    statistics.points_drawn = statistics.points_drawn + nodes_.size();
    return statistics;
}

} // namespace gui_forms
