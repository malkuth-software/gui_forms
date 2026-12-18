// The chart-marks page: the candlestick, radar and Sankey marks as PlotView
// series (plot_series_chart_marks.hpp), each in a plot of its own, with
// the plot's pan, zoom and fit. The same geometry draws through the graphics
// engine (chart_marks.hpp).

#include "demo_parts.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/controls/plot_series_chart_marks.hpp"
#include "gui_forms/controls/plot_series_item.hpp"
#include "gui_forms/controls/plot_view.hpp"
#include "gui_forms/controls/plot_axis_item.hpp"

#include "stxlib/math.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::gallery::pages {
namespace {

// Keep the authored extent on the axis itself. Layout takes the axes
// after construction, and Reset can always return to the same view.
void add_axis(PlotView& plot, PlotAxisDirection direction, plots::PlotRange range) {
    std::string id(plot.stable_id().value());
    id += direction == PlotAxisDirection::horizontal ? ".x" : ".y";
    const std::shared_ptr<PlotAxisItem> axis = make_control<PlotAxisItem>(StableId(std::move(id)));
    (*axis).direction = direction;
    (*axis).auto_fit = false;
    (*axis).minimum = range.minimum;
    (*axis).maximum = range.maximum;
    plot.add_child(axis);
}

[[nodiscard]] std::shared_ptr<PlotView> plot_of(const std::string_view stem, const std::string_view name,
                                                std::shared_ptr<PlotCustomSeries> series) {
    const std::shared_ptr<PlotView> plot =
        make_control<PlotView>(StableId(std::string("gallery.chart-marks.").append(stem)));
    (*plot).accessible_name = std::string(name);
    const std::shared_ptr<PlotSeriesItem> item =
        make_control<PlotSeriesItem>(StableId(std::string("gallery.chart-marks.").append(stem).append(".series")));
    const PlotCustomExtent limits = (*series).extent();
    (*item).set_custom(std::move(series));
    (*plot).add_child(item);
    // Establish the initial ranges once. Later user pan and zoom own them.
    if (stem == "radar") {
        // Square data units inside the axes of the 436 by 258 specimen.
        add_axis(*plot, PlotAxisDirection::horizontal, {-1.93, 1.93});
        add_axis(*plot, PlotAxisDirection::vertical, {-1.10, 1.10});
    } else if (stem == "candles") {
        const double padding = limits.y.extent() * 0.06;
        add_axis(*plot, PlotAxisDirection::horizontal, {limits.x.minimum - 0.5, limits.x.maximum + 0.5});
        add_axis(*plot, PlotAxisDirection::vertical, {limits.y.minimum - padding, limits.y.maximum + padding});
    }
    return plot;
}

[[nodiscard]] std::shared_ptr<PlotCandlestickSeries> candles() {
    std::vector<plots::Candle> rows;
    double close = 100.0;
    for (std::size_t day = 0U; day < 40U; ++day) {
        const double t = static_cast<double>(day);
        const double open = close;
        close = open + 3.0 * stxlib::math::sin(t * 0.7) + 1.5 * stxlib::math::cos(t * 1.9);
        const double high = std::max(open, close) + 1.0 + 0.8 * stxlib::math::sin(t * 2.3) * stxlib::math::sin(t * 2.3);
        const double low = std::min(open, close) - 1.0 - 0.6 * stxlib::math::cos(t * 1.1) * stxlib::math::cos(t * 1.1);
        rows.push_back(plots::Candle{t, open, high, low, close});
    }
    const std::shared_ptr<PlotCandlestickSeries> series =
        gui_forms::detail::make_library_shared<PlotCandlestickSeries>();
    (*series).set_candles(rows, 0.7);
    return series;
}

[[nodiscard]] std::shared_ptr<PlotRadarSeries> radar() {
    const plots::RadarFrame frame{6U, 0.0, 10.0};
    constexpr std::array<double, 12> values{8.0, 6.5, 7.0, 4.0, 9.0, 5.5, 5.0, 8.5, 3.5, 7.5, 6.0, 9.0};
    const std::shared_ptr<PlotRadarSeries> series = gui_forms::detail::make_library_shared<PlotRadarSeries>();
    (*series).set_polygons(frame, values);
    return series;
}

[[nodiscard]] std::shared_ptr<PlotSankeySeries> sankey() {
    constexpr std::array<std::size_t, 7> columns{0U, 0U, 1U, 1U, 1U, 2U, 2U};
    constexpr std::array<plots::SankeyLink, 8> links{
        plots::SankeyLink{0U, 2U, 30.0}, plots::SankeyLink{0U, 3U, 20.0}, plots::SankeyLink{1U, 3U, 15.0},
        plots::SankeyLink{1U, 4U, 25.0}, plots::SankeyLink{2U, 5U, 30.0}, plots::SankeyLink{3U, 5U, 10.0},
        plots::SankeyLink{3U, 6U, 25.0}, plots::SankeyLink{4U, 6U, 25.0}};
    const std::shared_ptr<PlotSankeySeries> series = gui_forms::detail::make_library_shared<PlotSankeySeries>();
    (*series).set_flows(columns, links, plots::SankeyLayoutOptions{});
    const std::array<Color, 4> colors{accent, green, orange, violet};
    (*series).set_colors(colors, 110U);
    return series;
}

} // namespace

void add_chart_marks(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>&) {
    Surface& body = *page;
    add_page_heading(body, "chart-marks", "CANDLESTICK, RADAR, SANKEY",
                     "Three marks as PlotView series: they take the plot's axes, pan, zoom, fit and theme like "
                     "the built-in kinds.");
    const std::shared_ptr<LayoutGroup> stock = group("gallery.chart-marks.stock-group", "Candlestick", {460.0, 300.0});
    body.add_at(stock, {24.0, 92.0, 460.0, 300.0});
    (*stock).add_at(plot_of("candles", "Candlestick chart", candles()), {12.0, 30.0, 436.0, 258.0});
    const std::shared_ptr<LayoutGroup> spider = group("gallery.chart-marks.radar-group", "Radar", {460.0, 300.0});
    body.add_at(spider, {504.0, 92.0, 460.0, 300.0});
    (*spider).add_at(plot_of("radar", "Radar chart", radar()), {12.0, 30.0, 436.0, 258.0});
    const std::shared_ptr<LayoutGroup> flows = group("gallery.chart-marks.sankey-group", "Sankey", {940.0, 220.0});
    body.add_at(flows, {24.0, 404.0, 940.0, 220.0});
    (*flows).add_at(plot_of("sankey", "Sankey diagram", sankey()), {12.0, 30.0, 916.0, 178.0});
}

} // namespace gui_forms::gallery::pages
