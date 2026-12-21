#pragma once
#include "gui_forms/host.hpp"
#include <windows.h>
namespace gui_forms::host::detail {
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
// Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).

// The printer and its settings as the common dialogs last returned them,
// and the page setup's margins: owned by the window's print service
// (WindowsHostServices), UI thread only.
class WindowsPrintState final {
public:
    WindowsPrintState() = default;
    ~WindowsPrintState();
    WindowsPrintState(const WindowsPrintState&) = delete;
    WindowsPrintState& operator=(const WindowsPrintState&) = delete;

    [[nodiscard]] HGLOBAL mode() const noexcept { return mode_; }
    [[nodiscard]] HGLOBAL names() const noexcept { return names_; }
    // Takes the dialog's handles, freeing those they replace.
    void update(HGLOBAL mode, HGLOBAL names) noexcept;
    // How many margin units make an inch: hundredths of a millimetre when
    // metric, else thousandths of an inch.
    [[nodiscard]] double units_per_inch() const noexcept { return metric ? 2540.0 : 1000.0; }

    RECT margins{};
    bool metric{};

private:
    static void release(HGLOBAL& handle) noexcept;
    static void replace(HGLOBAL& current, HGLOBAL replacement) noexcept;
    HGLOBAL mode_{};
    HGLOBAL names_{};
};

// HostServices::print_sheets on Windows: the common print dialog
// (PrintDlgW) owned by `owner` asks for the printer and copies, then GDI
// prints a page a sheet (StartDocW, StretchDIBits), each fitted inside the
// margins the last page setup chose and centred. The chosen printer and its
// settings are kept in `state` for the next job. completed is false when
// the user cancelled the dialog.
[[nodiscard]] HostPrintResult print_windows_sheets(HWND owner, const HostPrintRequest& request,
                                                   WindowsPrintState& state);
// The common page setup dialog (PageSetupDlgW), sharing the printer state.
[[nodiscard]] HostPrintResult run_windows_page_setup(HWND owner, WindowsPrintState& state);
#endif
} // namespace gui_forms::host::detail
