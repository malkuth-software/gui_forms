#pragma once

#include "gui_forms/window.hpp"

namespace gui_forms::abi1 {

// One synchronous ABI call, on its admitted thread. The caller holds both
// controls. Their registry references guarantee storage, not membership.
// A focus callback may even put the same objects back in the same window.
class FocusAttachment final {
public:
    FocusAttachment(SurfaceRoot& root, const Control& control, const Control& target) noexcept
        : root_(&root), window_(root.window_ref()), watched_(window_.get() != nullptr),
          control_slot_(control.surface_slot()), target_slot_(target.surface_slot()) {}

    [[nodiscard]] bool current(const Control& control, const Control& target) const noexcept {
        if (watched_) {
            const Window* const window = window_.get();
            if (!window) {
                return false;
            }
            const HostLifecyclePhase phase = (*window).host_lifecycle_phase();
            if (phase == HostLifecyclePhase::close_authorized || phase == HostLifecyclePhase::closed ||
                phase == HostLifecyclePhase::shutdown) {
                return false;
            }
        }
        return belongs(control, control_slot_) && (&control == &target || belongs(target, target_slot_));
    }

private:
    [[nodiscard]] bool belongs(const Control& control, detail::tracker::Slot slot) const noexcept {
        return slot.assigned() && control.is_alive() && control.surface_slot() == slot &&
               control.attached_surface_root() == root_;
    }

    const SurfaceRoot* root_;
    WindowRef window_;
    bool watched_;
    detail::tracker::Slot control_slot_;
    detail::tracker::Slot target_slot_;
};

} // namespace gui_forms::abi1
