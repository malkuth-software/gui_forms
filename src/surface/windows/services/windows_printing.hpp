#pragma once
#include "gui_forms/host.hpp"
#include <windows.h>
namespace gui_forms::host::detail {
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
// Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).

// HostServices::print_sheets on Windows: the common print dialog
// (PrintDlgW) owned by `owner` asks for the printer and copies, then GDI
// prints a page a sheet (StartDocW, StretchDIBits), each fitted inside the
// margins the last page setup chose and centred. The chosen printer and its
// settings are kept for the next job of the process. completed is false
// when the user cancelled the dialog.
[[nodiscard]] HostPrintResult print_windows_sheets(HWND owner, const HostPrintRequest& request);
// The common page setup dialog (PageSetupDlgW), sharing the printer state.
[[nodiscard]] HostPrintResult run_windows_page_setup(HWND owner);
#endif
} // namespace gui_forms::host::detail
