#pragma once

#include "gui_forms/control.hpp"

#include <utility>
#include <vector>

namespace gui_forms {

// The root in a native popup window that holds a presented dialog
// (DialogSurface::native_popup): the dialog fills the popup's client area,
// whatever size the host grants it. The dialog itself measures at its
// popup window's layout, after the settle, and records a new size when it
// changed (DialogPresentation::resize_popup), which the popup window's next
// present asks of the host; the frame its
// show() opened with is only the first request. UI thread only.
class DialogPopupRoot final : public Control {
public:
    explicit DialogPopupRoot(StableId stable_id) : Control(std::move(stable_id)) {}

    void arrange(Rect final_bounds) override {
        arrange_self(final_bounds);
        const Rect client = client_rectangle();
        const std::vector<Control::Ptr> children = snapshot_layout_children();
        for (const Control::Ptr& child : children) {
            if (is_current_layout_child(child)) {
                set_child_layout(child, client);
            }
        }
    }
};

} // namespace gui_forms
