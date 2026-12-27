#include "paint_product_maker_skia.hpp"

#include "skia_paint_path.hpp"

#include "../../../core/damage/device_damage/device_damage.hpp"
#include "../../frame/frame_shadow.hpp"

#include "gui_forms/types/linear_light/linear_light_stops.hpp"

#include "stx_skia/blit_kernels.hpp"
#include "stx_skia/draw_kernels.hpp"
#include "stx_skia/generator_kernels.hpp"
#include "stx_skia/shadow_kernels.hpp"

#include "include/core/SkColor.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"
#include "include/core/SkRect.h"
#include "include/core/SkSpan.h"

#include <stxlib/view.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <vector>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

// The Skia adapter's product maker (paint_product_maker_skia.hpp), on
// stx_skia's generators (stx branch claude/stx-draw-kernels,
// stx_skia/generator_kernels.hpp, namespace stx_skia::kernels):
// rrect_coverage, drrect_coverage, line_coverage,
// path_coverage, stroke_coverage with PreparedStrokeOutline,
// gradient_pixels with PreparedRamp and apply_coverage; a shadow's coverage
// on stx_skia's shadow kernels (stx_skia/shadow_kernels.hpp), its shapes as
// Generate draws them (frame_shadow.hpp). Each generator writes its scratch's view over a device area;
// the maker copies that view into the keeper's product at the product's
// box. The generators never grow their scratch: it is reserved here for the
// product's area and the path's points before each call, and once more on
// scratch_too_small.

namespace gui_forms::render {
namespace {

namespace kernels = stx_skia::kernels;

// A keeper's storage for this maker: the generators' scratch and prepared
// ramp, kept at their largest size.
struct SkiaProductScratch final : public detail::PaintProductScratch, public LibraryAllocated {
    kernels::CoverageScratch coverage{};
    kernels::CoverageScratch outline{};
    stx_skia::shadow::ShadowScratch shadow{};
    kernels::PixelScratch pixels{};
    kernels::PreparedRamp ramp{};
    PaintPath trimmed{};
    std::vector<std::uint8_t> product;
};

[[nodiscard]] bool written_or_nothing(const kernels::GeneratorStatus status) noexcept {
    return status == kernels::GeneratorStatus::written || status == kernels::GeneratorStatus::nothing;
}

// The keeper's map (axis-aligned, PaintKeeper::land) as the generators'.
[[nodiscard]] std::optional<kernels::DeviceMap> device_map_of(const detail::PaintMap& map) noexcept {
    if (map.b != 0.0 || map.c != 0.0) {
        return std::nullopt;
    }
    kernels::DeviceMap device{};
    device.scale_x = static_cast<float>(map.a);
    device.scale_y = static_cast<float>(map.d);
    device.translate_x = static_cast<float>(map.e);
    device.translate_y = static_cast<float>(map.f);
    return device;
}

// The product's box as a generator's area, grown by `margin` on each side:
// none when a side passes maximum_generator_side or a coordinate is far
// from the int32 range.
[[nodiscard]] std::optional<SkIRect> area_of(const detail::PaintDeviceBox& box, const std::int64_t margin) noexcept {
    const std::int64_t width = static_cast<std::int64_t>(box.width) + 2 * margin;
    const std::int64_t height = static_cast<std::int64_t>(box.height) + 2 * margin;
    const std::int64_t left = box.left - margin;
    const std::int64_t top = box.top - margin;
    const std::int64_t side = kernels::maximum_generator_side;
    const std::int64_t most = std::int64_t{1} << 30;
    if (width <= 0 || height <= 0 || width > side || height > side) {
        return std::nullopt;
    }
    if (left < -most || top < -most || left > most || top > most) {
        return std::nullopt;
    }
    const SkIRect area = SkIRect::MakeXYWH(static_cast<std::int32_t>(left), static_cast<std::int32_t>(top),
                                           static_cast<std::int32_t>(width), static_cast<std::int32_t>(height));
    return area;
}

[[nodiscard]] std::size_t area_pixels(const SkIRect& area) noexcept {
    return static_cast<std::size_t>(area.width()) * static_cast<std::size_t>(area.height());
}

[[nodiscard]] SkRect sk_rect(const Rect rect) noexcept {
    return SkRect::MakeXYWH(static_cast<SkScalar>(rect.x), static_cast<SkScalar>(rect.y),
                            static_cast<SkScalar>(rect.width), static_cast<SkScalar>(rect.height));
}

[[nodiscard]] SkPoint sk_point(const Point point) noexcept {
    return SkPoint::Make(static_cast<SkScalar>(point.x), static_cast<SkScalar>(point.y));
}

// SkiaRaster's to_sk_rrect_corners: each radius held within half the
// shorter side.
[[nodiscard]] SkRRect sk_rrect(const Rect rect, const PaintCornerRadii radii) noexcept {
    const double limit = std::max(0.0, std::min(rect.width, rect.height) * 0.5);
    const std::array<double, 4> written{radii.top_left, radii.top_right, radii.bottom_right, radii.bottom_left};
    std::array<SkVector, 4> corners{};
    for (std::size_t index = 0U; index < corners.size(); ++index) {
        const SkScalar bounded = static_cast<SkScalar>(std::clamp(written[index], 0.0, limit));
        corners[index] = SkVector::Make(bounded, bounded);
    }
    SkRRect result;
    result.setRectRadii(sk_rect(rect), corners.data());
    return result;
}

[[nodiscard]] Rect outset_rect(const Rect rect, const double amount) noexcept {
    const Rect result{rect.x - amount, rect.y - amount, rect.width + amount * 2.0, rect.height + amount * 2.0};
    return result;
}

// An own rectangle's device edges under the keeper's map, each snapped to a
// whole device pixel, halves upward, then sorted (SkiaRaster's
// snapped_device_rect). The map's translation is the landing's phase, so
// the edges snap as they do where the product lands.
[[nodiscard]] SkRect snapped_device_rect(const kernels::DeviceMap& map, const Rect rect) noexcept {
    const double scale_x = static_cast<double>(map.scale_x);
    const double scale_y = static_cast<double>(map.scale_y);
    const double translate_x = static_cast<double>(map.translate_x);
    const double translate_y = static_cast<double>(map.translate_y);
    const double left = detail::snap_device_edge(rect.x * scale_x + translate_x);
    const double top = detail::snap_device_edge(rect.y * scale_y + translate_y);
    const double right = detail::snap_device_edge((rect.x + rect.width) * scale_x + translate_x);
    const double bottom = detail::snap_device_edge((rect.y + rect.height) * scale_y + translate_y);
    SkRect device = SkRect::MakeLTRB(static_cast<SkScalar>(left), static_cast<SkScalar>(top),
                                     static_cast<SkScalar>(right), static_cast<SkScalar>(bottom));
    device.sort();
    return device;
}

// An own radius in device pixels along each axis, at most half the device
// box it rounds (SkiaRaster's device_radii).
[[nodiscard]] SkVector device_radius(const kernels::DeviceMap& map, const double radius,
                                     const SkRect& device) noexcept {
    const double across = std::fabs(static_cast<double>(map.scale_x)) * radius;
    const double down = std::fabs(static_cast<double>(map.scale_y)) * radius;
    const double half_width = static_cast<double>(device.width()) * 0.5;
    const double half_height = static_cast<double>(device.height()) * 0.5;
    const SkVector radii = SkVector::Make(static_cast<SkScalar>(std::clamp(across, 0.0, half_width)),
                                          static_cast<SkScalar>(std::clamp(down, 0.0, half_height)));
    return radii;
}

[[nodiscard]] std::array<double, 4> corner_array(const PaintCornerRadii radii) noexcept {
    const std::array<double, 4> corners{radii.top_left, radii.top_right, radii.bottom_right, radii.bottom_left};
    return corners;
}

// A rectangle or rounded rectangle filled as the painter fills it
// (fill_rect, fill_rounded_rect_corners; Generate's rect and rounded fill
// kernels): its bounds snapped to whole device pixels, each corner held to
// half the shorter side, a rectangle hard-edged, corners antialiased. In
// device pixels of the keeper's placement, under the identity.
[[nodiscard]] SkRRect snapped_fill(const kernels::DeviceMap& map, const Rect rect, const PaintCornerRadii radii) {
    const SkRect device = snapped_device_rect(map, rect);
    const double limit = std::max(0.0, std::min(rect.width, rect.height) * 0.5);
    const std::array<double, 4> written = corner_array(radii);
    std::array<SkVector, 4> corners{};
    for (std::size_t index = 0U; index < corners.size(); ++index) {
        corners[index] = device_radius(map, std::clamp(written[index], 0.0, limit), device);
    }
    SkRRect shape{};
    shape.setRectRadii(device, corners.data());
    return shape;
}

// A rectangle or rounded rectangle stroked as the painter strokes it
// (stroke_rect, stroke_rounded_rect_corners; Generate's stroke kernels):
// the ring between the snapped outer bounds (a rounded corner grown by half
// the width, a square one kept square) and the snapped inner bounds (each
// corner shrunk by half the width), antialiased; where the inner bounds are
// empty, the outer shape.
class SnappedRingStroke final {
public:
    SnappedRingStroke(const kernels::DeviceMap& map, const Rect rect, const PaintCornerRadii radii, const double width,
                      const SkIRect& area) noexcept
        : area_(area) {
        const double half = width * 0.5;
        const SkRect outer = snapped_device_rect(map, outset_rect(rect, half));
        const SkRect inner = snapped_device_rect(map, outset_rect(rect, -half));
        const double limit = std::max(0.0, std::min(rect.width, rect.height) * 0.5);
        const std::array<double, 4> written = corner_array(radii);
        std::array<SkVector, 4> outer_corners{};
        std::array<SkVector, 4> inner_corners{};
        for (std::size_t index = 0U; index < outer_corners.size(); ++index) {
            const double bounded = std::clamp(written[index], 0.0, limit);
            const double outside = bounded > 0.0 ? bounded + half : 0.0;
            outer_corners[index] = device_radius(map, outside, outer);
            inner_corners[index] = device_radius(map, std::max(0.0, bounded - half), inner);
        }
        outer_.setRectRadii(outer, outer_corners.data());
        ringed_ = !inner.isEmpty();
        if (ringed_) {
            inner_.setRectRadii(inner, inner_corners.data());
        }
    }
    kernels::GeneratorStatus operator()(kernels::CoverageScratch& scratch) const {
        const kernels::DeviceMap identity = kernels::identity_map();
        if (!ringed_) {
            return kernels::rrect_coverage(identity, outer_, kernels::Edges::antialiased, area_, scratch);
        }
        return kernels::drrect_coverage(identity, outer_, inner_, area_, scratch);
    }

private:
    SkRRect outer_{};
    SkRRect inner_{};
    bool ringed_{};
    SkIRect area_;
};

[[nodiscard]] SkPathFillType fill_type_of(const PolygonFillRule rule) noexcept {
    return rule == PolygonFillRule::even_odd ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding;
}

[[nodiscard]] SkPaint::Join join_of(const StrokeJoin join) noexcept {
    switch (join) {
    case StrokeJoin::round: return SkPaint::kRound_Join;
    case StrokeJoin::bevel: return SkPaint::kBevel_Join;
    case StrokeJoin::miter:
    // miter, and a value outside StrokeJoin, take Skia's miter join below.
    default: break;
    }
    return SkPaint::kMiter_Join;
}

[[nodiscard]] SkPaint::Cap cap_of(const StrokeCap cap) noexcept {
    switch (cap) {
    case StrokeCap::round: return SkPaint::kRound_Cap;
    case StrokeCap::square: return SkPaint::kSquare_Cap;
    case StrokeCap::butt:
    // butt, and a value outside StrokeCap, take Skia's butt cap below.
    default: break;
    }
    return SkPaint::kButt_Cap;
}

[[nodiscard]] PaintPathView view_of(const detail::PaintGeometry& geometry) noexcept {
    const PaintPathView view = geometry.path();
    return view;
}

// Where a generator's result lies: its bytes, `row_bytes` apart, over
// `width` x `height` device pixels from (left, top).
struct GeneratedArea final {
    std::span<const std::uint8_t> pixels{};
    std::size_t row_bytes{};
    std::int64_t left{};
    std::int64_t top{};
    std::int64_t width{};
    std::int64_t height{};
};

[[nodiscard]] GeneratedArea generated_of(const kernels::CoverageView& view) noexcept {
    const GeneratedArea area{view.pixels, view.row_bytes, view.left, view.top, view.width, view.height};
    return area;
}

[[nodiscard]] GeneratedArea generated_of(const kernels::PixelView& view) noexcept {
    const GeneratedArea area{view.pixels, view.row_bytes, view.left, view.top, view.width, view.height};
    return area;
}

// The generated bytes where they meet `box`, copied into `out` (the
// product over `box`, `bytes_per_pixel` each, rows `out_row_bytes` apart);
// the rest of `out` is left as it is. A row that would pass either buffer
// ends the copy.
void copy_generated(const GeneratedArea& generated, const detail::PaintDeviceBox& box,
                    const std::size_t bytes_per_pixel, std::span<std::uint8_t> out,
                    const std::size_t out_row_bytes) noexcept {
    const std::int64_t left = std::max(generated.left, box.left);
    const std::int64_t top = std::max(generated.top, box.top);
    const std::int64_t right =
        std::min(generated.left + generated.width, box.left + static_cast<std::int64_t>(box.width));
    const std::int64_t bottom =
        std::min(generated.top + generated.height, box.top + static_cast<std::int64_t>(box.height));
    if (right <= left || bottom <= top) {
        return;
    }
    const std::size_t run = static_cast<std::size_t>(right - left) * bytes_per_pixel;
    for (std::int64_t row = top; row < bottom; ++row) {
        const std::size_t from = static_cast<std::size_t>(row - generated.top) * generated.row_bytes +
                                 static_cast<std::size_t>(left - generated.left) * bytes_per_pixel;
        const std::size_t to = static_cast<std::size_t>(row - box.top) * out_row_bytes +
                               static_cast<std::size_t>(left - box.left) * bytes_per_pixel;
        if (from + run > generated.pixels.size() || to + run > out.size()) {
            return;
        }
        std::memcpy(out.data() + to, generated.pixels.data() + from, run);
    }
}

// The generators as named callables over a scratch, each holding its
// arguments (borrowed ones outlive the call that uses them).
class RRectFill final {
public:
    RRectFill(const kernels::DeviceMap& map, const SkRRect& rrect, const kernels::Edges edges,
              const SkIRect& area) noexcept
        : map_(map), rrect_(rrect), edges_(edges), area_(area) {}
    kernels::GeneratorStatus operator()(kernels::CoverageScratch& scratch) const {
        return kernels::rrect_coverage(map_, rrect_, edges_, area_, scratch);
    }

private:
    kernels::DeviceMap map_;
    SkRRect rrect_;
    kernels::Edges edges_;
    SkIRect area_;
};

class PathFill final {
public:
    PathFill(const kernels::DeviceMap& map, const SkPath& path, const SkIRect& area) noexcept
        : map_(map), path_(path), area_(area) {}
    kernels::GeneratorStatus operator()(kernels::CoverageScratch& scratch) const {
        const kernels::MappedPath device = kernels::device_path(map_, path_, scratch);
        if (device.status != kernels::GeneratorStatus::written) {
            return device.status;
        }
        return kernels::path_coverage(device.path, kernels::Edges::antialiased, area_, scratch);
    }

private:
    kernels::DeviceMap map_;
    const SkPath& path_;
    SkIRect area_;
};

class LineStroke final {
public:
    LineStroke(const kernels::DeviceMap& map, const SkPoint from, const SkPoint to, const float width,
               const SkPaint::Cap cap, const SkIRect& area) noexcept
        : map_(map), from_(from), to_(to), width_(width), cap_(cap), area_(area) {}
    kernels::GeneratorStatus operator()(kernels::CoverageScratch& scratch) const {
        return kernels::line_coverage(map_, from_, to_, width_, cap_, area_, scratch);
    }

private:
    kernels::DeviceMap map_;
    SkPoint from_;
    SkPoint to_;
    float width_;
    SkPaint::Cap cap_;
    SkIRect area_;
};

class OutlineStroke final {
public:
    OutlineStroke(const kernels::DeviceMap& map, const kernels::PreparedStrokeOutline& outline,
                  const SkIRect& area) noexcept
        : map_(map), outline_(outline), area_(area) {}
    kernels::GeneratorStatus operator()(kernels::CoverageScratch& scratch) const {
        const kernels::MappedPath device = kernels::device_path(map_, outline_, scratch);
        if (device.status != kernels::GeneratorStatus::written) {
            return device.status;
        }
        return kernels::stroke_coverage(device.path, area_, scratch);
    }

private:
    kernels::DeviceMap map_;
    const kernels::PreparedStrokeOutline& outline_;
    SkIRect area_;
};

// `run` with `scratch` reserved for `area` and `points`; reserved once more
// (twice the points) when it answers scratch_too_small.
template <typename Generator>
[[nodiscard]] kernels::GeneratorStatus generate_reserved(kernels::CoverageScratch& scratch, const SkIRect& area,
                                                         const std::size_t points, const Generator& run) {
    scratch.reserve(area_pixels(area), points);
    kernels::GeneratorStatus status = run(scratch);
    if (status == kernels::GeneratorStatus::scratch_too_small) {
        scratch.reserve(area_pixels(area), points * 2U + 64U);
        status = run(scratch);
    }
    return status;
}

// The outline's fill coverage over `area`, into `scratch`.
[[nodiscard]] kernels::GeneratorStatus outline_fill(const detail::PaintGeometry& geometry,
                                                    const kernels::DeviceMap& map, const SkIRect& area,
                                                    kernels::CoverageScratch& scratch) {
    switch (geometry.outline) {
    case detail::PaintOutline::rect:
    case detail::PaintOutline::rounded_rect: {
        if (geometry.rect.empty() || !geometry.rect.finite()) {
            return kernels::GeneratorStatus::nothing;
        }
        const bool rounded = geometry.outline == detail::PaintOutline::rounded_rect;
        const PaintCornerRadii radii = rounded ? geometry.radii : PaintCornerRadii{};
        const kernels::Edges edges = rounded ? kernels::Edges::antialiased : kernels::Edges::hard;
        const RRectFill fill(kernels::identity_map(), snapped_fill(map, geometry.rect, radii), edges, area);
        return generate_reserved(scratch, area, 0U, fill);
    }
    case detail::PaintOutline::path: {
        const SkPath path = skia_paint_path::built_path(view_of(geometry), fill_type_of(geometry.fill_rule));
        const PathFill fill(map, path, area);
        return generate_reserved(scratch, area, static_cast<std::size_t>(path.countPoints()), fill);
    }
    case detail::PaintOutline::line:
    // A line has no fill, and a value outside PaintOutline fills nothing: invalid below.
    default: break;
    }
    return kernels::GeneratorStatus::invalid;
}

// The stroked geometry as a path for the general stroker (`path` is a
// path outline's points, trimmed when its stroke trims it).
[[nodiscard]] SkPath stroked_path(const detail::PaintGeometry& geometry, const PaintPathView path) {
    switch (geometry.outline) {
    case detail::PaintOutline::path: return skia_paint_path::built_path(path, fill_type_of(geometry.fill_rule));
    case detail::PaintOutline::line: {
        SkPathBuilder builder;
        builder.moveTo(sk_point(geometry.from));
        builder.lineTo(sk_point(geometry.to));
        SkPath line = builder.detach();
        return line;
    }
    case detail::PaintOutline::rounded_rect: return SkPath::RRect(sk_rrect(geometry.rect, geometry.radii));
    case detail::PaintOutline::rect:
    // rect, and a value outside PaintOutline, stroke the square-cornered rectangle below.
    default: break;
    }
    return SkPath::RRect(sk_rrect(geometry.rect, PaintCornerRadii{}));
}

class SkiaPaintProductMaker final : public detail::PaintProductMaker {
public:
    [[nodiscard]] std::unique_ptr<detail::PaintProductScratch> make_scratch() const override {
        std::unique_ptr<detail::PaintProductScratch> made = std::make_unique<SkiaProductScratch>();
        return made;
    }

    [[nodiscard]] bool shape_coverage(const detail::ShapePayload& shape, const detail::PaintMap& map,
                                      const detail::PaintDeviceBox& box, detail::PaintProductScratch& scratch,
                                      detail::CoverageMask& mask) const override {
        SkiaProductScratch& work = static_cast<SkiaProductScratch&>(scratch);
        const std::optional<kernels::DeviceMap> device = device_map_of(map);
        const std::optional<SkIRect> area = area_of(box, 0);
        if (!device || !area) {
            return false;
        }
        const std::span<std::uint8_t> out(mask.coverage.data(), mask.coverage.size());
        const std::size_t out_row = static_cast<std::size_t>(mask.stride);
        const detail::PaintGeometry& geometry = shape.geometry;
        kernels::GeneratorStatus status = kernels::GeneratorStatus::invalid;
        if (!shape.stroked) {
            status = outline_fill(geometry, *device, *area, work.coverage);
        } else {
            const StrokeStyle& style = shape.stroke;
            const bool whole = valid_stroke_trim(style.trim) && stroke_trim_keeps_whole(style.trim);
            // An odd dash count is refused as solid (StrokeStyle).
            const std::size_t dashes =
                style.dash_count % 2U == 0U ? std::min(style.dash_count, maximum_dash_intervals) : 0U;
            const float width = static_cast<float>(style.width);
            const bool plain = dashes == 0U && whole;
            if (plain && geometry.outline == detail::PaintOutline::line) {
                const LineStroke line(*device, sk_point(geometry.from), sk_point(geometry.to), width,
                                      cap_of(style.cap), *area);
                status = generate_reserved(work.coverage, *area, 0U, line);
            } else if (plain && style.join == StrokeJoin::miter && geometry.outline != detail::PaintOutline::path) {
                // The ring's square corners are the miter join's.
                if (geometry.rect.empty() || !geometry.rect.finite() || !(style.width > 0.0)) {
                    return true;
                }
                const PaintCornerRadii radii =
                    geometry.outline == detail::PaintOutline::rounded_rect ? geometry.radii : PaintCornerRadii{};
                const SnappedRingStroke ring(*device, geometry.rect, radii, style.width, *area);
                status = generate_reserved(work.coverage, *area, 0U, ring);
            } else {
                // The general stroker: joins, caps and dashes; a path's trim
                // cut in the core, as Painter::stroke_path cuts it.
                PaintPathView drawn = view_of(geometry);
                if (!whole) {
                    if (geometry.outline != detail::PaintOutline::path) {
                        return false;
                    }
                    const PaintPathTrimResult trimmed =
                        trim_paint_path(drawn, style.trim, stroke_trim_tolerance, work.trimmed);
                    if (trimmed == PaintPathTrimResult::refused) {
                        return false;
                    }
                    if (trimmed == PaintPathTrimResult::empty) {
                        return true;
                    }
                    if (trimmed == PaintPathTrimResult::trimmed) {
                        drawn = work.trimmed.view();
                    }
                }
                std::array<float, maximum_dash_intervals> intervals{};
                for (std::size_t index = 0U; index < dashes; ++index) {
                    intervals[index] = static_cast<float>(style.dashes[index]);
                }
                kernels::PreparedStroke stroke;
                const bool prepared = stroke.prepare(SK_ColorWHITE, width, join_of(style.join), cap_of(style.cap),
                                                     static_cast<float>(style.miter_limit),
                                                     SkSpan<const float>(intervals.data(), dashes),
                                                     static_cast<float>(style.dash_phase));
                if (!prepared) {
                    return false;
                }
                const SkPath path = stroked_path(geometry, drawn);
                const float resolution = std::max(std::fabs((*device).scale_x), std::fabs((*device).scale_y));
                kernels::PreparedStrokeOutline outline;
                if (!outline.prepare(path, stroke, resolution)) {
                    return false;
                }
                const OutlineStroke run(*device, outline, *area);
                status = generate_reserved(work.coverage, *area,
                                           static_cast<std::size_t>(outline.outline().countPoints()), run);
            }
        }
        if (!written_or_nothing(status)) {
            return false;
        }
        if (status == kernels::GeneratorStatus::written) {
            copy_generated(generated_of(work.coverage.view()), box, 1U, out, out_row);
        }
        return true;
    }

    // A blurred shadow's coverage through stx_skia's shadow kernels, its
    // shapes as Generate's shadow kernel draws them (frame_shadow.hpp): the
    // kept product blends the bytes the draw would. An unblurred shadow, a
    // map that does not scale both axes up, is not made (the item stays a
    // shadow).
    [[nodiscard]] bool shadow_coverage(const detail::ShadowPayload& shadow, const detail::PaintMap& map,
                                       const detail::PaintDeviceBox& box, detail::PaintProductScratch& scratch,
                                       detail::CoverageMask& mask) const override {
        namespace shadow_kernels = stx_skia::shadow;
        SkiaProductScratch& work = static_cast<SkiaProductScratch&>(scratch);
        if (map.b != 0.0 || map.c != 0.0 || !(map.a > 0.0) || !(map.d > 0.0) || !(shadow.blur > 0.0)) {
            return false;
        }
        const std::optional<SkIRect> area = area_of(box, 0);
        if (!area) {
            return false;
        }
        const SkMatrix matrix =
            SkMatrix::MakeAll(static_cast<float>(map.a), 0.0F, static_cast<float>(map.e), 0.0F,
                              static_cast<float>(map.d), static_cast<float>(map.f), 0.0F, 0.0F, 1.0F);
        const frame::ShadowGeometry geometry{shadow.rect, shadow.radii, shadow.offset,
                                             shadow.blur, shadow.spread, shadow.inset};
        const frame::DeviceShadow device =
            frame::device_shadow(geometry, matrix, map.a, map.d, stx_skia::blit::StraightColour{});
        if (device.form == frame::DeviceShadowForm::none) {
            return true;
        }
        if (device.form == frame::DeviceShadowForm::invalid) {
            return false;
        }
        const std::span<std::uint8_t> out(mask.coverage.data(), mask.coverage.size());
        const std::size_t row_bytes = static_cast<std::size_t>(mask.stride);
        // A call that needs more scratch says how much; the inset's second
        // mask may ask again.
        for (std::int32_t attempt = 0; attempt < 4; ++attempt) {
            const shadow_kernels::ShadowStatus status =
                device.form == frame::DeviceShadowForm::outer
                    ? shadow_kernels::outer_shadow_coverage(*area, device.outer, out, row_bytes, work.shadow)
                    : shadow_kernels::inset_shadow_coverage(*area, device.inset, out, row_bytes, work.shadow);
            if (status == shadow_kernels::ShadowStatus::drawn || status == shadow_kernels::ShadowStatus::nothing) {
                return true;
            }
            if (status != shadow_kernels::ShadowStatus::scratch_too_small) {
                return false;
            }
            work.shadow.reserve(work.shadow.needed_pixels(), work.shadow.needed_side());
        }
        return false;
    }

    [[nodiscard]] bool gradient_pixels(const detail::GradientPayload& gradient, const detail::PaintMap& map,
                                       const detail::PaintDeviceBox& box, detail::PaintProductScratch& scratch,
                                       PartRaster& raster) const override {
        SkiaProductScratch& work = static_cast<SkiaProductScratch&>(scratch);
        const std::optional<kernels::DeviceMap> device = device_map_of(map);
        const std::optional<SkIRect> area = area_of(box, 0);
        if (!device || !area) {
            return false;
        }
        const PartRasterView view = raster.view();
        if (view.extent.width != box.width || view.extent.height != box.height) {
            return false;
        }
        // The ramp in linear light, expanded as SkiaRaster expands it
        // (to_sk_gradient).
        std::array<GradientStop, maximum_linear_light_stops> expanded{};
        const stxlib::View<GradientStop> stop_view(gradient.stops.data(), gradient.stops.size());
        const stxlib::MutableView<GradientStop> expanded_view(expanded.data(), expanded.size());
        const std::size_t count = expand_linear_light_stops(stop_view, expanded_view);
        if (count == 0U) {
            return false;
        }
        std::array<SkColor, maximum_linear_light_stops> colours{};
        std::array<float, maximum_linear_light_stops> offsets{};
        for (std::size_t index = 0U; index < count; ++index) {
            const Color colour = expanded[index].color;
            colours[index] = SkColorSetARGB(colour.alpha, colour.red, colour.green, colour.blue);
            offsets[index] = static_cast<float>(expanded[index].offset);
        }
        kernels::GradientSpread spread = kernels::GradientSpread::pad;
        if (gradient.spread == GradientSpreadMode::repeat) {
            spread = kernels::GradientSpread::repeat;
        }
        if (gradient.spread == GradientSpreadMode::reflect) {
            spread = kernels::GradientSpread::reflect;
        }
        const bool ramp_prepared = work.ramp.prepare(SkSpan<const SkColor>(colours.data(), count),
                                                     SkSpan<const float>(offsets.data(), count), spread);
        if (!ramp_prepared) {
            return false;
        }
        const SkPoint start = sk_point(gradient.start);
        SkPoint end = sk_point(gradient.end);
        // A radial or focal ellipse is the circle of its across radius
        // stretched down about the centre by height / width: the ramp is
        // generated for that circle through the device map with the stretch
        // folded in (scale_y times it, and translate_y moved so the centre
        // stays put), and the focus taken back by the stretch. The outline
        // keeps the item's own map.
        kernels::DeviceMap ramp_device = *device;
        const bool elliptical = gradient.gradient == detail::PaintGradientKind::radial ||
                                gradient.gradient == detail::PaintGradientKind::focal;
        float circle_radius = 0.0F;
        if (elliptical) {
            if (!(gradient.radii.width > 0.0) || !(gradient.radii.height > 0.0)) {
                return false;
            }
            const double stretch = gradient.radii.height / gradient.radii.width;
            ramp_device.scale_y = static_cast<float>(map.d * stretch);
            ramp_device.translate_y = static_cast<float>(map.d * gradient.start.y * (1.0 - stretch) + map.f);
            const double focus_y = gradient.start.y + (gradient.end.y - gradient.start.y) / stretch;
            end = SkPoint::Make(static_cast<float>(gradient.end.x), static_cast<float>(focus_y));
            circle_radius = static_cast<float>(gradient.radii.width);
        }
        kernels::GradientGeometry geometry{kernels::LinearGradient{start, end}};
        switch (gradient.gradient) {
        // The linear geometry is the one set above.
        case detail::PaintGradientKind::linear: break;
        case detail::PaintGradientKind::radial:
            geometry = kernels::RadialGradient{start, circle_radius};
            break;
        case detail::PaintGradientKind::conic: {
            // The payload holds the conic's start angle in `radius`.
            const float from = static_cast<float>(gradient.radius);
            geometry = kernels::ConicGradient{start, from, from + 360.0F};
            break;
        }
        case detail::PaintGradientKind::focal:
            // The focal circle in the circle's units: a fraction of the
            // across radius.
            geometry = kernels::FocalGradient{end, start, circle_radius,
                                              static_cast<float>(gradient.focal_radius * gradient.radii.width)};
            break;
        default: return false;
        }
        work.pixels.reserve(area_pixels(*area));
        const kernels::GeneratorStatus ramped =
            kernels::gradient_pixels(ramp_device, geometry, work.ramp, *area, work.pixels);
        if (!written_or_nothing(ramped)) {
            return false;
        }
        if (ramped == kernels::GeneratorStatus::nothing) {
            return true;
        }
        // Within the outline: the ramp times its coverage.
        const kernels::GeneratorStatus outlined = outline_fill(gradient.geometry, *device, *area, work.outline);
        if (!written_or_nothing(outlined)) {
            return false;
        }
        if (outlined == kernels::GeneratorStatus::nothing) {
            return true;
        }
        const kernels::GeneratorStatus limited = kernels::apply_coverage(work.pixels, work.outline.view());
        if (limited != kernels::GeneratorStatus::written) {
            return false;
        }
        copy_generated(generated_of(work.pixels.view()), box, 4U, view.pixels, view.row_bytes);
        return true;
    }
};

} // namespace

const detail::PaintProductMaker& skia_paint_product_maker() noexcept {
    static const SkiaPaintProductMaker maker{};
    return maker;
}

} // namespace gui_forms::render
