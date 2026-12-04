#include "paint_list.hpp"

#include <algorithm>
#include <array>
#include <cmath>

// A picture's list and the item's map (paint_list.hpp, paint_item.hpp).

namespace gui_forms::detail {

Rect PaintMap::bounds_of(const Rect rect) const noexcept {
    const std::array<Point, 4> corners{apply(Point{rect.x, rect.y}), apply(Point{rect.right(), rect.y}),
                              apply(Point{rect.x, rect.bottom()}), apply(Point{rect.right(), rect.bottom()})};
    double left = corners[0].x;
    double top = corners[0].y;
    double right = corners[0].x;
    double bottom = corners[0].y;
    for (const Point& corner : corners) {
        left = std::min(left, corner.x);
        top = std::min(top, corner.y);
        right = std::max(right, corner.x);
        bottom = std::max(bottom, corner.y);
    }
    const Rect mapped{left, top, right - left, bottom - top};
    return mapped;
}

void PaintList::clear() noexcept {
    items_.clear();
    sources_.clear();
    source_calls_.clear();
    splices_.clear();
    fills_.clear();
    pixels_.clear();
    coverage_.clear();
    shapes_.clear();
    gradients_.clear();
    shadows_.clear();
    glyphs_.clear();
    groups_.clear();
    clip_shapes_.clear();
    legacy_.clear();
    live_.clear();
    kind_counts_.fill(0U);
    dropped_ = 0U;
    dropped_calls_ = 0U;
    closed_ = true;
}

} // namespace gui_forms::detail
