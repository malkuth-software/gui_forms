// The AI-mode veil of the automation's sign (owner, 2026-11-24): grey
// barber-pole stripes over a window's control surfaces while a model holds
// control, and the X cursor over the window. The stripes take the
// progress bar's stripe geometry (progress_bar.cpp, owner rulings of
// 2026-11-11): the band 0.4 of the pitch, leaning 45 degrees back. They
// stand still (round 4: the decoration costs almost nothing, and moving
// stripes repainted every control surface under them about 25 times a
// second at 2x). One pattern runs in window space, so the stripes of
// neighbouring controls line up.
//
// Control surfaces are found by semantic role: buttons, fields, lists,
// scroll bars, tabs, menus, toolbars and the like are striped whole; a
// container (a group, a pane, a tab page) is searched below; content (a
// canvas, an image, a document, a label) is left clear. The surfaces are
// gathered again when the window's semantics or layout change.

#include "../../surface_root/model_sign/model_sign_state.hpp"

#include "gui_forms/window.hpp"
#include "../../display/recording_painter/recording_painter.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace gui_forms {

void Window::set_model_veil(bool shown) {
    require_root_thread("model veil");
    if (!shown && !owned_model_sign()) {
        return;
    }
    detail::ModelSignState& sign = model_sign_state();
    if (sign.veil_shown == shown) {
        return;
    }
    sign.veil_shown = shown;
    if (shown) {
        gather_veil_surfaces(sign);
    }
    damage_veil(sign);
    if (!shown) {
        sign.veil_rects.clear();
    }
}

bool Window::model_veil() const noexcept {
    const bool shown = owned_model_sign() && (*owned_model_sign()).veil_shown;
    return shown;
}

std::uint64_t Window::model_veil_frames() const noexcept {
    // The stripes stand still: no frame of theirs is ever asked for.
    return 0U;
}

} // namespace gui_forms
