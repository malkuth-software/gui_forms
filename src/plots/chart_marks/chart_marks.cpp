// Candlestick, radar and Sankey geometry (chart_marks.hpp).

#include "gui_forms/plots/chart_marks/chart_marks.hpp"

#include <stxlib/math.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>
#include <cstddef>

namespace gui_forms::plots {
namespace {

constexpr double pi = 3.14159265358979323846;

[[nodiscard]] bool finite_point(Point point) noexcept { return std::isfinite(point.x) && std::isfinite(point.y); }

[[nodiscard]] Rect rect_between(Point first, Point second) noexcept {
    const double left = std::min(first.x, second.x);
    const double top = std::min(first.y, second.y);
    const Rect rect{left, top, std::fabs(second.x - first.x), std::fabs(second.y - first.y)};
    return rect;
}

// A cubic's point at t from `from` to `to` leaving and arriving horizontally,
// its control points at the middle x.
[[nodiscard]] Point flow_point(double from_x, double from_y, double to_x, double to_y, double t) noexcept {
    const double middle = 0.5 * (from_x + to_x);
    const double u = 1.0 - t;
    const double b0 = u * u * u;
    const double b1 = 3.0 * u * u * t;
    const double b2 = 3.0 * u * t * t;
    const double b3 = t * t * t;
    const Point point{b0 * from_x + (b1 + b2) * middle + b3 * to_x, (b0 + b1) * from_y + (b2 + b3) * to_y};
    return point;
}

} // namespace

bool valid_candle(const Candle& candle) noexcept {
    const bool finite = std::isfinite(candle.x) && std::isfinite(candle.open) && std::isfinite(candle.high) &&
                        std::isfinite(candle.low) && std::isfinite(candle.close);
    if (!finite) {
        return false;
    }
    const bool ordered = candle.low <= std::min(candle.open, candle.close) &&
                         candle.high >= std::max(candle.open, candle.close);
    return ordered;
}

CandleMarks candle_marks(const Candle& candle, double body_width, double wick_width,
                         const PlotTransform& transform) noexcept {
    CandleMarks marks{};
    if (!valid_candle(candle) || !std::isfinite(body_width) || !(body_width > 0.0) || !std::isfinite(wick_width) ||
        !(wick_width > 0.0)) {
        return marks;
    }
    const double half = body_width * 0.5;
    const Point body_first = transform.to_device(candle.x - half, candle.open);
    const Point body_second = transform.to_device(candle.x + half, candle.close);
    const Point wick_top = transform.to_device(candle.x, candle.high);
    const Point wick_bottom = transform.to_device(candle.x, candle.low);
    if (!finite_point(body_first) || !finite_point(body_second) || !finite_point(wick_top) ||
        !finite_point(wick_bottom)) {
        return marks;
    }
    Rect body = rect_between(body_first, body_second);
    if (body.height < 1.0) {
        const double centre = body.y + body.height * 0.5;
        body.y = centre - 0.5;
        body.height = 1.0;
    }
    const Rect wick_span = rect_between(wick_top, wick_bottom);
    const double centre_x = wick_top.x;
    marks.body = body;
    marks.wick = Rect{centre_x - wick_width * 0.5, wick_span.y, wick_width, wick_span.height};
    marks.rising = candle.close >= candle.open;
    marks.drawn = true;
    return marks;
}

bool valid_radar_frame(const RadarFrame& frame) noexcept {
    const bool valid = frame.axes >= 3U && std::isfinite(frame.minimum) && std::isfinite(frame.maximum) &&
                       frame.maximum > frame.minimum;
    return valid;
}

Point radar_point(const RadarFrame& frame, std::size_t axis, double value) noexcept {
    if (!valid_radar_frame(frame) || !std::isfinite(value)) {
        return Point{};
    }
    const double share = std::clamp((value - frame.minimum) / (frame.maximum - frame.minimum), 0.0, 1.0);
    // Up first, then clockwise as seen with y up.
    const double angle = 0.5 * pi - 2.0 * pi * static_cast<double>(axis % frame.axes) / static_cast<double>(frame.axes);
    const Point point{share * stxlib::math::cos(angle), share * stxlib::math::sin(angle)};
    return point;
}

std::size_t radar_polygon(const RadarFrame& frame, std::span<const double> values, std::span<Point> points) noexcept {
    if (!valid_radar_frame(frame) || values.size() != frame.axes || points.size() < frame.axes) {
        return 0U;
    }
    for (std::size_t axis = 0U; axis < frame.axes; ++axis) {
        points[axis] = radar_point(frame, axis, values[axis]);
    }
    return frame.axes;
}

namespace {

// Node slots by column, then node number: each column's nodes in node order.
struct NodesByColumn final {
    std::span<const std::size_t> columns{};
    bool operator()(const std::size_t first, const std::size_t second) const noexcept {
        if (columns[first] != columns[second]) {
            return columns[first] < columns[second];
        }
        return first < second;
    }
};

// Link slots by source (or target) node, then link number: each node's
// links in link order.
struct LinksByEnd final {
    std::span<const SankeyLink> links{};
    bool by_source{};
    bool operator()(const std::size_t first, const std::size_t second) const noexcept {
        const std::size_t first_end = by_source ? links[first].source : links[first].target;
        const std::size_t second_end = by_source ? links[second].source : links[second].target;
        if (first_end != second_end) {
            return first_end < second_end;
        }
        return first < second;
    }
};

} // namespace

SankeyCheck sankey_layout(std::span<const std::size_t> columns, std::span<const SankeyLink> links,
                          const SankeyLayoutOptions& options, std::span<Rect> nodes, std::span<SankeyBand> bands,
                          std::span<std::size_t> order) noexcept {
    const std::size_t node_count = columns.size();
    if (nodes.size() < node_count || bands.size() < links.size() || order.size() < sankey_order_size(columns, links)) {
        return SankeyCheck::too_small;
    }
    // The options are read once: the node and band stores below could alias
    // them, so a field read in a loop would be loaded again after each store.
    const Rect area = options.area;
    const double node_width = options.node_width;
    const double node_gap = options.node_gap;
    const bool area_valid = std::isfinite(area.x) && std::isfinite(area.y) && area.width > 0.0 && area.height > 0.0 &&
                            std::isfinite(area.width) && std::isfinite(area.height);
    if (!area_valid || !std::isfinite(node_width) || node_width < 0.0 || node_width > area.width ||
        !std::isfinite(node_gap) || node_gap < 0.0) {
        return SankeyCheck::invalid_argument;
    }
    std::size_t column_count = 0U;
    for (const std::size_t column : columns) {
        // The last column number has no column after it to count to.
        if (column == std::numeric_limits<std::size_t>::max()) {
            return SankeyCheck::invalid_argument;
        }
        column_count = std::max(column_count, column + 1U);
    }
    for (const SankeyLink& link : links) {
        const bool valid = link.source < node_count && link.target < node_count && std::isfinite(link.value) &&
                           link.value > 0.0 && columns[link.source] < columns[link.target];
        if (!valid) {
            return SankeyCheck::invalid_argument;
        }
    }
    if (node_count == 0U) {
        return SankeyCheck::ok;
    }
    // Node values: the larger of inflow and outflow. The node boxes hold
    // inflow in their heights' x field and outflow in y while summing.
    for (std::size_t node = 0U; node < node_count; ++node) {
        nodes[node] = Rect{};
    }
    for (const SankeyLink& link : links) {
        nodes[link.source].y += link.value;
        nodes[link.target].x += link.value;
    }
    // The nodes grouped by column, each column's in node order, so every
    // column below is one run of `order` and the work follows the nodes,
    // not the column numbers.
    for (std::size_t node = 0U; node < node_count; ++node) {
        order[node] = node;
    }
    const NodesByColumn by_column{columns};
    const std::span<std::size_t> node_order = std::span(order).first(node_count);
    std::sort(node_order.begin(), node_order.end(), by_column);
    // One scale for the chart: the column that needs the most room fills
    // the area's height less its gaps.
    double scale = 0.0;
    bool scaled = false;
    for (std::size_t first = 0U; first < node_count;) {
        const std::size_t column = columns[order[first]];
        double total = 0.0;
        std::size_t end = first;
        while (end < node_count && columns[order[end]] == column) {
            const std::size_t node = order[end];
            total += std::max(nodes[node].x, nodes[node].y);
            ++end;
        }
        const std::size_t members = end - first;
        first = end;
        if (!(total > 0.0)) {
            continue;
        }
        const double room = area.height - node_gap * static_cast<double>(members - 1U);
        if (!(room > 0.0)) {
            return SankeyCheck::invalid_argument;
        }
        const double column_scale = room / total;
        scale = scaled ? std::min(scale, column_scale) : column_scale;
        scaled = true;
    }
    const double spacing =
        column_count > 1U ? (area.width - node_width) / static_cast<double>(column_count - 1U) : 0.0;
    for (std::size_t first = 0U; first < node_count;) {
        const std::size_t column = columns[order[first]];
        double used = 0.0;
        std::size_t end = first;
        while (end < node_count && columns[order[end]] == column) {
            const std::size_t node = order[end];
            used += std::max(nodes[node].x, nodes[node].y) * scale;
            ++end;
        }
        const std::size_t members = end - first;
        used += node_gap * static_cast<double>(members - 1U);
        double top = area.y + area.height - 0.5 * (area.height - used);
        const double x = area.x + spacing * static_cast<double>(column);
        for (std::size_t at = first; at < end; ++at) {
            const std::size_t node = order[at];
            const double height = std::max(nodes[node].x, nodes[node].y) * scale;
            nodes[node] = Rect{x, top - height, node_width, height};
            top = top - height - node_gap;
        }
        first = end;
    }
    // Bands stack from each node's top in link order: the links grouped by
    // source node, each node's in link order, give the source edges as one
    // running top per node; then grouped by target, the target edges.
    for (std::size_t pass = 0U; pass < 2U; ++pass) {
        const bool by_source = pass == 0U;
        for (std::size_t index = 0U; index < links.size(); ++index) {
            order[index] = index;
        }
        const LinksByEnd by_end{links, by_source};
        const std::span<std::size_t> link_order = std::span(order).first(links.size());
        std::sort(link_order.begin(), link_order.end(), by_end);
        std::size_t current = std::numeric_limits<std::size_t>::max();
        double running_top = 0.0;
        for (std::size_t at = 0U; at < links.size(); ++at) {
            const std::size_t index = order[at];
            const SankeyLink& link = links[index];
            const std::size_t end_node = by_source ? link.source : link.target;
            if (end_node != current) {
                current = end_node;
                running_top = nodes[end_node].y + nodes[end_node].height;
            }
            const double thickness = link.value * scale;
            SankeyBand& band = bands[index];
            band.link = index;
            if (by_source) {
                band.source_x = nodes[link.source].x + nodes[link.source].width;
                band.source_low = running_top - thickness;
                band.source_high = running_top;
            } else {
                band.target_x = nodes[link.target].x;
                band.target_low = running_top - thickness;
                band.target_high = running_top;
            }
            running_top -= thickness;
        }
    }
    return SankeyCheck::ok;
}

std::size_t sankey_band_outline(const SankeyBand& band, std::size_t steps, std::span<Point> points) noexcept {
    const std::size_t count = 2U * (steps + 1U);
    if (steps == 0U || points.size() < count) {
        return 0U;
    }
    // A copy of the band: a store into `points` could alias it, so its fields
    // would be loaded again for every point.
    const SankeyBand edges = band;
    for (std::size_t step = 0U; step <= steps; ++step) {
        const double t = static_cast<double>(step) / static_cast<double>(steps);
        points[step] = flow_point(edges.source_x, edges.source_high, edges.target_x, edges.target_high, t);
        // index: step <= steps and points holds 2 * (steps + 1), checked above.
        points[steps + 1U + step] = flow_point(edges.target_x, edges.target_low, edges.source_x, edges.source_low, t);
    }
    return count;
}

} // namespace gui_forms::plots
