#pragma once

// PlotView's candlestick, radar and Sankey series: custom series
// (PlotCustomSeries) drawing the chart marks' geometry (chart_marks.hpp)
// inside the plot's frame, so they get its axes, pan, zoom, fit, legend and
// theme like the built-in kinds. Install one with PlotSeriesItem::set_custom.
//
// The setters copy their data and throw std::invalid_argument, changing
// nothing, for data the geometry refuses, as PlotHeatmapSeries' do. Paint
// writes into storage sized by the setters, so painting does not allocate.

#include "gui_forms/controls/plot_series_item_custom.hpp"
#include "gui_forms/plots/chart_marks/chart_marks.hpp"

#include <cstddef>
#include <span>
#include <vector>

namespace gui_forms {

// Candles over a time or index x axis; rising candles in the rising colour
// (by default the series colour), falling ones in the falling colour.
class GUI_FORMS_API PlotCandlestickSeries final : public PlotCustomSeries {
public:
    // Copies `candles` (each valid_candle). `body_width` is in x units.
    void set_candles(std::span<const plots::Candle> candles, double body_width);
    void set_colors(Color rising, Color falling) noexcept;
    [[nodiscard]] std::span<const plots::Candle> candles() const& noexcept { return candles_; }
    std::span<const plots::Candle> candles() const&& = delete;

    [[nodiscard]] PlotCustomExtent extent() const override;
    plots::MarkStatistics paint(Painter& painter, const plots::PlotTransform& transform,
                                plots::SeriesMarkPainter& marks, Color color) override;
    // The candle whose wick or body holds the pointer's x (element its
    // index, y its close).
    [[nodiscard]] plots::PickResult pick(Point device, const plots::PlotTransform& transform) const override;

private:
    std::vector<plots::Candle> candles_{};
    double body_width_{0.6};
    std::vector<Rect> rects_{};
    std::vector<Color> colors_{};
    Color rising_{38U, 166U, 91U, 255U};
    Color falling_{214U, 69U, 65U, 255U};
};

// Radar (spider) polygons over shared spokes, drawn in data units about the
// origin ([-1, 1] both ways), so the plot's fit keeps them round when its
// aspect is locked. Each polygon fills with its colour at `fill_alpha` and
// is outlined in it.
class GUI_FORMS_API PlotRadarSeries final : public PlotCustomSeries {
public:
    // `values` row-major: one row of frame.axes values per polygon.
    void set_polygons(const plots::RadarFrame& frame, std::span<const double> values);
    void set_style(std::uint8_t fill_alpha, double outline_width) noexcept;

    [[nodiscard]] PlotCustomExtent extent() const override;
    plots::MarkStatistics paint(Painter& painter, const plots::PlotTransform& transform,
                                plots::SeriesMarkPainter& marks, Color color) override;

private:
    plots::RadarFrame frame_{};
    std::vector<double> values_{};
    std::vector<Point> points_{};
    std::vector<PaintSegment> spokes_{};
    std::uint8_t fill_alpha_{64U};
    double outline_width_{1.5};
};

// A Sankey diagram laid out in the unit square of data space: nodes as
// boxes in the series colour, bands in their source node's colour (the
// colours given, cycled, or the series colour) at `band_alpha`.
class GUI_FORMS_API PlotSankeySeries final : public PlotCustomSeries {
public:
    void set_flows(std::span<const std::size_t> columns, std::span<const plots::SankeyLink> links,
                   const plots::SankeyLayoutOptions& options);
    void set_colors(std::span<const Color> node_colors, std::uint8_t band_alpha);
    [[nodiscard]] std::span<const Rect> nodes() const& noexcept { return nodes_; }
    std::span<const Rect> nodes() const&& = delete;
    [[nodiscard]] std::span<const plots::SankeyBand> bands() const& noexcept { return bands_; }
    std::span<const plots::SankeyBand> bands() const&& = delete;

    [[nodiscard]] PlotCustomExtent extent() const override;
    plots::MarkStatistics paint(Painter& painter, const plots::PlotTransform& transform,
                                plots::SeriesMarkPainter& marks, Color color) override;

    // Chords per band edge.
    static constexpr std::size_t band_steps = 32U;

private:
    std::vector<plots::SankeyLink> links_{};
    plots::SankeyLayoutOptions options_{};
    std::vector<Rect> nodes_{};
    std::vector<plots::SankeyBand> bands_{};
    std::vector<Color> node_colors_{};
    std::uint8_t band_alpha_{110U};
    std::vector<Point> outline_{};
    std::vector<Rect> rects_{};
    std::vector<Color> colors_{};
};

} // namespace gui_forms
