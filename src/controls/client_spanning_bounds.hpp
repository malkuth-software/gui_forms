#pragma once

#include "gui_forms/control/control/control.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/types/geometry/geometry.hpp"

namespace gui_forms::detail {

// The bounds an overlay layer that spans its window's client area takes at
// each layout: the client of the surface root it is attached to, from the
// origin. A window arranges an overlay root at its requested bounds, which
// a layer sets once, when it is shown; arranged here instead, the layer
// follows a resize, which marks the overlays' bounds, at the next layout.
// `handed`, the bounds the layer was given, while it is attached to none or
// laid out inside another control (it is no overlay root then).
[[nodiscard]] inline Rect client_spanning_bounds(const Control& layer, Rect handed) noexcept {
    const SurfaceRoot* const root = layer.attached_surface_root();
    if (root == nullptr || layer.parent()) {
        return handed;
    }
    const Size client = (*root).client_size();
    const Rect spanned{0.0, 0.0, client.width, client.height};
    return spanned;
}

} // namespace gui_forms::detail
