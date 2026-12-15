// The fill_triangles raster (shaded_triangle_raster.hpp): the command's
// corners mapped through its transform into device pixels, its clip rounded
// to whole pixels as a non-anti-aliased clip rounds, then the shared raster
// (src/core/raster/shaded_triangles) prepares, orders and draws the
// triangles. Samples, the top-left rule and the linear-light shading are the
// shared raster's.

#include "shaded_triangle_raster.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <new>
#include <span>

namespace gui_drawing::render {
namespace {

namespace shared = gui_forms::raster;

// `point` through `transform`, as Matrix::transform maps it, in device
// pixels.
struct DevicePoint final {
    double x{};
    double y{};
};

[[nodiscard]] DevicePoint device_point(const Matrix& transform, PointF point) noexcept {
    const double device_x = point.x * transform.m11() + point.y * transform.m21() + transform.dx();
    const double device_y = point.x * transform.m12() + point.y * transform.m22() + transform.dy();
    const DevicePoint mapped{device_x, device_y};
    return mapped;
}

// A pixel edge of the clip: the first pixel whose centre lies at or past
// `edge` (as a non-anti-aliased clip rounds), within [0, limit].
[[nodiscard]] std::int64_t clip_pixel_edge(double edge, std::int64_t limit) noexcept {
    // !(edge > 0) takes NaN to 0 as well.
    if (!(edge > 0.0)) {
        return 0;
    }
    if (edge >= static_cast<double>(limit)) {
        return limit;
    }
    const double rounded = std::floor(edge + 0.5);
    const std::int64_t pixel = static_cast<std::int64_t>(rounded);
    return std::min(pixel, limit);
}

// GUI.Drawing's colour as the shared raster's straight colour; an empty
// colour is transparent.
[[nodiscard]] gui_forms::Color corner_colour(Color color) noexcept {
    if (color.is_empty()) {
        const gui_forms::Color transparent{0U, 0U, 0U, 0U};
        return transparent;
    }
    const gui_forms::Color straight{color.red(), color.green(), color.blue(), color.alpha()};
    return straight;
}

} // namespace

RasterError shaded_triangles_refusal(const DrawingCommand& command) noexcept {
    const std::size_t count = command.points.size();
    const bool whole = count != 0U && count % 3U == 0U && count == command.colors.size() &&
                       count <= GraphicsRecorder::maximum_batch_elements;
    if (!whole) {
        return RasterError::invalid_argument;
    }
    for (const PointF point : command.points) {
        const DevicePoint mapped = device_point(command.state.transform, point);
        if (!shared::shaded_corner_in_range(mapped.x, mapped.y)) {
            return RasterError::dimension_limit_exceeded;
        }
    }
    return RasterError::none;
}

RasterError draw_shaded_triangles(const DrawingCommand& command, ShadedTriangleTarget target,
                                  ShadedTriangleScratch& scratch) {
    const RasterError refused = shaded_triangles_refusal(command);
    if (refused != RasterError::none) {
        return refused;
    }
    const double widest = static_cast<double>(std::max(target.width, target.height));
    if (widest > maximum_shaded_triangle_coordinate) {
        return RasterError::dimension_limit_exceeded;
    }

    // The clipped pixel rectangle.
    shared::ShadedPixelBox clip{0, 0, target.width, target.height};
    if (command.state.clip.present()) {
        const RectF state_clip = (*command.state.clip.value());
        clip.left = clip_pixel_edge(state_clip.x, target.width);
        clip.top = clip_pixel_edge(state_clip.y, target.height);
        clip.right = clip_pixel_edge(state_clip.x + state_clip.width, target.width);
        clip.bottom = clip_pixel_edge(state_clip.y + state_clip.height, target.height);
    }
    if (clip.right <= clip.left || clip.bottom <= clip.top) {
        return RasterError::none;
    }
    const bool hard_edges = command.state.smoothing == SmoothingMode::none ||
                            command.state.smoothing == SmoothingMode::high_speed;
    const shared::ShadedSampling sampling = hard_edges ? shared::ShadedSampling::one
                                                       : shared::ShadedSampling::four_by_four;
    const shared::ShadedCompositing compositing = command.state.compositing == CompositingMode::source_copy
                                                      ? shared::ShadedCompositing::source_copy
                                                      : shared::ShadedCompositing::source_over;

    // The triangles in device units, made before any pixel is written, so
    // that a failed allocation leaves the target as it was.
    const std::size_t triangle_count = command.points.size() / 3U;
    scratch.triangles.clear();
    scratch.triangles.reserve(triangle_count);
    for (std::size_t triangle = 0U; triangle < triangle_count; ++triangle) {
        std::array<shared::ShadedCorner, 3> corners{};
        for (std::size_t corner = 0U; corner < 3U; ++corner) {
            const std::size_t at = triangle * 3U + corner;
            const DevicePoint mapped = device_point(command.state.transform, command.points[at]);
            corners[corner] = shared::ShadedCorner{mapped.x, mapped.y, corner_colour(command.colors[at])};
        }
        shared::ShadedTriangle made{};
        if (shared::make_shaded_triangle(corners, made) == shared::ShadedTriangleMade::made) {
            scratch.triangles.push_back(made);
        }
    }
    if (scratch.triangles.empty()) {
        return RasterError::none;
    }
    const std::span<const shared::ShadedTriangle> triangles(scratch.triangles.data(), scratch.triangles.size());
    scratch.order.resize(scratch.triangles.size());
    const std::span<std::uint32_t> ordered(scratch.order.data(), scratch.order.size());
    shared::order_shaded_triangles(triangles, ordered);
    const std::span<const std::uint32_t> order(scratch.order.data(), scratch.order.size());
    // The executor's edge for storage stays a throw, as its own scratch's
    // growth above throws.
    if (!shared::draw_shaded_triangles(triangles, order, clip, sampling, compositing, target, scratch.band)) {
        throw std::bad_alloc();
    }
    return RasterError::none;
}

} // namespace gui_drawing::render
