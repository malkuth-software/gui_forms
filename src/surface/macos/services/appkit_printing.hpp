#pragma once
#include "gui_forms/host.hpp"
namespace gui_forms::host::detail {
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
// Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).

// HostServices::print_sheets on macOS: an NSPrintOperation over a view of
// the request's sheets, one page a sheet, each fitted to the page AppKit's
// print panel sets up (NSPrintInfo's shared info, which page setup
// changes). Each sheet is rendered as the operation draws it, at 300 dots
// an inch. completed is false when the user cancelled the panel.
[[nodiscard]] HostPrintResult print_appkit_sheets(const HostPrintRequest& request);
// NSPageLayout over the shared print info.
[[nodiscard]] HostPrintResult run_appkit_page_setup();
#endif
} // namespace gui_forms::host::detail
