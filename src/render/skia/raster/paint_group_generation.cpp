#include "paint_group_generation.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <exception>
#include <new>
#include <span>

// Groups as items (paint_group_generation.hpp).

namespace gui_forms::render {
namespace {

using stx_skia::blit::PixelRect;

[[nodiscard]] bool empty_rect(const PixelRect& rect) noexcept {
    return rect.right <= rect.left || rect.bottom <= rect.top;
}

[[nodiscard]] PixelRect intersected(const PixelRect& left, const PixelRect& right) noexcept {
    const PixelRect both{std::max(left.left, right.left), std::max(left.top, right.top),
                         std::min(left.right, right.right), std::min(left.bottom, right.bottom)};
    return both;
}

// The whole device pixels a rectangle touches (empty for one not finite).
[[nodiscard]] PixelRect pixels_of(const Rect rect) noexcept {
    const double limit = stx_skia::blit::coordinate_limit;
    if (!rect.finite() || rect.empty()) return PixelRect{};
    const double left = std::clamp(std::floor(rect.x), -limit, limit);
    const double top = std::clamp(std::floor(rect.y), -limit, limit);
    const double right = std::clamp(std::ceil(rect.right()), -limit, limit);
    const double bottom = std::clamp(std::ceil(rect.bottom()), -limit, limit);
    const PixelRect pixels{gui_forms::detail::saturating_cast<std::int64_t>(left), gui_forms::detail::saturating_cast<std::int64_t>(top),
                           gui_forms::detail::saturating_cast<std::int64_t>(right), gui_forms::detail::saturating_cast<std::int64_t>(bottom)};
    return pixels;
}

[[nodiscard]] PixelRect raster_pixels(const PaintRaster& raster) noexcept {
    const PixelRect pixels{raster.left, raster.top, raster.left + static_cast<std::int64_t>(raster.width),
                           raster.top + static_cast<std::int64_t>(raster.height)};
    return pixels;
}

// Whether the group needs an image of its own (SkiaRaster::begin_group's
// rule).
[[nodiscard]] bool isolates(const detail::GroupPayload& group) noexcept {
    const bool isolate = group.opacity < 1.0 || group.isolated ||
                         group.composite != PaintGroupComposite::source_over || group.effect != nullptr;
    return isolate;
}

} // namespace

// The steps of one group, with the scratch's private storage.
class PaintGroupGeneration final {
public:
    // The image of level `level`, cleared over `width` x `height`: false
    // when it cannot be held.
    static bool prepare_level(PaintGroupScratch& scratch, std::size_t level, std::uint32_t width,
                              std::uint32_t height) noexcept {
        std::vector<std::uint8_t>& pixels = scratch.levels_[level].pixels;
        const std::size_t bytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4U;
        try {
            if (pixels.size() < bytes) pixels.resize(bytes);
        } catch (const std::exception&) {
            // std::bad_alloc, or std::length_error past max_size: not held.
            return false;
        }
        std::fill(pixels.begin(), pixels.begin() + static_cast<std::ptrdiff_t>(bytes), std::uint8_t{0U});
        return true;
    }

    static PaintGroupResult generate(const detail::PaintList& list, const std::uint32_t begin,
                                     const PaintRaster& target, const PixelRect& clip,
                                     const stx_skia::blit::BlitClip& composite_clip, PaintRangeGenerator& inner,
                                     PaintGroupScratch& scratch) {
        if (begin >= list.size()) return PaintGroupResult::refused;
        const detail::PaintItem& item = list.item(begin);
        if (item.kind != detail::PaintItemKind::begin_group || item.partner == detail::no_paint_index ||
            item.partner <= begin || item.partner >= list.size()) {
            ++scratch.counts_.refused;
            return PaintGroupResult::refused;
        }
        const detail::GroupPayload& group = list.group(item);
        const std::uint32_t first = begin + 1U;
        const std::uint32_t end = item.partner;
        // What is shown: the box (the bounds and the effect's reach), under
        // the clip, on the raster.
        const PixelRect shown = intersected(intersected(pixels_of(item.box), clip), raster_pixels(target));
        if (!(group.opacity > 0.0) || empty_rect(shown)) {
            ++scratch.counts_.empty;
            return PaintGroupResult::empty;
        }
        // The group's own items stay within its bounds.
        const PixelRect own = pixels_of(item.map.bounds_of(group.bounds));
        if (!isolates(group)) {
            inner.generate_range(list, first, end, target, intersected(shown, own), scratch);
            ++scratch.counts_.direct;
            return PaintGroupResult::direct;
        }
        if (scratch.depth_ >= maximum_paint_group_depth) {
            // Refused by name, as a painter refuses it: drawn without
            // isolation, limited to its bounds.
            inner.generate_range(list, first, end, target, intersected(shown, own), scratch);
            ++scratch.counts_.refused;
            return PaintGroupResult::direct;
        }
        // The image: what is shown, grown by the effect's reach within the
        // box, so that the blur reads past the clip's edge.
        PixelRect region = shown;
        const double scale = std::fabs(item.map.a);
        if (group.effect != nullptr) {
            const double reach_pixels = std::ceil(group.reach * scale);
            const std::int64_t grow = std::isfinite(reach_pixels) && reach_pixels > 0.0
                                          ? gui_forms::detail::saturating_cast<std::int64_t>(std::min(reach_pixels, 32768.0))
                                          : 0;
            const PixelRect grown{shown.left - grow, shown.top - grow, shown.right + grow, shown.bottom + grow};
            region = intersected(grown, pixels_of(item.box));
        }
        const std::int64_t wide = region.right - region.left;
        const std::int64_t tall = region.bottom - region.top;
        const std::int64_t most = static_cast<std::int64_t>(stx_skia::blit::maximum_extent);
        if (wide <= 0 || tall <= 0 || wide > most || tall > most) {
            ++scratch.counts_.refused;
            return PaintGroupResult::refused;
        }
        const std::uint32_t width = static_cast<std::uint32_t>(wide);
        const std::uint32_t height = static_cast<std::uint32_t>(tall);
        const std::size_t level = scratch.depth_;
        if (!prepare_level(scratch, level, width, height)) {
            ++scratch.counts_.refused;
            return PaintGroupResult::refused;
        }
        std::vector<std::uint8_t>& pixels = scratch.levels_[level].pixels;
        const std::size_t row_bytes = static_cast<std::size_t>(width) * 4U;
        PaintRaster image{};
        image.pixels = pixels.data();
        image.row_bytes = row_bytes;
        image.width = width;
        image.height = height;
        image.left = region.left;
        image.top = region.top;
        // The items inside, one level deeper; the depth is restored on every
        // way out.
        class DepthHold final {
        public:
            explicit DepthHold(std::size_t& depth_in) noexcept : depth(depth_in) { ++depth; }
            DepthHold(const DepthHold&) = delete;
            DepthHold& operator=(const DepthHold&) = delete;
            DepthHold(DepthHold&&) = delete;
            DepthHold& operator=(DepthHold&&) = delete;
            ~DepthHold() { --depth; }

        private:
            std::size_t& depth;
        };
        {
            const DepthHold hold(scratch.depth_);
            inner.generate_range(list, first, end, image, intersected(region, own), scratch);
        }
        const std::span<std::uint8_t> written(pixels.data(), row_bytes * static_cast<std::size_t>(height));
        if (group.effect != nullptr) {
            // The effect stage, in place, before the composite (the
            // adapter's end_group); a refusal composites the image as drawn.
            const Rect bounds_device = item.map.bounds_of(group.bounds);
            detail::GroupEffectImage effect_image{};
            effect_image.pixels = written;
            effect_image.width = width;
            effect_image.height = height;
            effect_image.row_bytes = row_bytes;
            detail::GroupEffectPlacement placement{};
            placement.bounds_left = gui_forms::detail::saturating_cast<std::int64_t>(std::floor(bounds_device.x)) - region.left;
            placement.bounds_top = gui_forms::detail::saturating_cast<std::int64_t>(std::floor(bounds_device.y)) - region.top;
            placement.bounds_size = Size{group.bounds.width, group.bounds.height};
            placement.scale = DeviceScale{scale};
            placement.device_bounds = Rect{bounds_device.x - static_cast<double>(region.left),
                                           bounds_device.y - static_cast<double>(region.top), bounds_device.width,
                                           bounds_device.height};
            detail::GroupEffectStatus status = detail::GroupEffectStatus::refused;
            try {
                status = detail::apply_group_effect(group.effect, effect_image, placement, scratch.effect_work_);
            } catch (const std::bad_alloc&) {
                status = detail::GroupEffectStatus::refused;
            }
            if (status != detail::GroupEffectStatus::applied) ++scratch.counts_.effects_refused;
        }
        // The result as a pixels item: blended onto the raster beneath at the
        // group's opacity by its composite, within what is shown.
        stx_skia::blit::BlitTarget destination{};
        destination.pixels = target.pixels;
        destination.row_bytes = target.row_bytes;
        destination.width = target.width;
        destination.height = target.height;
        destination.opaque = target.opaque;
        stx_skia::blit::BlitClip under = composite_clip;
        const std::int64_t unit = stx_skia::blit::fixed_unit;
        const stx_skia::blit::FixedRect shown_fixed{(shown.left - target.left) * unit, (shown.top - target.top) * unit,
                                                    (shown.right - target.left) * unit,
                                                    (shown.bottom - target.top) * unit};
        under.rect.left = std::max(under.rect.left, shown_fixed.left);
        under.rect.top = std::max(under.rect.top, shown_fixed.top);
        under.rect.right = std::min(under.rect.right, shown_fixed.right);
        under.rect.bottom = std::min(under.rect.bottom, shown_fixed.bottom);
        stx_skia::blit::PixelsRow row{};
        row.source.pixels = std::span<const std::uint8_t>(written.data(), written.size());
        row.source.width = width;
        row.source.height = height;
        row.source.row_bytes = row_bytes;
        row.left = region.left - target.left;
        row.top = region.top - target.top;
        row.opacity = stx_skia::blit::opacity_byte(group.opacity);
        row.blend = group_blend(group.composite);
        row.solid = false;
        const stx_skia::blit::BlitStatus blitted =
            stx_skia::blit::blend_pixels(destination, under, std::span<const stx_skia::blit::PixelsRow>(&row, 1U));
        if (blitted != stx_skia::blit::BlitStatus::success) {
            ++scratch.counts_.refused;
            return PaintGroupResult::refused;
        }
        ++scratch.counts_.isolated;
        return PaintGroupResult::isolated;
    }
};

stx_skia::blit::Blend group_blend(const PaintGroupComposite composite) noexcept {
    switch (composite) {
    case PaintGroupComposite::source_over: return stx_skia::blit::Blend::source_over;
    case PaintGroupComposite::plus: return stx_skia::blit::Blend::plus;
    case PaintGroupComposite::multiply: return stx_skia::blit::Blend::multiply;
    case PaintGroupComposite::screen: return stx_skia::blit::Blend::screen;
    case PaintGroupComposite::copy: return stx_skia::blit::Blend::copy;
    case PaintGroupComposite::overlay: return stx_skia::blit::Blend::overlay;
    case PaintGroupComposite::darken: return stx_skia::blit::Blend::darken;
    case PaintGroupComposite::lighten: return stx_skia::blit::Blend::lighten;
    case PaintGroupComposite::color_dodge: return stx_skia::blit::Blend::color_dodge;
    case PaintGroupComposite::color_burn: return stx_skia::blit::Blend::color_burn;
    case PaintGroupComposite::hard_light: return stx_skia::blit::Blend::hard_light;
    case PaintGroupComposite::soft_light: return stx_skia::blit::Blend::soft_light;
    case PaintGroupComposite::difference: return stx_skia::blit::Blend::difference;
    case PaintGroupComposite::exclusion: return stx_skia::blit::Blend::exclusion;
    default: break;
    }
    return stx_skia::blit::Blend::source_over;
}

PaintGroupResult generate_paint_group(const detail::PaintList& list, const std::uint32_t begin,
                                      const PaintRaster& target, const stx_skia::blit::PixelRect& clip,
                                      const stx_skia::blit::BlitClip& composite_clip, PaintRangeGenerator& inner,
                                      PaintGroupScratch& scratch) {
    const PaintGroupResult result =
        PaintGroupGeneration::generate(list, begin, target, clip, composite_clip, inner, scratch);
    return result;
}

} // namespace gui_forms::render
