#pragma once

// The graphics engine's coverage rasterizer: exact area coverage of filled
// outlines by signed-area accumulation (the method of libart, FreeType's
// gray rasterizer and font-rs). Each line adds, to the cells of the rows it
// crosses, the change it makes to the area covered right of it; a running
// sum along a row is then each pixel's winding-weighted coverage, folded by
// the fill rule. No samples, so no sample-pattern error: single boundaries integrate to float
// precision. Several crossings in a cell can have different winding.
//
// One band of rows at a time (the caller splits tall boxes), so the cells
// stay in cache and storage stays bounded. Private to the engine.

#include "gui_forms/types/geometry/geometry.hpp"
#include "gui_forms/types/paint_marks/paint_marks.hpp"

#include <stxlib/vector.hpp>

#include <cstddef>
#include <cstdint>
#include <span>

namespace gui_forms::graphics::detail {

// Whole device pixels [left, right) x [top, bottom).
struct PixelBox final {
    std::int32_t left{};
    std::int32_t top{};
    std::int32_t right{};
    std::int32_t bottom{};
    [[nodiscard]] constexpr bool empty() const noexcept { return right <= left || bottom <= top; }
};

[[nodiscard]] PixelBox intersect_boxes(PixelBox first, PixelBox second) noexcept;
// The whole pixels `rect` touches, clamped to +-2^30.
[[nodiscard]] PixelBox box_around(Rect rect) noexcept;
[[nodiscard]] Rect rect_of(PixelBox box) noexcept;

// Receives a band's coverage row by row: pixels x .. x + coverage.size() - 1
// of row y, each covered 0 to 1.
class CoverageSink {
public:
    virtual void row(std::int32_t y, std::int32_t x, std::span<const float> coverage) noexcept = 0;

protected:
    CoverageSink() = default;
    ~CoverageSink() = default;
    CoverageSink(const CoverageSink&) = default;
    CoverageSink& operator=(const CoverageSink&) = default;
    CoverageSink(CoverageSink&&) = default;
    CoverageSink& operator=(CoverageSink&&) = default;
};

class CoverageRaster final {
public:
    // The most rows one band holds.
    static constexpr std::int32_t band_rows = 64;

    // Starts a band over `box` (at most band_rows tall). False when the
    // cells cannot grow; nothing is drawn then.
    [[nodiscard]] bool begin(PixelBox box) noexcept;
    // Adds the line from `from` to `to` (device pixels). The part outside
    // the band's rows adds nothing; left of it the line counts as running
    // down the band's left edge, right of it it adds nothing visible.
    void add_line(Point from, Point to) noexcept;
    // Adds a closed polygon: `points` in order, the last joined to the first.
    void add_polygon(std::span<const Point> points) noexcept;
    // Folds the band's sums by `rule` and hands each touched row to `sink`;
    // the cells are left cleared for the next band.
    void resolve(PolygonFillRule rule, CoverageSink& sink, PixelBox clip) noexcept;

private:
    void add_row_piece(std::int32_t row, double x_top, double x_bottom, double height) noexcept;
    void add_clamped_line(double x0, double y0, double x1, double y1) noexcept;

    PixelBox box_{};
    std::int32_t width_{};
    std::int32_t rows_{};
    // (width + 2) cells per row; a row's first and last touched cell.
    stxlib::Vector<float> cells_{};
    stxlib::Vector<std::int32_t> first_touched_{};
    stxlib::Vector<std::int32_t> last_touched_{};
    stxlib::Vector<float> coverage_{};
};

} // namespace gui_forms::graphics::detail
