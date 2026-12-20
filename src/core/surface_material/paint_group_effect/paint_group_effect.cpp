// A paint group's effect stage: see paint_group_effect.hpp.

#include "gui_forms/surface_material/paint_group_effect/paint_group_effect.hpp"

#include "gui_forms/surface_material/painting/surface_material_painting.hpp"

#include <algorithm>
#include <cmath>

namespace gui_forms {

namespace {

bool valid_mask_shape(const PaintGroupMaskShape& shape) noexcept {
    if (!valid_paint_path(shape.path.path) || !valid_paint_transform(shape.map)) {
        return false;
    }
    if (shape.rule != PolygonFillRule::nonzero && shape.rule != PolygonFillRule::even_odd) {
        return false;
    }
    if (!std::isfinite(shape.opacity)) {
        return false;
    }
    const PaintGroupMaskGradient& gradient = shape.gradient;
    if (!gradient.ramp.owner) {
        return true;
    }
    if (!valid_prepared_gradient_ramp(gradient.ramp) || !valid_paint_transform(gradient.map)) {
        return false;
    }
    const bool finite = std::isfinite(gradient.start.x) && std::isfinite(gradient.start.y) &&
                        std::isfinite(gradient.end.x) && std::isfinite(gradient.end.y) &&
                        std::isfinite(gradient.focus.x) && std::isfinite(gradient.focus.y);
    if (!finite) {
        return false;
    }
    if (gradient.kind == PreparedGradientKind::linear) {
        return true;
    }
    const bool round = gradient.radii.width > 0.0 && gradient.radii.height > 0.0 &&
                       std::isfinite(gradient.radii.width) && std::isfinite(gradient.radii.height) &&
                       gradient.focus_radius >= 0.0 && gradient.focus_radius < 1.0;
    return round;
}

} // namespace

bool valid_paint_group_mask(const PaintGroupMask& mask) noexcept {
    const bool known = mask.mode == PaintGroupMaskMode::alpha || mask.mode == PaintGroupMaskMode::luminance ||
                       mask.mode == PaintGroupMaskMode::coverage;
    if (!known || !valid_paint_transform(mask.map)) {
        return false;
    }
    for (const Point corner : mask.region) {
        if (!std::isfinite(corner.x) || !std::isfinite(corner.y)) {
            return false;
        }
    }
    std::size_t count = mask.shapes.size();
    for (const PaintGroupMaskClip& clip : mask.clips) {
        if (clip.shapes.size() > maximum_paint_group_mask_shapes) {
            return false;
        }
        count += clip.shapes.size();
    }
    if (count > maximum_paint_group_mask_shapes) {
        return false;
    }
    for (const PaintGroupMaskShape& shape : mask.shapes) {
        if (!valid_mask_shape(shape)) {
            return false;
        }
    }
    for (const PaintGroupMaskClip& clip : mask.clips) {
        for (const PaintGroupMaskShape& shape : clip.shapes) {
            if (!valid_mask_shape(shape)) {
                return false;
            }
        }
    }
    return true;
}

bool valid_paint_group_effect(const PaintGroupEffect& effect) noexcept {
    if (!(effect.blur >= 0.0 && effect.blur <= maximum_paint_group_effect_blur)) {
        return false;
    }
    const MaterialDropShadow* const shadow = effect.drop_shadow.value();
    const double spread_limit = shadow != nullptr ? maximum_paint_group_shadow_spread : 0.0;
    if (!(effect.shadow_spread >= 0.0 && effect.shadow_spread <= spread_limit)) {
        return false;
    }
    if (shadow != nullptr) {
        const bool placed = std::abs((*shadow).offset.x) <= maximum_paint_group_shadow_offset &&
                            std::abs((*shadow).offset.y) <= maximum_paint_group_shadow_offset;
        const bool bounded = (*shadow).blur_radius >= 0.0 && (*shadow).blur_radius <= maximum_paint_group_effect_blur;
        if (!placed || !bounded) {
            return false;
        }
    }
    if (effect.vector_mask && !valid_paint_group_mask(*effect.vector_mask)) {
        return false;
    }
    if (effect.masks.size() > SurfaceMaterial::maximum_mask_layers) {
        return false;
    }
    for (const MaterialMaskLayer& layer : effect.masks) {
        if (layer.source.kind == MaterialFillKind::image) {
            return false;
        }
    }
    if (effect.masks.empty() && !effect.colour_filter) {
        return true;
    }
    // The masks and colour stages as a material would hold them. Building
    // the probe may throw; an effect that cannot be held is not drawn
    // either.
    try {
        SurfaceMaterial probe = paint_group_effect_mask_material(effect);
        probe.colour_filter = effect.colour_filter;
        const bool valid = valid_surface_material(probe);
        return valid;
    } catch (...) {
        return false;
    }
}

double paint_group_effect_reach(const PaintGroupEffect& effect) noexcept {
    double reach = effect.blur > 0.0 ? std::ceil(1.5 * effect.blur) + 3.0 : 0.0;
    const MaterialDropShadow* const shadow = effect.drop_shadow.value();
    if (shadow != nullptr) {
        const double blur = (*shadow).blur_radius;
        if (blur > 0.0) {
            reach += std::ceil(1.5 * blur) + 3.0;
        }
        if (effect.shadow_spread > 0.0) {
            reach += std::ceil(effect.shadow_spread) + 1.0;
        }
        const Point shift = (*shadow).offset;
        const double moved = std::max(std::abs(shift.x), std::abs(shift.y));
        // Offsets round to the nearest device pixel. Half a pixel at
        // the minimum scale is one logical unit.
        if (moved > 0.0) {
            reach += std::ceil(moved) + 1.0;
        }
    }
    return reach;
}

SurfaceMaterial paint_group_effect_mask_material(const PaintGroupEffect& effect) {
    SurfaceMaterial material{};
    material.fills.assign(1U, MaterialFillLayer::solid(Color::rgba(255, 255, 255)));
    material.masks = effect.masks;
    return material;
}

} // namespace gui_forms
