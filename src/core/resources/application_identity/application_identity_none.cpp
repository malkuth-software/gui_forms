// The empty identity of a program that declares none: the one member of the
// archive gui_forms_application_identity_none, which Core names as an
// ordinary library, so the linker takes it only when no object of the
// program defines program_application_identity
// (gui_forms_application_identity, cmake/GUIFormsApplicationIdentity.cmake).

#include "gui_forms/application/application_identity/application_identity.hpp"

namespace gui_forms::detail {
namespace {

constexpr ApplicationIdentity no_identity{};

} // namespace

const ApplicationIdentity& program_application_identity() noexcept {
    return no_identity;
}

} // namespace gui_forms::detail
