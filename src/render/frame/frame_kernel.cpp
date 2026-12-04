#include "frame_kernel.hpp"
#include "frame_kernel_scratch.hpp"
#include "frame_shadow.hpp"

#include "../../core/damage/device_damage/device_damage.hpp"
#include "../../core/display/chunk/display_chunk.hpp"
#include "../skia/raster/retained_products.hpp"
#include "../skia/raster/skia_paint_path.hpp"
#include "../text/glyph_run/glyph_run_raster.hpp"
#include "gui_forms/engine/part_raster/part_raster.hpp"

#include "stx_skia/blit_kernels.hpp"
#include "stx_skia/draw_kernels.hpp"
#include "stx_skia/glyph_kernels.hpp"
#include "stx_skia/gradient_kernels.hpp"
#include "stx_skia/shadow_kernels.hpp"

#include "include/core/SkColor.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPoint.h"
#include "include/core/SkRRect.h"
#include "include/core/SkRect.h"
#include "include/core/SkSpan.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <numbers>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

// One kernel draw of Generate (frame_kernel.hpp).

namespace gui_forms::render::frame {
namespace {

[[nodiscard]] bool whole_pixel(const double value) noexcept {
    return std::isfinite(value) && std::fabs(value - std::round(value)) <= 1.0e-6;
}

// The device pixel nearest where the canvas maps an own coordinate, in
// float as SkMatrix::mapPoint maps it: where composite_part puts a raster's
// first pixel (and composite_part_scaled its corners). `scale` and `offset`
// are the map's along that axis.
[[nodiscard]] std::int64_t nearest_device_pixel(const double own, const double scale, const double offset) noexcept {
    const float device = static_cast<float>(own) * static_cast<float>(scale) + static_cast<float>(offset);
    if (!std::isfinite(device)) return 0;
    return std::llround(static_cast<double>(device));
}

[[nodiscard]] stx_skia::blit::StraightColour straight(const Color color) noexcept {
    const stx_skia::blit::StraightColour colour{color.red, color.green, color.blue, color.alpha};
    return colour;
}

// The device origin of the item's picture.
[[nodiscard]] Point picture_origin(const FrameBatchItem& item, const double batch_scale) noexcept {
    return Point{item.frame.origin.x * batch_scale, item.frame.origin.y * batch_scale};
}

[[nodiscard]] Rect intersection(const Rect first, const Rect second) noexcept {
    const double left = std::max(first.x, second.x);
    const double top = std::max(first.y, second.y);
    const double right = std::min(first.right(), second.right());
    const double bottom = std::min(first.bottom(), second.bottom());
    if (!(right > left) || !(bottom > top)) return Rect{};
    const Rect overlap{left, top, right - left, bottom - top};
    return overlap;
}

[[nodiscard]] Rect outset_rect(const Rect rect, const double amount) noexcept {
    const Rect result{rect.x - amount, rect.y - amount, rect.width + amount * 2.0, rect.height + amount * 2.0};
    return result;
}

[[nodiscard]] stx_skia::kernels::DeviceMap device_map(const FrameKernelInput& input) noexcept {
    const stx_skia::kernels::DeviceMap map{static_cast<float>(input.map_a), static_cast<float>(input.map_d),
                                           static_cast<float>(input.map_e), static_cast<float>(input.map_f)};
    return map;
}

// An own rectangle's device edges, each snapped to a whole device pixel,
// halves upward, then sorted (SkiaRaster's snapped_device_rect).
[[nodiscard]] SkRect snapped_device_rect(const FrameKernelInput& input, const Rect rect) noexcept {
    const double left = detail::snap_device_edge(rect.x * input.map_a + input.map_e);
    const double top = detail::snap_device_edge(rect.y * input.map_d + input.map_f);
    const double right = detail::snap_device_edge((rect.x + rect.width) * input.map_a + input.map_e);
    const double bottom = detail::snap_device_edge((rect.y + rect.height) * input.map_d + input.map_f);
    SkRect device = SkRect::MakeLTRB(static_cast<SkScalar>(left), static_cast<SkScalar>(top),
                                     static_cast<SkScalar>(right), static_cast<SkScalar>(bottom));
    device.sort();
    return device;
}

// An own radius in device pixels along each axis, at most half the device
// box it rounds (SkiaRaster's device_radii).
[[nodiscard]] SkVector device_radius(const FrameKernelInput& input, const double radius, const SkRect& device) noexcept {
    const double across = std::fabs(input.map_a) * radius;
    const double down = std::fabs(input.map_d) * radius;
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

// A clip edge on whole pixels, halves upward: Skia's aliased clipRect rounds
// the painter's clip so (SkScalarRoundToInt), and the kernels keep to the
// pixels the painter keeps to.
[[nodiscard]] double snapped_clip_edge(const double edge) noexcept {
    return std::floor(edge + 0.5);
}

// The blit clip: the input's clip, snapped to whole pixels as the painter's
// is, within the target and the band.
[[nodiscard]] std::optional<stx_skia::blit::BlitClip> blit_clip(const FrameKernelInput& input, const FrameTarget& target,
                                                               const double band_top, const double band_bottom) {
    const double left = std::max(snapped_clip_edge(input.clip.x), 0.0);
    const double top = std::max({snapped_clip_edge(input.clip.y), band_top, 0.0});
    const double right = std::min(snapped_clip_edge(input.clip.right()), static_cast<double>(target.width));
    const double bottom =
        std::min({snapped_clip_edge(input.clip.bottom()), band_bottom, static_cast<double>(target.height)});
    if (!(right > left) || !(bottom > top)) return std::nullopt;
    stx_skia::blit::ClipShape shape{};
    shape.rect = stx_skia::blit::ClipArea{left, top, right - left, bottom - top};
    return stx_skia::blit::clip_of_shape(shape);
}

// The composite clip: the input's clip as it is, fractional, within the
// target and the band. The painter's own composites (text, part rasters,
// coverage drawn as one) clip antialiased to the device clip's fractional
// edges (TextCompositeClip, which composite_text_coverage and
// composite_part_raster read), not to the snapped pixels of its canvas
// clip. Inside a transform group (FrameKernelInput::transformed) the
// composites give way to Skia's draws, whose clip is snapped: there it is
// the blit clip.
[[nodiscard]] std::optional<stx_skia::blit::BlitClip> composite_clip(const FrameKernelInput& input,
                                                                    const FrameTarget& target, const double band_top,
                                                                    const double band_bottom) {
    if (input.transformed) return blit_clip(input, target, band_top, band_bottom);
    const double left = std::max(input.clip.x, 0.0);
    const double top = std::max({input.clip.y, band_top, 0.0});
    const double right = std::min(input.clip.right(), static_cast<double>(target.width));
    const double bottom = std::min({input.clip.bottom(), band_bottom, static_cast<double>(target.height)});
    if (!(right > left) || !(bottom > top)) return std::nullopt;
    stx_skia::blit::ClipShape shape{};
    shape.rect = stx_skia::blit::ClipArea{left, top, right - left, bottom - top};
    return stx_skia::blit::clip_of_shape(shape);
}

// The device pixels a shape's coverage is generated over: its area
// (frame_kernel_area) within the band.
[[nodiscard]] std::optional<SkIRect> coverage_area(const FrameKernelInput& input, const FrameTarget& target,
                                                   const double band_top, const double band_bottom) noexcept {
    FramePixelRect area = frame_kernel_area(input, target);
    area.top = std::max(area.top, static_cast<std::int64_t>(std::floor(band_top)));
    area.bottom = std::min(area.bottom, static_cast<std::int64_t>(std::ceil(band_bottom)));
    if (area.empty()) return std::nullopt;
    const SkIRect rect = SkIRect::MakeLTRB(static_cast<std::int32_t>(area.left), static_cast<std::int32_t>(area.top),
                                           static_cast<std::int32_t>(area.right),
                                           static_cast<std::int32_t>(area.bottom));
    return rect;
}

[[nodiscard]] std::size_t area_pixels(const SkIRect& area) noexcept {
    return static_cast<std::size_t>(area.width()) * static_cast<std::size_t>(area.height());
}

// The scratch's coverage blended in `colour` (true when blended).
[[nodiscard]] bool blend_scratch(const stx_skia::blit::BlitTarget& target, const stx_skia::blit::BlitClip& clip,
                                 const FrameKernelScratch& scratch, const Color colour) {
    stx_skia::blit::CoverageRow row{};
    row.coverage = stx_skia::kernels::coverage_source(scratch.coverage.view());
    row.colour = straight(colour);
    const stx_skia::blit::BlitStatus status =
        stx_skia::blit::blend_coverage(target, clip, std::span<const stx_skia::blit::CoverageRow>(&row, 1U));
    return status == stx_skia::blit::BlitStatus::success;
}

// What a generator's status means for the draw: written is blended,
// nothing is drawn as nothing, anything else refused.
enum class Generated : std::uint8_t { blend, nothing, refused };

[[nodiscard]] Generated generated(const stx_skia::kernels::GeneratorStatus status) noexcept {
    switch (status) {
    case stx_skia::kernels::GeneratorStatus::written: return Generated::blend;
    case stx_skia::kernels::GeneratorStatus::nothing: return Generated::nothing;
    default: return Generated::refused;
    }
}

// A rounded rectangle (or a ring of two) in device pixels under the
// identity, antialiased; `inner` empty for a plain one.
[[nodiscard]] Generated device_rrect_coverage(const SkRRect& outer, const SkRRect* const inner,
                                              const stx_skia::kernels::Edges edges, const SkIRect& area,
                                              FrameKernelScratch& scratch) {
    if (scratch.coverage.area_capacity() < area_pixels(area)) scratch.coverage.reserve(area_pixels(area), 0U);
    const stx_skia::kernels::DeviceMap identity = stx_skia::kernels::identity_map();
    stx_skia::kernels::GeneratorStatus status = stx_skia::kernels::GeneratorStatus::invalid;
    if (inner != nullptr) {
        status = stx_skia::kernels::drrect_coverage(identity, outer, *inner, area, scratch.coverage);
    } else {
        status = stx_skia::kernels::rrect_coverage(identity, outer, edges, area, scratch.coverage);
    }
    return generated(status);
}

// A path's coverage under `map`, its scratch grown for its points.
[[nodiscard]] Generated mapped_path_coverage(const stx_skia::kernels::DeviceMap& map, const SkPath& path,
                                             const SkIRect& area, FrameKernelScratch& scratch) {
    const std::size_t points = static_cast<std::size_t>(std::max(path.countPoints(), 0));
    scratch.coverage.reserve(area_pixels(area), points);
    const stx_skia::kernels::GeneratorStatus status = stx_skia::kernels::path_coverage(
        map, path, stx_skia::kernels::Edges::antialiased, area, scratch.coverage);
    return generated(status);
}

// Whether Skia draws a stroke `width` wide as a hairline (SkDrawTreatAsHairline: an antialiased
// stroke whose width maps to at most one pixel along both axes).
[[nodiscard]] bool hairline_stroke(const FrameKernelInput& input, const double width) noexcept {
    const double across = std::fabs(width * input.map_a);
    const double down = std::fabs(width * input.map_d);
    return width == 0.0 || (across <= 1.0 && down <= 1.0);
}

// A hairline Skia draws at full coverage (its widths average one pixel:
// SkDrawTreatAsHairline's coverage 1, the stroke width then 0).
[[nodiscard]] bool exact_hairline(const FrameKernelInput& input, const double width) noexcept {
    const double across = std::fabs(width * input.map_a);
    const double down = std::fabs(width * input.map_d);
    const bool full_coverage = std::fabs((across + down) * 0.5 - 1.0) <= 1.0e-6;
    return width == 0.0 || (full_coverage && across <= 1.0 && down <= 1.0);
}

// Skia's resolution scale for stroking under the map
// (SkMatrixPriv::ComputeResScaleForStroking of a scale and translation).
[[nodiscard]] float stroke_resolution(const FrameKernelInput& input) noexcept {
    const float across = std::fabs(static_cast<float>(input.map_a));
    const float down = std::fabs(static_cast<float>(input.map_d));
    const float scale = std::max(across, down);
    if (!std::isfinite(scale) || !(scale > 0.0F)) return 1.0F;
    return scale;
}

[[nodiscard]] SkPaint::Join sk_join(const StrokeJoin join) noexcept {
    switch (join) {
    case StrokeJoin::round: return SkPaint::kRound_Join;
    case StrokeJoin::bevel: return SkPaint::kBevel_Join;
    default: return SkPaint::kMiter_Join;
    }
}

[[nodiscard]] SkPaint::Cap sk_cap(const StrokeCap cap) noexcept {
    switch (cap) {
    case StrokeCap::round: return SkPaint::kRound_Cap;
    case StrokeCap::square: return SkPaint::kSquare_Cap;
    default: return SkPaint::kButt_Cap;
    }
}

[[nodiscard]] PaintPathView path_view(const FrameKernelInput& input) noexcept {
    const PaintPathView path{input.verbs, input.points};
    return path;
}

// Whether `input` blends a colour of no alpha (source-over), which writes
// nothing: every kind but the store and the part raster blends its colour.
[[nodiscard]] bool blends_nothing(const FrameKernelInput& input) noexcept {
    switch (input.kind) {
    case FrameRouteKind::fill_blend:
    case FrameRouteKind::coverage_mask:
    case FrameRouteKind::rect_fill:
    case FrameRouteKind::rounded_rect_fill:
    case FrameRouteKind::path_fill:
        return input.colour.alpha == 0U;
    case FrameRouteKind::rect_stroke:
    case FrameRouteKind::rounded_rect_stroke:
    case FrameRouteKind::line:
    case FrameRouteKind::path_stroke:
        return input.stroke.color.alpha == 0U;
    case FrameRouteKind::shadow:
    case FrameRouteKind::glyphs:
        return input.colour.alpha == 0U;
    default:
        return false;
    }
}

// ---- the kernels, one per route kind ------------------------------------

// The box is the fill, its edges snapped to whole pixels as fill_rect
// snaps them (owner decision L-Q8), so the store writes whole pixels.
[[nodiscard]] bool draw_fill_store(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                                   const stx_skia::blit::BlitClip& clip) {
    const Rect box = input.box;
    const double left = detail::snap_device_edge(box.x);
    const double top = detail::snap_device_edge(box.y);
    const double right = detail::snap_device_edge(box.right());
    const double bottom = detail::snap_device_edge(box.bottom());
    if (!(right > left) || !(bottom > top)) return true;
    stx_skia::blit::ScaledStoreRow row{};
    row.rect = stx_skia::blit::FixedRect{std::llround(left * 256.0), std::llround(top * 256.0),
                                         std::llround(right * 256.0), std::llround(bottom * 256.0)};
    row.pixel = stx_skia::blit::premultiplied_word(straight(input.colour));
    const stx_skia::blit::BlitStatus status =
        stx_skia::blit::store_scaled(target, clip, std::span<const stx_skia::blit::ScaledStoreRow>(&row, 1U));
    return status == stx_skia::blit::BlitStatus::success;
}

// A device rectangle of whole pixels drawn in a colour: stored when the
// colour is opaque, else full coverage blended (Skia's rectangle without
// antialiasing).
[[nodiscard]] bool draw_device_rect(const SkRect& device, const Color colour, const stx_skia::blit::BlitTarget& target,
                                    const stx_skia::blit::BlitClip& clip, const SkIRect& area,
                                    FrameKernelScratch& scratch) {
    if (device.isEmpty()) return true;
    if (colour.alpha == 255U) {
        stx_skia::blit::ScaledStoreRow row{};
        row.rect = stx_skia::blit::FixedRect{
            std::llround(static_cast<double>(device.left()) * 256.0),
            std::llround(static_cast<double>(device.top()) * 256.0),
            std::llround(static_cast<double>(device.right()) * 256.0),
            std::llround(static_cast<double>(device.bottom()) * 256.0)};
        row.pixel = stx_skia::blit::premultiplied_word(straight(colour));
        const stx_skia::blit::BlitStatus status =
            stx_skia::blit::store_scaled(target, clip, std::span<const stx_skia::blit::ScaledStoreRow>(&row, 1U));
        return status == stx_skia::blit::BlitStatus::success;
    }
    const SkRRect shape = SkRRect::MakeRect(device);
    const Generated made = device_rrect_coverage(shape, nullptr, stx_skia::kernels::Edges::hard, area, scratch);
    if (made == Generated::nothing) return true;
    if (made == Generated::refused) return false;
    return blend_scratch(target, clip, scratch, colour);
}

[[nodiscard]] bool draw_fill_blend(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                                   const stx_skia::blit::BlitClip& clip, const SkIRect& area,
                                   FrameKernelScratch& scratch) {
    // The box is the fill, pixel aligned (the default fills it as
    // fill_rect, which snaps to the same edges).
    const Rect box = input.box;
    const SkRect device = SkRect::MakeLTRB(static_cast<SkScalar>(detail::snap_device_edge(box.x)),
                                           static_cast<SkScalar>(detail::snap_device_edge(box.y)),
                                           static_cast<SkScalar>(detail::snap_device_edge(box.right())),
                                           static_cast<SkScalar>(detail::snap_device_edge(box.bottom())));
    return draw_device_rect(device, input.colour, target, clip, area, scratch);
}

[[nodiscard]] bool draw_pixels(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                               const stx_skia::blit::BlitClip& clip) {
    const stx_skia::blit::PixelSource source{input.source, input.source_width, input.source_height,
                                             input.source_row_bytes};
    // Its first pixel where composite_part puts it, from the rectangle and
    // the map (as frame_kernel_input sets left and top).
    const std::int64_t left = nearest_device_pixel(input.rect.x, input.map_a, input.map_e);
    const std::int64_t top = nearest_device_pixel(input.rect.y, input.map_d, input.map_f);
    stx_skia::blit::BlitStatus status = stx_skia::blit::BlitStatus::invalid_geometry;
    if (input.replaces) {
        const stx_skia::blit::CopyRow row{source, left, top};
        status = stx_skia::blit::copy_rows(target, clip, std::span<const stx_skia::blit::CopyRow>(&row, 1U));
    } else {
        stx_skia::blit::PixelsRow row{};
        row.source = source;
        row.left = left;
        row.top = top;
        row.opacity = input.opacity;
        row.solid = input.solid;
        row.solid_interior = stx_skia::blit::PixelRect{input.interior.left, input.interior.top, input.interior.right,
                                                       input.interior.bottom};
        status = stx_skia::blit::blend_pixels(target, clip, std::span<const stx_skia::blit::PixelsRow>(&row, 1U));
    }
    return status == stx_skia::blit::BlitStatus::success;
}

[[nodiscard]] bool draw_mask(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                             const stx_skia::blit::BlitClip& clip) {
    stx_skia::blit::CoverageRow row{};
    row.coverage = stx_skia::blit::CoverageSource{input.source, input.source_width, input.source_height,
                                                  input.source_row_bytes, input.left, input.top};
    row.colour = straight(input.colour);
    const stx_skia::blit::BlitStatus status =
        stx_skia::blit::blend_coverage(target, clip, std::span<const stx_skia::blit::CoverageRow>(&row, 1U));
    return status == stx_skia::blit::BlitStatus::success;
}

// glyphs: kept text's run coverage (frame_kernel_input found it current),
// one piece blended in the run's colour, as the painter's composite_run
// blends it (composite_text_coverage).
[[nodiscard]] bool draw_glyphs(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                               const stx_skia::blit::BlitClip& clip) {
    const stx_skia::glyph::CoveragePiece piece{input.source,           input.source_width, input.source_height,
                                               input.source_row_bytes, input.left,         input.top};
    const stx_skia::blit::BlitStatus status = stx_skia::glyph::blend_run(
        target, clip, std::span<const stx_skia::glyph::CoveragePiece>(&piece, 1U), straight(input.colour), {});
    return status == stx_skia::blit::BlitStatus::success;
}

// fill_rect: the snapped edges, without antialiasing.
[[nodiscard]] bool draw_rect_fill(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                                  const stx_skia::blit::BlitClip& clip, const SkIRect& area,
                                  FrameKernelScratch& scratch) {
    if (!input.rect.finite()) return true;
    const SkRect device = snapped_device_rect(input, input.rect);
    return draw_device_rect(device, input.colour, target, clip, area, scratch);
}

// fill_rounded_rect_corners: the bounds snap, each corner held to half the
// shorter side (in own units, then in device pixels), antialiased.
[[nodiscard]] bool draw_rounded_rect_fill(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                                          const stx_skia::blit::BlitClip& clip, const SkIRect& area,
                                          FrameKernelScratch& scratch) {
    const Rect rect = input.rect;
    if (rect.empty() || !rect.finite()) return true;
    const SkRect device = snapped_device_rect(input, rect);
    const double limit = std::max(0.0, std::min(rect.width, rect.height) * 0.5);
    const std::array<double, 4> written = corner_array(input.radii);
    std::array<SkVector, 4> corners{};
    for (std::size_t index = 0U; index < corners.size(); ++index) {
        corners[index] = device_radius(input, std::clamp(written[index], 0.0, limit), device);
    }
    SkRRect shape{};
    shape.setRectRadii(device, corners.data());
    const Generated made = device_rrect_coverage(shape, nullptr, stx_skia::kernels::Edges::antialiased, area, scratch);
    if (made == Generated::nothing) return true;
    if (made == Generated::refused) return false;
    return blend_scratch(target, clip, scratch, input.colour);
}

// stroke_rect: the ring between the snapped outer and inner edges (the
// stroke centred on the rectangle's), without antialiasing; where the inner
// edges hold no pixel, the outer rectangle. The ring is its four sides, each
// a rectangle of whole pixels: the bands above and below the inner edges,
// then the columns beside them. They do not overlap, so each pixel is drawn
// once, as the painter's even-odd ring draws it, and no pixel inside the
// ring is visited.
[[nodiscard]] bool draw_rect_stroke(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                                    const stx_skia::blit::BlitClip& clip, const SkIRect& area,
                                    FrameKernelScratch& scratch) {
    const double half = input.stroke.width * 0.5;
    if (!std::isfinite(half) || !(half > 0.0) || !input.rect.finite()) return true;
    const SkRect outer = snapped_device_rect(input, outset_rect(input.rect, half));
    const SkRect inner = snapped_device_rect(input, outset_rect(input.rect, -half));
    const Color colour = input.stroke.color;
    if (inner.isEmpty()) return draw_device_rect(outer, colour, target, clip, area, scratch);
    if (outer.isEmpty()) return true;
    const std::array<SkRect, 4> sides{
        SkRect::MakeLTRB(outer.left(), outer.top(), outer.right(), inner.top()),
        SkRect::MakeLTRB(outer.left(), inner.bottom(), outer.right(), outer.bottom()),
        SkRect::MakeLTRB(outer.left(), inner.top(), inner.left(), inner.bottom()),
        SkRect::MakeLTRB(inner.right(), inner.top(), outer.right(), inner.bottom()),
    };
    for (const SkRect& side : sides) {
        if (side.isEmpty()) continue;
        // The side's own pixels within the item's area.
        SkIRect side_area = side.roundOut();
        if (!side_area.intersect(area)) continue;
        if (!draw_device_rect(side, colour, target, clip, side_area, scratch)) return false;
    }
    return true;
}

// stroke_rounded_rect_corners: the ring between the snapped outer bounds
// (a rounded corner grown by half the width, a square one kept square) and
// the snapped inner bounds (each corner shrunk by half the width),
// antialiased; where the inner bounds are empty, the outer shape.
[[nodiscard]] bool draw_rounded_rect_stroke(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                                            const stx_skia::blit::BlitClip& clip, const SkIRect& area,
                                            FrameKernelScratch& scratch) {
    const Rect rect = input.rect;
    const double width = input.stroke.width;
    if (rect.empty() || !rect.finite() || !std::isfinite(width) || !(width > 0.0)) return true;
    const double half = width * 0.5;
    const SkRect outer = snapped_device_rect(input, outset_rect(rect, half));
    const SkRect inner = snapped_device_rect(input, outset_rect(rect, -half));
    const double limit = std::max(0.0, std::min(rect.width, rect.height) * 0.5);
    const std::array<double, 4> written = corner_array(input.radii);
    std::array<SkVector, 4> outer_corners{};
    std::array<SkVector, 4> inner_corners{};
    for (std::size_t index = 0U; index < outer_corners.size(); ++index) {
        const double bounded = std::clamp(written[index], 0.0, limit);
        const double outside = bounded > 0.0 ? bounded + half : 0.0;
        outer_corners[index] = device_radius(input, outside, outer);
        inner_corners[index] = device_radius(input, std::max(0.0, bounded - half), inner);
    }
    SkRRect outer_shape{};
    outer_shape.setRectRadii(outer, outer_corners.data());
    Generated made = Generated::refused;
    if (inner.isEmpty()) {
        made = device_rrect_coverage(outer_shape, nullptr, stx_skia::kernels::Edges::antialiased, area, scratch);
    } else {
        SkRRect inner_shape{};
        inner_shape.setRectRadii(inner, inner_corners.data());
        made = device_rrect_coverage(outer_shape, &inner_shape, stx_skia::kernels::Edges::antialiased, area, scratch);
    }
    if (made == Generated::nothing) return true;
    if (made == Generated::refused) return false;
    return blend_scratch(target, clip, scratch, input.stroke.color);
}

// draw_line: Skia's stroked line with butt caps (the painter's
// draw_line), or its hairline at full coverage.
[[nodiscard]] bool draw_line(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                             const stx_skia::blit::BlitClip& clip, const SkIRect& area, FrameKernelScratch& scratch) {
    const double width = input.stroke.width;
    if (!std::isfinite(width) || width < 0.0) return true;
    const float drawn_width = hairline_stroke(input, width) ? 0.0F : static_cast<float>(width);
    scratch.coverage.reserve(area_pixels(area), 0U);
    const SkPoint from = SkPoint::Make(static_cast<SkScalar>(input.from.x), static_cast<SkScalar>(input.from.y));
    const SkPoint to = SkPoint::Make(static_cast<SkScalar>(input.to.x), static_cast<SkScalar>(input.to.y));
    const stx_skia::kernels::GeneratorStatus status = stx_skia::kernels::line_coverage(
        device_map(input), from, to, drawn_width, SkPaint::kButt_Cap, area, scratch.coverage);
    const Generated made = generated(status);
    if (made == Generated::nothing) return true;
    if (made == Generated::refused) return false;
    return blend_scratch(target, clip, scratch, input.stroke.color);
}

// fill_path: the path built as the painter builds it, antialiased.
[[nodiscard]] bool draw_path_fill(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                                  const stx_skia::blit::BlitClip& clip, const SkIRect& area,
                                  FrameKernelScratch& scratch) {
    const PaintPathView view = path_view(input);
    if (!valid_paint_path(view)) return true;
    const SkPathFillType fill =
        input.fill_rule == PolygonFillRule::even_odd ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding;
    const SkPath path = skia_paint_path::built_path(view, fill);
    const Generated made = mapped_path_coverage(device_map(input), path, area, scratch);
    if (made == Generated::nothing) return true;
    if (made == Generated::refused) return false;
    return blend_scratch(target, clip, scratch, input.colour);
}

// stroke_path: the outline Skia's stroker makes of the path under the
// stroke's paint (configure_mark_stroke), at the map's resolution scale.
[[nodiscard]] bool draw_path_stroke(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                                    const stx_skia::blit::BlitClip& clip, const SkIRect& area,
                                    FrameKernelScratch& scratch) {
    PaintPathView view = path_view(input);
    if (!valid_paint_path(view) || !valid_stroke_style(input.stroke)) return true;
    const StrokeStyle& style = input.stroke;
    // A trimmed stroke strokes the sub-path the core cuts, as every painter
    // does (SkiaRaster::stroke_path): nothing when it keeps nothing.
    if (!stroke_trim_keeps_whole(style.trim)) {
        const PaintPathTrimResult trimmed = trim_paint_path(view, style.trim, stroke_trim_tolerance, scratch.trimmed);
        if (trimmed != PaintPathTrimResult::trimmed) return true;
        view = scratch.trimmed.view();
    }
    std::array<float, maximum_dash_intervals> dashes{};
    for (std::size_t index = 0U; index < style.dash_count; ++index) {
        dashes[index] = static_cast<float>(style.dashes[index]);
    }
    stx_skia::kernels::PreparedStroke stroke{};
    const SkColor colour = SkColorSetARGB(style.color.alpha, style.color.red, style.color.green, style.color.blue);
    const bool prepared = stroke.prepare(colour,
                                         static_cast<float>(style.width), sk_join(style.join), sk_cap(style.cap),
                                         static_cast<float>(style.miter_limit),
                                         SkSpan<const float>(dashes.data(), style.dash_count),
                                         static_cast<float>(style.dash_phase));
    // A dash stx_skia refuses draws nothing, as the painter's does.
    if (!prepared) return true;
    const SkPath path = skia_paint_path::built_path(view, SkPathFillType::kWinding);
    stx_skia::kernels::PreparedStrokeOutline outline{};
    if (!outline.prepare(path, stroke, stroke_resolution(input))) return false;
    const Generated made = mapped_path_coverage(device_map(input), outline.outline(), area, scratch);
    if (made == Generated::nothing) return true;
    if (made == Generated::refused) return false;
    return blend_scratch(target, clip, scratch, style.color);
}

// ---- gradients ----------------------------------------------------------

// The clip in whole device pixels: the input's clip snapped as the painter's
// aliased clip is, within the target and the band; none when empty.
[[nodiscard]] std::optional<stx_skia::blit::PixelRect> clip_pixels(const FrameKernelInput& input,
                                                                   const FrameTarget& target, const double band_top,
                                                                   const double band_bottom) noexcept {
    const double left = std::max(snapped_clip_edge(input.clip.x), 0.0);
    const double top = std::ceil(std::max({snapped_clip_edge(input.clip.y), band_top, 0.0}));
    const double right = std::min(snapped_clip_edge(input.clip.right()), static_cast<double>(target.width));
    const double bottom = std::floor(
        std::min({snapped_clip_edge(input.clip.bottom()), band_bottom, static_cast<double>(target.height)}));
    if (!(right > left) || !(bottom > top)) return std::nullopt;
    const stx_skia::blit::PixelRect pixels{static_cast<std::int64_t>(left), static_cast<std::int64_t>(top),
                                           static_cast<std::int64_t>(right), static_cast<std::int64_t>(bottom)};
    return pixels;
}

[[nodiscard]] SkIRect sk_pixels(const stx_skia::blit::PixelRect& pixels) noexcept {
    return SkIRect::MakeLTRB(static_cast<std::int32_t>(pixels.left), static_cast<std::int32_t>(pixels.top),
                             static_cast<std::int32_t>(pixels.right), static_cast<std::int32_t>(pixels.bottom));
}

// A radial or focal gradient's radii: the payload's ellipse (both zero
// before PaintListWriter fills them is the circle of gradient_radius).
[[nodiscard]] Size gradient_radii(const FrameKernelInput& input) noexcept {
    if (input.gradient_radii.width == 0.0 && input.gradient_radii.height == 0.0) {
        const Size circle{input.gradient_radius, input.gradient_radius};
        return circle;
    }
    return input.gradient_radii;
}

// The field taking a device pixel's centre into the gradient's own space,
// the item's map x' = a x + e, y' = d y + f undone first.
[[nodiscard]] stx_skia::gradient::Field gradient_field(const FrameKernelInput& input, const Size radii) noexcept {
    namespace gradient = stx_skia::gradient;
    gradient::Field field{};
    switch (input.spread) {
    case GradientSpreadMode::pad: field.spread = gradient::Spread::pad; break;
    case GradientSpreadMode::repeat: field.spread = gradient::Spread::repeat; break;
    case GradientSpreadMode::reflect: field.spread = gradient::Spread::reflect; break;
    }
    // Own coordinates of device x: (x - e) / a.
    const double own_x0 = -input.map_e / input.map_a;
    const double own_y0 = -input.map_f / input.map_d;
    const Point start = input.gradient_start;
    switch (input.gradient) {
    case detail::PaintGradientKind::linear: {
        const double dx = input.gradient_end.x - start.x;
        const double dy = input.gradient_end.y - start.y;
        const double length = dx * dx + dy * dy;
        field.shape = gradient::Shape::linear;
        field.ux = dx / (input.map_a * length);
        field.uy = dy / (input.map_d * length);
        field.u0 = ((own_x0 - start.x) * dx + (own_y0 - start.y) * dy) / length;
        break;
    }
    case detail::PaintGradientKind::radial:
    case detail::PaintGradientKind::focal: {
        const bool radial = input.gradient == detail::PaintGradientKind::radial;
        field.shape = radial ? gradient::Shape::radial : gradient::Shape::focal;
        field.ux = 1.0 / (input.map_a * radii.width);
        field.u0 = (own_x0 - start.x) / radii.width;
        field.vy = 1.0 / (input.map_d * radii.height);
        field.v0 = (own_y0 - start.y) / radii.height;
        if (!radial) {
            field.focus_u = (input.gradient_end.x - start.x) / radii.width;
            field.focus_v = (input.gradient_end.y - start.y) / radii.height;
        }
        break;
    }
    case detail::PaintGradientKind::conic: {
        // The turn from the start angle (degrees, in gradient_radius),
        // clockwise on the y-down surface: the place turned back by it. A
        // whole turn from any start (the painter's sweep clamps where the
        // start is not zero, a defect the kernel lab records).
        const double turn = std::fmod(input.gradient_radius, 360.0) * (std::numbers::pi / 180.0);
        const double c = std::cos(turn);
        const double s = std::sin(turn);
        field.shape = gradient::Shape::conic;
        field.spread = gradient::Spread::pad;
        field.ux = c / input.map_a;
        field.uy = s / input.map_d;
        field.u0 = c * (own_x0 - start.x) + s * (own_y0 - start.y);
        field.vx = -s / input.map_a;
        field.vy = c / input.map_d;
        field.v0 = -s * (own_x0 - start.x) + c * (own_y0 - start.y);
        break;
    }
    }
    return field;
}

// Whether the gradient kernel takes the item: a map that scales both axes
// up, a finite rectangle that is not empty, no path outline, stops the
// painter draws, a linear gradient of some length, radii and a focus the
// painter draws.
[[nodiscard]] bool gradient_takes(const FrameKernelInput& input) noexcept {
    if (!(input.map_a > 0.0) || !(input.map_d > 0.0) || !input.rect.finite() || input.rect.empty() ||
        !input.verbs.empty() || !valid_gradient_stops(input.stops)) {
        return false;
    }
    // The ramp sampled when the item was written, whole.
    if (input.ramp_offsets.size() != input.stops.size() ||
        input.ramp_samples.size() != stx_skia::gradient::ramp_sample_count(input.stops.size())) {
        return false;
    }
    const Size radii = gradient_radii(input);
    const bool round = radii.width > 0.0 && radii.height > 0.0 && std::isfinite(radii.width) &&
                       std::isfinite(radii.height);
    switch (input.gradient) {
    case detail::PaintGradientKind::linear: {
        const double dx = input.gradient_end.x - input.gradient_start.x;
        const double dy = input.gradient_end.y - input.gradient_start.y;
        return std::isfinite(dx) && std::isfinite(dy) && dx * dx + dy * dy > 0.0;
    }
    case detail::PaintGradientKind::radial: return round;
    case detail::PaintGradientKind::focal: {
        if (!round) return false;
        const double u = (input.gradient_end.x - input.gradient_start.x) / radii.width;
        const double v = (input.gradient_end.y - input.gradient_start.y) / radii.height;
        return u * u + v * v < 1.0;
    }
    case detail::PaintGradientKind::conic: return std::isfinite(input.gradient_radius);
    }
    return false;
}

// SkAlphaMul's scale of `value` by a 0..256 fraction.
[[nodiscard]] std::uint32_t antialiased_scale(const std::uint32_t value, const std::int32_t scale256) noexcept {
    return (value * static_cast<std::uint32_t>(scale256)) >> 8U;
}

// A 24.8 fixed-point edge of a device coordinate (SkScalarToFixed, then
// rounded to 1/256).
[[nodiscard]] std::int32_t antialiased_dot8(const float value) noexcept {
    const std::int32_t fixed = static_cast<std::int32_t>(value * 65536.0F);
    return (fixed + 0x80) >> 8;
}

// The antialiased box's coverage plane over `area`.
struct AntialiasedPlane final {
    SkIRect area{};
    std::uint8_t* out{};
};

void antialiased_put(const AntialiasedPlane& plane, const std::int32_t x, const std::int32_t y,
                     const std::int32_t height, const std::uint32_t alpha) noexcept {
    const SkIRect& area = plane.area;
    if (x < area.left() || x >= area.right()) return;
    for (std::int32_t row = std::max(y, area.top()); row < std::min(y + height, area.bottom()); ++row) {
        plane.out[static_cast<std::size_t>(row - area.top()) * static_cast<std::size_t>(area.width()) +
                  static_cast<std::size_t>(x - area.left())] = static_cast<std::uint8_t>(std::min(alpha, 255U));
    }
}

// One row of the box from left_edge to right_edge (24.8) at `alpha`.
void antialiased_scanline(const AntialiasedPlane& plane, const std::int32_t left_edge, const std::int32_t row,
                          const std::int32_t right_edge, const std::uint32_t alpha) noexcept {
    if ((left_edge >> 8) == ((right_edge - 1) >> 8)) {
        antialiased_put(plane, left_edge >> 8, row, 1, antialiased_scale(alpha, right_edge - left_edge));
        return;
    }
    std::int32_t left = left_edge >> 8;
    if ((left_edge & 0xFF) != 0) {
        antialiased_put(plane, left, row, 1, antialiased_scale(alpha, 256 - (left_edge & 0xFF)));
        ++left;
    }
    const std::int32_t right = right_edge >> 8;
    for (std::int32_t x = left; x < right; ++x) antialiased_put(plane, x, row, 1, alpha);
    if ((right_edge & 0xFF) != 0) antialiased_put(plane, right, row, 1, antialiased_scale(alpha, right_edge & 0xFF));
}

// Skia's antialiased rectangle (SkScan::AntiFillRect under a rectangular
// clip, SkScan_Antihair.cpp's antifilldot8): `device` within the whole
// pixels `area`, its edges in 24.8 fixed point, a partial row or column
// covered by its fraction of 256, into `plane` (area.width() bytes a row).
// False when nothing is covered.
[[nodiscard]] bool antialiased_rect_into(SkRect device, const SkIRect& area, std::vector<std::uint8_t>& plane) {
    plane.assign(area_pixels(area), 0U);
    if (!device.intersect(SkRect::Make(area))) return false;
    const std::int32_t left_edge = antialiased_dot8(device.left());
    const std::int32_t top_edge = antialiased_dot8(device.top());
    const std::int32_t right_edge = antialiased_dot8(device.right());
    const std::int32_t bottom_edge = antialiased_dot8(device.bottom());
    if (left_edge >= right_edge || top_edge >= bottom_edge) return false;
    const AntialiasedPlane out{area, plane.data()};
    std::int32_t top = top_edge >> 8;
    if (top == ((bottom_edge - 1) >> 8)) {
        antialiased_scanline(out, left_edge, top, right_edge, static_cast<std::uint32_t>(bottom_edge - top_edge - 1));
        return true;
    }
    if ((top_edge & 0xFF) != 0) {
        antialiased_scanline(out, left_edge, top, right_edge, static_cast<std::uint32_t>(256 - (top_edge & 0xFF)));
        ++top;
    }
    const std::int32_t bottom = bottom_edge >> 8;
    const std::int32_t height = bottom - top;
    if (height > 0) {
        std::int32_t left = left_edge >> 8;
        if (left == ((right_edge - 1) >> 8)) {
            antialiased_put(out, left, top, height, static_cast<std::uint32_t>(right_edge - left_edge - 1));
        } else {
            if ((left_edge & 0xFF) != 0) {
                antialiased_put(out, left, top, height, static_cast<std::uint32_t>(256 - (left_edge & 0xFF)));
                ++left;
            }
            const std::int32_t right = right_edge >> 8;
            for (std::int32_t x = left; x < right; ++x) antialiased_put(out, x, top, height, 255U);
            if ((right_edge & 0xFF) != 0) {
                antialiased_put(out, right, top, height, static_cast<std::uint32_t>(right_edge & 0xFF));
            }
        }
    }
    if ((bottom_edge & 0xFF) != 0) {
        antialiased_scanline(out, left_edge, bottom, right_edge, static_cast<std::uint32_t>(bottom_edge & 0xFF));
    }
    return true;
}

// A coverage view's byte at device (x, y); 0 outside it.
[[nodiscard]] std::uint32_t coverage_at(const stx_skia::kernels::CoverageView& view, const std::int32_t x,
                                        const std::int32_t y) noexcept {
    if (x < view.left || y < view.top || x >= view.left + view.width || y >= view.top + view.height) return 0U;
    return view.pixels[static_cast<std::size_t>(y - view.top) * view.row_bytes + static_cast<std::size_t>(x - view.left)];
}

// gradient: the painter's fill_gradient. The item's box snapped to whole
// device pixels (L-Q8), filled without antialiasing for a linear or conic
// gradient; for a radial or focal one the snapped box is a hard clip and
// the box itself, mapped into the ellipse's space as Skia maps it, is drawn
// antialiased within it; a rounded outline is an antialiased clip around
// either, the two coverages multiplied as Skia's clip blitter merges them.
[[nodiscard]] bool draw_gradient(const FrameKernelInput& input, const FrameTarget& frame_target,
                                 const stx_skia::blit::BlitTarget& target, const double band_top,
                                 const double band_bottom, FrameKernelScratch& scratch) {
    namespace blit = stx_skia::blit;
    namespace kernels = stx_skia::kernels;
    namespace gradient = stx_skia::gradient;
    if (!gradient_takes(input)) return false;
    const std::optional<blit::PixelRect> clip = clip_pixels(input, frame_target, band_top, band_bottom);
    if (!clip) return true;
    const SkRect snapped = snapped_device_rect(input, input.rect);
    const blit::PixelRect area{std::max(static_cast<std::int64_t>(snapped.left()), (*clip).left),
                               std::max(static_cast<std::int64_t>(snapped.top()), (*clip).top),
                               std::min(static_cast<std::int64_t>(snapped.right()), (*clip).right),
                               std::min(static_cast<std::int64_t>(snapped.bottom()), (*clip).bottom)};
    if (area.right <= area.left || area.bottom <= area.top) return true;
    const SkIRect sk_area = sk_pixels(area);
    const std::size_t pixels = area_pixels(sk_area);
    const Rect rect = input.rect;
    const Size radii = gradient_radii(input);
    // A rounded outline: the antialiased clip of its corners, each at most
    // half the shorter side (to_sk_rrect_corners).
    const PaintCornerRadii& corners = input.radii;
    std::optional<kernels::CoverageView> outline{};
    if (corners.top_left > 0.0 || corners.top_right > 0.0 || corners.bottom_right > 0.0 || corners.bottom_left > 0.0) {
        const double limit = std::max(0.0, std::min(rect.width, rect.height) * 0.5);
        const std::array<double, 4> written = corner_array(corners);
        std::array<SkVector, 4> held{};
        for (std::size_t index = 0U; index < held.size(); ++index) {
            const float radius = static_cast<float>(std::clamp(written[index], 0.0, limit));
            held[index] = SkVector::Make(radius, radius);
        }
        SkRRect shape;
        shape.setRectRadii(SkRect::MakeXYWH(static_cast<float>(rect.x), static_cast<float>(rect.y),
                                            static_cast<float>(rect.width), static_cast<float>(rect.height)),
                           held.data());
        scratch.coverage.reserve(pixels, 0U);
        const kernels::GeneratorStatus status =
            kernels::rrect_coverage(device_map(input), shape, kernels::Edges::antialiased, sk_area, scratch.coverage);
        if (status == kernels::GeneratorStatus::nothing) return true;
        if (status != kernels::GeneratorStatus::written) return false;
        outline = scratch.coverage.view();
    }
    // A radial or focal gradient's box, drawn in the ellipse's coordinates
    // (the canvas translated to the centre and scaled by the radii):
    // partial pixels where its device edges are not whole.
    std::optional<kernels::CoverageView> box{};
    if (input.gradient == detail::PaintGradientKind::radial || input.gradient == detail::PaintGradientKind::focal) {
        SkMatrix ellipse = SkMatrix::MakeAll(static_cast<float>(input.map_a), 0.0F, static_cast<float>(input.map_e),
                                             0.0F, static_cast<float>(input.map_d), static_cast<float>(input.map_f),
                                             0.0F, 0.0F, 1.0F);
        ellipse.preTranslate(static_cast<float>(input.gradient_start.x), static_cast<float>(input.gradient_start.y));
        ellipse.preScale(static_cast<float>(radii.width), static_cast<float>(radii.height));
        const Point start = input.gradient_start;
        const SkRect local = SkRect::MakeLTRB(static_cast<float>((rect.x - start.x) / radii.width),
                                              static_cast<float>((rect.y - start.y) / radii.height),
                                              static_cast<float>((rect.right() - start.x) / radii.width),
                                              static_cast<float>((rect.bottom() - start.y) / radii.height));
        const SkRect device = ellipse.mapRect(local);
        const bool whole_edges = device.left() == std::floor(device.left()) &&
                                 device.top() == std::floor(device.top()) &&
                                 device.right() == std::floor(device.right()) &&
                                 device.bottom() == std::floor(device.bottom());
        if (!whole_edges) {
            if (!antialiased_rect_into(device, sk_area, scratch.box)) return true;
            box = kernels::CoverageView{std::span<const std::uint8_t>(scratch.box.data(), scratch.box.size()),
                                        static_cast<std::size_t>(sk_area.width()), sk_area.width(), sk_area.height(),
                                        sk_area.left(), sk_area.top()};
        }
    }
    blit::CoverageSource coverage{};
    if (outline.has_value() && box.has_value()) {
        // Both: the clip's coverage times the box's (SkMulDiv255Round).
        scratch.combined.assign(pixels, 0U);
        const std::size_t width = static_cast<std::size_t>(sk_area.width());
        for (std::int32_t y = sk_area.top(); y < sk_area.bottom(); ++y) {
            for (std::int32_t x = sk_area.left(); x < sk_area.right(); ++x) {
                const std::uint32_t product = coverage_at(*outline, x, y) * coverage_at(*box, x, y) + 128U;
                scratch.combined[static_cast<std::size_t>(y - sk_area.top()) * width +
                                 static_cast<std::size_t>(x - sk_area.left())] =
                    static_cast<std::uint8_t>((product + (product >> 8U)) >> 8U);
            }
        }
        coverage = blit::CoverageSource{std::span<const std::uint8_t>(scratch.combined.data(), pixels),
                                        static_cast<std::uint32_t>(sk_area.width()),
                                        static_cast<std::uint32_t>(sk_area.height()), width, area.left, area.top};
    } else if (outline.has_value()) {
        coverage = kernels::coverage_source(*outline);
    } else if (box.has_value()) {
        coverage = kernels::coverage_source(*box);
    }
    gradient::GradientRow row{};
    row.field = gradient_field(input, radii);
    row.ramp = gradient::Ramp{input.ramp_offsets, input.ramp_samples};
    row.area = area;
    row.coverage = coverage;
    const blit::BlitStatus status = gradient::fill_gradient(target, blit::clip_of_pixels(*clip),
                                                            std::span<const gradient::GradientRow>(&row, 1U));
    return status == blit::BlitStatus::success;
}

// ---- shadows ------------------------------------------------------------

// Whether the shadow kernel takes the item: a map that scales both axes up,
// a finite rectangle that is not empty, a positive finite blur (or none on
// an outer shadow, draw_sharp_shadow; an unblurred inset stays with the
// painter), a finite offset and spread.
[[nodiscard]] bool shadow_takes(const FrameKernelInput& input) noexcept {
    return input.map_a > 0.0 && input.map_d > 0.0 && input.rect.finite() && !input.rect.empty() &&
           std::isfinite(input.shadow_blur) && (input.shadow_blur > 0.0 || (input.shadow_blur == 0.0 && !input.inset)) &&
           std::isfinite(input.shadow_spread) &&
           std::isfinite(input.shadow_offset.x) && std::isfinite(input.shadow_offset.y);
}

// One shadow kernel call: the outer or inset shadow of the item, its shapes
// as frame_shadow.hpp makes them (and the keeper's maker keeps them).
[[nodiscard]] stx_skia::shadow::ShadowStatus shadow_call(const FrameKernelInput& input,
                                                         const stx_skia::blit::BlitTarget& target,
                                                         const stx_skia::blit::BlitClip& clip,
                                                         const SkIRect& clip_bounds, const SkMatrix& matrix,
                                                         stx_skia::shadow::ShadowScratch& scratch) {
    namespace shadow = stx_skia::shadow;
    const ShadowGeometry geometry{input.rect,        input.radii,         input.shadow_offset,
                                  input.shadow_blur, input.shadow_spread, input.inset};
    const DeviceShadow device = device_shadow(geometry, matrix, input.map_a, input.map_d, straight(input.colour));
    switch (device.form) {
    case DeviceShadowForm::none: return shadow::ShadowStatus::nothing;
    case DeviceShadowForm::outer: return shadow::draw_outer_shadow(target, clip, clip_bounds, device.outer, scratch);
    case DeviceShadowForm::inset: return shadow::draw_inset_shadow(target, clip, clip_bounds, device.inset, scratch);
    default: return shadow::ShadowStatus::invalid;
    }
}

// shadow: the painter's draw_box_shadow and draw_inset_box_shadow
// (device_shadow, frame_shadow.hpp, says how). A shadow the keeper keeps
// reaches Generate as a coverage item instead, and is only blended.
// An outer shadow of no blur: Skia draws its rounded rectangle (the item's
// moved by the offset and grown by the spread, each corner grown by the
// spread and held within half the shorter side, as to_sk_rrect holds it)
// unblurred, antialiased and unsnapped, under the canvas map
// (draw_box_shadow). The four corners are the payload's.
[[nodiscard]] bool draw_sharp_shadow(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                                     const stx_skia::blit::BlitClip& clip, const SkIRect& area, const SkMatrix& matrix,
                                     FrameKernelScratch& scratch) {
    const double spread = input.shadow_spread;
    const Rect shadow{input.rect.x + input.shadow_offset.x - spread, input.rect.y + input.shadow_offset.y - spread,
                      input.rect.width + spread * 2.0, input.rect.height + spread * 2.0};
    if (shadow.empty() || !shadow.finite()) return true;
    const double limit = std::max(0.0, std::min(shadow.width, shadow.height) * 0.5);
    const std::array<double, 4> written = corner_array(input.radii);
    std::array<SkVector, 4> corners{};
    for (std::size_t index = 0U; index < corners.size(); ++index) {
        const SkScalar bounded = static_cast<SkScalar>(std::clamp(std::max(0.0, written[index] + spread), 0.0, limit));
        corners[index] = SkVector::Make(bounded, bounded);
    }
    SkRRect own{};
    own.setRectRadii(SkRect::MakeXYWH(static_cast<float>(shadow.x), static_cast<float>(shadow.y),
                                      static_cast<float>(shadow.width), static_cast<float>(shadow.height)),
                     corners.data());
    SkRRect device{};
    if (!own.transform(matrix, &device)) return false;
    const Generated made = device_rrect_coverage(device, nullptr, stx_skia::kernels::Edges::antialiased, area, scratch);
    if (made == Generated::nothing) return true;
    if (made == Generated::refused) return false;
    return blend_scratch(target, clip, scratch, input.colour);
}

[[nodiscard]] bool draw_shadow(const FrameKernelInput& input, const FrameTarget& frame_target,
                               const stx_skia::blit::BlitTarget& target, const double band_top,
                               const double band_bottom, FrameKernelScratch& scratch) {
    namespace shadow = stx_skia::shadow;
    if (!shadow_takes(input)) return false;
    const std::optional<stx_skia::blit::PixelRect> pixels = clip_pixels(input, frame_target, band_top, band_bottom);
    if (!pixels) return true;
    const stx_skia::blit::BlitClip clip = stx_skia::blit::clip_of_pixels(*pixels);
    const SkMatrix matrix = SkMatrix::MakeAll(static_cast<float>(input.map_a), 0.0F, static_cast<float>(input.map_e),
                                              0.0F, static_cast<float>(input.map_d), static_cast<float>(input.map_f),
                                              0.0F, 0.0F, 1.0F);
    if (input.shadow_blur == 0.0) return draw_sharp_shadow(input, target, clip, sk_pixels(*pixels), matrix, scratch);
    // A call that needs more scratch says how much; the inset's second mask
    // may ask again.
    for (int attempt = 0; attempt < 4; ++attempt) {
        const shadow::ShadowStatus status =
            shadow_call(input, target, clip, sk_pixels(*pixels), matrix, scratch.shadow);
        if (status == shadow::ShadowStatus::drawn || status == shadow::ShadowStatus::nothing) return true;
        if (status != shadow::ShadowStatus::scratch_too_small) return false;
        scratch.shadow.reserve(scratch.shadow.needed_pixels(), scratch.shadow.needed_side());
    }
    return false;
}

// The route kind of a paint item, from its kind and payload.
[[nodiscard]] std::optional<FrameRouteKind> route_kind(const detail::PaintList& list,
                                                       const detail::PaintItem& paint) noexcept {
    switch (paint.kind) {
    case detail::PaintItemKind::fill:
        return paint.replaces() ? FrameRouteKind::fill_store : FrameRouteKind::fill_blend;
    case detail::PaintItemKind::pixels: {
        const detail::PixelsPayload& pixels = list.pixels(paint);
        const bool in_place = pixels.source == detail::PixelSource::part_raster && pixels.part_raster &&
                              !pixels.material && pixels.source_region.empty();
        return in_place ? FrameRouteKind::pixels_in_place : FrameRouteKind::pixels_other;
    }
    case detail::PaintItemKind::coverage:
        return FrameRouteKind::coverage_mask;
    case detail::PaintItemKind::shape: {
        const detail::ShapePayload& shape = list.shape(paint);
        switch (shape.geometry.outline) {
        case detail::PaintOutline::rect: return shape.stroked ? FrameRouteKind::rect_stroke : FrameRouteKind::rect_fill;
        case detail::PaintOutline::rounded_rect:
            return shape.stroked ? FrameRouteKind::rounded_rect_stroke : FrameRouteKind::rounded_rect_fill;
        case detail::PaintOutline::line:
            // A filled line draws nothing (fill_geometry).
            if (!shape.stroked) return std::nullopt;
            return FrameRouteKind::line;
        case detail::PaintOutline::path: return shape.stroked ? FrameRouteKind::path_stroke : FrameRouteKind::path_fill;
        default: return std::nullopt;
        }
    }
    case detail::PaintItemKind::gradient: return FrameRouteKind::gradient;
    case detail::PaintItemKind::shadow: return FrameRouteKind::shadow;
    case detail::PaintItemKind::glyphs: return FrameRouteKind::glyphs;
    default: return std::nullopt;
    }
}

// Kept text's coverage (GlyphsPayload::retained): the run coverage the
// painter keeps in the cache (ShapedTextMemo, made by prepare_commands
// before the frame), when it holds this text in this font and was made at
// the draw's scale and phase (run_coverage_fits, the painter's own test in
// draw_retained_text_utf8), placed where the painter places it: the run's
// device origin as the canvas maps it (in float), its whole pixel plus the
// coverage's offset. The source stays empty otherwise, and the run is the
// painter's.
void kept_text_coverage(const detail::GlyphsPayload& glyphs, FrameKernelInput& input) noexcept {
    if (!glyphs.retained || glyphs.prepared || glyphs.degrees != 0.0 ||
        glyphs.orientation != TextOrientation::horizontal) {
        return;
    }
    if (!(input.map_a > 0.0) || input.map_a != input.map_d || !std::isfinite(input.map_e) ||
        !std::isfinite(input.map_f)) {
        return;
    }
    const ShapedTextMemo* const memo = shaped_text_memo(*glyphs.retained);
    if (memo == nullptr) return;
    const std::string_view text(glyphs.text);
    const bool current = !(*memo).engine.expired() && (*memo).font == glyphs.font &&
                         (*memo).text_bytes == text.size() &&
                         (*memo).text_hash == std::hash<std::string_view>{}(text);
    if (!current) return;
    const float scale = static_cast<float>(input.map_a);
    const float device_x = static_cast<float>(glyphs.origin.x) * scale + static_cast<float>(input.map_e);
    const float device_y = static_cast<float>(glyphs.origin.y) * scale + static_cast<float>(input.map_f);
    const text::GlyphRunOrigin placement =
        text::glyph_run_origin(static_cast<double>(device_x), static_cast<double>(device_y));
    const text::GlyphRunCoverage& coverage = (*memo).coverage;
    if (!run_coverage_fits(coverage, (*memo).coverage_scale, (*memo).coverage_phase, static_cast<double>(scale),
                           placement.phase_x)) {
        return;
    }
    input.source = std::span<const std::uint8_t>(coverage.pixels.data(), coverage.pixels.size());
    input.source_width = coverage.width;
    input.source_height = coverage.height;
    input.source_row_bytes = coverage.width;
    input.left = placement.pixel_x + coverage.left;
    input.top = placement.pixel_y + coverage.top;
}

// Whether generate_paint_item draws an item of `kind` and `map` inside a
// transform group: open_own opens one where the map over the picture's
// scale is more than a translation (the same arithmetic as its
// local_transform). Coverage is drawn from its mask with no group
// (draw_coverage).
[[nodiscard]] bool drawn_in_transform_group(const FrameRouteKind kind, const detail::PaintMap& map,
                                            const double picture_scale) noexcept {
    if (kind == FrameRouteKind::coverage_mask || !std::isfinite(picture_scale) || !(picture_scale > 0.0)) return false;
    const double inverse = 1.0 / picture_scale;
    const PaintTransform transform{map.a * inverse, map.b * inverse, map.c * inverse,
                                   map.d * inverse, map.e * inverse, map.f * inverse};
    return !paint_transform_is_translation(transform);
}

// The payload's share of the input, by kind.
void fill_payload(const detail::PaintList& list, const detail::PaintItem& paint, const Point origin,
                  const double picture_scale, FrameKernelInput& input) noexcept {
    switch (paint.kind) {
    case detail::PaintItemKind::fill:
        input.colour = list.fill(paint).color;
        break;
    case detail::PaintItemKind::pixels: {
        const detail::PixelsPayload& pixels = list.pixels(paint);
        // A baked material's raster is composited in place from its box less
        // the outset, at full opacity (draw_baked_surface_material).
        const bool material = pixels.material != nullptr;
        input.opacity = material ? std::uint8_t{255U} : stx_skia::blit::opacity_byte(pixels.opacity);
        input.replaces = paint.replaces();
        input.rect = pixels.destination;
        if (material) {
            input.rect = Rect{pixels.material_box.x - pixels.material_outset,
                              pixels.material_box.y - pixels.material_outset, pixels.destination.width,
                              pixels.destination.height};
        }
        input.left = nearest_device_pixel(input.rect.x, input.map_a, input.map_e);
        input.top = nearest_device_pixel(input.rect.y, input.map_d, input.map_f);
        // A pattern, a region of the raster or no raster (an image, a live
        // surface): no source, the painter's.
        if (!pixels.part_raster || pixels.tiled || !pixels.source_region.empty()) break;
        const PartRaster& raster = *pixels.part_raster;
        input.source = raster.pixels();
        input.source_width = raster.extent().width;
        input.source_height = raster.extent().height;
        input.source_row_bytes = raster.row_bytes();
        input.solid = paint.solid() || raster.opaque();
        const PartRasterInterior interior = raster.opaque_interior();
        input.interior = FramePixelRect{interior.left, interior.top, interior.right, interior.bottom};
        // One raster pixel per device pixel: the raster made at the
        // picture's scale, and drawn in place or stretched over exactly its
        // own size once its corners land on device pixels
        // (composite_part_scaled then blends it unscaled). Any other is
        // resampled, which the kernels do not do.
        const bool scale_matches = std::fabs(raster.scale().value - picture_scale) <= 1.0e-9;
        const std::int64_t right = nearest_device_pixel(input.rect.right(), input.map_a, input.map_e);
        const std::int64_t bottom = nearest_device_pixel(input.rect.bottom(), input.map_d, input.map_f);
        const bool own_size = material || pixels.in_place ||
                              (right - input.left == static_cast<std::int64_t>(input.source_width) &&
                               bottom - input.top == static_cast<std::int64_t>(input.source_height));
        input.one_to_one = scale_matches && own_size;
        break;
    }
    case detail::PaintItemKind::coverage: {
        const detail::CoveragePayload& coverage = list.coverage(paint);
        input.colour = coverage.color;
        input.left = std::llround(coverage.origin.x + paint.map.e + origin.x);
        input.top = std::llround(coverage.origin.y + paint.map.f + origin.y);
        if (!coverage.mask) break;
        const detail::CoverageMask& mask = *coverage.mask;
        input.source = std::span<const std::uint8_t>(mask.coverage.data(), mask.coverage.size());
        input.source_width = static_cast<std::uint32_t>(std::max(mask.width, 0));
        input.source_height = static_cast<std::uint32_t>(std::max(mask.height, 0));
        input.source_row_bytes = static_cast<std::size_t>(std::max(mask.stride, 0));
        break;
    }
    case detail::PaintItemKind::shape: {
        const detail::ShapePayload& shape = list.shape(paint);
        const detail::PaintGeometry& geometry = shape.geometry;
        input.colour = shape.color;
        input.rect = geometry.rect;
        input.radii = geometry.radii;
        input.from = geometry.from;
        input.to = geometry.to;
        input.verbs = std::span<const PaintPathVerb>(geometry.verbs.data(), geometry.verbs.size());
        input.points = std::span<const Point>(geometry.points.data(), geometry.points.size());
        input.fill_rule = geometry.fill_rule;
        input.stroke = shape.stroke;
        break;
    }
    case detail::PaintItemKind::gradient: {
        const detail::GradientPayload& gradient = list.gradient(paint);
        const detail::PaintGeometry& geometry = gradient.geometry;
        input.rect = geometry.rect;
        input.radii = geometry.radii;
        input.verbs = std::span<const PaintPathVerb>(geometry.verbs.data(), geometry.verbs.size());
        input.points = std::span<const Point>(geometry.points.data(), geometry.points.size());
        input.fill_rule = geometry.fill_rule;
        input.gradient = gradient.gradient;
        input.gradient_start = gradient.start;
        input.gradient_end = gradient.end;
        input.gradient_radius = gradient.radius;
        input.gradient_radii = gradient.radii;
        input.focal_radius = gradient.focal_radius;
        input.spread = gradient.spread;
        input.stops = std::span<const GradientStop>(gradient.stops.data(), gradient.stops.size());
        if (gradient.ramp) {
            const detail::GradientRamp& ramp = *gradient.ramp;
            input.ramp_offsets = std::span<const float>(ramp.offsets.data(), ramp.offsets.size());
            input.ramp_samples = std::span<const std::uint32_t>(ramp.samples.data(), ramp.samples.size());
        }
        break;
    }
    case detail::PaintItemKind::shadow: {
        const detail::ShadowPayload& shadow = list.shadow(paint);
        input.rect = shadow.rect;
        input.radii = shadow.radii;
        input.shadow_offset = shadow.offset;
        input.shadow_blur = shadow.blur;
        input.shadow_spread = shadow.spread;
        input.colour = shadow.color;
        input.inset = shadow.inset;
        break;
    }
    case detail::PaintItemKind::glyphs: {
        const detail::GlyphsPayload& glyphs = list.glyphs(paint);
        input.colour = glyphs.color;
        input.from = glyphs.origin;
        input.rect = glyphs.rect;
        kept_text_coverage(glyphs, input);
        break;
    }
    default:
        break;
    }
}

} // namespace

bool frame_kernel_input(const FrameBatchItem& item, const double batch_scale, FrameKernelInput& input) noexcept {
    if (item.kind != FrameBatchItemKind::paint_item || item.chunk == nullptr) return false;
    const detail::PaintList& list = (*item.chunk).paint_list();
    if (item.paint_index >= list.size()) return false;
    const detail::PaintItem& paint = list.item(item.paint_index);
    const std::optional<FrameRouteKind> kind = route_kind(list, paint);
    if (!kind) return false;
    input = FrameKernelInput{};
    input.kind = *kind;
    input.plane = paint.plane;
    input.axis_aligned = paint.map.axis_aligned();
    input.shaped_clip = paint.clip_shape != detail::no_paint_index;
    const Point origin = picture_origin(item, batch_scale);
    input.map_a = paint.map.a;
    input.map_d = paint.map.d;
    input.map_e = paint.map.e + origin.x;
    input.map_f = paint.map.f + origin.y;
    input.transformed = drawn_in_transform_group(*kind, paint.map, batch_scale * item.frame.scale);
    input.box = Rect{paint.box.x + origin.x, paint.box.y + origin.y, paint.box.width, paint.box.height};
    const Rect batch_clip{item.clip.x * batch_scale, item.clip.y * batch_scale, item.clip.width * batch_scale,
                          item.clip.height * batch_scale};
    const Rect own_clip{paint.clip.x + origin.x, paint.clip.y + origin.y, paint.clip.width, paint.clip.height};
    input.clip = intersection(batch_clip, own_clip);
    fill_payload(list, paint, origin, batch_scale * item.frame.scale, input);
    return true;
}

bool frame_kernel_takes(const FrameKernelInput& input) noexcept {
    if (!input.axis_aligned || input.shaped_clip) return false;
    if (!std::isfinite(input.map_a) || !std::isfinite(input.map_d) || !std::isfinite(input.map_e) ||
        !std::isfinite(input.map_f) || input.map_a == 0.0 || input.map_d == 0.0) {
        return false;
    }
    switch (input.kind) {
    case FrameRouteKind::fill_store:
    case FrameRouteKind::fill_blend:
        return true;
    case FrameRouteKind::pixels_in_place:
    case FrameRouteKind::pixels_other: {
        // A part raster (a material's bake among them) at one raster pixel
        // per device pixel, on the device pixel nearest its origin as
        // composite_part puts it.
        if (input.source.empty() || !input.one_to_one) return false;
        if (!input.transformed) return true;
        // Inside a transform group Skia draws it (and redraws a material):
        // one to one only for a plain raster under a unit map on whole
        // device pixels (a kept product in a picture of another scale).
        return input.kind == FrameRouteKind::pixels_in_place && input.map_a == 1.0 && input.map_d == 1.0 &&
               whole_pixel(input.rect.x + input.map_e) && whole_pixel(input.rect.y + input.map_f);
    }
    case FrameRouteKind::coverage_mask: {
        if (input.map_a != 1.0 || input.map_d != 1.0) return false;
        if (input.source_width == 0U || input.source_height == 0U || input.source_row_bytes < input.source_width) {
            return false;
        }
        const std::size_t needed = input.source_row_bytes * static_cast<std::size_t>(input.source_height);
        return input.source.size() >= needed;
    }
    case FrameRouteKind::rect_fill:
    case FrameRouteKind::rounded_rect_fill:
    case FrameRouteKind::rounded_rect_stroke:
    case FrameRouteKind::path_fill:
        return true;
    case FrameRouteKind::rect_stroke:
        // A stroke of no width is the painter's hairline rectangle.
        return std::isfinite(input.stroke.width) && input.stroke.width > 0.0;
    case FrameRouteKind::line:
        // A hairline Skia draws at partial coverage (narrower than a device
        // pixel) is the painter's.
        return !hairline_stroke(input, input.stroke.width) || exact_hairline(input, input.stroke.width);
    case FrameRouteKind::path_stroke:
        // A valid trim (cut in the core, as the painter cuts it) and no
        // hairline (no generator draws a hairline path).
        return valid_stroke_trim(input.stroke.trim) && !hairline_stroke(input, input.stroke.width);
    case FrameRouteKind::gradient:
        return gradient_takes(input);
    case FrameRouteKind::shadow:
        return shadow_takes(input);
    case FrameRouteKind::glyphs: {
        // Kept text whose coverage was found current (kept_text_coverage);
        // any other run is the painter's.
        if (input.source.empty() || input.source_width == 0U || input.source_height == 0U ||
            input.source_row_bytes < input.source_width) {
            return false;
        }
        const std::size_t needed = input.source_row_bytes * static_cast<std::size_t>(input.source_height);
        return input.source.size() >= needed;
    }
    default:
        return false;
    }
}

FramePixelRect frame_kernel_area(const FrameKernelInput& input, const FrameTarget& target) noexcept {
    const Rect box = input.box;
    const Rect clip = input.clip;
    FramePixelRect area{};
    if (!box.finite() || !clip.finite() || box.empty() || clip.empty()) return area;
    const double left = std::max({std::floor(box.x) - 1.0, std::floor(clip.x), 0.0});
    const double top = std::max({std::floor(box.y) - 1.0, std::floor(clip.y), 0.0});
    const double right = std::min({std::ceil(box.right()) + 1.0, std::ceil(clip.right()), static_cast<double>(target.width)});
    const double bottom =
        std::min({std::ceil(box.bottom()) + 1.0, std::ceil(clip.bottom()), static_cast<double>(target.height)});
    if (!(right > left) || !(bottom > top)) return area;
    area.left = static_cast<std::int64_t>(left);
    area.top = static_cast<std::int64_t>(top);
    area.right = static_cast<std::int64_t>(right);
    area.bottom = static_cast<std::int64_t>(bottom);
    return area;
}

bool draw_frame_kernel_input(const FrameKernelInput& input, const FrameTarget& frame_target, const double band_top,
                             const double band_bottom, FrameKernelScratch& scratch) {
    const std::size_t index = static_cast<std::size_t>(input.kind);
    if (index >= frame_route_kind_count || !frame_kernel_written[index]) return false;
    const stx_skia::blit::BlitTarget target{frame_target.pixels, frame_target.row_bytes, frame_target.width,
                                            frame_target.height, frame_target.opaque};
    // A blend in a colour of no alpha changes no pixel: drawn, as nothing
    // (the painter's canvas drops it too, SkPaint::nothingToDraw).
    if (blends_nothing(input)) return true;
    // The kinds the painter's own composites draw, under their clip.
    if (input.kind == FrameRouteKind::pixels_in_place || input.kind == FrameRouteKind::pixels_other ||
        input.kind == FrameRouteKind::coverage_mask || input.kind == FrameRouteKind::glyphs) {
        const std::optional<stx_skia::blit::BlitClip> clip = composite_clip(input, frame_target, band_top, band_bottom);
        // Nothing of it within the target and its clip: drawn, as nothing.
        if (!clip) return true;
        if (input.kind == FrameRouteKind::pixels_in_place || input.kind == FrameRouteKind::pixels_other) {
            return draw_pixels(input, target, *clip);
        }
        if (input.kind == FrameRouteKind::coverage_mask) return draw_mask(input, target, *clip);
        return draw_glyphs(input, target, *clip);
    }
    const std::optional<stx_skia::blit::BlitClip> clip = blit_clip(input, frame_target, band_top, band_bottom);
    // Nothing of it within the target and its clip: drawn, as nothing.
    if (!clip) return true;
    switch (input.kind) {
    case FrameRouteKind::fill_store: return draw_fill_store(input, target, *clip);
    case FrameRouteKind::gradient: return draw_gradient(input, frame_target, target, band_top, band_bottom, scratch);
    case FrameRouteKind::shadow: return draw_shadow(input, frame_target, target, band_top, band_bottom, scratch);
    default: break;
    }
    const std::optional<SkIRect> area = coverage_area(input, frame_target, band_top, band_bottom);
    if (!area) return true;
    switch (input.kind) {
    case FrameRouteKind::fill_blend: return draw_fill_blend(input, target, *clip, *area, scratch);
    case FrameRouteKind::rect_fill: return draw_rect_fill(input, target, *clip, *area, scratch);
    case FrameRouteKind::rounded_rect_fill: return draw_rounded_rect_fill(input, target, *clip, *area, scratch);
    case FrameRouteKind::rect_stroke: return draw_rect_stroke(input, target, *clip, *area, scratch);
    case FrameRouteKind::rounded_rect_stroke: return draw_rounded_rect_stroke(input, target, *clip, *area, scratch);
    case FrameRouteKind::line: return draw_line(input, target, *clip, *area, scratch);
    case FrameRouteKind::path_fill: return draw_path_fill(input, target, *clip, *area, scratch);
    case FrameRouteKind::path_stroke: return draw_path_stroke(input, target, *clip, *area, scratch);
    default: return false;
    }
}

} // namespace gui_forms::render::frame
