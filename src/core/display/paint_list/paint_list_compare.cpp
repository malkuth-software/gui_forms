#include "paint_list_compare.hpp"

#include <cstring>

// Comparing items and payloads (paint_list_compare.hpp).

namespace gui_forms::detail {
namespace {

[[nodiscard]] bool same_items(const PaintItem& left, const PaintItem& right) noexcept {
    const bool same = left.kind == right.kind && left.plane == right.plane && left.flags == right.flags &&
                      left.box == right.box && left.clip == right.clip && left.covers == right.covers &&
                      left.map == right.map && left.clip_shape == right.clip_shape &&
                      left.partner == right.partner;
    return same;
}

[[nodiscard]] bool same_rasters(const std::shared_ptr<const PartRaster>& left,
                                const std::shared_ptr<const PartRaster>& right) noexcept {
    if (left.get() == right.get()) {
        return true;
    }
    if (!left || !right) {
        return false;
    }
    const bool same = (*left).content_digest() == (*right).content_digest();
    return same;
}

[[nodiscard]] bool same_pixels_payload(const PixelsPayload& left, const PixelsPayload& right) noexcept {
    const bool same = left.source == right.source && left.destination == right.destination &&
                      left.source_region == right.source_region && left.opacity == right.opacity &&
                      left.sampling == right.sampling && same_rasters(left.part_raster, right.part_raster) &&
                      left.in_place == right.in_place && left.material.get() == right.material.get() &&
                      left.material_box == right.material_box && left.material_outset == right.material_outset &&
                      left.image == right.image &&
                      left.image_revision == right.image_revision &&
                      left.live_surface.get() == right.live_surface.get() && left.tiled == right.tiled &&
                      left.tile_size == right.tile_size && left.source_pixel_size == right.source_pixel_size &&
                      left.wrap == right.wrap && left.hatch == right.hatch &&
                      left.projected == right.projected && left.corners == right.corners;
    return same;
}

[[nodiscard]] bool same_coverage_payload(const CoveragePayload& left, const CoveragePayload& right) noexcept {
    if (!(left.origin == right.origin) || !(left.color == right.color)) {
        return false;
    }
    if (left.mask.get() == right.mask.get()) {
        return true;
    }
    if (!left.mask || !right.mask) {
        return false;
    }
    const bool same = same_coverage_mask(*left.mask, *right.mask);
    return same;
}

[[nodiscard]] bool same_glyphs_payload(const GlyphsPayload& left, const GlyphsPayload& right) noexcept {
    const bool same = left.rect == right.rect && left.text == right.text && left.font == right.font &&
                      left.color == right.color && left.orientation == right.orientation &&
                      left.degrees == right.degrees && left.prepared.get() == right.prepared.get();
    return same;
}

[[nodiscard]] bool same_group_payload(const GroupPayload& left, const GroupPayload& right) noexcept {
    const bool same = left.bounds == right.bounds && left.opacity == right.opacity &&
                      left.composite == right.composite && left.isolated == right.isolated &&
                      left.effect.get() == right.effect.get() && left.reach == right.reach;
    return same;
}

// A live item: its box and plane (same_items) and the surface it
// stands for.
[[nodiscard]] bool same_live_payload(const LivePayload& left, const LivePayload& right) noexcept {
    const bool same = left.surface.get() == right.surface.get() && left.destination == right.destination &&
                      left.opacity == right.opacity;
    return same;
}

// The payloads of two items already found the same kind.
[[nodiscard]] bool same_payloads(const PaintList& left_list, const PaintItem& left, const PaintList& right_list,
                                 const PaintItem& right) noexcept {
    switch (left.kind) {
    case PaintItemKind::fill: return left_list.fill(left).color == right_list.fill(right).color;
    case PaintItemKind::pixels: return same_pixels_payload(left_list.pixels(left), right_list.pixels(right));
    case PaintItemKind::coverage: return same_coverage_payload(left_list.coverage(left), right_list.coverage(right));
    case PaintItemKind::shape: return same_shape_payload(left_list.shape(left), right_list.shape(right));
    case PaintItemKind::gradient: return same_gradient_payload(left_list.gradient(left), right_list.gradient(right));
    case PaintItemKind::shadow: return same_shadow_payload(left_list.shadow(left), right_list.shadow(right));
    case PaintItemKind::glyphs: return same_glyphs_payload(left_list.glyphs(left), right_list.glyphs(right));
    case PaintItemKind::begin_group: return same_group_payload(left_list.group(left), right_list.group(right));
    case PaintItemKind::begin_clip_shape:
        return same_paint_geometry(left_list.clip_shape(left).geometry, right_list.clip_shape(right).geometry);
    case PaintItemKind::live: return same_live_payload(left_list.live(left), right_list.live(right));
    case PaintItemKind::end_group:
    case PaintItemKind::end_clip_shape: return true;
    case PaintItemKind::count: break;
    default:
        // count, or a kind outside the enumeration, has no payload: never the same.
        break;
    }
    return false;
}

// The same path: one shared path's same spans, or equal verbs and points.
bool same_path(const PaintPathView left, const PaintPathView right) noexcept {
    if (left.verbs.size() != right.verbs.size() || left.points.size() != right.points.size()) {
        return false;
    }
    if (left.verbs.data() == right.verbs.data() && left.points.data() == right.points.data()) {
        return true;
    }
    const bool same = std::equal(left.verbs.begin(), left.verbs.end(), right.verbs.begin()) &&
                      std::equal(left.points.begin(), left.points.end(), right.points.begin());
    return same;
}

} // namespace

bool same_paint_geometry(const PaintGeometry& left, const PaintGeometry& right) noexcept {
    const bool same = left.outline == right.outline && left.rect == right.rect && left.radii == right.radii &&
                      left.from == right.from && left.to == right.to && same_path(left.path(), right.path()) &&
                      left.fill_rule == right.fill_rule;
    return same;
}

bool same_shape_coverage(const ShapePayload& left, const ShapePayload& right) noexcept {
    if (left.stroked != right.stroked || !same_paint_geometry(left.geometry, right.geometry)) {
        return false;
    }
    if (!left.stroked) {
        return true;
    }
    // The stroke's geometry: its style with the colours set aside.
    StrokeStyle left_style = left.stroke;
    StrokeStyle right_style = right.stroke;
    left_style.color = Color{};
    right_style.color = Color{};
    const bool same = left_style == right_style;
    return same;
}

bool same_shape_payload(const ShapePayload& left, const ShapePayload& right) noexcept {
    const bool same = same_shape_coverage(left, right) && left.color == right.color && left.stroke == right.stroke;
    return same;
}

bool same_gradient_payload(const GradientPayload& left, const GradientPayload& right) noexcept {
    const bool same = left.gradient == right.gradient && left.start == right.start && left.end == right.end &&
                      left.radius == right.radius && left.radii == right.radii &&
                      left.focal_radius == right.focal_radius && left.spread == right.spread && left.stops == right.stops &&
                      left.prepared_owner == right.prepared_owner &&
                      left.prepared_offsets.data() == right.prepared_offsets.data() &&
                      left.prepared_offsets.size() == right.prepared_offsets.size() &&
                      left.prepared_samples.data() == right.prepared_samples.data() &&
                      left.prepared_samples.size() == right.prepared_samples.size() &&
                      same_paint_geometry(left.geometry, right.geometry);
    return same;
}

bool same_shadow_coverage(const ShadowPayload& left, const ShadowPayload& right) noexcept {
    const bool same = left.rect == right.rect && left.radii == right.radii && left.offset == right.offset &&
                      left.blur == right.blur && left.spread == right.spread && left.inset == right.inset;
    return same;
}

bool same_shadow_payload(const ShadowPayload& left, const ShadowPayload& right) noexcept {
    const bool same = same_shadow_coverage(left, right) && left.color == right.color;
    return same;
}

bool same_coverage_mask(const CoverageMask& left, const CoverageMask& right) noexcept {
    if (left.width != right.width || left.height != right.height || left.stride != right.stride) {
        return false;
    }
    if (left.coverage.size() != right.coverage.size()) {
        return false;
    }
    if (left.coverage.empty()) {
        return true;
    }
    const bool same = std::memcmp(left.coverage.data(), right.coverage.data(), left.coverage.size()) == 0;
    return same;
}

bool same_paint_lists(const PaintList& left, const PaintList& right) noexcept {
    if (left.size() != right.size()) {
        return false;
    }
    const std::size_t count = left.size();
    for (std::size_t index = 0U; index < count; ++index) {
        const PaintItem& left_item = left.item(index);
        const PaintItem& right_item = right.item(index);
        if (!same_items(left_item, right_item)) {
            return false;
        }
        if (!same_payloads(left, left_item, right, right_item)) {
            return false;
        }
    }
    return true;
}

} // namespace gui_forms::detail
