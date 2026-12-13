#include "paint_keep_policy.hpp"

#include <limits>

// The keep policy (paint_keep_policy.hpp).

namespace gui_forms::detail {
namespace {

constexpr std::uint64_t most_units = std::numeric_limits<std::uint64_t>::max();

// a * b, held at most_units.
[[nodiscard]] std::uint64_t saturating_product(const std::uint64_t a, const std::uint64_t b) noexcept {
    if (a != 0U && b > most_units / a) {
        return most_units;
    }
    return a * b;
}

[[nodiscard]] std::uint64_t saturating_sum(const std::uint64_t a, const std::uint64_t b) noexcept {
    if (b > most_units - a) {
        return most_units;
    }
    return a + b;
}

// The straight edges a path's verbs flatten to, as the generators flatten
// them at their tolerance (estimated: a quadratic as four lines, a cubic or
// an arc as eight).
[[nodiscard]] std::uint64_t flattened_edges(const PaintGeometry& geometry) noexcept {
    std::uint64_t edges = 0U;
    for (const PaintPathVerb verb : geometry.path().verbs) {
        std::uint64_t added = 0U;
        switch (verb) {
        case PaintPathVerb::line_to:
        case PaintPathVerb::close: added = 1U; break;
        case PaintPathVerb::quad_to: added = 4U; break;
        case PaintPathVerb::cubic_to:
        case PaintPathVerb::arc_to: added = 8U; break;
        case PaintPathVerb::move_to: added = 0U; break;
        default: added = 1U; break;
        }
        edges = saturating_sum(edges, added);
    }
    return edges;
}

// The coverage of an outline: its pixels, and for a path its edges across
// its rows.
[[nodiscard]] std::uint64_t outline_units(const PaintGeometry& geometry, const bool stroked,
                                          const std::uint64_t device_pixels, const std::uint64_t device_rows) noexcept {
    const PaintKeepWeights& weights = paint_keep_weights;
    std::uint64_t units = saturating_product(device_pixels, weights.coverage);
    if (geometry.outline != PaintOutline::path) {
        return units;
    }
    const std::uint64_t sides = stroked ? 4U : 1U;
    const std::uint64_t edges = saturating_product(flattened_edges(geometry), sides);
    const std::uint64_t edge_rows = saturating_product(edges, device_rows);
    units = saturating_sum(units, saturating_product(edge_rows, weights.path_edge_row));
    return units;
}

[[nodiscard]] bool trims_or_dashes(const StrokeStyle& stroke) noexcept {
    const bool whole = valid_stroke_trim(stroke.trim) && stroke_trim_keeps_whole(stroke.trim);
    return stroke.dash_count != 0U || !whole;
}

} // namespace

bool simple_shape(const ShapePayload& shape) noexcept {
    const PaintOutline outline = shape.geometry.outline;
    const bool simple_kind =
        outline == PaintOutline::rect || outline == PaintOutline::rounded_rect || outline == PaintOutline::line;
    if (!simple_kind) {
        return false;
    }
    if (shape.stroked && trims_or_dashes(shape.stroke)) {
        return false;
    }
    return true;
}

std::uint64_t shape_regeneration_units(const ShapePayload& shape, const std::uint64_t device_pixels,
                                       const std::uint64_t device_rows) noexcept {
    const std::uint64_t units = outline_units(shape.geometry, shape.stroked, device_pixels, device_rows);
    return units;
}

std::uint64_t gradient_regeneration_units(const GradientPayload& gradient, const std::uint64_t device_pixels,
                                          const std::uint64_t device_rows) noexcept {
    const PaintKeepWeights& weights = paint_keep_weights;
    std::uint64_t per_pixel = 0U;
    switch (gradient.gradient) {
    case PaintGradientKind::linear: per_pixel = weights.linear; break;
    case PaintGradientKind::radial:
    case PaintGradientKind::focal: per_pixel = weights.radial; break;
    case PaintGradientKind::conic: per_pixel = weights.conic; break;
    default: per_pixel = weights.conic; break;
    }
    const std::uint64_t stops = gradient.stops.size();
    const std::uint64_t extra_stops = stops > 2U ? stops - 2U : 0U;
    per_pixel = saturating_sum(per_pixel, saturating_product(extra_stops, weights.gradient_stop));
    const std::uint64_t ramp = saturating_product(device_pixels, per_pixel);
    const std::uint64_t units = saturating_sum(ramp, outline_units(gradient.geometry, false, device_pixels, device_rows));
    return units;
}

std::uint64_t shadow_regeneration_units(const ShadowPayload& shadow, const std::uint64_t device_pixels) noexcept {
    const PaintKeepWeights& weights = paint_keep_weights;
    std::uint64_t per_pixel = weights.coverage;
    if (shadow.inset) {
        per_pixel = saturating_sum(per_pixel, weights.inset_shadow);
    } else {
        const PaintCornerRadii& radii = shadow.radii;
        const bool rounded =
            radii.top_left > 0.0 || radii.top_right > 0.0 || radii.bottom_right > 0.0 || radii.bottom_left > 0.0;
        if (rounded) {
            per_pixel = saturating_sum(per_pixel, weights.shadow_corner);
        }
    }
    if (shadow.blur > 0.0) {
        per_pixel = saturating_sum(per_pixel, weights.shadow_blur);
    }
    const std::uint64_t units = saturating_product(device_pixels, per_pixel);
    return units;
}

PaintKeepDecision decide_paint_keep(const PaintKeepInputs& inputs) noexcept {
    const bool keepable_kind = inputs.kind == PaintItemKind::shape || inputs.kind == PaintItemKind::gradient ||
                               inputs.kind == PaintItemKind::shadow;
    if (!keepable_kind || !inputs.axis_aligned || inputs.device_pixels == 0U) {
        return PaintKeepDecision::draw;
    }
    // Rectangles and simple rounded rectangles are never kept: a shape item
    // of one is its own cheapest form. A gradient or a shadow over one is
    // judged by its ramp or its blur.
    if (inputs.kind == PaintItemKind::shape && inputs.simple_outline) {
        return PaintKeepDecision::draw;
    }
    if (inputs.product_bytes == 0U || inputs.product_bytes > maximum_kept_product_bytes ||
        inputs.product_bytes > inputs.budget_left) {
        return PaintKeepDecision::draw;
    }
    // A blur is a kept product: made once, then only blended.
    if (inputs.kind == PaintItemKind::shadow && inputs.blurred) {
        return PaintKeepDecision::keep;
    }
    // What one draw of the kept product costs, against regenerating it.
    const std::uint64_t blit_units = saturating_product(inputs.device_pixels, paint_keep_weights.blit);
    if (inputs.regeneration_units >= saturating_product(blit_units, keep_at_once_ratio)) {
        return PaintKeepDecision::keep;
    }
    // Written before unchanged: drawn again at every repaint of its region,
    // so a moderate saving pays for its generation from the next draw on.
    const bool stable = inputs.times_written >= 1U;
    if (stable && inputs.regeneration_units >= saturating_product(blit_units, keep_when_stable_ratio)) {
        return PaintKeepDecision::keep;
    }
    return PaintKeepDecision::draw;
}

} // namespace gui_forms::detail
