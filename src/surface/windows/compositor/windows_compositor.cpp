#include "windows_compositor.hpp"

#include <dwmapi.h>
#include <uiautomation.h>
#include <versionhelpers.h>

#include <cstdint>
#include <cstring>
#include <optional>
#include <type_traits>
#include <cwchar>

namespace gui_forms::host::detail {
namespace {

// dwmapi.dll's entry points, typed from their declarations (house style
// section 2) and loaded once. A missing library or entry point leaves its
// pointer null.
using DwmIsCompositionEnabledFunction = decltype(&::DwmIsCompositionEnabled);
using DwmEnableBlurBehindWindowFunction = decltype(&::DwmEnableBlurBehindWindow);
using DwmSetWindowAttributeFunction = decltype(&::DwmSetWindowAttribute);
using DwmGetWindowAttributeFunction = decltype(&::DwmGetWindowAttribute);

struct DwmFunctions final {
    DwmIsCompositionEnabledFunction composition_enabled{};
    DwmEnableBlurBehindWindowFunction enable_blur_behind{};
    DwmSetWindowAttributeFunction set_attribute{};
    DwmGetWindowAttributeFunction get_attribute{};
};
// Held in function-local statics, destroyed at exit with nothing to release
// (rule 1, tools/check_exit_statics.py).
static_assert(std::is_trivially_destructible_v<DwmFunctions>);

template <typename Function>
Function dwm_function(HMODULE library, const char* name) noexcept {
    static_assert(sizeof(Function) == sizeof(FARPROC));
    const FARPROC raw = GetProcAddress(library, name);
    Function function{};
    std::memcpy(&function, &raw, sizeof(function));
    return function;
}

DwmFunctions load_dwm_functions() noexcept {
    DwmFunctions functions{};
    const HMODULE library = LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (library == nullptr) {
        return functions;
    }
    functions.composition_enabled = dwm_function<DwmIsCompositionEnabledFunction>(library, "DwmIsCompositionEnabled");
    functions.enable_blur_behind =
        dwm_function<DwmEnableBlurBehindWindowFunction>(library, "DwmEnableBlurBehindWindow");
    functions.set_attribute = dwm_function<DwmSetWindowAttributeFunction>(library, "DwmSetWindowAttribute");
    functions.get_attribute = dwm_function<DwmGetWindowAttributeFunction>(library, "DwmGetWindowAttribute");
    return functions;
}

// Loaded on first use; the library stays loaded for the process.
const DwmFunctions& dwm() noexcept {
    static const DwmFunctions functions = load_dwm_functions();
    return functions;
}

// The transparency-effects setting: HKCU\...\Themes\Personalize
// EnableTransparency, on when the value is absent (as Windows treats it).
// MEASUREMENTS.md C2 found it agreeing with UISettings.AdvancedEffectsEnabled.
bool transparency_effects_enabled() noexcept {
    DWORD value = 1U;
    DWORD size = sizeof(value);
    const LSTATUS status =
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &value, &size);
    if (status != ERROR_SUCCESS) {
        return true;
    }
    const bool enabled = value != 0U;
    return enabled;
}

// Whether the user chose dark applications (Settings, Colours, "Choose
// your default app mode"): AppsUseLightTheme 0. Light where the value is
// absent (before Windows 10 1809).
bool dark_applications() noexcept {
    DWORD value = 1U;
    DWORD size = sizeof(value);
    const LSTATUS status =
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
    if (status != ERROR_SUCCESS) {
        return false;
    }
    const bool dark = value == 0U;
    return dark;
}

// The accent colour (Settings, Colours, "Accent colour"): DWM's
// AccentColor, a DWORD laid out 0xAABBGGRR; empty where it is absent.
std::optional<Color> accent_colour() noexcept {
    DWORD value = 0U;
    DWORD size = sizeof(value);
    const LSTATUS status = RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AccentColor",
                                        RRF_RT_REG_DWORD, nullptr, &value, &size);
    if (status != ERROR_SUCCESS) {
        return std::nullopt;
    }
    const Color colour = Color::rgba(static_cast<std::uint8_t>(value & 0xFFU),
                                     static_cast<std::uint8_t>((value >> 8U) & 0xFFU),
                                     static_cast<std::uint8_t>((value >> 16U) & 0xFFU));
    return colour;
}

// The text-selection colour (COLOR_HIGHLIGHT), which GetSysColor always
// answers.
Color highlight_colour() noexcept {
    const COLORREF value = GetSysColor(COLOR_HIGHLIGHT);
    const Color colour = Color::rgba(GetRValue(value), GetGValue(value), GetBValue(value));
    return colour;
}

Color system_colour(int index) noexcept {
    const COLORREF value = GetSysColor(index);
    const Color colour = Color::rgba(GetRValue(value), GetGValue(value), GetBValue(value));
    return colour;
}

// The active contrast theme's palette, as GetSysColor answers it while
// high contrast is on (a theme the user edited included). The three state
// colours Windows has no names for are GUI.Forms' own.
HighContrastPalette system_high_contrast_palette() noexcept {
    HighContrastPalette palette = gui_forms_high_contrast_palette();
    palette.window = system_colour(COLOR_WINDOW);
    palette.window_text = system_colour(COLOR_WINDOWTEXT);
    palette.button_face = system_colour(COLOR_BTNFACE);
    palette.button_text = system_colour(COLOR_BTNTEXT);
    palette.highlight = system_colour(COLOR_HIGHLIGHT);
    palette.highlight_text = system_colour(COLOR_HIGHLIGHTTEXT);
    palette.gray_text = system_colour(COLOR_GRAYTEXT);
    palette.hot_light = system_colour(COLOR_HOTLIGHT);
    return palette;
}

bool high_contrast_on() noexcept {
    HIGHCONTRASTW contrast{};
    contrast.cbSize = sizeof(contrast);
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) == FALSE) {
        return false;
    }
    const bool on = (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0U;
    return on;
}

// Whether the user turned client-area animations off (Settings,
// Accessibility, Visual effects, "Animation effects"): reduced motion. On
// when the read fails, as Windows treats it.
bool client_area_animations_on() noexcept {
    BOOL animations = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0U, &animations, 0U) == FALSE) {
        return true;
    }
    const bool on = animations != FALSE;
    return on;
}

// The user's text size (Settings, Accessibility, Text size): HKCU\Software\
// Microsoft\Accessibility TextScaleFactor, a percentage from 100 to 225;
// 1 where it is absent or out of range.
double text_scale_factor() noexcept {
    DWORD value = 100U;
    DWORD size = sizeof(value);
    const LSTATUS status = RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Accessibility", L"TextScaleFactor",
                                        RRF_RT_REG_DWORD, nullptr, &value, &size);
    if (status != ERROR_SUCCESS || value < 100U || value > 225U) {
        return 1.0;
    }
    const double scale = static_cast<double>(value) / 100.0;
    return scale;
}

// Whether DWMWA_SYSTEMBACKDROP_TYPE exists: it reads back on build 22621
// and later (MEASUREMENTS.md C2), so reading it changes nothing.
bool backdrop_attribute_readable(HWND window) noexcept {
    const DwmFunctions& functions = dwm();
    if (functions.get_attribute == nullptr || window == nullptr) {
        return false;
    }
    int type = 0;
    const HRESULT read = functions.get_attribute(window, DWMWA_SYSTEMBACKDROP_TYPE, &type, sizeof(type));
    const bool readable = SUCCEEDED(read);
    return readable;
}

HRESULT set_backdrop_type(HWND window, int type) noexcept {
    const HRESULT set = dwm().set_attribute(window, DWMWA_SYSTEMBACKDROP_TYPE, &type, sizeof(type));
    return set;
}

// Blur behind on with an empty region (the client's alpha shown, nothing
// blurred), or off.
HRESULT set_client_alpha(HWND window, bool enabled) noexcept {
    DWM_BLURBEHIND blur{};
    blur.dwFlags = DWM_BB_ENABLE;
    blur.fEnable = enabled ? TRUE : FALSE;
    HRGN empty = nullptr;
    if (enabled) {
        empty = CreateRectRgn(0, 0, -1, -1);
        if (empty == nullptr) {
            return E_OUTOFMEMORY;
        }
        blur.dwFlags = DWM_BB_ENABLE | DWM_BB_BLURREGION;
        blur.hRgnBlur = empty;
    }
    const HRESULT applied = dwm().enable_blur_behind(window, &blur);
    if (empty != nullptr) {
        DeleteObject(empty);
    }
    return applied;
}

} // namespace

CompositorState read_windows_compositor_state(HWND window, CompositorGeneration generation) noexcept {
    CompositorState state{};
    state.generation = generation;
    const DwmFunctions& functions = dwm();
    // DWM composes every desktop from Windows 8 on and cannot be turned
    // off; DwmIsCompositionEnabled answers FALSE under a contrast theme
    // there all the same (the owner's run, MEASUREMENTS.md C2), so it is
    // asked only on an older system.
    state.compositing = CompositorPresence::unknown;
    if (IsWindows8OrGreater()) {
        state.compositing = CompositorPresence::present;
    } else {
        BOOL composing = FALSE;
        const bool known =
            functions.composition_enabled != nullptr && SUCCEEDED(functions.composition_enabled(&composing));
        if (known) {
            state.compositing = composing != FALSE ? CompositorPresence::present : CompositorPresence::absent;
        }
    }
    const bool alpha_available = functions.enable_blur_behind != nullptr;
    const bool materials_available = functions.set_attribute != nullptr && backdrop_attribute_readable(window);
    const WindowBackdropSupport transparent_support =
        alpha_available ? WindowBackdropSupport::supported : WindowBackdropSupport::host_unsupported;
    WindowBackdropSupport material_support = WindowBackdropSupport::os_version;
    if (!alpha_available || functions.set_attribute == nullptr) {
        material_support = WindowBackdropSupport::host_unsupported;
    }
    if (materials_available) {
        material_support = WindowBackdropSupport::supported;
    }
    state.support[static_cast<std::size_t>(WindowBackdrop::transparent)] = transparent_support;
    state.support[static_cast<std::size_t>(WindowBackdrop::window_material)] = material_support;
    state.support[static_cast<std::size_t>(WindowBackdrop::transient_material)] = material_support;
    // Windows has one switch for both: transparency effects off is also
    // reduced transparency for what the window draws (PLAN.md §4.5).
    const bool effects = transparency_effects_enabled();
    state.transparency_enabled = effects;
    state.reduced_transparency = !effects;
    state.high_contrast = high_contrast_on();
    // Capability accessibility_preferences: animation effects and text size.
    state.reduced_motion = !client_area_animations_on();
    state.text_scale = text_scale_factor();
    // T4 theme variants, and the contrast theme's palette while high
    // contrast is on: GUI.Forms' high contrast draws in it.
    state.dark_scheme = dark_applications();
    if (state.high_contrast) {
        state.system_colours.high_contrast.set(system_high_contrast_palette());
    }
    const std::optional<Color> accent = accent_colour();
    if (accent.has_value()) {
        state.system_colours.accent.set(*accent);
    }
    state.system_colours.highlight.set(highlight_colour());
    state.assistive_technology = windows_assistive_technology_listening();
    return state;
}

bool windows_assistive_technology_listening() noexcept {
    const bool listening = UiaClientsAreListening() != FALSE;
    return listening;
}

bool windows_compositor_message(UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    // A system colour changed (a contrast theme chosen or edited).
    if (message == WM_THEMECHANGED || message == WM_DWMCOMPOSITIONCHANGED || message == WM_SYSCOLORCHANGE) {
        return true;
    }
    if (message != WM_SETTINGCHANGE) {
        return false;
    }
    // High contrast, and animation effects (reduced motion).
    if (wparam == SPI_SETHIGHCONTRAST || wparam == SPI_SETCLIENTAREAANIMATION) {
        return true;
    }
    if (lparam == 0) {
        return false;
    }
    const wchar_t* const area = reinterpret_cast<const wchar_t*>(lparam);
    // The colour set, and the text size, which Settings announces as the
    // window metrics changing.
    const bool colour_set = std::wcscmp(area, L"ImmersiveColorSet") == 0;
    const bool metrics = std::wcscmp(area, L"WindowMetrics") == 0;
    return colour_set || metrics;
}

HostServiceStatus apply_windows_backdrop(HWND window, WindowBackdrop backdrop) noexcept {
    const DwmFunctions& functions = dwm();
    if (window == nullptr) {
        return {HostServiceError::backend_failure};
    }
    const bool materials = functions.set_attribute != nullptr && backdrop_attribute_readable(window);
    if (backdrop == WindowBackdrop::opaque) {
        // Nothing was applied without the library.
        if (functions.enable_blur_behind == nullptr) {
            return {};
        }
        const HRESULT unblurred = set_client_alpha(window, false);
        const HRESULT automatic = materials ? set_backdrop_type(window, DWMSBT_AUTO) : S_OK;
        if (FAILED(unblurred) || FAILED(automatic)) {
            return {HostServiceError::backend_failure};
        }
        return {};
    }
    if (functions.enable_blur_behind == nullptr) {
        return {HostServiceError::backend_failure};
    }
    int type = DWMSBT_AUTO;
    if (backdrop == WindowBackdrop::window_material) {
        type = DWMSBT_MAINWINDOW;
    }
    if (backdrop == WindowBackdrop::transient_material) {
        type = DWMSBT_TRANSIENTWINDOW;
    }
    if (type != DWMSBT_AUTO && !materials) {
        return {HostServiceError::backend_failure};
    }
    const HRESULT alpha = set_client_alpha(window, true);
    if (FAILED(alpha)) {
        return {HostServiceError::backend_failure};
    }
    const HRESULT material = materials ? set_backdrop_type(window, type) : S_OK;
    if (FAILED(material)) {
        return {HostServiceError::backend_failure};
    }
    return {};
}

void apply_windows_popup_frame(HWND window) noexcept {
    const DwmFunctions& functions = dwm();
    if (window == nullptr || functions.set_attribute == nullptr) {
        return;
    }
    const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_DONOTROUND;
    static_cast<void>(functions.set_attribute(window, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners)));
    const COLORREF border = DWMWA_COLOR_NONE;
    static_cast<void>(functions.set_attribute(window, DWMWA_BORDER_COLOR, &border, sizeof(border)));
}

HostServiceStatus apply_windows_border_colour(HWND window, stxlib::Optional<Color> colour) noexcept {
    const DwmFunctions& functions = dwm();
    if (window == nullptr || functions.set_attribute == nullptr) {
        return {HostServiceError::backend_failure};
    }
    COLORREF border = DWMWA_COLOR_DEFAULT;
    if (const Color* const chosen = colour.value()) {
        border = RGB((*chosen).red, (*chosen).green, (*chosen).blue);
    }
    const HRESULT set = functions.set_attribute(window, DWMWA_BORDER_COLOR, &border, sizeof(border));
    if (FAILED(set)) {
        return {HostServiceError::unsupported};
    }
    return {};
}

void apply_windows_caption_scheme(HWND window, bool dark) noexcept {
    const DwmFunctions& functions = dwm();
    if (window == nullptr || functions.set_attribute == nullptr) {
        return;
    }
    // DWMWA_USE_IMMERSIVE_DARK_MODE by its value: the SDK headers before
    // 10.0.22000 do not name it.
    constexpr DWORD immersive_dark_mode = 20U;
    const BOOL value = dark ? TRUE : FALSE;
    static_cast<void>(functions.set_attribute(window, immersive_dark_mode, &value, sizeof(value)));
}

HostWindowCornersResult apply_windows_corners(HWND window, WindowCornerPreference preference) noexcept {
    HostWindowCornersResult result{};
    const DwmFunctions& functions = dwm();
    if (window == nullptr || functions.set_attribute == nullptr) {
        result.status.error = HostServiceError::backend_failure;
        return result;
    }
    DWM_WINDOW_CORNER_PREFERENCE value = DWMWCP_DEFAULT;
    if (preference == WindowCornerPreference::square) {
        value = DWMWCP_DONOTROUND;
    }
    if (preference == WindowCornerPreference::round) {
        value = DWMWCP_ROUND;
    }
    // DWM shapes the window and the window state says which shape it has.
    result.report.source = WindowCornerSource::platform;
    const HRESULT set = functions.set_attribute(window, DWMWA_WINDOW_CORNER_PREFERENCE, &value, sizeof(value));
    if (FAILED(set)) {
        // Before Windows 11 the attribute is refused: windows are square,
        // and cannot be rounded.
        result.report.shape = WindowCornerShape::square;
        result.report.complied = preference != WindowCornerPreference::round;
        return result;
    }
    const NativeWindowState state = read_windows_window_state(window);
    if (preference == WindowCornerPreference::square) {
        result.report.shape = WindowCornerShape::square;
        result.report.complied = true;
    } else if (squares_corners(state)) {
        // DWM keeps the preference and applies it once the window is
        // restored; until then its corners are square.
        result.report.shape = WindowCornerShape::square;
        result.report.complied = preference != WindowCornerPreference::round;
    } else {
        result.report.shape = WindowCornerShape::rounded;
        result.report.radius = windows_corner_radius;
        result.report.complied = true;
    }
    return result;
}

NativeWindowState read_windows_window_state(HWND window) noexcept {
    if (window == nullptr) {
        return NativeWindowState::normal;
    }
    if (IsIconic(window) != FALSE) {
        return NativeWindowState::minimized;
    }
    if (IsZoomed(window) != FALSE) {
        return NativeWindowState::maximized;
    }
    RECT frame{};
    if (GetWindowRect(window, &frame) == FALSE) {
        return NativeWindowState::normal;
    }
    const LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE);
    const bool captioned = (style & WS_CAPTION) == WS_CAPTION;
    if (!captioned) {
        const HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (monitor != nullptr && GetMonitorInfoW(monitor, &info) != FALSE) {
            const RECT& screen = info.rcMonitor;
            if (frame.left <= screen.left && frame.top <= screen.top && frame.right >= screen.right &&
                frame.bottom >= screen.bottom) {
                return NativeWindowState::full_screen;
            }
        }
    }
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    if (GetWindowPlacement(window, &placement) == FALSE) {
        return NativeWindowState::normal;
    }
    // The restore rectangle is in workspace coordinates, which a taskbar on
    // the top or left edge offsets from the screen's: only sizes compare.
    const RECT& normal = placement.rcNormalPosition;
    const LONG frame_width = frame.right - frame.left;
    const LONG frame_height = frame.bottom - frame.top;
    const LONG normal_width = normal.right - normal.left;
    const LONG normal_height = normal.bottom - normal.top;
    const bool snapped = frame_width != normal_width || frame_height != normal_height;
    return snapped ? NativeWindowState::snapped : NativeWindowState::normal;
}

} // namespace gui_forms::host::detail
