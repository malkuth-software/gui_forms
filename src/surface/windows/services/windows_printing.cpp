#include "windows_printing.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <span>
#include <string_view>
#include <vector>

// Win32 base types precede the common-dialog declarations.
// clang-format off
#include <windows.h>
#include <commdlg.h>
// clang-format on

namespace gui_forms::host::detail {
#if !defined(GUI_FORMS_HIGH_INTEGRITY)

namespace {

// The printer and its settings as the common dialogs last returned them,
// and the page setup's margins: kept for the process, UI thread only.
class PrintState final {
public:
    PrintState() = default;
    ~PrintState() {
        if (mode_ != nullptr) {
            GlobalFree(mode_);
        }
        if (names_ != nullptr) {
            GlobalFree(names_);
        }
    }
    PrintState(const PrintState&) = delete;
    PrintState& operator=(const PrintState&) = delete;

    [[nodiscard]] HGLOBAL mode() const noexcept { return mode_; }
    [[nodiscard]] HGLOBAL names() const noexcept { return names_; }
    void update(HGLOBAL mode, HGLOBAL names) noexcept {
        replace(mode_, mode);
        replace(names_, names);
    }
    // The margins, in thousandths of an inch or hundredths of a millimetre
    // (units() is how many make an inch).
    RECT margins{};
    double units{1000.0};

private:
    static void replace(HGLOBAL& current, HGLOBAL replacement) noexcept {
        if (current != replacement) {
            if (current != nullptr) {
                GlobalFree(current);
            }
            current = replacement;
        }
    }
    HGLOBAL mode_{};
    HGLOBAL names_{};
};

PrintState& print_state() {
    static PrintState state;
    return state;
}

// The UTF-16 of `text`, empty when it does not convert.
std::wstring wide_title(std::string_view text) {
    if (text.empty()) {
        return L"Document";
    }
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                           static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) {
        return L"Document";
    }
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), wide.data(),
                        length);
    return wide;
}

// The printable area inside the page setup's margins, in device pixels
// from the printable origin.
RECT printable_area(HDC context) {
    const PrintState& state = print_state();
    const double dpi_x = static_cast<double>(GetDeviceCaps(context, LOGPIXELSX));
    const double dpi_y = static_cast<double>(GetDeviceCaps(context, LOGPIXELSY));
    const int page_width = GetDeviceCaps(context, HORZRES);
    const int page_height = GetDeviceCaps(context, VERTRES);
    const int offset_x = GetDeviceCaps(context, PHYSICALOFFSETX);
    const int offset_y = GetDeviceCaps(context, PHYSICALOFFSETY);
    const int left = std::max(0, static_cast<int>(state.margins.left * dpi_x / state.units) - offset_x);
    const int top = std::max(0, static_cast<int>(state.margins.top * dpi_y / state.units) - offset_y);
    const int right = std::min(page_width, GetDeviceCaps(context, PHYSICALWIDTH) - offset_x -
                                               static_cast<int>(state.margins.right * dpi_x / state.units));
    const int bottom = std::min(page_height, GetDeviceCaps(context, PHYSICALHEIGHT) - offset_y -
                                                 static_cast<int>(state.margins.bottom * dpi_y / state.units));
    RECT area{};
    area.left = left;
    area.top = top;
    area.right = std::max(left + 1, right);
    area.bottom = std::max(top + 1, bottom);
    return area;
}

// One sheet onto the page: composited onto white (a premultiplied pixel
// plus the white it lets through) and stretched into `area` at its aspect.
bool print_sheet(HDC context, RECT area, const HostImage& image) {
    if (image.width == 0U || image.height == 0U) {
        return false;
    }
    const std::size_t row = static_cast<std::size_t>(image.width) * 4U;
    std::vector<std::uint8_t> flat(row * image.height);
    for (std::uint32_t y = 0U; y < image.height; ++y) {
        const std::size_t source_row = static_cast<std::size_t>(y) * static_cast<std::size_t>(image.row_bytes);
        for (std::uint32_t x = 0U; x < image.width; ++x) {
            const std::span<const std::byte> from =
                std::span<const std::byte>(image.pixels).subspan(source_row + static_cast<std::size_t>(x) * 4U, 4U);
            const std::span<std::uint8_t> to = std::span<std::uint8_t>(flat).subspan(
                static_cast<std::size_t>(y) * row + static_cast<std::size_t>(x) * 4U, 4U);
            const unsigned alpha = static_cast<unsigned>(from[3]);
            for (std::size_t channel = 0U; channel < 3U; ++channel) {
                const unsigned value = static_cast<unsigned>(from[channel]) + 255U - alpha;
                to[channel] = static_cast<std::uint8_t>(std::min(255U, value));
            }
            to[3] = 255U;
        }
    }
    const double area_width = static_cast<double>(area.right - area.left);
    const double area_height = static_cast<double>(area.bottom - area.top);
    const double scale = std::min(area_width / static_cast<double>(image.width),
                                  area_height / static_cast<double>(image.height));
    const int width = std::max(1, static_cast<int>(static_cast<double>(image.width) * scale));
    const int height = std::max(1, static_cast<int>(static_cast<double>(image.height) * scale));
    BITMAPINFO bitmap{};
    bitmap.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bitmap.bmiHeader.biWidth = static_cast<LONG>(image.width);
    bitmap.bmiHeader.biHeight = -static_cast<LONG>(image.height);
    bitmap.bmiHeader.biPlanes = 1;
    bitmap.bmiHeader.biBitCount = 32;
    bitmap.bmiHeader.biCompression = BI_RGB;
    SetStretchBltMode(context, HALFTONE);
    SetBrushOrgEx(context, 0, 0, nullptr);
    const int drawn = StretchDIBits(context, area.left + (static_cast<int>(area_width) - width) / 2,
                                    area.top + (static_cast<int>(area_height) - height) / 2, width, height, 0, 0,
                                    static_cast<int>(image.width), static_cast<int>(image.height), flat.data(),
                                    &bitmap, DIB_RGB_COLORS, SRCCOPY);
    return drawn != static_cast<int>(GDI_ERROR) && drawn > 0;
}

} // namespace

HostPrintResult print_windows_sheets(HWND owner, const HostPrintRequest& request) {
    HostPrintResult result{};
    PrintState& state = print_state();
    PRINTDLGW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.hDevMode = state.mode();
    dialog.hDevNames = state.names();
    dialog.Flags = PD_RETURNDC | PD_NOPAGENUMS | PD_NOSELECTION | PD_USEDEVMODECOPIESANDCOLLATE;
    const bool accepted = PrintDlgW(&dialog) != 0;
    state.update(dialog.hDevMode, dialog.hDevNames);
    if (!accepted) {
        // Cancelled (no extended error) or failed.
        if (CommDlgExtendedError() != 0U) {
            result.status.error = HostServiceError::backend_failure;
        }
        return result;
    }
    const HDC context = dialog.hDC;
    if (context == nullptr) {
        result.status.error = HostServiceError::backend_failure;
        return result;
    }
    const std::wstring title = wide_title(request.title);
    DOCINFOW document{};
    document.cbSize = sizeof(document);
    document.lpszDocName = title.c_str();
    bool success = StartDocW(context, &document) > 0;
    const RECT area = printable_area(context);
    // Each sheet rendered at the printer's resolution across the area.
    const double sheet_scale = std::max(
        1.0, std::min(static_cast<double>(area.right - area.left) / request.sheet.width,
                      static_cast<double>(area.bottom - area.top) / request.sheet.height));
    const std::size_t count = (*request.source).sheet_count();
    for (std::size_t sheet = 0U; success && sheet < count; ++sheet) {
        HostImage image{};
        success = (*request.source).render_sheet(sheet, sheet_scale, image);
        if (success) {
            success = StartPage(context) > 0;
        }
        if (success) {
            success = print_sheet(context, area, image);
            success = EndPage(context) > 0 && success;
        }
    }
    if (success) {
        success = EndDoc(context) > 0;
    } else {
        AbortDoc(context);
    }
    DeleteDC(context);
    if (!success) {
        result.status.error = HostServiceError::backend_failure;
        return result;
    }
    result.completed = true;
    return result;
}

HostPrintResult run_windows_page_setup(HWND owner) {
    HostPrintResult result{};
    PrintState& state = print_state();
    PAGESETUPDLGW setup{};
    setup.lStructSize = sizeof(setup);
    setup.hwndOwner = owner;
    setup.hDevMode = state.mode();
    setup.hDevNames = state.names();
    setup.Flags = PSD_DEFAULTMINMARGINS;
    if (state.margins.left != 0 || state.margins.top != 0 || state.margins.right != 0 ||
        state.margins.bottom != 0) {
        setup.rtMargin = state.margins;
        setup.Flags |= PSD_MARGINS |
                       (state.units == 2540.0 ? PSD_INHUNDREDTHSOFMILLIMETERS : PSD_INTHOUSANDTHSOFINCHES);
    }
    const bool accepted = PageSetupDlgW(&setup) != 0;
    if (accepted) {
        state.margins = setup.rtMargin;
        state.units = (setup.Flags & PSD_INHUNDREDTHSOFMILLIMETERS) != 0U ? 2540.0 : 1000.0;
    }
    state.update(setup.hDevMode, setup.hDevNames);
    if (!accepted && CommDlgExtendedError() != 0U) {
        result.status.error = HostServiceError::backend_failure;
        return result;
    }
    result.completed = accepted;
    return result;
}

#endif
} // namespace gui_forms::host::detail
