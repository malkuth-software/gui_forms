#include "../../core/collections/array.hpp"
#include "frame_kernel.hpp"
#include "stxlib/require.hpp"
#include "frame_image_painter.hpp"
#include "frame_kernel_scratch.hpp"
#include "frame_shadow.hpp"

#include "../../core/damage/device_damage/device_damage.hpp"
#include "../../core/display/chunk/display_chunk.hpp"
#include "../../core/types/painter/text_turn.hpp"
#include "../skia/raster/retained_products.hpp"
#include "../skia/raster/skia_map_scale.hpp"
#include "../skia/raster/skia_paint_path.hpp"
#include "../text/glyph_run/glyph_run_raster.hpp"
#include "gui_forms/types/part_raster/part_raster.hpp"
#include "stxlib/rounding.hpp"

#include "stx_skia/blit_kernels.hpp"
#include "stx_skia/draw_kernels.hpp"
#include "stx_skia/glyph_kernels.hpp"
#include "stx_skia/gradient_kernels.hpp"
#include "stx_skia/shadow_kernels.hpp"

#include "include/core/SkColor.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkPoint.h"
#include "include/core/SkRRect.h"
#include "include/core/SkRect.h"
#include "include/core/SkSpan.h"

#include <stxlib/math.hpp>
#include <stxlib/require.hpp>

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
    if (!std::isfinite(device)) {
        return 0;
    }
    return stxlib::round_to_i64_saturated(static_cast<double>(device));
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
    if (!(right > left) || !(bottom > top)) {
        return Rect{};
    }
    const Rect overlap{left, top, right - left, bottom - top};
    return overlap;
}

[[nodiscard]] Rect outset_rect(const Rect rect, const double amount) noexcept {
    const Rect result{rect.x - amount, rect.y - amount, rect.width + amount * 2.0, rect.height + amount * 2.0};
    return result;
}

[[nodiscard]] SkRect sk_rect(const Rect rect) noexcept {
    return SkRect::MakeXYWH(static_cast<SkScalar>(rect.x), static_cast<SkScalar>(rect.y),
                            static_cast<SkScalar>(rect.width), static_cast<SkScalar>(rect.height));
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

// The item's shaped clip coverage as the blitters read it (present only
// when frame_kernel_takes found it whole).
[[nodiscard]] std::optional<stx_skia::blit::CoverageClipView> shaped_clip_view(const FrameKernelInput& input) noexcept {
    if (input.clip_coverage.empty()) {
        return std::nullopt;
    }
    const stx_skia::blit::CoverageClipView view{input.clip_coverage, input.clip_width, input.clip_height,
                                                input.clip_left, input.clip_top};
    return view;
}

// A clip of whole pixels, under the item's shaped clip when it has one.
[[nodiscard]] stx_skia::blit::BlitClip pixel_clip(const FrameKernelInput& input,
                                                  const stx_skia::blit::PixelRect& pixels) noexcept {
    const std::optional<stx_skia::blit::CoverageClipView> mask = shaped_clip_view(input);
    if (mask) {
        return stx_skia::blit::clip_of_coverage(pixels, *mask);
    }
    return stx_skia::blit::clip_of_pixels(pixels);
}

// The blit clip: the input's clip, snapped to whole pixels as the painter's
// is, within the target and the band, under its shaped clip.
[[nodiscard]] std::optional<stx_skia::blit::BlitClip> blit_clip(const FrameKernelInput& input, const FrameTarget& target,
                                                               const double band_top, const double band_bottom) {
    const double left = std::max(snapped_clip_edge(input.clip.x), 0.0);
    const double top = std::max({snapped_clip_edge(input.clip.y), band_top, 0.0});
    const double right = std::min(snapped_clip_edge(input.clip.right()), static_cast<double>(target.width));
    const double bottom =
        std::min({snapped_clip_edge(input.clip.bottom()), band_bottom, static_cast<double>(target.height)});
    if (!(right > left) || !(bottom > top)) {
        return std::nullopt;
    }
    stx_skia::blit::ClipShape shape{};
    shape.rect = stx_skia::blit::ClipArea{left, top, right - left, bottom - top};
    shape.mask = shaped_clip_view(input);
    return stx_skia::blit::clip_of_shape(shape);
}

// Whether the composites clip `input` to its shaped clip's rounded outline
// itself (composite_clip, as the painter's composites keep a rounded clip:
// one, not nested, under a map that scales up), needing no coverage.
[[nodiscard]] bool analytic_rounded_clip(const FrameKernelInput& input) noexcept {
    const detail::PaintMap& map = input.clip_map;
    return input.shaped_clip && input.clip_geometry && !input.clip_nested &&
           input.clip_outline == detail::PaintOutline::rounded_rect && map.b == 0.0 && map.c == 0.0 && map.a > 0.0 &&
           map.d > 0.0;
}

// The composite clip: the input's clip as it is, fractional, within the
// target and the band. The painter's own composites (text, part rasters,
// coverage drawn as one) clip antialiased to the device clip's fractional
// edges (TextCompositeClip, which composite_text_coverage and
// composite_part_raster read), not to the snapped pixels of its canvas
// clip. Inside a transform group (FrameKernelInput::transformed) the
// composites give way to Skia's draws, whose clip is snapped: there it is
// the blit clip. So too for every composite kind in a scaled picture, which
// the painter draws under the frame's scaling group (open_chunk_scope): a
// raster (a material's bake, by Skia's drawImage there), a coverage mask
// and kept text.
[[nodiscard]] std::optional<stx_skia::blit::BlitClip> composite_clip(const FrameKernelInput& input,
                                                                    const FrameTarget& target, const double band_top,
                                                                    const double band_bottom) {
    if (input.transformed || input.scaled_frame) {
        return blit_clip(input, target, band_top, band_bottom);
    }
    double left = std::max(input.clip.x, 0.0);
    double top = std::max({input.clip.y, band_top, 0.0});
    double right = std::min(input.clip.right(), static_cast<double>(target.width));
    double bottom = std::min({input.clip.bottom(), band_bottom, static_cast<double>(target.height)});
    stx_skia::blit::ClipShape shape{};
    shape.mask = shaped_clip_view(input);
    // A rounded clip, as the composites keep it (SkiaRaster's
    // clip_rounded_rect_corners): its device rectangle rounded by its
    // largest radius, the rectangle clip cut to it.
    const detail::PaintMap& map = input.clip_map;
    if (analytic_rounded_clip(input)) {
        const SkRect device = SkRect::MakeXYWH(
            static_cast<SkScalar>(input.clip_rect.x * map.a + map.e), static_cast<SkScalar>(input.clip_rect.y * map.d + map.f),
            static_cast<SkScalar>(input.clip_rect.width * map.a), static_cast<SkScalar>(input.clip_rect.height * map.d));
        const PaintCornerRadii& radii = input.clip_radii;
        const double largest =
            std::max(std::max(radii.top_left, radii.top_right), std::max(radii.bottom_right, radii.bottom_left));
        shape.mask.reset();
        shape.rounded = stx_skia::blit::RoundedClipArea{
            stx_skia::blit::ClipArea{static_cast<double>(device.x()), static_cast<double>(device.y()),
                                     static_cast<double>(device.width()), static_cast<double>(device.height())},
            std::max(0.0, largest) * map.a};
        left = std::max(left, static_cast<double>(device.left()));
        top = std::max(top, static_cast<double>(device.top()));
        right = std::min(right, static_cast<double>(device.right()));
        bottom = std::min(bottom, static_cast<double>(device.bottom()));
    }
    if (!(right > left) || !(bottom > top)) {
        return std::nullopt;
    }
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
    if (area.empty()) {
        return std::nullopt;
    }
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
    const stx_skia::kernels::CoverageView view = scratch.coverage.view();
    stx_skia::blit::CoverageRow row{};
    row.coverage = stx_skia::kernels::coverage_source(view);
    row.colour = straight(colour);
    // The runs the generator filled whole, blended without reading them,
    // and for a generation for the blend the bytes it wrote.
    row.full = view.full;
    row.extents = view.extents;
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
    // scratch_too_small and invalid: the generator drew nothing it can stand by,
    // so the item is refused.
    default: return Generated::refused;
    }
}

// A rounded rectangle (or a ring of two) in device pixels under the
// identity, antialiased; `inner` empty for a plain one. For the blend
// (CoverageUse::blend) only blend_scratch may read the coverage.
[[nodiscard]] Generated device_rrect_coverage(const SkRRect& outer, const SkRRect* const inner,
                                              const stx_skia::kernels::Edges edges, const SkIRect& area,
                                              FrameKernelScratch& scratch,
                                              const stx_skia::kernels::CoverageUse use =
                                                  stx_skia::kernels::CoverageUse::blend) {
    if (scratch.coverage.area_capacity() < area_pixels(area)) {
        scratch.coverage.reserve(area_pixels(area), 0U);
    }
    const stx_skia::kernels::DeviceMap identity = stx_skia::kernels::identity_map();
    stx_skia::kernels::GeneratorStatus status = stx_skia::kernels::GeneratorStatus::invalid;
    if (inner != nullptr) {
        status = stx_skia::kernels::drrect_coverage(identity, outer, *inner, area, scratch.coverage, use);
    } else {
        status = stx_skia::kernels::rrect_coverage(identity, outer, edges, area, scratch.coverage, use);
    }
    return generated(status);
}

// A path's coverage under `map`, its scratch grown for its points. The
// path reaches the converter only as stx_skia's DevicePath, so a point the
// map sends past the device limit refuses the item. For the blend
// (CoverageUse::blend, the default) only blend_scratch may read the
// coverage; a clip mask takes the plane.
[[nodiscard]] Generated mapped_path_coverage(const stx_skia::kernels::DeviceMap& map, const SkPath& path,
                                             const SkIRect& area, FrameKernelScratch& scratch,
                                             const stx_skia::kernels::CoverageUse use =
                                                 stx_skia::kernels::CoverageUse::blend) {
    const std::size_t points = static_cast<std::size_t>(std::max(path.countPoints(), 0));
    scratch.coverage.reserve(area_pixels(area), points);
    const stx_skia::kernels::MappedPath device = stx_skia::kernels::device_path(map, path, scratch.coverage);
    if (device.status != stx_skia::kernels::GeneratorStatus::written) {
        return generated(device.status);
    }
    const stx_skia::kernels::GeneratorStatus status = stx_skia::kernels::path_coverage(
        device.path, stx_skia::kernels::Edges::antialiased, area, scratch.coverage, use);
    return generated(status);
}

// Whether Skia draws a stroke `width` wide as a hairline (SkDrawTreatAsHairline: an antialiased
// stroke whose width maps to at most one pixel along both axes).
[[nodiscard]] bool hairline_stroke(const FrameKernelInput& input, const double width) noexcept {
    const double across = std::fabs(width * input.map_a);
    const double down = std::fabs(width * input.map_d);
    return width == 0.0 || (across <= 1.0 && down <= 1.0);
}

// The colour Skia draws a hairline `width` wide in (SkDraw::drawPath under
// SkDrawTreatAsHairline): as it is for a width of 0, else its alpha scaled
// by the width's coverage, the mean of its mapped lengths, in float and
// truncated to 1/256 as Skia scales it.
[[nodiscard]] Color hairline_colour(const FrameKernelInput& input, const double width, Color colour) noexcept {
    if (width == 0.0) {
        return colour;
    }
    const float across = std::fabs(static_cast<float>(width) * static_cast<float>(input.map_a));
    const float down = std::fabs(static_cast<float>(width) * static_cast<float>(input.map_d));
    const float coverage = (across + down) * 0.5F;
    if (coverage == 1.0F) {
        return colour;
    }
    const std::uint32_t scale = static_cast<std::uint32_t>(coverage * 256.0F);
    colour.alpha = static_cast<std::uint8_t>((static_cast<std::uint32_t>(colour.alpha) * scale) >> 8U);
    return colour;
}

// Whether a path stroke Skia draws as a hairline is one the line kernel
// draws segment by segment as Skia's hairline path does (SkScan::AntiHairPath
// with butt caps): straight edges only, no dash and no trim.
[[nodiscard]] bool straight_hairline_path(const FrameKernelInput& input) noexcept {
    if (input.stroke.cap != StrokeCap::butt || input.stroke.dash_count != 0U ||
        !stroke_trim_keeps_whole(input.stroke.trim)) {
        return false;
    }
    for (const PaintPathVerb verb : input.verbs) {
        if (verb != PaintPathVerb::move_to && verb != PaintPathVerb::line_to && verb != PaintPathVerb::close) {
            return false;
        }
    }
    return true;
}

// Skia's resolution scale for stroking under the map
// (SkMatrixPriv::ComputeResScaleForStroking of a scale and translation).
[[nodiscard]] float stroke_resolution(const FrameKernelInput& input) noexcept {
    const float across = std::fabs(static_cast<float>(input.map_a));
    const float down = std::fabs(static_cast<float>(input.map_d));
    const float scale = std::max(across, down);
    if (!std::isfinite(scale) || !(scale > 0.0F)) {
        return 1.0F;
    }
    return scale;
}

[[nodiscard]] SkPaint::Join sk_join(const StrokeJoin join) noexcept {
    switch (join) {
    case StrokeJoin::round: return SkPaint::kRound_Join;
    case StrokeJoin::bevel: return SkPaint::kBevel_Join;
    // miter, and a join outside the enumeration, are Skia's miter join.
    default: return SkPaint::kMiter_Join;
    }
}

[[nodiscard]] SkPaint::Cap sk_cap(const StrokeCap cap) noexcept {
    switch (cap) {
    case StrokeCap::round: return SkPaint::kRound_Cap;
    case StrokeCap::square: return SkPaint::kSquare_Cap;
    // butt, and a cap outside the enumeration, are Skia's butt cap.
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
        return input.colour.alpha == 0U || input.text_state == FrameTextState::blank;
    // Stores, pixels, gradients and the rest draw something whatever a color's
    // alpha: never skipped as blank.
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
    if (!(right > left) || !(bottom > top)) {
        return true;
    }
    stx_skia::blit::ScaledStoreRow row{};
    row.rect = stx_skia::blit::FixedRect{stxlib::round_to_i64_saturated(left * 256.0),
                                         stxlib::round_to_i64_saturated(top * 256.0),
                                         stxlib::round_to_i64_saturated(right * 256.0),
                                         stxlib::round_to_i64_saturated(bottom * 256.0)};
    row.pixel = stx_skia::blit::premultiplied_word(straight(input.colour));
    const stx_skia::blit::BlitStatus status =
        stx_skia::blit::store_scaled(target, clip, std::span<const stx_skia::blit::ScaledStoreRow>(&row, 1U));
    return status == stx_skia::blit::BlitStatus::success;
}

// A device rectangle of whole pixels drawn in a colour: stored when the
// colour is opaque, else blended at full coverage within `area` (Skia's
// rectangle without antialiasing covers the pixels between its whole edges;
// blend_colour blends them as blend_coverage blends a coverage of 255, with
// no coverage made).
[[nodiscard]] bool draw_device_rect(const SkRect& device, const Color colour, const stx_skia::blit::BlitTarget& target,
                                    const stx_skia::blit::BlitClip& clip, const SkIRect& area) {
    if (device.isEmpty()) {
        return true;
    }
    if (colour.alpha == 255U) {
        stx_skia::blit::ScaledStoreRow row{};
        row.rect = stx_skia::blit::FixedRect{
            stxlib::round_to_i64_saturated(static_cast<double>(device.left()) * 256.0),
            stxlib::round_to_i64_saturated(static_cast<double>(device.top()) * 256.0),
            stxlib::round_to_i64_saturated(static_cast<double>(device.right()) * 256.0),
            stxlib::round_to_i64_saturated(static_cast<double>(device.bottom()) * 256.0)};
        row.pixel = stx_skia::blit::premultiplied_word(straight(colour));
        const stx_skia::blit::BlitStatus status =
            stx_skia::blit::store_scaled(target, clip, std::span<const stx_skia::blit::ScaledStoreRow>(&row, 1U));
        return status == stx_skia::blit::BlitStatus::success;
    }
    const SkIRect pixels = device.round();
    SkIRect covered = pixels;
    if (!covered.intersect(area)) {
        return true;
    }
    stx_skia::blit::ColourRow row{};
    row.rect = stx_skia::blit::PixelRect{covered.left(), covered.top(), covered.right(), covered.bottom()};
    row.colour = straight(colour);
    const stx_skia::blit::BlitStatus status =
        stx_skia::blit::blend_colour(target, clip, std::span<const stx_skia::blit::ColourRow>(&row, 1U));
    return status == stx_skia::blit::BlitStatus::success;
}

[[nodiscard]] bool draw_fill_blend(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                                   const stx_skia::blit::BlitClip& clip, const SkIRect& area) {
    // The box is the fill, pixel aligned (the default fills it as
    // fill_rect, which snaps to the same edges).
    const Rect box = input.box;
    const SkRect device = SkRect::MakeLTRB(static_cast<SkScalar>(detail::snap_device_edge(box.x)),
                                           static_cast<SkScalar>(detail::snap_device_edge(box.y)),
                                           static_cast<SkScalar>(detail::snap_device_edge(box.right())),
                                           static_cast<SkScalar>(detail::snap_device_edge(box.bottom())));
    return draw_device_rect(device, input.colour, target, clip, area);
}

// The device pixels a part raster's corners land on (composite_part_scaled
// maps both in float and takes the nearest pixels): its first pixel's, and
// past its last; empty when they cross.
[[nodiscard]] FramePixelRect shown_pixels(const FrameKernelInput& input) noexcept {
    const FramePixelRect shown{nearest_device_pixel(input.rect.x, input.map_a, input.map_e),
                               nearest_device_pixel(input.rect.y, input.map_d, input.map_f),
                               nearest_device_pixel(input.rect.x + input.own_size.width, input.map_a, input.map_e),
                               nearest_device_pixel(input.rect.y + input.own_size.height, input.map_d, input.map_f)};
    return shown;
}

// A part raster stretched over its corners' device pixels, sampled as the
// painter's shared composite samples it (composite_part_scaled: each device
// pixel's centre bilinearly, 8-bit weights, transparent beyond the edges).
[[nodiscard]] bool draw_pixels_scaled(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                                      const stx_skia::blit::BlitClip& clip) {
    const FramePixelRect shown = shown_pixels(input);
    if (shown.empty()) {
        return true;
    }
    stx_skia::blit::ScaledPixelsRow row{};
    row.source = stx_skia::blit::PixelSource{input.source, input.source_width, input.source_height,
                                             input.source_row_bytes};
    row.left = shown.left;
    row.top = shown.top;
    row.shown_width = static_cast<std::uint32_t>(shown.right - shown.left);
    row.shown_height = static_cast<std::uint32_t>(shown.bottom - shown.top);
    row.opacity = input.opacity;
    const stx_skia::blit::BlitStatus status =
        stx_skia::blit::blend_pixels_scaled(target, clip, std::span<const stx_skia::blit::ScaledPixelsRow>(&row, 1U));
    return status == stx_skia::blit::BlitStatus::success;
}

// Skia's linear sampling along one axis of a raster drawn over [first,
// first + count) device pixels: for each, the two source pixels its centre
// falls between (clamped to the raster, as an image shader clamps) and the
// second's weight. `own_origin` and `own_extent` are the raster's own
// rectangle along the axis, `scale` and `offset` the map's, `source` the
// raster's pixels along it.
// Inside a transform group, a plain raster Skia draws one to one: in place
// under a unit map on whole device pixels (a kept product in a picture of
// another scale).
[[nodiscard]] bool unit_map_raster(const FrameKernelInput& input) noexcept {
    return input.one_to_one && input.kind == FrameRouteKind::pixels_in_place && input.map_a == 1.0 &&
           input.map_d == 1.0 && whole_pixel(input.rect.x + input.map_e) && whole_pixel(input.rect.y + input.map_f);
}

// Pixels planned for the image painter (FrameKernelInput::image_plan) are
// its; a part raster stretched outside a transform group is sampled as the
// compositor samples it (composite_part_scaled).
[[nodiscard]] bool draw_pixels(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                               const stx_skia::blit::BlitClip& clip, FrameKernelScratch& scratch) {
    if (!input.image_plan.planned) {
        if (input.one_to_one || input.transformed) {
            return false;
        }
        return draw_pixels_scaled(input, target, clip);
    }
    FrameImageView source{};
    source.pixels = input.source;
    source.width = input.source_width;
    source.height = input.source_height;
    source.row_bytes = input.source_row_bytes;
    source.solid = input.solid;
    source.solid_interior =
        stx_skia::blit::PixelRect{input.interior.left, input.interior.top, input.interior.right, input.interior.bottom};
    return paint_frame_image(source, input.image_plan, input.opacity, input.replaces, target, clip, scratch.image);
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
                                  const stx_skia::blit::BlitClip& clip, const SkIRect& area) {
    if (!input.rect.finite()) {
        return true;
    }
    const SkRect device = snapped_device_rect(input, input.rect);
    return draw_device_rect(device, input.colour, target, clip, area);
}

// A device rounded rectangle's antialiased coverage over `area`, made and
// blended in `colour`.
[[nodiscard]] bool draw_rrect_area(const SkRRect& shape, const Color colour, const stx_skia::blit::BlitTarget& target,
                                   const stx_skia::blit::BlitClip& clip, const SkIRect& area,
                                   FrameKernelScratch& scratch) {
    const Generated made = device_rrect_coverage(shape, nullptr, stx_skia::kernels::Edges::antialiased, area, scratch);
    if (made == Generated::nothing) {
        return true;
    }
    if (made == Generated::refused) {
        return false;
    }
    return blend_scratch(target, clip, scratch, colour);
}

// fill_rounded_rect_corners: the bounds snap, each corner held to half the
// shorter side (in own units, then in device pixels), antialiased.
[[nodiscard]] bool draw_rounded_rect_fill(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                                          const stx_skia::blit::BlitClip& clip, const SkIRect& area,
                                          FrameKernelScratch& scratch) {
    const Rect rect = input.rect;
    if (rect.empty() || !rect.finite()) {
        return true;
    }
    const SkRect device = snapped_device_rect(input, rect);
    const double limit = std::max(0.0, std::min(rect.width, rect.height) * 0.5);
    const std::array<double, 4> written = corner_array(input.radii);
    std::array<SkVector, 4> corners{};
    for (std::size_t index = 0U; index < corners.size(); ++index) {
        corners[index] = device_radius(input, std::clamp(written[index], 0.0, limit), device);
    }
    SkRRect shape{};
    shape.setRectRadii(device, corners.data());
    // The rows clear of the corners are whole (rrect_whole_rows): blended as
    // one colour, coverage made only for the rows above and below them,
    // whose bytes the generator writes the same over an area cut to them.
    const std::optional<stx_skia::blit::PixelRect> whole =
        stx_skia::kernels::rrect_whole_rows(stx_skia::kernels::identity_map(), shape);
    if (!whole.has_value()) {
        return draw_rrect_area(shape, input.colour, target, clip, area, scratch);
    }
    const std::int32_t straight_top = static_cast<std::int32_t>((*whole).top);
    const std::int32_t straight_bottom = static_cast<std::int32_t>((*whole).bottom);
    const SkIRect above = SkIRect::MakeLTRB(area.left(), area.top(), area.right(), std::min(area.bottom(), straight_top));
    const SkIRect below =
        SkIRect::MakeLTRB(area.left(), std::max(area.top(), straight_bottom), area.right(), area.bottom());
    if (!above.isEmpty() && !draw_rrect_area(shape, input.colour, target, clip, above, scratch)) {
        return false;
    }
    SkIRect rows = SkIRect::MakeLTRB(static_cast<std::int32_t>((*whole).left), straight_top,
                                     static_cast<std::int32_t>((*whole).right), straight_bottom);
    if (rows.intersect(area)) {
        stx_skia::blit::ColourRow row{};
        row.rect = stx_skia::blit::PixelRect{rows.left(), rows.top(), rows.right(), rows.bottom()};
        row.colour = straight(input.colour);
        const stx_skia::blit::BlitStatus status =
            stx_skia::blit::blend_colour(target, clip, std::span<const stx_skia::blit::ColourRow>(&row, 1U));
        if (status != stx_skia::blit::BlitStatus::success) {
            return false;
        }
    }
    if (!below.isEmpty() && !draw_rrect_area(shape, input.colour, target, clip, below, scratch)) {
        return false;
    }
    return true;
}

// stroke_rect: the ring between the snapped outer and inner edges (the
// stroke centred on the rectangle's), without antialiasing; where the inner
// edges hold no pixel, the outer rectangle. The ring is its four sides, each
// a rectangle of whole pixels: the bands above and below the inner edges,
// then the columns beside them. They do not overlap, so each pixel is drawn
// once, as the painter's even-odd ring draws it, and no pixel inside the
// ring is visited.
[[nodiscard]] bool draw_rect_stroke(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                                    const stx_skia::blit::BlitClip& clip, const SkIRect& area) {
    const double half = input.stroke.width * 0.5;
    if (!std::isfinite(half) || !(half > 0.0) || !input.rect.finite()) {
        return true;
    }
    const SkRect outer = snapped_device_rect(input, outset_rect(input.rect, half));
    const SkRect inner = snapped_device_rect(input, outset_rect(input.rect, -half));
    const Color colour = input.stroke.color;
    if (inner.isEmpty()) {
        return draw_device_rect(outer, colour, target, clip, area);
    }
    if (outer.isEmpty()) {
        return true;
    }
    const stx::Array<SkRect, 4> sides{
        SkRect::MakeLTRB(outer.left(), outer.top(), outer.right(), inner.top()),
        SkRect::MakeLTRB(outer.left(), inner.bottom(), outer.right(), outer.bottom()),
        SkRect::MakeLTRB(outer.left(), inner.top(), inner.left(), inner.bottom()),
        SkRect::MakeLTRB(inner.right(), inner.top(), outer.right(), inner.bottom()),
    };
    for (const SkRect& side : sides.view()) {
        if (side.isEmpty()) {
            continue;
        }
        // The side's own pixels within the item's area.
        SkIRect side_area = side.roundOut();
        if (!side_area.intersect(area)) {
            continue;
        }
        if (!draw_device_rect(side, colour, target, clip, side_area)) {
            return false;
        }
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
    if (rect.empty() || !rect.finite() || !std::isfinite(width) || !(width > 0.0)) {
        return true;
    }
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
    if (made == Generated::nothing) {
        return true;
    }
    if (made == Generated::refused) {
        return false;
    }
    return blend_scratch(target, clip, scratch, input.stroke.color);
}

// draw_line: Skia's stroked line with butt caps (the painter's
// draw_line), or its hairline at full coverage.
// One covered pixel blended in a straight colour, as stx_skia's coverage
// blend does it (coverage_alpha and blend_coverage_pixel): the weight is
// coverage x colour alpha x a whole clip, rounded once; each channel then
// round((colour x weight + target x (255 - weight)) / 255), the alpha 255 on
// an opaque target. A weight of zero leaves the pixel as it was.
void blend_hairline_pixel(std::uint8_t* const pixel, const stx_skia::blit::StraightColour colour,
                          const std::uint32_t coverage, const bool opaque) noexcept {
    const std::uint32_t weight = (coverage * colour.alpha * 256U + 32640U) / 65280U;
    const std::uint32_t rest = 255U - weight;
    pixel[0] = static_cast<std::uint8_t>(stx_skia::blit::rounded_quotient_by_255(colour.blue * weight + pixel[0] * rest));
    pixel[1] =
        static_cast<std::uint8_t>(stx_skia::blit::rounded_quotient_by_255(colour.green * weight + pixel[1] * rest));
    pixel[2] = static_cast<std::uint8_t>(stx_skia::blit::rounded_quotient_by_255(colour.red * weight + pixel[2] * rest));
    const std::uint32_t alpha = stx_skia::blit::rounded_quotient_by_255(255U * weight + pixel[3] * rest);
    pixel[3] = static_cast<std::uint8_t>(opaque ? 255U : alpha);
}

// Where a device hairline's pixels go: the target within a rectangle of
// whole pixels (the clip, the item's area and the target), in one colour.
struct HairlineSink final {
    std::uint8_t* pixels{};
    std::size_t row_bytes{};
    bool opaque{};
    std::int64_t left{};
    std::int64_t top{};
    std::int64_t right{};
    std::int64_t bottom{};
    stx_skia::blit::StraightColour colour{};
};

// One pixel at coverage `alpha` (0..255), inside the sink's rectangle:
// tested where the line is not wholly inside it (`clipped`, chosen per
// line, so a contained line's loops test nothing but the coverage).
template <bool clipped>
void hair_pixel(const HairlineSink& sink, const std::int64_t x, const std::int64_t y, const std::uint32_t alpha) noexcept {
    if constexpr (clipped) {
        if (x < sink.left || x >= sink.right || y < sink.top || y >= sink.bottom) {
            return;
        }
    }
    if (alpha == 0U) {
        return;
    }
    blend_hairline_pixel(sink.pixels + static_cast<std::size_t>(y) * sink.row_bytes + static_cast<std::size_t>(x) * 4U,
                         sink.colour, alpha, sink.opaque);
}

// SkScan_Antihair's fixed point: 26.6 ends, 16.16 positions and slopes.
constexpr std::int32_t fixed_half = 0x8000;
constexpr std::int32_t dot6_one = 64;

[[nodiscard]] std::uint32_t fixed_alpha(const std::int32_t value) noexcept {
    return static_cast<std::uint32_t>((value >> 8) & 0xFF);
}

[[nodiscard]] std::uint32_t covered(const std::uint32_t alpha, const std::int32_t coverage) noexcept {
    return (alpha * static_cast<std::uint32_t>(coverage)) >> 6U;
}

// The four blitters of SkScan_Antihair, each a cap (one major step at a
// partial coverage) and a run of whole steps; each returns the minor
// position after it. The orientation is chosen once per line.
enum class HairAxis : std::uint8_t { level, across, plumb, down };

template <bool clipped>
std::int32_t hair_cap(const HairlineSink& sink, const HairAxis axis, const std::int32_t major, std::int32_t minor,
                      const std::int32_t slope, const std::int32_t coverage) noexcept {
    minor += fixed_half;
    const std::int32_t whole = minor >> 16;
    const std::uint32_t alpha = fixed_alpha(minor);
    switch (axis) {
    case HairAxis::level:
        hair_pixel<clipped>(sink, major, whole, covered(alpha, coverage));
        hair_pixel<clipped>(sink, major, whole - 1, covered(255U - alpha, coverage));
        return minor - fixed_half;
    case HairAxis::across:
        hair_pixel<clipped>(sink, major, whole - 1, covered(255U - alpha, coverage));
        hair_pixel<clipped>(sink, major, whole, covered(alpha, coverage));
        return minor + slope - fixed_half;
    case HairAxis::plumb:
        hair_pixel<clipped>(sink, whole, major, covered(alpha, coverage));
        hair_pixel<clipped>(sink, whole - 1, major, covered(255U - alpha, coverage));
        return minor - fixed_half;
    case HairAxis::down: break;
    default:
        // down, and an axis outside the enumeration, run below.
        break;
    }
    hair_pixel<clipped>(sink, whole - 1, major, covered(255U - alpha, coverage));
    hair_pixel<clipped>(sink, whole, major, covered(alpha, coverage));
    return minor + slope - fixed_half;
}

template <bool clipped>
std::int32_t hair_run(const HairlineSink& line_sink, const HairAxis axis, const std::int32_t first,
                      const std::int32_t stop, std::int32_t minor, const std::int32_t slope) noexcept {
    // The sink as a value: the pixel stores are bytes, which may alias the
    // caller's sink, so read through the reference every pixel would load
    // its pointer, row bytes, colour and opacity again.
    const HairlineSink sink = line_sink;
    minor += fixed_half;
    switch (axis) {
    case HairAxis::level: {
        const std::int32_t whole = minor >> 16;
        const std::uint32_t alpha = fixed_alpha(minor);
        for (std::int32_t major = first; major < stop; ++major) {
            hair_pixel<clipped>(sink, major, whole, alpha);
            hair_pixel<clipped>(sink, major, whole - 1, 255U - alpha);
        }
        return minor - fixed_half;
    }
    case HairAxis::across:
        for (std::int32_t major = first; major < stop; ++major) {
            const std::uint32_t alpha = fixed_alpha(minor);
            hair_pixel<clipped>(sink, major, (minor >> 16) - 1, 255U - alpha);
            hair_pixel<clipped>(sink, major, minor >> 16, alpha);
            minor += slope;
        }
        return minor - fixed_half;
    case HairAxis::plumb: {
        const std::int32_t whole = minor >> 16;
        const std::uint32_t alpha = fixed_alpha(minor);
        for (std::int32_t major = first; major < stop; ++major) {
            hair_pixel<clipped>(sink, whole, major, alpha);
            hair_pixel<clipped>(sink, whole - 1, major, 255U - alpha);
        }
        return minor - fixed_half;
    }
    case HairAxis::down: break;
    default:
        // down, and an axis outside the enumeration, run below.
        break;
    }
    for (std::int32_t major = first; major < stop; ++major) {
        const std::uint32_t alpha = fixed_alpha(minor);
        hair_pixel<clipped>(sink, (minor >> 16) - 1, major, 255U - alpha);
        hair_pixel<clipped>(sink, minor >> 16, major, alpha);
        minor += slope;
    }
    return minor - fixed_half;
}

// A line's steps [first, stop): its first cap, its whole steps, its last
// cap where it ends inside a pixel.
template <bool clipped>
void walk_steps(const HairlineSink& sink, const HairAxis axis, std::int32_t first, const std::int32_t stop,
                std::int32_t position, const std::int32_t slope, const std::int32_t start_coverage,
                const std::int32_t stop_coverage) noexcept {
    position = hair_cap<clipped>(sink, axis, first, position, slope, start_coverage);
    first += 1;
    const std::int32_t whole_steps = stop - first - (stop_coverage > 0 ? 1 : 0);
    if (whole_steps > 0) {
        position = hair_run<clipped>(sink, axis, first, first + whole_steps, position, slope);
    }
    if (stop_coverage > 0) {
        static_cast<void>(hair_cap<clipped>(sink, axis, stop - 1, position, slope, stop_coverage));
    }
}

// SkScan_Antihair.cpp do_anti_hairline for 26.6 ends under the sink's
// rectangle as its clip: a line longer than 511 pixels halved, the major
// axis walked from its first pixel's centre, a clipped start taking whole
// coverage, the caps at their partial coverage.
void anti_hairline(const HairlineSink& sink, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1) {
    const std::int32_t longest = 511 * dot6_one;
    if (std::abs(x1 - x0) > longest || std::abs(y1 - y0) > longest) {
        const std::int32_t half_x = (x0 >> 1) + (x1 >> 1);
        const std::int32_t half_y = (y0 >> 1) + (y1 >> 1);
        anti_hairline(sink, x0, y0, half_x, half_y);
        anti_hairline(sink, half_x, half_y, x1, y1);
        return;
    }
    const bool across = std::abs(x1 - x0) > std::abs(y1 - y0);
    // Major and minor coordinates, the major increasing.
    std::int32_t major0 = across ? x0 : y0;
    std::int32_t minor0 = across ? y0 : x0;
    std::int32_t major1 = across ? x1 : y1;
    std::int32_t minor1 = across ? y1 : x1;
    if (major0 > major1) {
        std::swap(major0, major1);
        std::swap(minor0, minor1);
    }
    if (!across && major0 == major1 && minor0 == minor1) {
        return;
    }
    std::int32_t first = major0 >> 6;
    std::int32_t stop = (major1 + 63) >> 6;
    std::int32_t slope = 0;
    std::int32_t position = 0;
    HairAxis axis = across ? HairAxis::level : HairAxis::plumb;
    if (minor0 == minor1) {
        position = minor0 * 1024;
    } else {
        // The major ends differ here: the major delta is at least the
        // minor one in size, and the minor ends differ in this branch.
        STXLIB_REQUIRE(major1 != major0, "anti_hairline: a sloped line with equal major ends");
        slope = static_cast<std::int32_t>((static_cast<std::int64_t>(minor1 - minor0) * 65536) / (major1 - major0));
        const std::int32_t to_centre = dot6_one / 2 - (major0 & (dot6_one - 1));
        position = minor0 * 1024 + ((slope * to_centre + dot6_one / 2) >> 6);
        axis = across ? HairAxis::across : HairAxis::down;
    }
    std::int32_t start_coverage = 0;
    std::int32_t stop_coverage = 0;
    if (stop - first == 1) {
        start_coverage = major1 - major0;
    } else {
        start_coverage = dot6_one - (major0 & (dot6_one - 1));
        stop_coverage = major1 & (dot6_one - 1);
    }
    // The clip, where the line's pixels are not all inside it (as the
    // region's quickContains asks): the major axis cut to it.
    const std::int64_t clip_first = across ? sink.left : sink.top;
    const std::int64_t clip_stop = across ? sink.right : sink.bottom;
    const std::int64_t minor_low = across ? sink.top : sink.left;
    const std::int64_t minor_high = across ? sink.bottom : sink.right;
    const bool contained = (major0 >> 6) - 1 >= clip_first && ((major1 + 63) >> 6) + 1 <= clip_stop &&
                           (std::min(minor0, minor1) >> 6) - 1 >= minor_low &&
                           ((std::max(minor0, minor1) + 63) >> 6) + 1 <= minor_high;
    if (!contained) {
        if (first >= clip_stop || stop <= clip_first) {
            return;
        }
        if (first < clip_first) {
            position = static_cast<std::int32_t>(position + static_cast<std::int64_t>(slope) * (clip_first - first));
            first = static_cast<std::int32_t>(clip_first);
            start_coverage = dot6_one;
            if (stop - first == 1) {
                start_coverage = ((major1 - 1) & (dot6_one - 1)) + 1;
                stop_coverage = 0;
            }
        }
        if (stop > clip_stop) {
            stop = static_cast<std::int32_t>(clip_stop);
            stop_coverage = 0;
        }
        if (first == stop) {
            return;
        }
    }
    if (contained) {
        walk_steps<false>(sink, axis, first, stop, position, slope, start_coverage, stop_coverage);
    } else {
        walk_steps<true>(sink, axis, first, stop, position, slope, start_coverage, stop_coverage);
    }
}

// SkLineClipper's crossings of a line with a horizontal or vertical edge:
// in double, the result pinned to the line's span; a line nearly parallel
// to the edge crosses it at its middle.
[[nodiscard]] float pinned_between(const double value, double low, double high) noexcept {
    if (high < low) {
        std::swap(low, high);
    }
    return static_cast<float>(std::clamp(value, low, high));
}

[[nodiscard]] float crossing_at_y(const std::array<SkPoint, 2>& line, const float y) noexcept {
    const float rise = line[1].fY - line[0].fY;
    if (std::fabs(rise) <= 1.0F / 4096.0F) {
        return (line[0].fX + line[1].fX) * 0.5F;
    }
    const double x0 = static_cast<double>(line[0].fX);
    const double y0 = static_cast<double>(line[0].fY);
    const double x1 = static_cast<double>(line[1].fX);
    const double y1 = static_cast<double>(line[1].fY);
    return pinned_between(x0 + (static_cast<double>(y) - y0) * (x1 - x0) / (y1 - y0), x0, x1);
}

[[nodiscard]] float crossing_at_x(const std::array<SkPoint, 2>& line, const float x) noexcept {
    const float run = line[1].fX - line[0].fX;
    if (std::fabs(run) <= 1.0F / 4096.0F) {
        return (line[0].fY + line[1].fY) * 0.5F;
    }
    const double x0 = static_cast<double>(line[0].fX);
    const double y0 = static_cast<double>(line[0].fY);
    const double x1 = static_cast<double>(line[1].fX);
    const double y1 = static_cast<double>(line[1].fY);
    return static_cast<float>(y0 + (static_cast<double>(x) - x0) * (y1 - y0) / (x1 - x0));
}

[[nodiscard]] bool apart(const float low, const float high, const float extent) noexcept {
    return low <= high && (low < high || extent > 0.0F);
}

// SkLineClipper::IntersectLine: the line cut to `clip`, false where none of
// it is inside. Skia's hairline cuts each line so before it walks it, to
// fixed point's range and then to the clip grown by a pixel; where a line
// is halved depends on the cut ends.
[[nodiscard]] bool intersect_line(std::array<SkPoint, 2>& line, const SkRect& clip) noexcept {
    const std::array<SkPoint, 2> source = line;
    SkRect bounds{};
    bounds.set(source[0], source[1]);
    if (clip.fLeft <= bounds.fLeft && clip.fTop <= bounds.fTop && clip.fRight >= bounds.fRight &&
        clip.fBottom >= bounds.fBottom) {
        return true;
    }
    if (apart(bounds.fRight, clip.fLeft, bounds.width()) || apart(clip.fRight, bounds.fLeft, bounds.width()) ||
        apart(bounds.fBottom, clip.fTop, bounds.height()) || apart(clip.fBottom, bounds.fTop, bounds.height())) {
        return false;
    }
    std::array<SkPoint, 2> cut = source;
    std::size_t low = source[0].fY < source[1].fY ? 0U : 1U;
    std::size_t high = 1U - low;
    if (cut[low].fY < clip.fTop) {
        cut[low].set(crossing_at_y(source, clip.fTop), clip.fTop);
    }
    if (cut[high].fY > clip.fBottom) {
        cut[high].set(crossing_at_y(source, clip.fBottom), clip.fBottom);
    }
    low = cut[0].fX < cut[1].fX ? 0U : 1U;
    high = 1U - low;
    if (cut[high].fX <= clip.fLeft || cut[low].fX >= clip.fRight) {
        if (cut[0].fX != cut[1].fX || cut[0].fX < clip.fLeft || cut[0].fX > clip.fRight) {
            return false;
        }
    }
    if (cut[low].fX < clip.fLeft) {
        cut[low].set(clip.fLeft, crossing_at_x(source, clip.fLeft));
    }
    if (cut[high].fX > clip.fRight) {
        cut[high].set(clip.fRight, crossing_at_x(source, clip.fRight));
    }
    line = cut;
    return true;
}

// A device hairline from `from` to `to` drawn straight into the target, as
// Skia's AntiHairLine draws it under the item's area (no coverage made, no
// pixel visited that the line does not cover), where the clip is a
// rectangle of whole pixels and the ends fit Skia's fixed point. False
// otherwise: the caller makes its coverage and blends it.
[[nodiscard]] bool walk_hairline(const stx_skia::blit::BlitTarget& target, const stx_skia::blit::BlitClip& clip,
                                 const SkIRect& area, const SkPoint from, const SkPoint to, const Color colour) {
    if (clip.rounded.has_value() || clip.mask.has_value()) {
        return false;
    }
    const stx_skia::blit::FixedRect& rect = clip.rect;
    if (((rect.left | rect.top | rect.right | rect.bottom) & 255) != 0) {
        return false;
    }
    if (!from.isFinite() || !to.isFinite()) {
        return false;
    }
    HairlineSink sink{};
    sink.pixels = target.pixels;
    sink.row_bytes = target.row_bytes;
    sink.opaque = target.opaque;
    sink.left = std::max<std::int64_t>({rect.left / 256, area.fLeft, 0});
    sink.top = std::max<std::int64_t>({rect.top / 256, area.fTop, 0});
    sink.right = std::min<std::int64_t>({rect.right / 256, area.fRight, static_cast<std::int64_t>(target.width)});
    sink.bottom = std::min<std::int64_t>({rect.bottom / 256, area.fBottom, static_cast<std::int64_t>(target.height)});
    if (sink.left >= sink.right || sink.top >= sink.bottom) {
        return true;
    }
    sink.colour = straight(colour);
    // AntiHairLineRgn's cuts: to fixed point's range, then to the clip's
    // bounds grown by a pixel.
    const float limit = 32767.0F;
    std::array<SkPoint, 2> line{from, to};
    if (!intersect_line(line, SkRect::MakeLTRB(-limit, -limit, limit, limit))) {
        return true;
    }
    const SkRect reach = SkRect::MakeLTRB(static_cast<float>(sink.left), static_cast<float>(sink.top),
                                          static_cast<float>(sink.right), static_cast<float>(sink.bottom))
                             .makeOutset(1.0F, 1.0F);
    if (!intersect_line(line, reach)) {
        return true;
    }
    // SkScalarToFDot6: the float times 64, truncated.
    anti_hairline(sink, static_cast<std::int32_t>(line[0].fX * 64.0F), static_cast<std::int32_t>(line[0].fY * 64.0F),
                  static_cast<std::int32_t>(line[1].fX * 64.0F), static_cast<std::int32_t>(line[1].fY * 64.0F));
    return true;
}

// The device point a hairline's own point lands on (line_coverage's map).
[[nodiscard]] SkPoint hairline_device(const stx_skia::kernels::DeviceMap& map, const SkPoint point) noexcept {
    return SkPoint::Make(map.scale_x * point.fX + map.translate_x, map.scale_y * point.fY + map.translate_y);
}

// The part of `area` a device hairline between own points `from` and `to`
// can touch: its ends' device bounds rounded out and grown by two pixels
// (line_coverage's own reach), within `area`; empty where it touches none.
// The hairline's coverage is made and blended over that alone, not over the
// item's whole area. Ends that do not map finite keep `area` (line_coverage
// refuses them).
[[nodiscard]] SkIRect hairline_reach(const stx_skia::kernels::DeviceMap& map, const SkPoint from, const SkPoint to,
                                     const SkIRect& area) noexcept {
    const float from_x = map.scale_x * from.fX + map.translate_x;
    const float from_y = map.scale_y * from.fY + map.translate_y;
    const float to_x = map.scale_x * to.fX + map.translate_x;
    const float to_y = map.scale_y * to.fY + map.translate_y;
    if (!std::isfinite(from_x) || !std::isfinite(from_y) || !std::isfinite(to_x) || !std::isfinite(to_y)) {
        return area;
    }
    const SkRect ends =
        SkRect::MakeLTRB(std::min(from_x, to_x), std::min(from_y, to_y), std::max(from_x, to_x), std::max(from_y, to_y));
    SkIRect reach = ends.roundOut().makeOutset(2, 2);
    if (!reach.intersect(area)) {
        return SkIRect::MakeEmpty();
    }
    return reach;
}

[[nodiscard]] bool draw_line(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                             const stx_skia::blit::BlitClip& clip, const SkIRect& area, FrameKernelScratch& scratch) {
    const double width = input.stroke.width;
    if (!std::isfinite(width) || width < 0.0) {
        return true;
    }
    const float drawn_width = hairline_stroke(input, width) ? 0.0F : static_cast<float>(width);
    const SkPoint from = SkPoint::Make(static_cast<SkScalar>(input.from.x), static_cast<SkScalar>(input.from.y));
    const SkPoint to = SkPoint::Make(static_cast<SkScalar>(input.to.x), static_cast<SkScalar>(input.to.y));
    const stx_skia::kernels::DeviceMap map = device_map(input);
    if (drawn_width == 0.0F && walk_hairline(target, clip, area, hairline_device(map, from), hairline_device(map, to),
                                             hairline_colour(input, width, input.stroke.color))) {
        return true;
    }
    const SkIRect drawn = drawn_width == 0.0F ? hairline_reach(map, from, to, area) : area;
    if (drawn.isEmpty()) {
        return true;
    }
    scratch.coverage.reserve(area_pixels(drawn), 0U);
    const stx_skia::kernels::GeneratorStatus status = stx_skia::kernels::line_coverage(
        map, from, to, drawn_width, SkPaint::kButt_Cap, drawn, scratch.coverage);
    const Generated made = generated(status);
    if (made == Generated::nothing) {
        return true;
    }
    if (made == Generated::refused) {
        return false;
    }
    const Color colour = drawn_width == 0.0F ? hairline_colour(input, width, input.stroke.color) : input.stroke.color;
    return blend_scratch(target, clip, scratch, colour);
}

// A hairline path of straight edges (straight_hairline_path): each edge,
// a closing one included, Skia's device hairline in the hairline colour,
// blended in path order as Skia's hairline path blits them (a pixel two
// edges share is blended twice).
[[nodiscard]] bool draw_hairline_path(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                                      const stx_skia::blit::BlitClip& clip, const SkIRect& area,
                                      FrameKernelScratch& scratch) {
    const Color colour = hairline_colour(input, input.stroke.width, input.stroke.color);
    if (colour.alpha == 0U) {
        return true;
    }
    const stx_skia::kernels::DeviceMap map = device_map(input);
    std::size_t point = 0U;
    SkPoint start = SkPoint::Make(0.0F, 0.0F);
    SkPoint current = start;
    for (const PaintPathVerb verb : input.verbs) {
        SkPoint to = current;
        if (verb == PaintPathVerb::close) {
            to = start;
        } else {
            if (point >= input.points.size()) {
                return true;
            }
            to = SkPoint::Make(static_cast<SkScalar>(input.points[point].x), static_cast<SkScalar>(input.points[point].y));
            ++point;
        }
        if (verb == PaintPathVerb::move_to) {
            start = to;
            current = to;
            continue;
        }
        const SkPoint from = current;
        current = to;
        if (from == to) {
            continue;
        }
        if (walk_hairline(target, clip, area, hairline_device(map, from), hairline_device(map, to), colour)) {
            continue;
        }
        const SkIRect reach = hairline_reach(map, from, to, area);
        if (reach.isEmpty()) {
            continue;
        }
        scratch.coverage.reserve(area_pixels(reach), 0U);
        const stx_skia::kernels::GeneratorStatus status =
            stx_skia::kernels::line_coverage(map, from, to, 0.0F, SkPaint::kButt_Cap, reach, scratch.coverage);
        const Generated made = generated(status);
        if (made == Generated::nothing) {
            continue;
        }
        if (made == Generated::refused) {
            return false;
        }
        if (!blend_scratch(target, clip, scratch, colour)) {
            return false;
        }
    }
    return true;
}

// fill_path: the path built as the painter builds it, antialiased.
[[nodiscard]] bool draw_path_fill(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                                  const stx_skia::blit::BlitClip& clip, const SkIRect& area,
                                  FrameKernelScratch& scratch) {
    const PaintPathView view = path_view(input);
    if (!valid_paint_path(view)) {
        return true;
    }
    const SkPathFillType fill =
        input.fill_rule == PolygonFillRule::even_odd ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding;
    const SkPath path = skia_paint_path::built_path(view, fill);
    const Generated made = mapped_path_coverage(device_map(input), path, area, scratch);
    if (made == Generated::nothing) {
        return true;
    }
    if (made == Generated::refused) {
        return false;
    }
    return blend_scratch(target, clip, scratch, input.colour);
}

// stroke_path: the outline Skia's stroker makes of the path under the
// stroke's paint (configure_mark_stroke), at the map's resolution scale.
[[nodiscard]] bool draw_path_stroke(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                                    const stx_skia::blit::BlitClip& clip, const SkIRect& area,
                                    FrameKernelScratch& scratch) {
    PaintPathView view = path_view(input);
    if (!valid_paint_path(view) || !valid_stroke_style(input.stroke)) {
        return true;
    }
    if (hairline_stroke(input, input.stroke.width)) {
        return draw_hairline_path(input, target, clip, area, scratch);
    }
    const StrokeStyle& style = input.stroke;
    // A trimmed stroke strokes the sub-path the core cuts, as every painter
    // does (SkiaRaster::stroke_path): nothing when it keeps nothing.
    if (!stroke_trim_keeps_whole(style.trim)) {
        const PaintPathTrimResult trimmed = trim_paint_path(view, style.trim, stroke_trim_tolerance, scratch.trimmed);
        if (trimmed != PaintPathTrimResult::trimmed) {
            return true;
        }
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
    if (!prepared) {
        return true;
    }
    const SkPath path = skia_paint_path::built_path(view, SkPathFillType::kWinding);
    stx_skia::kernels::PreparedStrokeOutline outline{};
    if (!outline.prepare(path, stroke, stroke_resolution(input))) {
        return false;
    }
    const Generated made = mapped_path_coverage(device_map(input), outline.outline(), area, scratch);
    if (made == Generated::nothing) {
        return true;
    }
    if (made == Generated::refused) {
        return false;
    }
    return blend_scratch(target, clip, scratch, style.color);
}

// ---- turned and skewed maps ----------------------------------------------

// The item's whole map as Skia's canvas holds it.
[[nodiscard]] SkMatrix whole_matrix(const FrameKernelInput& input) noexcept {
    const SkMatrix matrix = SkMatrix::MakeAll(static_cast<float>(input.map_a), static_cast<float>(input.map_c),
                                              static_cast<float>(input.map_e), static_cast<float>(input.map_b),
                                              static_cast<float>(input.map_d), static_cast<float>(input.map_f), 0.0F,
                                              0.0F, 1.0F);
    return matrix;
}

// Skia's resolution scale for stroking under any affine map
// (SkMatrixPriv::ComputeResScaleForStroking): the longer of its columns.
[[nodiscard]] float whole_stroke_resolution(const SkMatrix& matrix) noexcept {
    const float across = SkPoint::Length(matrix.getScaleX(), matrix.getSkewY());
    const float down = SkPoint::Length(matrix.getSkewX(), matrix.getScaleY());
    const float scale = std::max(across, down);
    if (!std::isfinite(scale) || !(scale > 0.0F)) {
        return 1.0F;
    }
    return std::min(scale, 1.0e5F);
}

// SkDrawTreatAsHairline's length of a mapped vector: the longer component
// plus half the shorter.
[[nodiscard]] float fast_length(const float x, const float y) noexcept {
    const float longer = std::max(std::fabs(x), std::fabs(y));
    const float shorter = std::min(std::fabs(x), std::fabs(y));
    return longer + shorter * 0.5F;
}

// Whether Skia draws a stroke `width` wide under the whole map as a
// hairline (both of its mapped widths at most a pixel).
[[nodiscard]] bool turned_hairline(const FrameKernelInput& input, const double width) noexcept {
    if (width == 0.0) {
        return true;
    }
    const float across = fast_length(static_cast<float>(width * input.map_a), static_cast<float>(width * input.map_b));
    const float down = fast_length(static_cast<float>(width * input.map_c), static_cast<float>(width * input.map_d));
    return across <= 1.0F && down <= 1.0F;
}

// The shape kinds the turned kernel draws, a stroke of some width that Skia
// does not draw as a hairline under the map.
[[nodiscard]] bool turned_shape_takes(const FrameKernelInput& input) noexcept {
    const double determinant = input.map_a * input.map_d - input.map_b * input.map_c;
    if (!std::isfinite(input.map_b) || !std::isfinite(input.map_c) || !std::isfinite(determinant) ||
        determinant == 0.0) {
        return false;
    }
    switch (input.kind) {
    case FrameRouteKind::rect_fill:
    case FrameRouteKind::rounded_rect_fill:
    case FrameRouteKind::path_fill:
        return true;
    case FrameRouteKind::rect_stroke:
    case FrameRouteKind::rounded_rect_stroke:
    case FrameRouteKind::line:
        return std::isfinite(input.stroke.width) && input.stroke.width > 0.0 &&
               !turned_hairline(input, input.stroke.width);
    case FrameRouteKind::path_stroke:
        return valid_stroke_trim(input.stroke.trim) && !turned_hairline(input, input.stroke.width);
    // The other kinds are not shapes: no turned shape to draw.
    default:
        return false;
    }
}

// A rounded rectangle in own coordinates as the painter builds it
// (to_sk_rrect_corners): each corner held to half the shorter side.
[[nodiscard]] SkRRect own_rrect(const Rect rect, const PaintCornerRadii radii) noexcept {
    const double limit = std::max(0.0, std::min(rect.width, rect.height) * 0.5);
    const std::array<double, 4> written = corner_array(radii);
    std::array<SkVector, 4> corners{};
    for (std::size_t index = 0U; index < corners.size(); ++index) {
        const SkScalar bounded = static_cast<SkScalar>(std::clamp(written[index], 0.0, limit));
        corners[index] = SkVector::Make(bounded, bounded);
    }
    SkRRect shape{};
    shape.setRectRadii(sk_rect(rect), corners.data());
    return shape;
}

// The stroke a turned shape is outlined with: a path's from its style
// (configure_mark_stroke), the others' Skia's default paint at the width
// (miter joins at 4, butt caps), as the painter's drawRect, drawRRect and
// drawLine strokes are. False where stx_skia refuses the dash (the painter
// draws nothing then).
[[nodiscard]] bool turned_stroke(const FrameKernelInput& input, stx_skia::kernels::PreparedStroke& stroke) {
    const StrokeStyle& style = input.stroke;
    const SkColor colour = SkColorSetARGB(style.color.alpha, style.color.red, style.color.green, style.color.blue);
    if (input.kind != FrameRouteKind::path_stroke) {
        return stroke.prepare(colour, static_cast<float>(style.width), SkPaint::kMiter_Join, SkPaint::kButt_Cap, 4.0F,
                              SkSpan<const float>(), 0.0F);
    }
    std::array<float, maximum_dash_intervals> dashes{};
    for (std::size_t index = 0U; index < style.dash_count; ++index) {
        dashes[index] = static_cast<float>(style.dashes[index]);
    }
    return stroke.prepare(colour, static_cast<float>(style.width), sk_join(style.join), sk_cap(style.cap),
                          static_cast<float>(style.miter_limit), SkSpan<const float>(dashes.data(), style.dash_count),
                          static_cast<float>(style.dash_phase));
}

// A shape under a map that turns or skews, as Skia draws it there (under
// such a canvas SkDraw fills a rectangle's and a rounded rectangle's path):
// its outline in own coordinates (a stroke's outlined at the map's
// resolution scale, a path stroke's trimmed first), mapped by the whole map
// in float and filled antialiased under the identity.
[[nodiscard]] bool draw_turned_shape(const FrameKernelInput& input, const stx_skia::blit::BlitTarget& target,
                                     const stx_skia::blit::BlitClip& clip, const SkIRect& area,
                                     FrameKernelScratch& scratch) {
    SkPath own{};
    bool stroked = false;
    Color colour = input.colour;
    switch (input.kind) {
    case FrameRouteKind::rect_fill: own = SkPath::Rect(sk_rect(input.rect)); break;
    case FrameRouteKind::rounded_rect_fill: own = SkPath::RRect(own_rrect(input.rect, input.radii)); break;
    case FrameRouteKind::path_fill: {
        const PaintPathView view = path_view(input);
        if (!valid_paint_path(view)) {
            return true;
        }
        const SkPathFillType fill =
            input.fill_rule == PolygonFillRule::even_odd ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding;
        own = skia_paint_path::built_path(view, fill);
        break;
    }
    case FrameRouteKind::rect_stroke: own = SkPath::Rect(sk_rect(input.rect)); stroked = true; break;
    case FrameRouteKind::rounded_rect_stroke:
        own = SkPath::RRect(own_rrect(input.rect, input.radii));
        stroked = true;
        break;
    case FrameRouteKind::line: {
        const SkPoint from = SkPoint::Make(static_cast<SkScalar>(input.from.x), static_cast<SkScalar>(input.from.y));
        const SkPoint to = SkPoint::Make(static_cast<SkScalar>(input.to.x), static_cast<SkScalar>(input.to.y));
        own = SkPath::Line(from, to);
        stroked = true;
        break;
    }
    case FrameRouteKind::path_stroke: {
        PaintPathView view = path_view(input);
        if (!valid_paint_path(view) || !valid_stroke_style(input.stroke)) {
            return true;
        }
        if (!stroke_trim_keeps_whole(input.stroke.trim)) {
            const PaintPathTrimResult trimmed =
                trim_paint_path(view, input.stroke.trim, stroke_trim_tolerance, scratch.trimmed);
            if (trimmed != PaintPathTrimResult::trimmed) {
                return true;
            }
            view = scratch.trimmed.view();
        }
        own = skia_paint_path::built_path(view, SkPathFillType::kWinding);
        stroked = true;
        break;
    }
    // The other kinds have no outline of their own to turn: not this route.
    default: return false;
    }
    const SkMatrix matrix = whole_matrix(input);
    SkPath filled = own;
    if (stroked) {
        colour = input.stroke.color;
        stx_skia::kernels::PreparedStroke stroke{};
        if (!turned_stroke(input, stroke)) {
            return true;
        }
        stx_skia::kernels::PreparedStrokeOutline outline{};
        if (!outline.prepare(own, stroke, whole_stroke_resolution(matrix))) {
            return false;
        }
        filled = outline.outline();
    }
    const SkPath device = filled.makeTransform(matrix);
    const Generated made = mapped_path_coverage(stx_skia::kernels::identity_map(), device, area, scratch);
    if (made == Generated::nothing) {
        return true;
    }
    if (made == Generated::refused) {
        return false;
    }
    return blend_scratch(target, clip, scratch, colour);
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
    if (!(right > left) || !(bottom > top)) {
        return std::nullopt;
    }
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
    default:
        // A spread outside the enumeration keeps the field's initial spread.
        break;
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
            field.focus_radius = input.focal_radius;
        }
        break;
    }
    case detail::PaintGradientKind::conic: {
        // The turn from the start angle (degrees, in gradient_radius),
        // clockwise on the y-down surface: the place turned back by it. A
        // whole turn from any start (the painter's sweep clamps where the
        // start is not zero, a defect the kernel lab records).
        const double turn = std::fmod(input.gradient_radius, 360.0) * (std::numbers::pi / 180.0);
        const double c = stxlib::math::cos(turn);
        const double s = stxlib::math::sin(turn);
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
    default:
        // A gradient kind outside the enumeration leaves the field as made above.
        break;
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
        if (!round) {
            return false;
        }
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
    if (x < area.left() || x >= area.right()) {
        return;
    }
    for (std::int32_t row = std::max(y, area.top()); row < std::min(y + height, area.bottom()); ++row) {
        plane.out[static_cast<std::size_t>(row - area.top()) * static_cast<std::size_t>(area.width()) +
                  static_cast<std::size_t>(x - area.left())] = static_cast<std::uint8_t>(std::min(alpha, 255U));
    }
}

// One row of the box from left_edge to right_edge (24.8) at `alpha`.
void antialiased_scanline(const AntialiasedPlane& row_plane, const std::int32_t left_edge, const std::int32_t row,
                          const std::int32_t right_edge, const std::uint32_t alpha) noexcept {
    // The plane as a value: the coverage stores are bytes, which may alias
    // the caller's plane, so read through the reference every pixel would
    // load its area and storage again.
    const AntialiasedPlane plane = row_plane;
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
    for (std::int32_t x = left; x < right; ++x) {
        antialiased_put(plane, x, row, 1, alpha);
    }
    if ((right_edge & 0xFF) != 0) {
        antialiased_put(plane, right, row, 1, antialiased_scale(alpha, right_edge & 0xFF));
    }
}

// Skia's antialiased rectangle (SkScan::AntiFillRect under a rectangular
// clip, SkScan_Antihair.cpp's antifilldot8): `device` within the whole
// pixels `area`, its edges in 24.8 fixed point, a partial row or column
// covered by its fraction of 256, into `plane` (area.width() bytes a row).
// False when nothing is covered.
[[nodiscard]] bool antialiased_rect_into(SkRect device, const SkIRect& area, std::vector<std::uint8_t>& plane) {
    plane.assign(area_pixels(area), 0U);
    if (!device.intersect(SkRect::Make(area))) {
        return false;
    }
    const std::int32_t left_edge = antialiased_dot8(device.left());
    const std::int32_t top_edge = antialiased_dot8(device.top());
    const std::int32_t right_edge = antialiased_dot8(device.right());
    const std::int32_t bottom_edge = antialiased_dot8(device.bottom());
    if (left_edge >= right_edge || top_edge >= bottom_edge) {
        return false;
    }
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
            for (std::int32_t x = left; x < right; ++x) {
                antialiased_put(out, x, top, height, 255U);
            }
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
    if (x < view.left || y < view.top || x >= view.left + view.width || y >= view.top + view.height) {
        return 0U;
    }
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
    if (!gradient_takes(input)) {
        return false;
    }
    const std::optional<blit::PixelRect> clip = clip_pixels(input, frame_target, band_top, band_bottom);
    if (!clip) {
        return true;
    }
    const SkRect snapped = snapped_device_rect(input, input.rect);
    const blit::PixelRect area{std::max(static_cast<std::int64_t>(snapped.left()), (*clip).left),
                               std::max(static_cast<std::int64_t>(snapped.top()), (*clip).top),
                               std::min(static_cast<std::int64_t>(snapped.right()), (*clip).right),
                               std::min(static_cast<std::int64_t>(snapped.bottom()), (*clip).bottom)};
    if (area.right <= area.left || area.bottom <= area.top) {
        return true;
    }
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
        if (status == kernels::GeneratorStatus::nothing) {
            return true;
        }
        if (status != kernels::GeneratorStatus::written) {
            return false;
        }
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
            if (!antialiased_rect_into(device, sk_area, scratch.box)) {
                return true;
            }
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
        // The views, the area and the output as values: the byte stores may
        // alias them (they live in memory the calls above were handed), so
        // read in place every pixel would load them again.
        const kernels::CoverageView outline_view = *outline;
        const kernels::CoverageView box_view = *box;
        const std::int32_t area_left = sk_area.left();
        const std::int32_t area_top = sk_area.top();
        const std::int32_t area_right = sk_area.right();
        const std::int32_t area_bottom = sk_area.bottom();
        std::uint8_t* const combined = scratch.combined.data();
        for (std::int32_t y = area_top; y < area_bottom; ++y) {
            std::uint8_t* const combined_row = combined + static_cast<std::size_t>(y - area_top) * width;
            for (std::int32_t x = area_left; x < area_right; ++x) {
                const std::uint32_t product = coverage_at(outline_view, x, y) * coverage_at(box_view, x, y) + 128U;
                combined_row[static_cast<std::size_t>(x - area_left)] =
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
    const blit::BlitStatus status = gradient::fill_gradient(target, pixel_clip(input, *clip),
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
    // A form outside the enumeration (invalid) is refused as an invalid shadow.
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
    if (shadow.empty() || !shadow.finite()) {
        return true;
    }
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
    if (!own.transform(matrix, &device)) {
        return false;
    }
    const Generated made = device_rrect_coverage(device, nullptr, stx_skia::kernels::Edges::antialiased, area, scratch);
    if (made == Generated::nothing) {
        return true;
    }
    if (made == Generated::refused) {
        return false;
    }
    return blend_scratch(target, clip, scratch, input.colour);
}

[[nodiscard]] bool draw_shadow(const FrameKernelInput& input, const FrameTarget& frame_target,
                               const stx_skia::blit::BlitTarget& target, const double band_top,
                               const double band_bottom, FrameKernelScratch& scratch) {
    namespace shadow = stx_skia::shadow;
    if (!shadow_takes(input)) {
        return false;
    }
    const std::optional<stx_skia::blit::PixelRect> pixels = clip_pixels(input, frame_target, band_top, band_bottom);
    if (!pixels) {
        return true;
    }
    const stx_skia::blit::BlitClip clip = pixel_clip(input, *pixels);
    const SkMatrix matrix = SkMatrix::MakeAll(static_cast<float>(input.map_a), 0.0F, static_cast<float>(input.map_e),
                                              0.0F, static_cast<float>(input.map_d), static_cast<float>(input.map_f),
                                              0.0F, 0.0F, 1.0F);
    if (input.shadow_blur == 0.0) {
        return draw_sharp_shadow(input, target, clip, sk_pixels(*pixels), matrix, scratch);
    }
    // A call that needs more scratch says how much; the inset's second mask
    // may ask again.
    for (std::int32_t attempt = 0; attempt < 4; ++attempt) {
        const shadow::ShadowStatus status =
            shadow_call(input, target, clip, sk_pixels(*pixels), matrix, scratch.shadow);
        if (status == shadow::ShadowStatus::drawn || status == shadow::ShadowStatus::nothing) {
            return true;
        }
        if (status != shadow::ShadowStatus::scratch_too_small) {
            return false;
        }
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
            if (!shape.stroked) {
                return std::nullopt;
            }
            return FrameRouteKind::line;
        case detail::PaintOutline::path: return shape.stroked ? FrameRouteKind::path_stroke : FrameRouteKind::path_fill;
        default: return std::nullopt;
        }
    }
    case detail::PaintItemKind::gradient: return FrameRouteKind::gradient;
    case detail::PaintItemKind::shadow: return FrameRouteKind::shadow;
    case detail::PaintItemKind::glyphs: return FrameRouteKind::glyphs;
    // Groups and clip shapes are composites the walk draws itself, never a route.
    default: return std::nullopt;
    }
}

// The 64ths of a pixel past the whole pixel at which the oriented
// rasterizer places a run (skia_raster.cpp sixty_fourths).
[[nodiscard]] std::int64_t sixty_fourths(const double device) noexcept {
    return stxlib::round_to_i64_saturated((device - std::floor(device)) * 64.0);
}

// A turned or rotated run's kept coverage (OrientedTextMemo, made by
// prepare_commands with the oriented rasterizer), as the painter's
// draw_retained_oriented_text_utf8 reads it: the memo holds this run's
// shaping, and coverage made for the key the draw's canvas matrix gives
// (turned_run_plan under the quarter turn about the origin, or
// rotated_run_plan about the anchor), placed at the run's device origin's
// whole pixel plus the coverage's offset. The coverage kernel then blends it
// as it blends a horizontal run's.
[[nodiscard]] FrameTextState kept_oriented_coverage(const detail::GlyphsPayload& glyphs,
                                                    FrameKernelInput& input) noexcept {
    if (!glyphs.retained) {
        return FrameTextState::not_kept;
    }
    const bool rotated = glyphs.degrees != 0.0;
    if (rotated && !std::isfinite(glyphs.degrees)) {
        return FrameTextState::turned;
    }
    const OrientedTextMemo* const memo = oriented_text_memo(*glyphs.retained);
    if (memo == nullptr) {
        return FrameTextState::no_memo;
    }
    if ((*memo).engine.expired()) {
        return FrameTextState::engine_gone;
    }
    const std::string_view text(glyphs.text);
    const bool same_text = (*memo).font == glyphs.font && (*memo).text_bytes == text.size() &&
                           (*memo).text_hash == std::hash<std::string_view>{}(text) &&
                           (*memo).orientation == glyphs.orientation && (*memo).degrees == glyphs.degrees;
    if (!same_text) {
        return FrameTextState::other_text;
    }
    // The canvas matrix as Skia holds it (float): x' = a x + c y + e.
    const float a = static_cast<float>(input.map_a);
    const float b = static_cast<float>(input.map_b);
    const float c = static_cast<float>(input.map_c);
    const float d = static_cast<float>(input.map_d);
    const float e = static_cast<float>(input.map_e);
    const float f = static_cast<float>(input.map_f);
    if (!std::isfinite(a) || !std::isfinite(b) || !std::isfinite(c) || !std::isfinite(d) || !std::isfinite(e) ||
        !std::isfinite(f)) {
        return FrameTextState::map;
    }
    const float origin_x = static_cast<float>(glyphs.origin.x);
    const float origin_y = static_cast<float>(glyphs.origin.y);
    const float device_x = e + (a * origin_x + c * origin_y);
    const float device_y = f + (b * origin_x + d * origin_y);
    OrientedRunKey key{};
    if (rotated) {
        const detail::TextTurnEntries turn = detail::text_turn_entries(glyphs.degrees);
        const double scale_x = static_cast<double>(a);
        const double skew_x = static_cast<double>(c);
        const double skew_y = static_cast<double>(b);
        const double scale_y = static_cast<double>(d);
        key.turned_call = b == 0.0F && c == 0.0F && a > 0.0F && a == d;
        if (key.turned_call) {
            key.degrees = glyphs.degrees;
            key.scale = scale_x;
        } else {
            key.xx = scale_x * turn.cosine - skew_x * turn.sine;
            key.xy = scale_x * turn.sine + skew_x * turn.cosine;
            key.yx = skew_y * turn.cosine - scale_y * turn.sine;
            key.yy = skew_y * turn.sine + scale_y * turn.cosine;
        }
    } else {
        // The canvas turned a quarter about the origin (turned_run_degrees:
        // bottom_to_top -90, top_to_bottom 90; Skia's rotation snaps the
        // sine to one and the cosine to zero), then turned_run_plan.
        const float sine = glyphs.orientation == TextOrientation::bottom_to_top ? -1.0F : 1.0F;
        const float turned_xx = c * sine;
        const float turned_xy = -(a * sine);
        const float turned_yx = d * sine;
        const float turned_yy = -(b * sine);
        // An even scale with no turn keeps no oriented coverage.
        const bool upright = turned_xy == 0.0F && turned_yx == 0.0F && turned_xx > 0.0F && turned_xx == turned_yy;
        if (upright) {
            return FrameTextState::turned;
        }
        key.xx = static_cast<double>(turned_xx);
        key.xy = static_cast<double>(turned_xy);
        key.yx = static_cast<double>(turned_yx);
        key.yy = static_cast<double>(turned_yy);
    }
    key.offset_x = sixty_fourths(static_cast<double>(device_x));
    key.offset_y = sixty_fourths(static_cast<double>(device_y));
    const text::GlyphRunCoverage* const kept = kept_coverage(*memo, key);
    if (kept == nullptr) {
        return FrameTextState::other_turn;
    }
    const text::GlyphRunCoverage& coverage = *kept;
    if (coverage.pixels.empty()) {
        return FrameTextState::blank;
    }
    input.source = std::span<const std::uint8_t>(coverage.pixels.data(), coverage.pixels.size());
    input.source_width = coverage.width;
    input.source_height = coverage.height;
    input.source_row_bytes = coverage.width;
    input.left = static_cast<std::int64_t>(std::floor(device_x)) + coverage.left;
    input.top = static_cast<std::int64_t>(std::floor(device_y)) + coverage.top;
    return FrameTextState::current;
}

// Kept text's coverage (GlyphsPayload::retained): the run coverage the
// painter keeps in the cache (ShapedTextMemo, made by prepare_commands
// before the frame), when it holds this text in this font and was made at
// the draw's scale and phase (run_coverage_fits, the painter's own test in
// draw_retained_text_utf8), placed where the painter places it: the run's
// device origin as the canvas maps it (in float), its whole pixel plus the
// coverage's offset. The source stays empty otherwise, and the run is the
// painter's; the state says why (FrameTextState, asked in its order).
[[nodiscard]] FrameTextState kept_text_coverage(const detail::GlyphsPayload& glyphs, FrameKernelInput& input) noexcept {
    if (glyphs.prepared) {
        return FrameTextState::prepared;
    }
    if (glyphs.degrees != 0.0 || glyphs.orientation != TextOrientation::horizontal) {
        return kept_oriented_coverage(glyphs, input);
    }
    if (!glyphs.retained) {
        return FrameTextState::not_kept;
    }
    if (!(input.map_a > 0.0) || input.map_a != input.map_d || input.map_b != 0.0 || input.map_c != 0.0 ||
        !std::isfinite(input.map_e) ||
        !std::isfinite(input.map_f)) {
        return FrameTextState::map;
    }
    const ShapedTextMemo* const memo = shaped_text_memo(*glyphs.retained);
    if (memo == nullptr) {
        return FrameTextState::no_memo;
    }
    if ((*memo).engine.expired()) {
        return FrameTextState::engine_gone;
    }
    const std::string_view text(glyphs.text);
    const bool same_text = (*memo).font == glyphs.font && (*memo).text_bytes == text.size() &&
                           (*memo).text_hash == std::hash<std::string_view>{}(text);
    if (!same_text) {
        return FrameTextState::other_text;
    }
    const float scale = static_cast<float>(input.map_a);
    const float device_x = static_cast<float>(glyphs.origin.x) * scale + static_cast<float>(input.map_e);
    const float device_y = static_cast<float>(glyphs.origin.y) * scale + static_cast<float>(input.map_f);
    const text::GlyphRunOrigin placement =
        text::glyph_run_origin(static_cast<double>(device_x), static_cast<double>(device_y));
    const text::GlyphRunCoverage& coverage = (*memo).coverage;
    if (coverage.pixels.empty()) {
        const bool made_here = (*memo).coverage_scale == static_cast<double>(scale) &&
                               (*memo).coverage_phase == placement.phase_x && coverage.outside_glyphs == 0U &&
                               coverage.profile_version == text::face_profile_version;
        return made_here ? FrameTextState::blank : FrameTextState::no_coverage;
    }
    if ((*memo).coverage_scale != static_cast<double>(scale)) {
        return FrameTextState::other_scale;
    }
    if ((*memo).coverage_phase != placement.phase_x) {
        return FrameTextState::other_phase;
    }
    if (!run_coverage_fits(coverage, (*memo).coverage_scale, (*memo).coverage_phase, static_cast<double>(scale),
                           placement.phase_x)) {
        return FrameTextState::partial_run;
    }
    input.source = std::span<const std::uint8_t>(coverage.pixels.data(), coverage.pixels.size());
    input.source_width = coverage.width;
    input.source_height = coverage.height;
    input.source_row_bytes = coverage.width;
    input.left = placement.pixel_x + coverage.left;
    input.top = placement.pixel_y + coverage.top;
    return FrameTextState::current;
}

// Whether generate_paint_item draws an item of `kind` and `map` inside a
// transform group: open_own opens one where the map over the picture's
// scale is more than a translation (the same arithmetic as its
// local_transform). Coverage is drawn from its mask with no group
// (draw_coverage).
[[nodiscard]] bool drawn_in_transform_group(const FrameRouteKind kind, const detail::PaintMap& map,
                                            const double picture_scale) noexcept {
    if (kind == FrameRouteKind::coverage_mask || !std::isfinite(picture_scale) || !(picture_scale > 0.0)) {
        return false;
    }
    const double inverse = 1.0 / picture_scale;
    const PaintTransform transform{map.a * inverse, map.b * inverse, map.c * inverse,
                                   map.d * inverse, map.e * inverse, map.f * inverse};
    return !paint_transform_is_translation(transform);
}

// The innermost shaped clip's coverage the list built (in its picture's
// device pixels), placed at the picture's device origin when that is a
// whole pixel; none otherwise.
void shaped_clip_coverage(const detail::PaintList& list, const detail::PaintItem& paint, const Point origin,
                          FrameKernelInput& input) noexcept {
    if (paint.clip_shape >= list.size() || !whole_pixel(origin.x) || !whole_pixel(origin.y)) {
        return;
    }
    const detail::PaintItem& begin = list.item(paint.clip_shape);
    if (begin.kind != detail::PaintItemKind::begin_clip_shape) {
        return;
    }
    const detail::ClipShapePayload& shape = list.clip_shape(begin);
    // The outline, for Skia's antialiased clip of it.
    const detail::PaintGeometry& geometry = shape.geometry;
    input.clip_geometry = true;
    input.clip_nested = begin.clip_shape != detail::no_paint_index;
    input.clip_outline = geometry.outline;
    input.clip_rect = geometry.rect;
    input.clip_radii = geometry.radii;
    input.clip_verbs = geometry.path().verbs;
    input.clip_points = geometry.path().points;
    input.clip_fill_rule = geometry.fill_rule;
    input.clip_map = begin.map;
    input.clip_map.e += origin.x;
    input.clip_map.f += origin.y;
    input.clip_identity = &shape;
    if (!shape.coverage) {
        return;
    }
    const detail::ClipShapeCoverage& coverage = *shape.coverage;
    const std::size_t entries = static_cast<std::size_t>(coverage.width) * static_cast<std::size_t>(coverage.height);
    if (entries == 0U || coverage.coverage.size() < entries) {
        return;
    }
    input.clip_coverage = std::span<const std::uint16_t>(coverage.coverage.data(), entries);
    input.clip_left = coverage.left + static_cast<std::int64_t>(stxlib::round_to_i64_saturated(origin.x));
    input.clip_top = coverage.top + static_cast<std::int64_t>(stxlib::round_to_i64_saturated(origin.y));
    input.clip_width = coverage.width;
    input.clip_height = coverage.height;
}

// A map entry as the canvas's float matrix holds it (part_image_plan reads
// that matrix).
[[nodiscard]] double canvas_value(const double value) noexcept {
    return static_cast<double>(static_cast<float>(value));
}

// A plan's device rectangle and origin for own rectangle `rect`, as the
// canvas maps SkRect::MakeXYWH of it (float): the source's top-left lands on
// the rectangle's.
void mapped_rect(const FrameKernelInput& input, const Rect rect, FrameImagePlan& plan) noexcept {
    const float scale_x = static_cast<float>(input.map_a);
    const float scale_y = static_cast<float>(input.map_d);
    const float offset_x = static_cast<float>(input.map_e);
    const float offset_y = static_cast<float>(input.map_f);
    const float left = static_cast<float>(rect.x);
    const float top = static_cast<float>(rect.y);
    const float right = left + static_cast<float>(rect.width);
    const float bottom = top + static_cast<float>(rect.height);
    plan.left = static_cast<double>(left * scale_x + offset_x);
    plan.top = static_cast<double>(top * scale_y + offset_y);
    plan.right = static_cast<double>(right * scale_x + offset_x);
    plan.bottom = static_cast<double>(bottom * scale_y + offset_y);
    plan.origin_x = plan.left;
    plan.origin_y = plan.top;
}

// The bake the settle made of a material for the draw's scale
// (SkiaRaster::Impl::prepare_material_bake, read by
// draw_retained_baked_surface_material) where its own raster is not drawn as
// it is (made at another scale, or in a scaled picture): kept for this
// material, box and the canvas's uniform scale, with a raster. Null
// otherwise.
[[nodiscard]] const MaterialBakeMemo* material_rebake(const detail::PixelsPayload& pixels,
                                                      const FrameKernelInput& input,
                                                      const double picture_scale) noexcept {
    if (!pixels.material || !pixels.retained) {
        return nullptr;
    }
    if (pixels.part_raster && std::fabs((*pixels.part_raster).scale().value - picture_scale) <= 1.0e-9 &&
        !input.scaled_frame) {
        return nullptr;
    }
    if (!(input.map_a > 0.0) || canvas_value(input.map_a) != canvas_value(input.map_d) || input.map_b != 0.0 ||
        input.map_c != 0.0) {
        return nullptr;
    }
    const MaterialBakeMemo* const memo = material_bake_memo(*pixels.retained);
    if (memo == nullptr || !(*memo).raster) {
        return nullptr;
    }
    const Size box{pixels.material_box.width, pixels.material_box.height};
    if (!material_bake_memo_matches(*memo, *pixels.material, box, canvas_value(input.map_a))) {
        return nullptr;
    }
    if ((*(*memo).raster).scale().value != (*memo).scale) {
        return nullptr;
    }
    return memo;
}

// The image painter's wrap for a pattern's.
[[nodiscard]] FrameImageWrap pattern_wrap(const ImagePatternWrap wrap) noexcept {
    switch (wrap) {
    case ImagePatternWrap::mirror: return FrameImageWrap::mirror;
    case ImagePatternWrap::clamp: return FrameImageWrap::clamp;
    case ImagePatternWrap::tile: break;
    default:
        // tile, and a wrap outside the enumeration, repeat: below.
        break;
    }
    return FrameImageWrap::tile;
}

// An image pattern's share (SkiaRaster::fill_image_pattern): named where
// its tile and the image's recorded pixel size are usable and its wrap
// known; the painter's otherwise.
void pattern_payload(const detail::PixelsPayload& pixels, FrameKernelInput& input) noexcept {
    frame_pattern_input(pixels.image, pixels.tile_size, pixels.source_pixel_size, pixels.wrap, input);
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
        input.pixel_source = pixels.source;
        input.tiled = pixels.tiled;
        input.opacity = material ? std::uint8_t{255U} : stx_skia::blit::opacity_byte(pixels.opacity);
        input.replaces = paint.replaces();
        input.rect = pixels.destination;
        // A material at another scale than its raster's: the bake the settle
        // made for the draw's scale (MaterialBakeMemo), else none.
        const MaterialBakeMemo* const rebaked = material ? material_rebake(pixels, input, picture_scale) : nullptr;
        if (material) {
            input.rect = Rect{pixels.material_box.x - pixels.material_outset,
                              pixels.material_box.y - pixels.material_outset, pixels.destination.width,
                              pixels.destination.height};
        }
        if (rebaked != nullptr) {
            input.rect.x = pixels.material_box.x - (*rebaked).outset;
            input.rect.y = pixels.material_box.y - (*rebaked).outset;
        }
        input.own_size = Size{input.rect.width, input.rect.height};
        input.left = nearest_device_pixel(input.rect.x, input.map_a, input.map_e);
        input.top = nearest_device_pixel(input.rect.y, input.map_d, input.map_f);
        input.live_surface = pixels.source == detail::PixelSource::live_surface ? pixels.live_surface.get() : nullptr;
        // An image pattern: its image named for the generator to read, the
        // tile's size as its own size, the image's recorded pixel size as
        // its shown size (FrameGenerator::resolve_image checks the image
        // against it) and its wrap for the plan.
        if (pixels.source == detail::PixelSource::image && pixels.tiled) {
            pattern_payload(pixels, input);
            break;
        }
        // A region of the raster or no raster (an image, a live surface): no
        // source, the painter's; a whole image, not tiled, is named for the
        // generator to read (FrameGenerator::resolve_image).
        if (pixels.source == detail::PixelSource::image && pixels.source_region.empty() && !pixels.part_raster) {
            input.image = pixels.image;
        }
        const PartRaster* const drawn = rebaked != nullptr ? (*rebaked).raster.get() : pixels.part_raster.get();
        if (drawn == nullptr || pixels.tiled || !pixels.source_region.empty()) {
            break;
        }
        const PartRaster& raster = *drawn;
        // A sliced raster holds no pixels: the generator leases them for
        // the frame (FrameGenerator::resolve_sliced).
        if (raster.sliced()) {
            input.sliced_raster = &raster;
        } else {
            input.source = unchecked_view(raster.pixels());
        }
        input.source_width = raster.extent().width;
        input.source_height = raster.extent().height;
        input.source_row_bytes = raster.row_bytes();
        input.solid = paint.solid() || raster.opaque();
        const PartRasterInterior interior = raster.opaque_interior();
        input.interior = FramePixelRect{interior.left, interior.top, interior.right, interior.bottom};
        // Drawn in place or as a material's bake, its own size is its
        // extent at its own scale (composite_part stretches it over that
        // when the scales differ); stretched, the destination's.
        const double raster_scale = raster.scale().value;
        if ((material || pixels.in_place) && std::isfinite(raster_scale) && raster_scale > 0.0) {
            input.own_size = Size{static_cast<double>(input.source_width) / raster_scale,
                                  static_cast<double>(input.source_height) / raster_scale};
        }
        const FramePixelRect shown = shown_pixels(input);
        const std::int64_t limit = static_cast<std::int64_t>(stx_skia::blit::maximum_extent);
        if (!shown.empty() && shown.right - shown.left <= limit && shown.bottom - shown.top <= limit) {
            input.shown_width = static_cast<std::uint32_t>(shown.right - shown.left);
            input.shown_height = static_cast<std::uint32_t>(shown.bottom - shown.top);
        }
        // One raster pixel per device pixel: the raster made at the scale
        // the item's map draws it at (the picture's, outside a transform
        // group that scales), and drawn in place or stretched over exactly
        // its own size once its corners land on device pixels
        // (composite_part_scaled then blends it unscaled). Any other is
        // sampled (draw_pixels_scaled, or the image painter inside a
        // transform group).
        // A material's bake is drawn as it is at the picture's scale outside
        // a scaled picture, and its bake for the draw's scale where the
        // settle made one (material_rebake); otherwise the painter draws it
        // again.
        const bool scale_matches =
            material ? rebaked != nullptr ||
                           (std::fabs(raster_scale - picture_scale) <= 1.0e-9 && !input.scaled_frame)
                     : std::fabs(raster_scale - input.map_a) <= 1.0e-9 && std::fabs(raster_scale - input.map_d) <= 1.0e-9;
        const bool own_size = material || pixels.in_place ||
                              (input.shown_width == input.source_width && input.shown_height == input.source_height);
        input.one_to_one = scale_matches && own_size;
        // Inside a transform group that shrinks it, Skia samples the copy
        // the painter reduced it to (draw_part_image), made at the settle
        // and kept in the command's cache (PartImageMemo, prepare_commands):
        // sampled from that copy, or not taken where none was kept.
        if (input.transformed && !input.one_to_one && !material) {
            const Rect destination{input.rect.x, input.rect.y, input.own_size.width, input.own_size.height};
            const PartImageMemo* const memo = pixels.retained ? part_image_memo(*pixels.retained) : nullptr;
            const bool kept_for_it = memo != nullptr && (*memo).image && (*memo).raster.get() == &raster &&
                                     (*memo).destination == destination && (*memo).opacity == pixels.opacity;
            if (!kept_for_it) {
                // None kept: taken only where the map does not shrink it.
                const double minimum = skia_map_scale::minimum_map_scale(
                    canvas_value(input.map_a), canvas_value(input.map_c), canvas_value(input.map_b),
                    canvas_value(input.map_d));
                input.unprepared = skia_map_scale::reduced_part_extent(raster.extent(), input.own_size, minimum).reduced;
                break;
            }
            // Kept for it: the reduced copy, or the raster as it is where the
            // map does not shrink it or the resampler refused.
            const std::optional<SkPixmap> peeked = (*(*memo).image).peekPixels();
            if (!peeked || (*peeked).colorType() != kBGRA_8888_SkColorType ||
                (*peeked).alphaType() != kPremul_SkAlphaType) {
                input.unprepared = true;
                break;
            }
            const SkPixmap& kept = *peeked;
            const std::uint32_t kept_width = static_cast<std::uint32_t>(kept.width());
            const std::uint32_t kept_height = static_cast<std::uint32_t>(kept.height());
            if (!(*memo).reduced || (kept_width == input.source_width && kept_height == input.source_height)) {
                break;
            }
            input.source = std::span<const std::uint8_t>(static_cast<const std::uint8_t*>(kept.addr()),
                                                         kept.computeByteSize());
            input.source_width = kept_width;
            input.source_height = kept_height;
            input.source_row_bytes = kept.rowBytes();
            input.interior = FramePixelRect{};
        }
        break;
    }
    case detail::PaintItemKind::coverage: {
        const detail::CoveragePayload& coverage = list.coverage(paint);
        input.colour = coverage.color;
        input.left = stxlib::round_to_i64_saturated(coverage.origin.x + paint.map.e + origin.x);
        input.top = stxlib::round_to_i64_saturated(coverage.origin.y + paint.map.f + origin.y);
        if (!coverage.mask) {
            break;
        }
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
        input.verbs = geometry.path().verbs;
        input.points = geometry.path().points;
        input.fill_rule = geometry.fill_rule;
        input.stroke = shape.stroke;
        break;
    }
    case detail::PaintItemKind::gradient: {
        const detail::GradientPayload& gradient = list.gradient(paint);
        const detail::PaintGeometry& geometry = gradient.geometry;
        input.rect = geometry.rect;
        input.radii = geometry.radii;
        input.verbs = geometry.path().verbs;
        input.points = geometry.path().points;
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
        } else if (gradient.prepared_owner != nullptr) {
            // The producer's own ramp (PaintListWriter::emit_prepared_gradient).
            input.ramp_offsets = gradient.prepared_offsets;
            input.ramp_samples = gradient.prepared_samples;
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
        input.text = std::string_view(glyphs.text);
        input.font = glyphs.font;
        input.text_degrees = glyphs.degrees;
        input.orientation = glyphs.orientation;
        input.text_state = kept_text_coverage(glyphs, input);
        break;
    }
    // Groups and clip shapes are the painter's own composites, drawn by the walk
    // around this call, never an item of their own here.
    default:
        break;
    }
}

// The kinds the painter's own composites draw (under the mask they follow;
// Skia draws the rest, under its antialiased clip).
[[nodiscard]] bool composite_kind(const FrameRouteKind kind) noexcept {
    return kind == FrameRouteKind::pixels_in_place || kind == FrameRouteKind::pixels_other ||
           kind == FrameRouteKind::coverage_mask || kind == FrameRouteKind::glyphs;
}

// A shaped clip's outline as the painter clips to it (clipRRect, clipPath):
// in own coordinates.
[[nodiscard]] SkPath clip_outline_path(const FrameKernelInput& input) {
    switch (input.clip_outline) {
    case detail::PaintOutline::rect: return SkPath::Rect(sk_rect(input.clip_rect));
    case detail::PaintOutline::rounded_rect: return SkPath::RRect(own_rrect(input.clip_rect, input.clip_radii));
    case detail::PaintOutline::path: {
        const PaintPathView view{input.clip_verbs, input.clip_points};
        if (!valid_paint_path(view)) {
            return SkPath{};
        }
        const SkPathFillType fill =
            input.clip_fill_rule == PolygonFillRule::even_odd ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding;
        return skia_paint_path::built_path(view, fill);
    }
    // A line clips nothing (no area), nor does an outline outside the enumeration:
    // the empty path.
    default: return SkPath{};
    }
}

// Skia's antialiased clip of the item's shaped clip (SkAAClip: the outline
// mapped to device pixels and scan converted as an antialiased path fill),
// as 0..256 per device pixel over the outline's pixels within the target
// and the band, in scratch.clip_mask; the last one built is kept for the
// next item under the same clip. Nothing where it covers no pixel there.
[[nodiscard]] Generated skia_clip_mask(const FrameKernelInput& input, const FrameTarget& target,
                                       const double band_top, const double band_bottom,
                                       FrameKernelScratch& scratch) {
    const detail::PaintMap& map = input.clip_map;
    const SkMatrix matrix = SkMatrix::MakeAll(static_cast<SkScalar>(map.a), static_cast<SkScalar>(map.c),
                                              static_cast<SkScalar>(map.e), static_cast<SkScalar>(map.b),
                                              static_cast<SkScalar>(map.d), static_cast<SkScalar>(map.f), 0.0F,
                                              0.0F, 1.0F);
    const SkPath device = clip_outline_path(input).makeTransform(matrix);
    const SkRect bounds = device.getBounds();
    if (!bounds.isFinite()) {
        return Generated::refused;
    }
    const std::int64_t left = std::max<std::int64_t>(static_cast<std::int64_t>(std::floor(bounds.left())), 0);
    const std::int64_t top = std::max<std::int64_t>(
        {static_cast<std::int64_t>(std::floor(bounds.top())), static_cast<std::int64_t>(std::floor(band_top)), 0});
    const std::int64_t right =
        std::min<std::int64_t>(static_cast<std::int64_t>(std::ceil(bounds.right())), target.width);
    const std::int64_t bottom = std::min<std::int64_t>(
        {static_cast<std::int64_t>(std::ceil(bounds.bottom())), static_cast<std::int64_t>(std::ceil(band_bottom)),
         static_cast<std::int64_t>(target.height)});
    const std::array<std::int64_t, 4> area{left, top, right, bottom};
    const detail::PaintMap& kept = scratch.clip_map;
    const bool same = input.clip_identity != nullptr && scratch.clip_identity == input.clip_identity &&
                      kept.a == map.a && kept.b == map.b && kept.c == map.c && kept.d == map.d && kept.e == map.e &&
                      kept.f == map.f && area == scratch.clip_area;
    if (same) {
        return scratch.clip_empty ? Generated::nothing : Generated::blend;
    }
    scratch.clip_identity = nullptr;
    if (right <= left || bottom <= top) {
        return Generated::nothing;
    }
    // The clip mask's cut to the target (frame_kernel_area's twin for clips).
    STXLIB_REQUIRE(left >= 0 && top >= 0 && right <= static_cast<std::int64_t>(target.width) &&
                       bottom <= static_cast<std::int64_t>(target.height),
                   "skia_clip_mask: an area handed on lies outside the target");
    const SkIRect pixels = SkIRect::MakeLTRB(static_cast<std::int32_t>(left), static_cast<std::int32_t>(top),
                                             static_cast<std::int32_t>(right), static_cast<std::int32_t>(bottom));
    const Generated made = mapped_path_coverage(stx_skia::kernels::identity_map(), device, pixels, scratch,
                                                stx_skia::kernels::CoverageUse::plane);
    if (made == Generated::refused) {
        return made;
    }
    scratch.clip_identity = input.clip_identity;
    scratch.clip_map = map;
    scratch.clip_area = area;
    scratch.clip_empty = made == Generated::nothing;
    if (scratch.clip_empty) {
        return made;
    }
    // Skia's clip alpha a (0..255) as the blitters' 0..256: a whole pixel
    // whole, the product with an item's coverage within 1 of Skia's
    // SkMulDiv255Round.
    const stx_skia::kernels::CoverageView view = scratch.coverage.view();
    const std::size_t width = static_cast<std::size_t>(view.width);
    const std::size_t height = static_cast<std::size_t>(view.height);
    std::size_t mask_size = 0U;
    if (__builtin_mul_overflow(width, height, &mask_size)) {
        // Nothing is kept for the next item: the clip was not built.
        scratch.clip_identity = nullptr;
        return Generated::refused;
    }
    scratch.clip_mask.resize(mask_size);
    for (std::size_t row = 0U; row < height; ++row) {
        const std::uint8_t* const line = view.pixels.data() + row * view.row_bytes;
        std::uint16_t* const out = scratch.clip_mask.data() + row * width;
        for (std::size_t column = 0U; column < width; ++column) {
            const std::uint16_t alpha = line[column];
            out[column] = static_cast<std::uint16_t>(alpha + (alpha >> 7U));
        }
    }
    scratch.clip_left = view.left;
    scratch.clip_top = view.top;
    scratch.clip_width = static_cast<std::uint32_t>(width);
    scratch.clip_height = static_cast<std::uint32_t>(height);
    return Generated::blend;
}

} // namespace

void frame_pattern_input(const ImageId image, const Size tile, const Size source, const ImagePatternWrap wrap,
                         FrameKernelInput& input) noexcept {
    const bool known_wrap = wrap == ImagePatternWrap::tile || wrap == ImagePatternWrap::mirror ||
                            wrap == ImagePatternWrap::clamp;
    const double limit = static_cast<double>(stx_skia::blit::maximum_extent);
    const bool usable = known_wrap && std::isfinite(tile.width) && std::isfinite(tile.height) && tile.width > 0.0 &&
                        tile.height > 0.0 && source.width >= 1.0 && source.height >= 1.0 && source.width <= limit &&
                        source.height <= limit && source.width == std::floor(source.width) &&
                        source.height == std::floor(source.height);
    if (!usable) {
        return;
    }
    input.image = image;
    input.own_size = tile;
    input.shown_width = static_cast<std::uint32_t>(source.width);
    input.shown_height = static_cast<std::uint32_t>(source.height);
    input.image_plan.wrap = pattern_wrap(wrap);
}

bool frame_kernel_input(const FrameBatchItem& item, const double batch_scale, FrameKernelInput& input) noexcept {
    if (item.kind != FrameBatchItemKind::paint_item || item.chunk == nullptr) {
        return false;
    }
    const detail::PaintList& list = (*item.chunk).paint_list();
    if (item.paint_index >= list.size()) {
        return false;
    }
    const detail::PaintItem& paint = list.item(item.paint_index);
    const std::optional<FrameRouteKind> kind = route_kind(list, paint);
    if (!kind) {
        return false;
    }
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
    input.map_b = paint.map.b;
    input.map_c = paint.map.c;
    input.transformed = drawn_in_transform_group(*kind, paint.map, batch_scale * item.frame.scale);
    input.scaled_frame = item.frame.scale != 1.0;
    input.box = Rect{paint.box.x + origin.x, paint.box.y + origin.y, paint.box.width, paint.box.height};
    const Rect batch_clip{item.clip.x * batch_scale, item.clip.y * batch_scale, item.clip.width * batch_scale,
                          item.clip.height * batch_scale};
    const Rect own_clip{paint.clip.x + origin.x, paint.clip.y + origin.y, paint.clip.width, paint.clip.height};
    input.clip = intersection(batch_clip, own_clip);
    if (input.shaped_clip) {
        shaped_clip_coverage(list, paint, origin, input);
    }
    fill_payload(list, paint, origin, batch_scale * item.frame.scale, input);
    plan_frame_image(input);
    return true;
}

void plan_frame_image(FrameKernelInput& input) noexcept {
    // A pattern's wrap, set by its payload, stays.
    const FrameImageWrap wrap = input.image_plan.wrap;
    input.image_plan = FrameImagePlan{};
    input.image_plan.wrap = wrap;
    const bool pixels = input.kind == FrameRouteKind::pixels_in_place || input.kind == FrameRouteKind::pixels_other;
    if (!pixels || input.source.empty() || input.source_width == 0U || input.source_height == 0U || input.unprepared) {
        return;
    }
    if (!input.axis_aligned || input.map_b != 0.0 || input.map_c != 0.0 || !(input.map_a > 0.0) ||
        !(input.map_d > 0.0) || !std::isfinite(input.map_a) || !std::isfinite(input.map_d) ||
        !std::isfinite(input.map_e) || !std::isfinite(input.map_f)) {
        return;
    }
    FrameImagePlan plan{};
    plan.wrap = wrap;
    const detail::PixelSource source = input.pixel_source;
    const bool image = source == detail::PixelSource::image;
    const bool live = source == detail::PixelSource::live_surface;
    const double width = static_cast<double>(input.source_width);
    const double height = static_cast<double>(input.source_height);
    if (input.one_to_one && !input.tiled && (!input.transformed || unit_map_raster(input) || image || live)) {
        // One source pixel per device pixel from (left, top): a raster in
        // place, a material's bake, an image or a live frame on whole
        // device pixels.
        plan.origin_x = static_cast<double>(input.left);
        plan.origin_y = static_cast<double>(input.top);
        plan.left = plan.origin_x;
        plan.top = plan.origin_y;
        plan.right = plan.origin_x + width;
        plan.bottom = plan.origin_y + height;
        plan.edges = FrameImageEdges::whole;
        plan.wrap = FrameImageWrap::clamp;
    } else if (image && input.tiled) {
        // fill_image_pattern: the destination filled without antialiasing,
        // each tile its own size showing the image's pixels, the first at
        // the destination's top-left, sampled linearly under the wrap (the
        // kept device tile repeats the same samples where it is used).
        plan.scale_x = input.map_a * input.own_size.width / width;
        plan.scale_y = input.map_d * input.own_size.height / height;
        mapped_rect(input, input.rect, plan);
        plan.edges = FrameImageEdges::rounded;
    } else if (image) {
        // draw_image: the image (or its reduced copy) over the destination,
        // linear, antialiased.
        plan.scale_x = input.map_a * input.rect.width / width;
        plan.scale_y = input.map_d * input.rect.height / height;
        mapped_rect(input, input.rect, plan);
        plan.edges = FrameImageEdges::antialiased;
        plan.wrap = FrameImageWrap::clamp;
    } else if (input.transformed && source != detail::PixelSource::material && !live) {
        // draw_part_image: the raster (or its reduced copy) over its own
        // rectangle, linear, as an aliased rectangle.
        const Rect own{input.rect.x, input.rect.y, input.own_size.width, input.own_size.height};
        if (!(own.width > 0.0) || !(own.height > 0.0) || !std::isfinite(own.width) || !std::isfinite(own.height)) {
            return;
        }
        plan.scale_x = input.map_a * own.width / width;
        plan.scale_y = input.map_d * own.height / height;
        mapped_rect(input, own, plan);
        plan.edges = FrameImageEdges::rounded;
        plan.wrap = FrameImageWrap::clamp;
    } else {
        return;
    }
    plan.planned = true;
    input.image_plan = plan;
}

bool frame_kernel_takes(const FrameKernelInput& input) noexcept {
    // Under a shaped clip: the composites' kinds with its coverage whole,
    // the others with its outline (Skia's clip of it), under no other.
    if (input.shaped_clip && !composite_kind(input.kind)) {
        if (!input.clip_geometry || input.clip_nested) {
            return false;
        }
    } else if (input.shaped_clip && !(analytic_rounded_clip(input) && !input.transformed && !input.scaled_frame)) {
        // Under any other shaped clip than a rounded outline the composites
        // keep themselves (composite_clip), its coverage, whole.
        const std::size_t entries =
            static_cast<std::size_t>(input.clip_width) * static_cast<std::size_t>(input.clip_height);
        if (entries == 0U || input.clip_coverage.size() < entries) {
            return false;
        }
    }
    if (!std::isfinite(input.map_e) || !std::isfinite(input.map_f)) {
        return false;
    }
    if (!input.axis_aligned) {
        return turned_shape_takes(input);
    }
    if (!std::isfinite(input.map_a) || !std::isfinite(input.map_d) || input.map_a == 0.0 || input.map_d == 0.0) {
        return false;
    }
    switch (input.kind) {
    case FrameRouteKind::fill_store:
    case FrameRouteKind::fill_blend:
        return true;
    case FrameRouteKind::pixels_in_place:
    case FrameRouteKind::pixels_other: {
        // Planned for the image painter (plan_frame_image): a raster one
        // to one (a material's bake for this scale among them), an image,
        // a pattern, a live frame, a raster resampled inside a transform
        // group. Otherwise a part raster stretched outside one, sampled as
        // composite_part_scaled samples it; a material not drawn from a
        // bake for this scale is the painter's (drawn again).
        if (input.source.empty() || input.unprepared) {
            return false;
        }
        if (input.image_plan.planned) {
            return true;
        }
        if (input.pixel_source != detail::PixelSource::part_raster || input.transformed || input.one_to_one) {
            return false;
        }
        return input.map_a > 0.0 && input.map_d > 0.0 && input.shown_width > 0U && input.shown_height > 0U;
    }
    case FrameRouteKind::coverage_mask: {
        if (input.map_a != 1.0 || input.map_d != 1.0) {
            return false;
        }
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
        // A hairline among them, in its hairline colour.
        return std::isfinite(input.stroke.width) && input.stroke.width >= 0.0;
    case FrameRouteKind::path_stroke:
        // A valid trim (cut in the core, as the painter cuts it); a hairline
        // only of straight edges (no generator draws a curved hairline).
        if (!valid_stroke_trim(input.stroke.trim)) {
            return false;
        }
        return !hairline_stroke(input, input.stroke.width) || straight_hairline_path(input);
    case FrameRouteKind::gradient:
        return gradient_takes(input);
    case FrameRouteKind::shadow:
        return shadow_takes(input);
    case FrameRouteKind::glyphs: {
        // Kept text whose coverage was found current (kept_text_coverage),
        // or blank (drawn as nothing); any other run is the painter's.
        if (input.text_state == FrameTextState::blank) {
            return true;
        }
        if (input.source.empty() || input.source_width == 0U || input.source_height == 0U ||
            input.source_row_bytes < input.source_width) {
            return false;
        }
        const std::size_t needed = input.source_row_bytes * static_cast<std::size_t>(input.source_height);
        return input.source.size() >= needed;
    }
    // count names no route; a kind outside the enumeration has nothing to draw.
    default:
        return false;
    }
}

FramePixelRect frame_kernel_area(const FrameKernelInput& input, const FrameTarget& target) noexcept {
    const Rect box = input.box;
    const Rect clip = input.clip;
    FramePixelRect area{};
    if (!box.finite() || !clip.finite() || box.empty() || clip.empty()) {
        return area;
    }
    const double left = std::max({std::floor(box.x) - 1.0, std::floor(clip.x), 0.0});
    const double top = std::max({std::floor(box.y) - 1.0, std::floor(clip.y), 0.0});
    const double right = std::min({std::ceil(box.right()) + 1.0, std::ceil(clip.right()), static_cast<double>(target.width)});
    const double bottom =
        std::min({std::ceil(box.bottom()) + 1.0, std::ceil(clip.bottom()), static_cast<double>(target.height)});
    if (!(right > left) || !(bottom > top)) {
        return area;
    }
    // The frame renderer's clip to its target: every kernel's pixel area
    // comes from here (and skia_clip_mask's from its own cut below), so an
    // item laid out at any size hands on only pixels inside the target.
    STXLIB_REQUIRE(left >= 0.0 && top >= 0.0 && right <= static_cast<double>(target.width) &&
                       bottom <= static_cast<double>(target.height),
                   "frame_kernel_area: an area handed on lies outside the target");
    area.left = static_cast<std::int64_t>(left);
    area.top = static_cast<std::int64_t>(top);
    area.right = static_cast<std::int64_t>(right);
    area.bottom = static_cast<std::int64_t>(bottom);
    return area;
}

bool draw_frame_kernel_input(const FrameKernelInput& input, const FrameTarget& frame_target, const double band_top,
                             const double band_bottom, FrameKernelScratch& scratch) {
    const std::size_t index = static_cast<std::size_t>(input.kind);
    if (index >= frame_route_kind_count || !frame_kernel_written[index]) {
        return false;
    }
    const stx_skia::blit::BlitTarget target{frame_target.pixels, frame_target.row_bytes, frame_target.width,
                                            frame_target.height, frame_target.opaque};
    // A blend in a colour of no alpha changes no pixel: drawn, as nothing
    // (the painter's canvas drops it too, SkPaint::nothingToDraw).
    if (blends_nothing(input)) {
        return true;
    }
    // The kinds the painter's own composites draw, under their clip.
    if (input.kind == FrameRouteKind::pixels_in_place || input.kind == FrameRouteKind::pixels_other ||
        input.kind == FrameRouteKind::coverage_mask || input.kind == FrameRouteKind::glyphs) {
        const std::optional<stx_skia::blit::BlitClip> clip = composite_clip(input, frame_target, band_top, band_bottom);
        // Nothing of it within the target and its clip: drawn, as nothing.
        if (!clip) {
            return true;
        }
        if (input.kind == FrameRouteKind::pixels_in_place || input.kind == FrameRouteKind::pixels_other) {
            return draw_pixels(input, target, *clip, scratch);
        }
        if (input.kind == FrameRouteKind::coverage_mask) {
            return draw_mask(input, target, *clip);
        }
        return draw_glyphs(input, target, *clip);
    }
    // The painter's own draws under a shaped clip: under Skia's clip of it.
    if (input.shaped_clip && input.clip_geometry) {
        const Generated mask = skia_clip_mask(input, frame_target, band_top, band_bottom, scratch);
        if (mask == Generated::nothing) {
            return true;
        }
        if (mask == Generated::refused) {
            return false;
        }
        FrameKernelInput clipped = input;
        clipped.clip_coverage = std::span<const std::uint16_t>(scratch.clip_mask.data(), scratch.clip_mask.size());
        clipped.clip_left = scratch.clip_left;
        clipped.clip_top = scratch.clip_top;
        clipped.clip_width = scratch.clip_width;
        clipped.clip_height = scratch.clip_height;
        clipped.clip_geometry = false;
        return draw_frame_kernel_input(clipped, frame_target, band_top, band_bottom, scratch);
    }
    const std::optional<stx_skia::blit::BlitClip> clip = blit_clip(input, frame_target, band_top, band_bottom);
    // Nothing of it within the target and its clip: drawn, as nothing.
    if (!clip) {
        return true;
    }
    switch (input.kind) {
    case FrameRouteKind::fill_store: return draw_fill_store(input, target, *clip);
    case FrameRouteKind::gradient: return draw_gradient(input, frame_target, target, band_top, band_bottom, scratch);
    case FrameRouteKind::shadow: return draw_shadow(input, frame_target, target, band_top, band_bottom, scratch);
    // The coverage kinds are drawn below, after their area is found; the pixel
    // kinds and the painter's own do not reach this route.
    default: break;
    }
    const std::optional<SkIRect> area = coverage_area(input, frame_target, band_top, band_bottom);
    if (!area) {
        return true;
    }
    if (!input.axis_aligned) {
        return draw_turned_shape(input, target, *clip, *area, scratch);
    }
    switch (input.kind) {
    case FrameRouteKind::fill_blend: return draw_fill_blend(input, target, *clip, *area);
    case FrameRouteKind::rect_fill: return draw_rect_fill(input, target, *clip, *area);
    case FrameRouteKind::rounded_rect_fill: return draw_rounded_rect_fill(input, target, *clip, *area, scratch);
    case FrameRouteKind::rect_stroke: return draw_rect_stroke(input, target, *clip, *area);
    case FrameRouteKind::rounded_rect_stroke: return draw_rounded_rect_stroke(input, target, *clip, *area, scratch);
    case FrameRouteKind::line: return draw_line(input, target, *clip, *area, scratch);
    case FrameRouteKind::path_fill: return draw_path_fill(input, target, *clip, *area, scratch);
    case FrameRouteKind::path_stroke: return draw_path_stroke(input, target, *clip, *area, scratch);
    // Every other kind is not a coverage kind (the caller routed it by
    // frame_route): it is not drawn here.
    default: return false;
    }
}

} // namespace gui_forms::render::frame
