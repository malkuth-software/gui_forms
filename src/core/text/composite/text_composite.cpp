// The shared composite (ADR-004) drawn through stx_skia's blitters
// (stx_skia/blit_kernels.hpp), the one implementation of its integer
// arithmetic: this file keeps the toolkit's types and validation order and
// hands the pixels to stx_skia::blit. The block kernels, the clip coverage
// and the blends live there.
#include "text_composite.hpp"

#include "gui_forms/types/painter/painter.hpp"

#include <stxlib/casts.hpp>

#include <stx_skia/blit_kernels.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace gui_forms::detail {
namespace {

namespace blit = stx_skia::blit;

// Coordinates beyond this are refused rather than risking overflow (the
// blitters' limit).
constexpr double coordinate_limit = blit::coordinate_limit;

bool valid_target(const TextCompositeTarget& target) noexcept {
    const bool valid = target.width != 0U && target.height != 0U && target.stride >= target.width &&
                       target.height <= target.pixels.size() / target.stride;
    return valid;
}

blit::BlitTarget blit_target(const TextCompositeTarget& target) noexcept {
    blit::BlitTarget result{};
    result.pixels = stxlib::byte_view<std::uint8_t>(target.pixels.data());
    result.row_bytes = target.stride * 4U;
    result.width = target.width;
    result.height = target.height;
    result.opaque = target.opaque;
    return result;
}

blit::ClipArea clip_area(const Rect rect) noexcept {
    const blit::ClipArea area{rect.x, rect.y, rect.width, rect.height};
    return area;
}

// The clip as the blitters take it. `hold_radii` holds a negative radius at
// 0 (text_clip_coverage reads one so; the composites refuse it).
std::optional<blit::BlitClip> blit_clip(const TextCompositeClip& clip, const bool hold_radii) noexcept {
    blit::ClipShape shape{};
    shape.rect = clip_area(clip.rect);
    if (clip.rounded) {
        const double radius = hold_radii && clip.radius < 0.0 ? 0.0 : clip.radius;
        shape.rounded = blit::RoundedClipArea{clip_area(clip.rounded_rect), radius};
        // The outer clip is read only beside an inner one.
        if (clip.outer_rounded) {
            const double outer_radius = hold_radii && clip.outer_radius < 0.0 ? 0.0 : clip.outer_radius;
            shape.outer_rounded = blit::RoundedClipArea{clip_area(clip.outer_rounded_rect), outer_radius};
        }
    }
    if (clip.masked) {
        shape.mask = blit::CoverageClipView{clip.mask.coverage, clip.mask.width, clip.mask.height, clip.mask.left,
                                            clip.mask.top};
    }
    return blit::clip_of_shape(shape);
}

bool beyond_limit(const std::int64_t value) noexcept {
    return std::abs(value) > static_cast<std::int64_t>(coordinate_limit);
}

TextCompositeStatus status_of(const blit::BlitStatus status) noexcept {
    if (status == blit::BlitStatus::success) {
        return TextCompositeStatus::success;
    }
    return TextCompositeStatus::invalid_geometry;
}

bool part_source_fits(const PartRasterSource& source) noexcept {
    const std::size_t row_pixel_bytes = static_cast<std::size_t>(source.width) * 4U;
    if (source.row_bytes < row_pixel_bytes || source.pixels.size() < row_pixel_bytes) {
        return false;
    }
    const std::size_t last_row = static_cast<std::size_t>(source.height) - 1U;
    const std::size_t room = source.pixels.size() - row_pixel_bytes;
    const bool fits = last_row <= room / source.row_bytes;
    return fits;
}

blit::Blend blit_blend(const PartCompositeBlend blend) noexcept {
    switch (blend) {
    case PartCompositeBlend::source_over: return blit::Blend::source_over;
    case PartCompositeBlend::plus: return blit::Blend::plus;
    case PartCompositeBlend::multiply: return blit::Blend::multiply;
    case PartCompositeBlend::screen: return blit::Blend::screen;
    case PartCompositeBlend::copy: return blit::Blend::copy;
    case PartCompositeBlend::overlay: return blit::Blend::overlay;
    case PartCompositeBlend::darken: return blit::Blend::darken;
    case PartCompositeBlend::lighten: return blit::Blend::lighten;
    case PartCompositeBlend::color_dodge: return blit::Blend::color_dodge;
    case PartCompositeBlend::color_burn: return blit::Blend::color_burn;
    case PartCompositeBlend::hard_light: return blit::Blend::hard_light;
    case PartCompositeBlend::soft_light: return blit::Blend::soft_light;
    case PartCompositeBlend::difference: return blit::Blend::difference;
    case PartCompositeBlend::exclusion: return blit::Blend::exclusion;
    }
    return blit::Blend::source_over;
}

} // namespace

std::uint32_t text_clip_coverage(const TextCompositeClip clip, const std::int64_t x, const std::int64_t y) noexcept {
    const std::optional<blit::BlitClip> prepared = blit_clip(clip, true);
    if (!prepared.has_value()) {
        return 0U;
    }
    return blit::clip_coverage(*prepared, x, y);
}

TextCompositeStatus composite_text_coverage(const TextCoverage coverage, const TextCompositeTarget target,
                                            const TextCompositeClip clip, const Color color,
                                            const TextCompositeMode mode) noexcept {
    if (!valid_target(target)) {
        return TextCompositeStatus::invalid_geometry;
    }
    const std::optional<blit::BlitClip> prepared = blit_clip(clip, false);
    if (!prepared.has_value() || beyond_limit(coverage.left) || beyond_limit(coverage.top)) {
        return TextCompositeStatus::invalid_geometry;
    }
    const bool source = mode == TextCompositeMode::source;
    if (coverage.width == 0 || coverage.height == 0 || (color.alpha == 0 && !source)) {
        return TextCompositeStatus::success;
    }
    if (coverage.height > coverage.pixels.size() / coverage.width) {
        return TextCompositeStatus::invalid_geometry;
    }
    blit::CoverageRow row{};
    row.coverage = blit::CoverageSource{coverage.pixels, coverage.width, coverage.height, coverage.width,
                                        coverage.left, coverage.top};
    row.colour = blit::StraightColour{color.red, color.green, color.blue, color.alpha};
    row.mode = source ? blit::CoverageMode::source : blit::CoverageMode::source_over;
    const blit::BlitStatus status =
        blit::blend_coverage(blit_target(target), *prepared, std::span<const blit::CoverageRow>(&row, 1U));
    return status_of(status);
}

std::uint32_t soft_light_term(const std::uint32_t backdrop, const std::uint32_t source) noexcept {
    return blit::soft_light_term(backdrop, source);
}

std::uint8_t part_composite_opacity(const double opacity) noexcept {
    return blit::opacity_byte(opacity);
}

TextCompositeStatus composite_part_raster(const PartRasterSource source, const TextCompositeTarget target,
                                          const TextCompositeClip clip, const std::uint8_t opacity) noexcept {
    if (!valid_target(target)) {
        return TextCompositeStatus::invalid_geometry;
    }
    const std::optional<blit::BlitClip> prepared = blit_clip(clip, false);
    if (!prepared.has_value() || beyond_limit(source.left) || beyond_limit(source.top) ||
        static_cast<double>(source.shown_width) > coordinate_limit ||
        static_cast<double>(source.shown_height) > coordinate_limit) {
        return TextCompositeStatus::invalid_geometry;
    }
    if (source.width == 0 || source.height == 0) {
        return TextCompositeStatus::success;
    }
    if (!part_source_fits(source)) {
        return TextCompositeStatus::invalid_geometry;
    }
    if (opacity == 0U) {
        return TextCompositeStatus::success;
    }
    const blit::PixelSource pixels{source.pixels, source.width, source.height, source.row_bytes};
    const blit::Blend blend = blit_blend(source.blend);
    const bool scaled = (source.shown_width != 0U && source.shown_width != source.width) ||
                        (source.shown_height != 0U && source.shown_height != source.height);
    const blit::BlitTarget raster = blit_target(target);
    if (!scaled) {
        blit::PixelsRow row{};
        row.source = pixels;
        row.left = source.left;
        row.top = source.top;
        row.opacity = opacity;
        row.blend = blend;
        row.solid = source.opaque;
        row.solid_interior = blit::PixelRect{source.opaque_left, source.opaque_top, source.opaque_right,
                                             source.opaque_bottom};
        const blit::BlitStatus status =
            blit::blend_pixels(raster, *prepared, std::span<const blit::PixelsRow>(&row, 1U));
        return status_of(status);
    }
    blit::ScaledPixelsRow row{};
    row.source = pixels;
    row.left = source.left;
    row.top = source.top;
    row.shown_width = source.shown_width;
    row.shown_height = source.shown_height;
    row.opacity = opacity;
    row.blend = blend;
    const blit::BlitStatus status =
        blit::blend_pixels_scaled(raster, *prepared, std::span<const blit::ScaledPixelsRow>(&row, 1U));
    return status_of(status);
}

PartCompositeBlend part_composite_blend(const PaintGroupComposite composite) noexcept {
    switch (composite) {
    case PaintGroupComposite::source_over: return PartCompositeBlend::source_over;
    case PaintGroupComposite::plus: return PartCompositeBlend::plus;
    case PaintGroupComposite::multiply: return PartCompositeBlend::multiply;
    case PaintGroupComposite::screen: return PartCompositeBlend::screen;
    case PaintGroupComposite::copy: return PartCompositeBlend::copy;
    case PaintGroupComposite::overlay: return PartCompositeBlend::overlay;
    case PaintGroupComposite::darken: return PartCompositeBlend::darken;
    case PaintGroupComposite::lighten: return PartCompositeBlend::lighten;
    case PaintGroupComposite::color_dodge: return PartCompositeBlend::color_dodge;
    case PaintGroupComposite::color_burn: return PartCompositeBlend::color_burn;
    case PaintGroupComposite::hard_light: return PartCompositeBlend::hard_light;
    case PaintGroupComposite::soft_light: return PartCompositeBlend::soft_light;
    case PaintGroupComposite::difference: return PartCompositeBlend::difference;
    case PaintGroupComposite::exclusion: return PartCompositeBlend::exclusion;
    }
    return PartCompositeBlend::source_over;
}

} // namespace gui_forms::detail
