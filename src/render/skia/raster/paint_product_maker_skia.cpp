#include "paint_product_maker_skia.hpp"

#include "skia_paint_path.hpp"

#include "gui_forms/types/linear_light/linear_light_stops.hpp"

#include "stx_skia/blit_kernels.hpp"
#include "stx_skia/draw_kernels.hpp"
#include "stx_skia/generator_kernels.hpp"

#include "include/core/SkColor.h"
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

// The Skia adapter's product maker (paint_product_maker_skia.hpp), on
// stx_skia's generators (stx branch claude/stx-draw-kernels,
// stx_skia/generator_kernels.hpp, namespace stx_skia::kernels):
// rrect_coverage, drrect_coverage, stroke_rrect_coverage, line_coverage,
// path_coverage, stroke_coverage with PreparedStrokeOutline,
// gradient_pixels with PreparedRamp, apply_coverage, blur_coverage and
// blur_margin. Each generator writes its scratch's view over a device area;
// the maker copies that view into the keeper's product at the product's
// box. The generators never grow their scratch: it is reserved here for the
// product's area and the path's points before each call, and once more on
// scratch_too_small.

namespace gui_forms::render {
namespace {

namespace kernels = stx_skia::kernels;

// A keeper's storage for this maker: the generators' scratch and prepared
// ramp, kept at their largest size.
class SkiaProductScratch final : public detail::PaintProductScratch {
public:
    kernels::CoverageScratch coverage{};
    kernels::CoverageScratch outline{};
    kernels::BlurScratch blur{};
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
    if (map.b != 0.0 || map.c != 0.0) return std::nullopt;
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
    if (width <= 0 || height <= 0 || width > side || height > side) return std::nullopt;
    if (left < -most || top < -most || left > most || top > most) return std::nullopt;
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

[[nodiscard]] SkPathFillType fill_type_of(const PolygonFillRule rule) noexcept {
    return rule == PolygonFillRule::even_odd ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding;
}

[[nodiscard]] SkPaint::Join join_of(const StrokeJoin join) noexcept {
    switch (join) {
    case StrokeJoin::round: return SkPaint::kRound_Join;
    case StrokeJoin::bevel: return SkPaint::kBevel_Join;
    case StrokeJoin::miter:
    default: break;
    }
    return SkPaint::kMiter_Join;
}

[[nodiscard]] SkPaint::Cap cap_of(const StrokeCap cap) noexcept {
    switch (cap) {
    case StrokeCap::round: return SkPaint::kRound_Cap;
    case StrokeCap::square: return SkPaint::kSquare_Cap;
    case StrokeCap::butt:
    default: break;
    }
    return SkPaint::kButt_Cap;
}

[[nodiscard]] PaintPathView view_of(const detail::PaintGeometry& geometry) noexcept {
    PaintPathView view{};
    view.verbs = std::span<const PaintPathVerb>(geometry.verbs.data(), geometry.verbs.size());
    view.points = std::span<const Point>(geometry.points.data(), geometry.points.size());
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
    if (right <= left || bottom <= top) return;
    const std::size_t run = static_cast<std::size_t>(right - left) * bytes_per_pixel;
    for (std::int64_t row = top; row < bottom; ++row) {
        const std::size_t from = static_cast<std::size_t>(row - generated.top) * generated.row_bytes +
                                 static_cast<std::size_t>(left - generated.left) * bytes_per_pixel;
        const std::size_t to = static_cast<std::size_t>(row - box.top) * out_row_bytes +
                               static_cast<std::size_t>(left - box.left) * bytes_per_pixel;
        if (from + run > generated.pixels.size() || to + run > out.size()) return;
        std::memcpy(out.data() + to, generated.pixels.data() + from, run);
    }
}

// The generators as named callables over a scratch, each holding its
// arguments (borrowed ones outlive the call that uses them).
class RRectFill final {
public:
    RRectFill(const kernels::DeviceMap& map, const SkRRect& rrect, const SkIRect& area) noexcept
        : map_(map), rrect_(rrect), area_(area) {}
    kernels::GeneratorStatus operator()(kernels::CoverageScratch& scratch) const {
        return kernels::rrect_coverage(map_, rrect_, kernels::Edges::antialiased, area_, scratch);
    }

private:
    kernels::DeviceMap map_;
    SkRRect rrect_;
    SkIRect area_;
};

class RingFill final {
public:
    RingFill(const kernels::DeviceMap& map, const SkRRect& outer, const SkRRect& inner, const SkIRect& area) noexcept
        : map_(map), outer_(outer), inner_(inner), area_(area) {}
    kernels::GeneratorStatus operator()(kernels::CoverageScratch& scratch) const {
        return kernels::drrect_coverage(map_, outer_, inner_, area_, scratch);
    }

private:
    kernels::DeviceMap map_;
    SkRRect outer_;
    SkRRect inner_;
    SkIRect area_;
};

class PathFill final {
public:
    PathFill(const kernels::DeviceMap& map, const SkPath& path, const SkIRect& area) noexcept
        : map_(map), path_(path), area_(area) {}
    kernels::GeneratorStatus operator()(kernels::CoverageScratch& scratch) const {
        return kernels::path_coverage(map_, path_, kernels::Edges::antialiased, area_, scratch);
    }

private:
    kernels::DeviceMap map_;
    const SkPath& path_;
    SkIRect area_;
};

class RRectStroke final {
public:
    RRectStroke(const kernels::DeviceMap& map, const SkRRect& rrect, const float width, const SkIRect& area) noexcept
        : map_(map), rrect_(rrect), width_(width), area_(area) {}
    kernels::GeneratorStatus operator()(kernels::CoverageScratch& scratch) const {
        return kernels::stroke_rrect_coverage(map_, rrect_, width_, area_, scratch);
    }

private:
    kernels::DeviceMap map_;
    SkRRect rrect_;
    float width_;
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
        return kernels::stroke_coverage(map_, outline_, area_, scratch);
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
        const PaintCornerRadii radii =
            geometry.outline == detail::PaintOutline::rounded_rect ? geometry.radii : PaintCornerRadii{};
        const RRectFill fill(map, sk_rrect(geometry.rect, radii), area);
        return generate_reserved(scratch, area, 0U, fill);
    }
    case detail::PaintOutline::path: {
        const SkPath path = skia_paint_path::built_path(view_of(geometry), fill_type_of(geometry.fill_rule));
        const PathFill fill(map, path, area);
        return generate_reserved(scratch, area, static_cast<std::size_t>(path.countPoints()), fill);
    }
    case detail::PaintOutline::line:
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
        if (!device || !area) return false;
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
                // stroke_rrect_coverage strokes with the default miter join.
                const PaintCornerRadii radii =
                    geometry.outline == detail::PaintOutline::rounded_rect ? geometry.radii : PaintCornerRadii{};
                const RRectStroke ring(*device, sk_rrect(geometry.rect, radii), width, *area);
                status = generate_reserved(work.coverage, *area, 0U, ring);
            } else {
                // The general stroker: joins, caps and dashes; a path's trim
                // cut in the core, as Painter::stroke_path cuts it.
                PaintPathView drawn = view_of(geometry);
                if (!whole) {
                    if (geometry.outline != detail::PaintOutline::path) return false;
                    const PaintPathTrimResult trimmed =
                        trim_paint_path(drawn, style.trim, stroke_trim_tolerance, work.trimmed);
                    if (trimmed == PaintPathTrimResult::refused) return false;
                    if (trimmed == PaintPathTrimResult::empty) return true;
                    if (trimmed == PaintPathTrimResult::trimmed) drawn = work.trimmed.view();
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
                if (!prepared) return false;
                const SkPath path = stroked_path(geometry, drawn);
                const float resolution = std::max(std::fabs((*device).scale_x), std::fabs((*device).scale_y));
                kernels::PreparedStrokeOutline outline;
                if (!outline.prepare(path, stroke, resolution)) return false;
                const OutlineStroke run(*device, outline, *area);
                status = generate_reserved(work.coverage, *area,
                                           static_cast<std::size_t>(outline.outline().countPoints()), run);
            }
        }
        if (!written_or_nothing(status)) return false;
        if (status == kernels::GeneratorStatus::written) {
            copy_generated(generated_of(work.coverage.view()), box, 1U, out, out_row);
        }
        return true;
    }

    [[nodiscard]] bool shadow_coverage(const detail::ShadowPayload& shadow, const detail::PaintMap& map,
                                       const detail::PaintDeviceBox& box, detail::PaintProductScratch& scratch,
                                       detail::CoverageMask& mask) const override {
        SkiaProductScratch& work = static_cast<SkiaProductScratch&>(scratch);
        const std::optional<kernels::DeviceMap> device = device_map_of(map);
        if (!device || map.a == 0.0 || map.d == 0.0) return false;
        // The blur's standard deviation in device pixels: half the blur
        // radius, scaled (SkiaRaster's box shadows take sigma so).
        const float sigma = static_cast<float>(shadow.blur * 0.5 * std::fabs(map.a));
        std::int64_t margin = 0;
        if (sigma > 0.0F) {
            const std::optional<std::int32_t> reach = kernels::blur_margin(sigma);
            if (!reach) return false;
            margin = *reach;
        }
        // The source covers the box grown by the blur's margin, so that the
        // blur reads every pixel that reaches the box.
        const std::optional<SkIRect> source_area = area_of(box, margin);
        const std::optional<SkIRect> box_area = area_of(box, 0);
        if (!source_area || !box_area) return false;
        const std::span<std::uint8_t> out(mask.coverage.data(), mask.coverage.size());
        const std::size_t out_row = static_cast<std::size_t>(mask.stride);
        const double spread = shadow.spread;
        const PaintCornerRadii& radii = shadow.radii;
        kernels::GeneratorStatus status = kernels::GeneratorStatus::invalid;
        if (!shadow.inset) {
            const Rect cast{shadow.rect.x + shadow.offset.x - spread, shadow.rect.y + shadow.offset.y - spread,
                            shadow.rect.width + 2.0 * spread, shadow.rect.height + 2.0 * spread};
            if (!(cast.width > 0.0) || !(cast.height > 0.0)) return true;
            const PaintCornerRadii grown{std::max(0.0, radii.top_left + spread), std::max(0.0, radii.top_right + spread),
                                         std::max(0.0, radii.bottom_right + spread),
                                         std::max(0.0, radii.bottom_left + spread)};
            const RRectFill fill(*device, sk_rrect(cast, grown), *source_area);
            status = generate_reserved(work.coverage, *source_area, 0U, fill);
        } else {
            // Inset: the ring between the source area, in the shadow's own
            // coordinates and a pixel larger, and the hole (the rectangle
            // moved by the offset, shrunk by the spread), blurred, then cut
            // by the outline.
            const double left = (static_cast<double>((*source_area).left()) - 1.0 - map.e) / map.a;
            const double top = (static_cast<double>((*source_area).top()) - 1.0 - map.f) / map.d;
            const double right = (static_cast<double>((*source_area).right()) + 1.0 - map.e) / map.a;
            const double bottom = (static_cast<double>((*source_area).bottom()) + 1.0 - map.f) / map.d;
            const Rect outer{std::min(left, right), std::min(top, bottom), std::fabs(right - left),
                             std::fabs(bottom - top)};
            // The hole held inside the outer rectangle (drrect_coverage's
            // rule); a hole moved wholly out leaves the whole area covered.
            const Rect moved{shadow.rect.x + shadow.offset.x + spread, shadow.rect.y + shadow.offset.y + spread,
                             shadow.rect.width - 2.0 * spread, shadow.rect.height - 2.0 * spread};
            const double hole_left = std::max(moved.x, outer.x + 0.5);
            const double hole_top = std::max(moved.y, outer.y + 0.5);
            const double hole_right = std::min(moved.right(), outer.right() - 0.5);
            const double hole_bottom = std::min(moved.bottom(), outer.bottom() - 0.5);
            const Rect hole{hole_left, hole_top, hole_right - hole_left, hole_bottom - hole_top};
            const SkRRect outer_rrect = sk_rrect(outer, PaintCornerRadii{});
            if (hole.width > 0.0 && hole.height > 0.0) {
                const PaintCornerRadii shrunk{std::max(0.0, radii.top_left - spread),
                                              std::max(0.0, radii.top_right - spread),
                                              std::max(0.0, radii.bottom_right - spread),
                                              std::max(0.0, radii.bottom_left - spread)};
                const RingFill ring(*device, outer_rrect, sk_rrect(hole, shrunk), *source_area);
                status = generate_reserved(work.coverage, *source_area, 0U, ring);
            } else {
                const RRectFill covered(*device, outer_rrect, *source_area);
                status = generate_reserved(work.coverage, *source_area, 0U, covered);
            }
        }
        if (!written_or_nothing(status)) return false;
        if (status == kernels::GeneratorStatus::nothing) return true;
        if (margin > 0) {
            const std::size_t grown_width = static_cast<std::size_t>((*source_area).width()) +
                                            2U * static_cast<std::size_t>(margin);
            const std::size_t grown_height = static_cast<std::size_t>((*source_area).height()) +
                                             2U * static_cast<std::size_t>(margin);
            const std::size_t longest = std::max(grown_width, grown_height);
            work.blur.reserve(grown_width * grown_height, static_cast<std::int32_t>(longest));
            const kernels::GeneratorStatus blurred = kernels::blur_coverage(work.coverage.view(), sigma, work.blur);
            if (!written_or_nothing(blurred)) return false;
            if (blurred == kernels::GeneratorStatus::written) {
                copy_generated(generated_of(work.blur.view()), box, 1U, out, out_row);
            }
        } else {
            copy_generated(generated_of(work.coverage.view()), box, 1U, out, out_row);
        }
        if (!shadow.inset) return true;
        // Cut by the outline: the rectangle with its radii.
        const RRectFill cut(*device, sk_rrect(shadow.rect, radii), *box_area);
        const kernels::GeneratorStatus outlined = generate_reserved(work.outline, *box_area, 0U, cut);
        if (!written_or_nothing(outlined)) return false;
        const std::size_t count = mask.coverage.size();
        work.product.assign(count, 0U);
        const std::span<std::uint8_t> outline(work.product.data(), count);
        if (outlined == kernels::GeneratorStatus::written) {
            copy_generated(generated_of(work.outline.view()), box, 1U, outline, out_row);
        }
        for (std::size_t index = 0U; index < count; ++index) {
            const std::uint32_t product = static_cast<std::uint32_t>(out[index]) * outline[index];
            out[index] = static_cast<std::uint8_t>(stx_skia::blit::rounded_quotient_by_255(product));
        }
        return true;
    }

    [[nodiscard]] bool gradient_pixels(const detail::GradientPayload& gradient, const detail::PaintMap& map,
                                       const detail::PaintDeviceBox& box, detail::PaintProductScratch& scratch,
                                       PartRaster& raster) const override {
        SkiaProductScratch& work = static_cast<SkiaProductScratch&>(scratch);
        const std::optional<kernels::DeviceMap> device = device_map_of(map);
        const std::optional<SkIRect> area = area_of(box, 0);
        if (!device || !area) return false;
        const PartRasterView view = raster.view();
        if (view.extent.width != box.width || view.extent.height != box.height) return false;
        // The ramp in linear light, expanded as SkiaRaster expands it
        // (to_sk_gradient).
        std::array<GradientStop, maximum_linear_light_stops> expanded{};
        const stxlib::View<GradientStop> stop_view(gradient.stops.data(), gradient.stops.size());
        const stxlib::MutableView<GradientStop> expanded_view(expanded.data(), expanded.size());
        const std::size_t count = expand_linear_light_stops(stop_view, expanded_view);
        if (count == 0U) return false;
        std::array<SkColor, maximum_linear_light_stops> colours{};
        std::array<float, maximum_linear_light_stops> offsets{};
        for (std::size_t index = 0U; index < count; ++index) {
            const Color colour = expanded[index].color;
            colours[index] = SkColorSetARGB(colour.alpha, colour.red, colour.green, colour.blue);
            offsets[index] = static_cast<float>(expanded[index].offset);
        }
        kernels::GradientSpread spread = kernels::GradientSpread::pad;
        if (gradient.spread == GradientSpreadMode::repeat) spread = kernels::GradientSpread::repeat;
        if (gradient.spread == GradientSpreadMode::reflect) spread = kernels::GradientSpread::reflect;
        const bool ramp_prepared = work.ramp.prepare(SkSpan<const SkColor>(colours.data(), count),
                                                     SkSpan<const float>(offsets.data(), count), spread);
        if (!ramp_prepared) return false;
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
            if (!(gradient.radii.width > 0.0) || !(gradient.radii.height > 0.0)) return false;
            const double stretch = gradient.radii.height / gradient.radii.width;
            ramp_device.scale_y = static_cast<float>(map.d * stretch);
            ramp_device.translate_y = static_cast<float>(map.d * gradient.start.y * (1.0 - stretch) + map.f);
            const double focus_y = gradient.start.y + (gradient.end.y - gradient.start.y) / stretch;
            end = SkPoint::Make(static_cast<float>(gradient.end.x), static_cast<float>(focus_y));
            circle_radius = static_cast<float>(gradient.radii.width);
        }
        kernels::GradientGeometry geometry{kernels::LinearGradient{start, end}};
        switch (gradient.gradient) {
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
            // The generator's focal gradient starts at a point.
            if (gradient.focal_radius != 0.0) return false;
            geometry = kernels::FocalGradient{end, start, circle_radius};
            break;
        default: return false;
        }
        work.pixels.reserve(area_pixels(*area));
        const kernels::GeneratorStatus ramped =
            kernels::gradient_pixels(ramp_device, geometry, work.ramp, *area, work.pixels);
        if (!written_or_nothing(ramped)) return false;
        if (ramped == kernels::GeneratorStatus::nothing) return true;
        // Within the outline: the ramp times its coverage.
        const kernels::GeneratorStatus outlined = outline_fill(gradient.geometry, *device, *area, work.outline);
        if (!written_or_nothing(outlined)) return false;
        if (outlined == kernels::GeneratorStatus::nothing) return true;
        const kernels::GeneratorStatus limited = kernels::apply_coverage(work.pixels, work.outline.view());
        if (limited != kernels::GeneratorStatus::written) return false;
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
