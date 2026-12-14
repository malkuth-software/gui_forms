#pragma once
// The touch rules' hold ring on the window (TouchReport::ring_phase;
// SurfaceRoot::show_touch_hold_ring): every host that runs the rules
// dispatches a report's pointer events and gesture, then calls this, then
// raises the context request, so the ring closes before a context menu
// opens.

#include "gui_forms/surface_root/surface_root.hpp"
#include "touch_contact_rules.hpp"

#include <chrono>

namespace gui_forms::host::touch_detail {

// Shows on `root` what `report` says of the ring: began shows it at the
// report's position, to grow over its hold time; completed stands it
// whole; closed takes it away; none changes nothing.
inline void dispatch_touch_hold_ring(SurfaceRoot& root, const TouchReport& report) {
    switch (report.ring_phase) {
    case TouchRingPhase::began: {
        const std::chrono::nanoseconds hold{static_cast<std::chrono::nanoseconds::rep>(report.ring_nanoseconds)};
        root.show_touch_hold_ring(report.ring_position, std::chrono::duration_cast<FrameInterval>(hold));
        break;
    }
    case TouchRingPhase::completed:
        root.complete_touch_hold_ring();
        break;
    case TouchRingPhase::closed:
        root.close_touch_hold_ring();
        break;
    case TouchRingPhase::none:
    default:
        break;
    }
}

} // namespace gui_forms::host::touch_detail
