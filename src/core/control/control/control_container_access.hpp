#pragma once

// A content region's reach into the control that owns it (restructure plan
// section 3.1): the one private step a ContentRegion takes on its owner.
//
// Holder: ContentRegion (src/core/control/content_region/), which a control
// owns and which names its owner for its whole life.
//
// Rights: request_content_gather, which asks the owner's window to gather
// the owner's content regions after its next layout. Nothing else of
// Control's private parts.
//
// Stale use: none. The region is a member of its owner, so the owner lives
// for the call. The function is static, inline, one call and keeps
// nothing, so Release builds give the code friendship gave (section 3.4).
//
// ContainerControl, the plan's other holder, needs none of it: window(),
// require_mutable() and publish_change(Event&, ...) are protected, which a
// derived class reaches on itself, so its friendship is deleted outright.

#include "gui_forms/control/control/control.hpp"

namespace gui_forms::detail {

class ControlContainerAccess final {
public:
    ControlContainerAccess() = delete;

    // The owner's first pending region item since its last gather: false,
    // asking nothing, while the owner is detached or initializing.
    [[nodiscard]] static bool request_content_gather(Control& owner) { return owner.request_content_gather(); }
};

} // namespace gui_forms::detail
