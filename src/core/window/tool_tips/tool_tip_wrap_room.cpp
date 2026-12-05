#include "../../surface_root/tool_tips/tool_tip_presenter.hpp"

#include "gui_forms/window.hpp"

// ToolTipPresenter's reading of the monitor's work area through the window
// (Window::popup_work_area), in the window area by the layer order.

namespace gui_forms::detail {

// The width the work area of the monitor under the subject leaves for a
// bubble, less a 4-unit inset each side; the client's width where the run
// cannot say (no Popup windows: the bubble is then an overlay in the
// client).
double ToolTipPresenter::wrap_room(const ToolTipSubject& subject) {
    const Point centre{subject.anchor.x + subject.anchor.width * 0.5, subject.anchor.y + subject.anchor.height * 0.5};
    const stxlib::Optional<Rect> area = window_.popup_work_area(centre);
    const double width = area.present() ? (*area.value()).width : window_.client_size().width;
    const double room = width - 8.0;
    return room;
}

} // namespace gui_forms::detail
