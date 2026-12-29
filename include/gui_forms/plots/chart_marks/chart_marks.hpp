#pragma once

// GUI.Forms plots: the geometry of the candlestick, radar and Sankey marks,
// computed once and drawn by both consumers: PlotView's custom series
// (plot_series_chart_marks.hpp, through the Painter's batched calls) and
// the graphics engine's scenes (graphics_scene.hpp, the Gallery's chart
// exhibit). Pure functions over std types; nothing allocates or throws.
//
// | Mark        | Like                                  | Geometry                      |
// |-------------|---------------------------------------|-------------------------------|
// | candlestick | matplotlib mplfinance, Excel's stock  | body and wick rectangles      |
// | radar       | Excel's radar, Chart.js radar         | polygon on equal-angle spokes |
// | Sankey      | Power BI's Sankey, d3-sankey          | node boxes, cubic flow bands  |

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/plots/plot_transform/plot_transform.hpp"
#include "gui_forms/types/geometry/geometry.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace gui_forms::plots {

// -- candlestick ---------------------------------------------------------------

// One period: open, high, low and close at `x` (data units).
struct GUI_FORMS_API Candle final {
    double x{};
    double open{};
    double high{};
    double low{};
    double close{};
};

// Finite, with low <= open, close <= high.
[[nodiscard]] GUI_FORMS_API bool valid_candle(const Candle& candle) noexcept;

// One candle in device pixels: the body between open and close,
// `body_width` data units wide (at least one device pixel tall, so a doji
// shows), and the wick from low to high, `wick_width` device pixels wide,
// centred on x. `rising` when close >= open. Not drawn for an invalid candle
// or one the transform cannot place.
struct GUI_FORMS_API CandleMarks final {
    Rect body{};
    Rect wick{};
    bool rising{};
    bool drawn{};
};

[[nodiscard]] GUI_FORMS_API CandleMarks candle_marks(const Candle& candle, double body_width, double wick_width,
                                                     const PlotTransform& transform) noexcept;

// -- radar -----------------------------------------------------------------------

// `axes` spokes (3 or more) of equal angle, the first straight up, the rest
// clockwise; a value maps linearly from [minimum, maximum] to the radius
// [0, 1] about the origin (clamped).
struct GUI_FORMS_API RadarFrame final {
    std::size_t axes{};
    double minimum{};
    double maximum{1.0};
};

[[nodiscard]] GUI_FORMS_API bool valid_radar_frame(const RadarFrame& frame) noexcept;

// Axis `axis` at `value`, in data units (y up). A non-finite value lies at
// the centre.
[[nodiscard]] GUI_FORMS_API Point radar_point(const RadarFrame& frame, std::size_t axis, double value) noexcept;

// The polygon of `values` (one per axis): writes frame.axes points to
// `points` and returns how many; 0 for an invalid frame, a value count other
// than frame.axes or too little room.
[[nodiscard]] GUI_FORMS_API std::size_t radar_polygon(const RadarFrame& frame, std::span<const double> values,
                                                      std::span<Point> points) noexcept;

// -- Sankey ------------------------------------------------------------------------

// A flow of `value` (positive) from node `source` to node `target`, whose
// column must lie right of the source's.
struct GUI_FORMS_API SankeyLink final {
    std::size_t source{};
    std::size_t target{};
    double value{};
};

// The layout area in data units ([x, x + width] by [y, y + height], nodes
// stacked from the top, y + height), node width and the gap between nodes
// of a column in the same units.
struct GUI_FORMS_API SankeyLayoutOptions final {
    Rect area{0.0, 0.0, 1.0, 1.0};
    double node_width{0.04};
    double node_gap{0.04};
};

// One link's band: it leaves its source node's right edge at source_x
// between source_low and source_high, and reaches its target's left edge at
// target_x between target_low and target_high. The two heights are equal:
// a band's thickness is its value at the layout's one scale.
struct GUI_FORMS_API SankeyBand final {
    std::size_t link{};
    double source_x{};
    double source_low{};
    double source_high{};
    double target_x{};
    double target_low{};
    double target_high{};
};

enum class SankeyCheck : std::uint8_t {
    ok,
    invalid_argument, // a node or link out of range, a link not running right, a value not positive and finite
    too_small,        // `nodes`, `bands` or `order` shorter than sankey_layout asks
};

// The entries sankey_layout's `order` needs: the larger of the node and
// link counts.
[[nodiscard]] constexpr std::size_t sankey_order_size(std::span<const std::size_t> columns,
                                                      std::span<const SankeyLink> links) noexcept {
    return columns.size() > links.size() ? columns.size() : links.size();
}

// Lays out nodes (node i in column columns[i]) and links: a node is as tall
// as the larger of its inflow and outflow at one scale for the whole chart
// (the tallest column filling the area less its gaps), columns spread
// evenly across, each centred vertically; bands stack on their nodes in link
// order. Writes columns.size() node boxes (data units) and links.size()
// bands. `order` is the caller's scratch, sankey_order_size entries (its
// contents on return are unspecified): the nodes and links are grouped
// through it by sorting, so the cost is n log n in the nodes and links,
// whatever the column numbers. A column number of SIZE_MAX is refused.
[[nodiscard]] GUI_FORMS_API SankeyCheck sankey_layout(std::span<const std::size_t> columns,
                                                      std::span<const SankeyLink> links,
                                                      const SankeyLayoutOptions& options, std::span<Rect> nodes,
                                                      std::span<SankeyBand> bands,
                                                      std::span<std::size_t> order) noexcept;

// Points of a band's outline in data units: its top edge as a cubic from
// source to target (horizontal at both ends), then its bottom edge back,
// each in `steps` chords. Writes 2 * (steps + 1) points; returns how many (0
// when `points` is too short or steps is 0).
[[nodiscard]] GUI_FORMS_API std::size_t sankey_band_outline(const SankeyBand& band, std::size_t steps,
                                                            std::span<Point> points) noexcept;

} // namespace gui_forms::plots
