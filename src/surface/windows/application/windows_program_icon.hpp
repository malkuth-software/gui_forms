#pragma once

// The program's own icon on its windows: the executable's icon group 1,
// which gui_forms_application_identity compiles in
// (cmake/GUIFormsApplicationIdentity.cmake). Explorer shows a file's first
// icon group; a GUI.Forms window shows the same one in its title bar, the
// taskbar and Alt+Tab:
// - the host's window class names it at the system DPI's two sizes
//   (fill_program_class_icons), so a window that sets no icon shows it;
// - each window takes it again at its monitor's DPI (ProgramWindowIcons,
//   through WM_SETICON), on creation and on WM_DPICHANGED, while the
//   program has set no icon of its own (Window::icon).
// An executable without icon group 1 keeps Windows' generic application
// icon (IDI_APPLICATION), the one fallback.
//
// Header-only, so the host and its tests share one definition. UI thread.

#include <windows.h>

#include <cstring>

namespace gui_forms::host::windows_detail {

// The executable's icon group, by GUI.Forms' convention and Explorer's.
inline constexpr WORD program_icon_group = 1U;

// RT_GROUP_ICON and IDI_APPLICATION in their wide form. The SDK spells both
// through MAKEINTRESOURCE, which is narrow unless the includer defines
// UNICODE; this header calls the W functions, so it names the wide
// resources itself and compiles whichever character set the includer chose.
inline constexpr WORD group_icon_resource_type = 14U; // RT_GROUP_ICON: RT_ICON (3) + DIFFERENCE (11)
inline constexpr WORD generic_application_icon = 32512U; // IDI_APPLICATION

// Whether `module` carries icon group 1 (RT_GROUP_ICON).
[[nodiscard]] inline bool program_has_icon_group(HINSTANCE module) noexcept {
    const HRSRC found = FindResourceW(module, MAKEINTRESOURCEW(program_icon_group),
                                      MAKEINTRESOURCEW(group_icon_resource_type));
    const bool present = found != nullptr;
    return present;
}

// Icon group 1 of `module` at `side` pixels square (the entry nearest that
// size, scaled by Windows when none matches), or null when the module has
// none or `side` is not positive. The caller owns the handle (DestroyIcon).
[[nodiscard]] inline HICON load_program_icon(HINSTANCE module, int side) noexcept {
    if (side <= 0 || !program_has_icon_group(module)) {
        return nullptr;
    }
    const HANDLE loaded = LoadImageW(module, MAKEINTRESOURCEW(program_icon_group), IMAGE_ICON, side, side,
                                     LR_DEFAULTCOLOR);
    HICON icon = static_cast<HICON>(loaded);
    return icon;
}

// A window class's icons: icon group 1 at the system's large and small
// icon sizes, or Windows' generic application icon (and no small icon,
// which Windows then derives) when `module` has no group 1. The class
// keeps the handles for the life of the process (a class icon is never
// destroyed while the class is registered, and GUI.Forms' class stays
// registered).
inline void fill_program_class_icons(WNDCLASSEXW& native_class, HINSTANCE module) noexcept {
    HICON large = load_program_icon(module, GetSystemMetrics(SM_CXICON));
    HICON small = load_program_icon(module, GetSystemMetrics(SM_CXSMICON));
    if (large == nullptr) {
        large = LoadIconW(nullptr, MAKEINTRESOURCEW(generic_application_icon));
    }
    native_class.hIcon = large;
    native_class.hIconSm = small;
}

// GetSystemMetricsForDpi (Windows 10 1607), typed from its declaration and
// found at run time; null before it, where the system DPI's sizes serve.
using SystemMetricsForDpiFunction = decltype(&::GetSystemMetricsForDpi);

[[nodiscard]] inline SystemMetricsForDpiFunction system_metrics_for_dpi() noexcept {
    SystemMetricsForDpiFunction function = nullptr;
    const HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 == nullptr) {
        return function;
    }
    const FARPROC raw = GetProcAddress(user32, "GetSystemMetricsForDpi");
    static_assert(sizeof(function) == sizeof(raw));
    std::memcpy(&function, &raw, sizeof(function));
    return function;
}

// The icon size `metric` (SM_CXICON or SM_CXSMICON) at `dpi`.
[[nodiscard]] inline int icon_side_for_dpi(int metric, UINT dpi) noexcept {
    const SystemMetricsForDpiFunction for_dpi = system_metrics_for_dpi();
    if (for_dpi != nullptr && dpi != 0U) {
        const int side = for_dpi(metric, dpi);
        return side;
    }
    const int side = GetSystemMetrics(metric);
    return side;
}

// One window's icon group 1 at its monitor's DPI, set through WM_SETICON
// and owned here: the handles a window shows stay alive until it shows
// others. Used only while the program has set no icon of its own.
class ProgramWindowIcons final {
public:
    ProgramWindowIcons() = default;
    ProgramWindowIcons(const ProgramWindowIcons&) = delete;
    ProgramWindowIcons& operator=(const ProgramWindowIcons&) = delete;
    ProgramWindowIcons(ProgramWindowIcons&&) = delete;
    ProgramWindowIcons& operator=(ProgramWindowIcons&&) = delete;
    ~ProgramWindowIcons() { destroy_handles(); }

    // Loads group 1 at `dpi`'s sizes and gives them to `window`; nothing
    // when the executable has no group 1 (the class icon stays). False when
    // a load failed, leaving the window's icons as they were.
    bool apply(HWND window, UINT dpi) noexcept {
        const HINSTANCE module = GetModuleHandleW(nullptr);
        if (window == nullptr || !program_has_icon_group(module)) {
            return false;
        }
        HICON large = load_program_icon(module, icon_side_for_dpi(SM_CXICON, dpi));
        HICON small = load_program_icon(module, icon_side_for_dpi(SM_CXSMICON, dpi));
        if (large == nullptr || small == nullptr) {
            if (large != nullptr) {
                DestroyIcon(large);
            }
            if (small != nullptr) {
                DestroyIcon(small);
            }
            return false;
        }
        // stxc-wait: host-unbounded WM_SETICON to a window of this thread: SendMessage calls its procedure
        SendMessageW(window, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(large));
        // stxc-wait: host-unbounded WM_SETICON to a window of this thread: SendMessage calls its procedure
        SendMessageW(window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(small));
        // The window no longer shows the previous handles.
        destroy_handles();
        large_ = large;
        small_ = small;
        return true;
    }

    // Forgets the handles after the window was given other icons (or
    // none): destroys them. The window must no longer show them.
    void release() noexcept { destroy_handles(); }

    [[nodiscard]] bool applied() const noexcept { return large_ != nullptr; }

private:
    void destroy_handles() noexcept {
        if (large_ != nullptr) {
            DestroyIcon(large_);
        }
        if (small_ != nullptr) {
            DestroyIcon(small_);
        }
        large_ = nullptr;
        small_ = nullptr;
    }

    HICON large_{};
    HICON small_{};
};

} // namespace gui_forms::host::windows_detail
