#pragma once

// GUI.Forms application identity: the name, application identifier,
// version, vendor and icon a program carries in its executable and its
// package, declared once in the program's build:
//
//   gui_forms_application_identity(ledger NAME "Ledger" ID com.example.ledger
//                                  VERSION 2.1.0 VENDOR "Example Works"
//                                  ICON assets/ledger.svg)
//
// (cmake/GUIFormsApplicationIdentity.cmake). From the one source image the
// build makes each platform's own form: on Windows an ICON resource (id 1)
// over a multi-size .ico, VERSIONINFO and the application manifest; on
// macOS an .icns and the bundle's Info.plist keys; on Linux a .desktop file
// and the hicolor icon sizes. The build also compiles the identity into the
// program, read here, so the hosts show the icon on a window that names
// none (WM_SETICON through the window class, _NET_WM_ICON, the AppKit
// dock) and the business card names the program before any
// set_program_identity.
//
// Like a Windows Forms program's assembly attributes and its
// ApplicationIcon, the identity is fixed at build time; unlike them, one
// declaration serves every host.

#include "gui_forms/export/application_export.hpp"

#include <cstdint>
#include <span>
#include <string_view>

namespace gui_forms {

// One size of the program's icon: a PNG file of `side` x `side` pixels
// (static storage).
struct GUI_FORMS_API ApplicationIconImage final {
    std::uint32_t side{};
    std::span<const unsigned char> png{};
};

// The program's identity, all static storage. Every text is UTF-8;
// `identifier` is reverse-DNS ("com.example.ledger"). `icon` holds the
// sizes the build embedded, smallest first: empty on Windows, where the
// executable's ICON resource carries them, and for a program that
// declares no identity (identifier empty).
struct GUI_FORMS_API ApplicationIdentity final {
    std::string_view name{};
    std::string_view identifier{};
    std::string_view version{};
    std::string_view vendor{};
    std::string_view description{};
    std::string_view copyright{};
    std::string_view website{};
    std::span<const ApplicationIconImage> icon{};

    [[nodiscard]] constexpr bool declared() const noexcept { return !identifier.empty(); }
};

// The identity the program's build declared; every field empty when it
// declared none. Any thread.
[[nodiscard]] GUI_FORMS_API const ApplicationIdentity& application_identity() noexcept;

namespace detail {

// The definition the build generates into the program's own sources
// (gui_forms_icon_tool's --runtime output). A program without one takes the
// empty identity from the archive gui_forms_application_identity_none,
// linked ordinarily (not whole), so its one member is linked only where no
// object of the program defines this already, as program_theme_bakes is.
[[nodiscard]] GUI_FORMS_API const ApplicationIdentity& program_application_identity() noexcept;

} // namespace detail

} // namespace gui_forms
