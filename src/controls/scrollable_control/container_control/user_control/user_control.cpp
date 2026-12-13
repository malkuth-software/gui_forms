#include "../../../../core/collections/array.hpp"
#include "gui_forms/controls/user_control.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "../../scrollable_anatomy.hpp"

#include <array>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>

namespace gui_forms {

UserControl::UserControl(StableId stable_id)
    : ContainerControl(std::move(stable_id)) {
    // An application's own paint may read the size: the Control default
    // (ScrollableControl clears resize_redraw for its bar-only paint).
    Control::set_style(ControlStyles::resize_redraw, true);
    // A Windows Forms panel contains what overflows it (stage VA, decision 4).
    viewport_fit = panel_viewport_fit;
}

// Load's handlers run inside the attachment: a std::exception one throws
// (the lifecycle guard's refusal it let out, for one) reaches the call that
// attached the control, which takes the attachment back. Inside
// BeginInit/EndInit the event is kept for end_init, which has no such
// channel; a handler's exception there fails fast (publish_change).
void UserControl::on_attached_to_window() {
    attached_ = true;
    if (!loaded_) {
        loaded_ = true;
        if (initializing()) {
            publish_change(loaded_event_);
        } else {
            gui_forms::detail::call_out_last_delivering(loaded_event_);
        }
    }
}

void UserControl::on_attachment_committed() noexcept {
    ++attachment_count_;
}

void UserControl::on_detached_from_window() noexcept {
    attached_ = false;
}


namespace {

constexpr ControlAnatomy user_control_anatomy{
    .control_id = "user_control",
    .parts = scrollable_detail::grounded_parts,
    .states = scrollable_detail::states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

const ControlAnatomy& UserControl::anatomy() const noexcept {
    return user_control_anatomy;
}

namespace {

// The events UserControl adds to those of ContainerControl, in declaration order.
constexpr stx::Array<InteractionDeclaration, 1> user_control_interactions{{
    {.name = "loaded", .payload = "", .mutable_payload = false},
}};

} // namespace

void UserControl::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    ContainerControl::append_interactions(interactions);
    interactions.insert(interactions.end(), user_control_interactions.begin(), user_control_interactions.end());
}

} // namespace gui_forms
