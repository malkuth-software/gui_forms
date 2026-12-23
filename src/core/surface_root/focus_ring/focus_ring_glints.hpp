#pragma once

// Where the focus ring's two gold glints lie along its outline, read by the
// ring's painting (surface_root_focus_ring.cpp) and by the present-time
// composition that keeps the glints apart from the still blue
// (surface_root_band.cpp).

#include "../../collections/array.hpp"

namespace gui_forms::detail {

// Each glint's share of the outline.
inline constexpr double focus_ring_glint_fraction = 0.16;
// Where the two glints are centred along the outline, which starts at the
// end of the top-left corner and runs clockwise: on the top-left and the
// bottom-right corners.
inline constexpr stx::Array<double, 2> focus_ring_glint_centres{0.0, 0.5};

} // namespace gui_forms::detail
