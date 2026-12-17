#include "../../../client_spanning_bounds.hpp"
#include "calendar_overlay_layer.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include <utility>

namespace gui_forms {

void CalendarOverlayLayer::arrange(Rect final_bounds) {
    Panel::arrange(detail::client_spanning_bounds(*this, final_bounds));
}

CalendarOverlayLayer::CalendarOverlayLayer(StableId stable_id)
    : Panel(std::move(stable_id)) {
    set_paint_plane(PaintPlane::overlay);
    // The layer places its popup itself and never scrolls (auto_scroll
    // is on by default).
    auto_scroll = false;
    border_style = BorderStyle::none;
    set_background(Color::rgba(0, 0, 0, 0));
}

void CalendarOverlayLayer::on_mouse_down(MouseEventArgs& arguments) {
    if (arguments.button == PointerButton::primary) {
        if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this), dismissed_)) {
            return;
        }
        arguments.handled = true;
    }
    Control::on_mouse_down(arguments);
}

} // namespace gui_forms
