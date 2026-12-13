// Path clip coverage masks (clip_mask.hpp) through stx_skia's polygon
// rasterizer and coverage intersection (stx_skia/blit_kernels.hpp), the one
// implementation: the toolkit's path is restated in the blitters' terms in
// the workspace, which grows before anything is written.
#include "clip_mask.hpp"

#include <cstddef>
#include <cstdint>

namespace gui_forms::detail {
namespace {

namespace blit = stx_skia::blit;

blit::CoverageBounds coverage_bounds(const ClipMaskBounds bounds) noexcept {
    const blit::CoverageBounds result{bounds.left, bounds.top, bounds.width, bounds.height};
    return result;
}

ClipMaskStatus status_of(const blit::PolygonStatus status) noexcept {
    switch (status) {
    case blit::PolygonStatus::success: return ClipMaskStatus::success;
    case blit::PolygonStatus::out_of_range: return ClipMaskStatus::out_of_range;
    case blit::PolygonStatus::invalid_geometry: return ClipMaskStatus::invalid_geometry;
    case blit::PolygonStatus::workspace_too_small: return ClipMaskStatus::invalid_geometry;
    }
    return ClipMaskStatus::invalid_geometry;
}

} // namespace

ClipMaskStatus rasterize_clip_mask(const std::span<const Point> points, const std::span<const FlattenedContour> contours,
                                   const PolygonFillRule rule, const ClipMaskBounds bounds,
                                   ClipMaskWorkspace& workspace, const std::span<std::uint16_t> coverage) {
    // The checks the workspace's growth depends on come first: an unknown
    // rule and a mask past the extent are refused before any allocation.
    blit::FillRule fill = blit::FillRule::nonzero;
    if (rule == PolygonFillRule::even_odd) {
        fill = blit::FillRule::even_odd;
    } else if (rule != PolygonFillRule::nonzero) {
        return ClipMaskStatus::invalid_geometry;
    }
    if (bounds.width > maximum_clip_mask_extent || bounds.height > maximum_clip_mask_extent) {
        return ClipMaskStatus::invalid_geometry;
    }
    // The storage first: every growth happens before a byte is written.
    workspace.points.resize(points.size());
    for (std::size_t index = 0U; index < points.size(); ++index) {
        workspace.points[index] = blit::PolygonPoint{points[index].x, points[index].y};
    }
    workspace.contour_ends.resize(contours.size());
    for (std::size_t index = 0U; index < contours.size(); ++index) {
        workspace.contour_ends[index] = contours[index].end;
    }
    workspace.polygon.reserve(points.size(), bounds.width);
    const blit::PolygonStatus status =
        blit::polygon_coverage(workspace.points, workspace.contour_ends, fill, coverage_bounds(bounds), workspace.polygon,
                               coverage);
    return status_of(status);
}

bool intersect_clip_mask(const ClipMaskBounds enclosing_bounds, const std::span<const std::uint16_t> enclosing,
                         const ClipMaskBounds bounds, const std::span<std::uint16_t> coverage) noexcept {
    return blit::intersect_coverage(coverage_bounds(enclosing_bounds), enclosing, coverage_bounds(bounds), coverage);
}

} // namespace gui_forms::detail
