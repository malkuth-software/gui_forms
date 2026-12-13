#include "frame_shadow.hpp"
#include "../../core/collections/array.hpp"

#include "include/core/SkPoint.h"
#include "include/core/SkRect.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>

// A box shadow's device shapes (frame_shadow.hpp).

namespace gui_forms::render::frame {

SkRRect shadow_rrect(const Rect rect, const PaintCornerRadii& radii, const double grow) noexcept {
    const double limit = std::max(0.0, std::min(rect.width, rect.height) * 0.5);
    const stx::Array<double, 4> written{radii.top_left, radii.top_right, radii.bottom_right, radii.bottom_left};
    stx::Array<SkVector, 4> held{};
    stx::View<const double> written_view = written.view();
    stx::View<SkVector> held_view = held.mutable_view();
    stx::View<const double>::Iterator written_position = written_view.begin();
    stx::View<SkVector>::Iterator held_position = held_view.begin();
    const stx::View<const double>::Iterator written_end = written_view.end();
    for (; written_position != written_end; ++written_position) {
        const float radius = static_cast<float>(std::clamp(*written_position + grow, 0.0, limit));
        *held_position = SkVector::Make(radius, radius);
        ++held_position;
    }
    SkRRect result;
    result.setRectRadii(SkRect::MakeXYWH(static_cast<float>(rect.x), static_cast<float>(rect.y),
                                         static_cast<float>(rect.width), static_cast<float>(rect.height)),
                        held.data());
    return result;
}

DeviceShadow device_shadow(const ShadowGeometry& shadow, const SkMatrix& matrix, const double map_a,
                           const double map_d, const stx_skia::blit::StraightColour colour) noexcept {
    namespace kernels = stx_skia::shadow;
    DeviceShadow device{};
    const float sigma = static_cast<float>(shadow.blur * 0.5);
    const Rect rect = shadow.rect;
    const double spread = shadow.spread;
    const Point offset = shadow.offset;
    if (!shadow.inset) {
        const Rect grown{rect.x + offset.x - spread, rect.y + offset.y - spread, rect.width + spread * 2.0,
                         rect.height + spread * 2.0};
        if (grown.empty()) {
            device.form = DeviceShadowForm::none;
            return device;
        }
        const std::optional<SkRRect> shape = shadow_rrect(grown, shadow.radii, spread).transform(matrix);
        if (!shape.has_value()) {
            return device;
        }
        device.form = DeviceShadowForm::outer;
        device.outer = kernels::OuterShadow{*shape, sigma, colour};
        return device;
    }
    const Rect hole{rect.x + offset.x + spread, rect.y + offset.y + spread, rect.width - spread * 2.0,
                    rect.height - spread * 2.0};
    // The outer rectangle need only lie beyond everything the blur carries
    // into the clip: the hole and the blur's margin (the painter's reach,
    // max(w, h) + |offset| + |spread| + 3 blur + 1, is far wider; its edges
    // never show either way, and a narrower one keeps the nine-patch small).
    const double margin = static_cast<double>(kernels::box_blur_margin(sigma) + 2) / std::min(map_a, map_d);
    const double reach = std::abs(offset.x) + std::abs(offset.y) + std::abs(spread) + margin + 1.0;
    const SkRect outside = SkRect::MakeXYWH(static_cast<float>(rect.x - reach), static_cast<float>(rect.y - reach),
                                            static_cast<float>(rect.width + reach * 2.0),
                                            static_cast<float>(rect.height + reach * 2.0));
    const std::optional<SkRRect> device_clip = shadow_rrect(rect, shadow.radii, 0.0).transform(matrix);
    std::optional<SkRRect> device_hole = SkRRect{};
    if (!hole.empty()) {
        device_hole = shadow_rrect(hole, shadow.radii, -spread).transform(matrix);
    }
    if (!device_clip.has_value() || !device_hole.has_value()) {
        return device;
    }
    device.form = DeviceShadowForm::inset;
    device.inset = kernels::InsetShadow{*device_clip, *device_hole, matrix.mapRect(outside), sigma, colour};
    return device;
}

} // namespace gui_forms::render::frame
