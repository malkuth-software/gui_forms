#pragma once
#include "gui_forms/host.hpp"
namespace gui_forms::host::detail {
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
// Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).

// Whether the host's print command, `lp` (CUPS's or the BSD one), is an
// executable on PATH: the X11 host reports printing when it is, read once
// at startup.
[[nodiscard]] bool lp_on_path();
// HostServices::print_sheets on X11 hosts (Linux and FreeBSD): every sheet
// rendered at 150 dots an inch into one PostScript job (print_postscript_*)
// in a private temporary file, handed to `lp -t <title> -n <copies>
// [-d <printer>] -- <file>`, which spools it before it exits; the file is
// then removed. The request's settings say the paper, copies and printer.
[[nodiscard]] HostPrintResult print_lp_sheets(const HostPrintRequest& request);
// The printers `lpstat -a` names.
[[nodiscard]] HostPrintersResult list_lp_printers();
#endif
} // namespace gui_forms::host::detail
