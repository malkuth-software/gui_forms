#pragma once

// A box shadow's device shapes for stx_skia's shadow kernels, in one place
// for the two that need them: Generate's shadow kernel, which draws a
// shadow item (frame_kernel.cpp), and the keeper's product maker, which
// makes the coverage a kept shadow blends (paint_product_maker_skia.cpp).
// Both reproduce the painter's draw_box_shadow and draw_inset_box_shadow
// (Skia's blur mask filter of sigma blur / 2 device pixels whatever the
// scale), so a kept shadow blends the bytes its draw would.
//
// Owner: none; pure functions of the shadow and its map.

#include "gui_forms/types/geometry/geometry.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include "stx_skia/blit_kernels.hpp"
#include "stx_skia/shadow_kernels.hpp"

#include "include/core/SkMatrix.h"
#include "include/core/SkRRect.h"

#include <cstdint>

namespace gui_forms::render::frame {

// A shadow in its own coordinates (detail::ShadowPayload's geometry).
struct ShadowGeometry final {
    Rect rect{};
    PaintCornerRadii radii{};
    Point offset{};
    double blur{};
    double spread{};
    bool inset{};
};

enum class DeviceShadowForm : std::uint8_t {
    // An outer shadow whose grown rectangle is empty: nothing to draw.
    none,
    outer,
    inset,
    // A shape the map cannot take to device pixels.
    invalid,
};

// The shapes the kernel draws: `outer` for an outer shadow, `inset` for an
// inset one (the other is not read).
struct DeviceShadow final {
    DeviceShadowForm form{DeviceShadowForm::invalid};
    stx_skia::shadow::OuterShadow outer{};
    stx_skia::shadow::InsetShadow inset{};
};

// A rounded rectangle in own coordinates, each corner `grow` larger (held at
// zero) and at most half the shorter side (to_sk_rrect's hold).
[[nodiscard]] SkRRect shadow_rrect(Rect rect, const PaintCornerRadii& radii, double grow) noexcept;

// The shadow under the map x' = map_a x + e, y' = map_d y + f (`matrix`,
// both scales positive), drawn in `colour`. Outer: the rectangle moved by
// the offset and grown by the spread, its corners grown by it. Inset: under
// the rectangle's antialiased rounded clip, the complement of the hole
// (moved by the offset, shrunk by the spread, its corners shrunk by it)
// within a rectangle past the blur's reach. The four radii are drawn (the
// painter takes the top-left one for all four, a defect the kernel lab
// records).
[[nodiscard]] DeviceShadow device_shadow(const ShadowGeometry& shadow, const SkMatrix& matrix, double map_a,
                                         double map_d, stx_skia::blit::StraightColour colour) noexcept;

} // namespace gui_forms::render::frame
