// GUI.Forms application identity's accessor
// (gui_forms/application/application_identity/application_identity.hpp).

#include "gui_forms/application/application_identity/application_identity.hpp"

namespace gui_forms {

const ApplicationIdentity& application_identity() noexcept {
    return detail::program_application_identity();
}

} // namespace gui_forms
