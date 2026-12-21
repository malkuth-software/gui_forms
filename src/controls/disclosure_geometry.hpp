#pragma once

#include "gui_forms/types/geometry/geometry.hpp"

#include <algorithm>

namespace gui_forms::detail {

// Seven units across by four deep is the arrow's native aspect. Place
// that exact ink rectangle at the actuator's centre, even before a mirror
// or a fractional display scale. Opening the list only flips the mark.
[[nodiscard]] inline Rect disclosure_ink(Rect actuator, double span) noexcept {
    if (span < 2.0) {
        return {};
    }
    const double depth = span * (4.0 / 7.0);
    const Rect glyph{actuator.x + (actuator.width - span) * 0.5,
                     actuator.y + (actuator.height - depth) * 0.5, span, depth};
    return glyph;
}

// A conventional 20-unit field leaves space for an edge and a divider.
// Grow with the smaller axis, up to the eight-unit disclosure on tall fields.
[[nodiscard]] inline Rect field_disclosure(Rect actuator) noexcept {
    const double side = std::min(actuator.width, actuator.height);
    const double span = std::min(8.0, side * 0.36);
    return disclosure_ink(actuator, span);
}

} // namespace gui_forms::detail
