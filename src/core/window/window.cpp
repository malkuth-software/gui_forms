#include "../failure/fail_fast.hpp"
#include "../surface_root/model_sign/model_sign_state.hpp"
#include "native_popup/popup_standby.hpp"
#include "gui_forms/diagnostics/shadow_frames/shadow_frames.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/surface_material/paint_group_effect/paint_group_effect.hpp"
#include "../surface_root/tool_tips/tool_tip_presenter.hpp"
#include "gui_forms/host/services/host_services.hpp"
#include "gui_forms/surface_material/painting/surface_material_painting.hpp"
#include "gui_forms/live_surface.hpp"
#include "gui_forms/detail/bound_member_function.hpp"
#include "../dispatcher/state/dispatcher_state.hpp"
#include "../failure/proven_calls.hpp"
#include "../drag_engine/drag_engine.hpp"
#include "../display/chunk/display_chunk.hpp"
#include "../control/control/control_tree_walk.hpp"
#include "../display/recording_painter/recording_painter.hpp"
#include "../display/replay/replay_display_chunk.hpp"
#include "../scheduler/request/scheduled_frame_request.hpp"
#include "../surface_root/accelerator/accelerator_attachment.hpp"
#include "../surface_root/overlay/overlay_attachment.hpp"
#include "../surface_root/interaction/interaction_state.hpp"
#include "../engine/theme_compiler/control_inline_style.hpp"
#include "../host/session/session_directory.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <functional>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <stxlib/threads.hpp>
#include <type_traits>
#include <unordered_set>

namespace gui_forms {

// --- Help asked of the window ----------------------------------------------

void Window::set_content_wash(double saturation) {
    require_root_thread("content wash");
    if (!std::isfinite(saturation)) {
        throw std::invalid_argument("GUI.Forms content wash must be finite");
    }
    const double clamped = std::clamp(saturation, 0.0, 1.0);
    if (same_value(clamped, owned_content_wash())) {
        return;
    }
    owned_content_wash() = clamped;
    if (owned_model_sign()) {
        (*owned_model_sign()).wash_effect.reset();
    }
    add_damage_all_planes({0.0, 0.0, owned_client_extent().width(), owned_client_extent().height()});
}

double Window::content_wash() const noexcept {
    return owned_content_wash();
}

stxlib::Optional<HostCloseReason> Window::host_close_reason() const noexcept {
    return host_close_reason_;
}

} // namespace gui_forms
