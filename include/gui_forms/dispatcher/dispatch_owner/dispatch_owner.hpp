#pragma once

#include "gui_forms/export/application_export.hpp"

namespace gui_forms::detail {

// What the dispatcher knows of the object that owns a piece of posted work
// (owner decision D11): an empty base of Control, so the dispatcher holds a
// work item's owner as a std::weak_ptr to DispatchOwner (converted from the
// control's weak_from_this(), no cast) without naming Control. Only the
// root's drain turns an owner back into its control, by one named downcast.
//
// It has no state, no virtual functions and adds nothing to Control's size:
// it is an empty base. Copying, moving and destroying are the derived class's.
class GUI_FORMS_API DispatchOwner {
protected:
    DispatchOwner() = default;
    DispatchOwner(const DispatchOwner&) = default;
    DispatchOwner& operator=(const DispatchOwner&) = default;
    DispatchOwner(DispatchOwner&&) = default;
    DispatchOwner& operator=(DispatchOwner&&) = default;
    ~DispatchOwner() = default;
};

} // namespace gui_forms::detail
