// The guest's Windows host (gui_forms/guest/guest_surface.hpp), included by
// windows_host.cpp in a guest build only (GUI_FORMS_GUEST_BUILD), inside
// its anonymous namespace, after WindowsHostState and window_procedure.
//
// A guest's window is a WS_CHILD of the embedder's window, run by the same
// WindowsHostState as a top-level window with mark_guest set:
// - the loop is the embedder's: the window's own messages (posted work,
//   render wakes, schedule wakes) and WM_PAINT arrive through it, and the
//   live and scheduler clocks ride the threadpool wait and WM_TIMER
//   (WindowsHostState::foreign_loop), so nothing waits on their handles;
// - paint first: the window is made hidden and shown once its first frame
//   is painted into the raster (show_with, paint_before_show);
// - an unhandled key goes to the parent (forward_key_to_embedder), and
//   activation follows the keyboard focus.
//
// Process citizenship: no CoInitializeEx (connect_windows_host and the runs
// make the apartment; a guest uses the embedder's), no process DPI
// awareness (the window is made, sized and moved inside a per-thread DPI
// context matching its parent's, ThreadDpiScope; its messages then run in
// the window's own context, which Windows sets around its window
// procedure), and a window class of its own module's, unique in the
// process, unregistered by the module's last guest
// (guest_module_on_release).
//
// Detach hides the window and moves it under the message-only parent
// (HWND_MESSAGE); attach moves it under the new parent and shows it. A
// window destroyed with its parent (the embedder destroyed the parent
// before detach) is lost: WM_DESTROY ended its session, and attach
// answers surface_lost.

// This module's handle: the image holding window_procedure, so that two
// modules with GUI.Forms in one process name two different classes.
HMODULE guest_module_handle() noexcept {
    HMODULE module = nullptr;
    const DWORD flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    if (GetModuleHandleExW(flags, reinterpret_cast<LPCWSTR>(&window_procedure), &module) == 0) {
        return nullptr;
    }
    return module;
}

// "GUIForms.Guest.v1." and the module's address in hexadecimal: unique in
// the process while the module is loaded. Written once, by the first
// registration; UI thread.
constexpr wchar_t guest_class_prefix[] = L"GUIForms.Guest.v1.";
constexpr std::size_t guest_class_prefix_length = sizeof(guest_class_prefix) / sizeof(wchar_t) - 1U;
constinit wchar_t guest_class_name[guest_class_prefix_length + 2U * sizeof(std::uintptr_t) + 1U]{};
constinit bool guest_class_registered{false};

void name_guest_class(const HMODULE module) noexcept {
    constexpr wchar_t digits[] = L"0123456789abcdef";
    for (std::size_t index = 0; index < guest_class_prefix_length; ++index) {
        guest_class_name[index] = guest_class_prefix[index];
    }
    const std::uintptr_t address = reinterpret_cast<std::uintptr_t>(module);
    constexpr std::size_t nibbles = 2U * sizeof(std::uintptr_t);
    for (std::size_t index = 0; index < nibbles; ++index) {
        const std::size_t shift = (nibbles - 1U - index) * 4U;
        guest_class_name[guest_class_prefix_length + index] = digits[(address >> shift) & 0xfU];
    }
    guest_class_name[guest_class_prefix_length + nibbles] = L'\0';
}

// The module's last guest (guest_module.cpp): its class goes with it. Every
// guest window is destroyed by then.
void unregister_guest_window_class() noexcept {
    if (!guest_class_registered) {
        return;
    }
    const HMODULE module = guest_module_handle();
    if (module != nullptr) {
        static_cast<void>(UnregisterClassW(guest_class_name, module));
    }
    guest_class_registered = false;
}

// Registers the guest class in this module, once until the module's last
// guest unregisters it; false when Windows refuses.
bool register_guest_window_class() noexcept {
    if (guest_class_registered) {
        return true;
    }
    const HMODULE module = guest_module_handle();
    if (module == nullptr) {
        return false;
    }
    name_guest_class(module);
    WNDCLASSEXW native_class{};
    native_class.cbSize = sizeof(native_class);
    // As the host's own class: the window decides what a resize damages.
    native_class.style = CS_DBLCLKS;
    native_class.lpfnWndProc = window_procedure;
    native_class.hInstance = module;
    native_class.hCursor = load_system_cursor(IDC_ARROW);
    native_class.hbrBackground = nullptr;
    native_class.lpszClassName = guest_class_name;
    if (RegisterClassExW(&native_class) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }
    guest_class_registered = true;
    gui_forms::detail::guest_module_on_release(&unregister_guest_window_class);
    return true;
}

// The calling thread's DPI awareness, set to the parent window's for one
// scope and restored after: what the guest's window is made, sized and
// moved in. The process's awareness is never touched. Without the calls
// (Windows before 10, version 1607) nothing changes.
class ThreadDpiScope final {
public:
    explicit ThreadDpiScope(const HWND parent) noexcept {
        using GetWindowContext = decltype(&::GetWindowDpiAwarenessContext);
        const HMODULE user32 = GetModuleHandleW(L"user32.dll");
        if (user32 == nullptr || parent == nullptr) {
            return;
        }
        const GetWindowContext get_window = load_function<GetWindowContext>(user32, "GetWindowDpiAwarenessContext");
        set_thread_ = load_function<SetThreadContext>(user32, "SetThreadDpiAwarenessContext");
        if (get_window == nullptr || set_thread_ == nullptr) {
            set_thread_ = nullptr;
            return;
        }
        const DPI_AWARENESS_CONTEXT wanted = get_window(parent);
        if (wanted != nullptr) {
            previous_ = set_thread_(wanted);
        }
    }
    ~ThreadDpiScope() {
        if (set_thread_ != nullptr && previous_ != nullptr) {
            static_cast<void>(set_thread_(previous_));
        }
    }
    ThreadDpiScope(const ThreadDpiScope&) = delete;
    ThreadDpiScope& operator=(const ThreadDpiScope&) = delete;

private:
    using SetThreadContext = decltype(&::SetThreadDpiAwarenessContext);
    SetThreadContext set_thread_{};
    DPI_AWARENESS_CONTEXT previous_{};
};

// The guest's parent window, or null for another platform's alternative.
HWND guest_parent_window(const GuestParent& parent) noexcept {
    const GuestWindowsParent* const windows = std::get_if<GuestWindowsParent>(&parent);
    if (windows == nullptr) {
        return nullptr;
    }
    const HWND window = static_cast<HWND>((*windows).window);
    return window;
}

// A logical size in whole device pixels at `scale`, at least one.
int guest_device_extent(const double logical, const double scale) noexcept {
    const double device = std::ceil(std::max(logical, 1.0) * scale);
    const int result = static_cast<int>(std::clamp(device, 1.0, 32767.0));
    return result;
}

class WindowsGuestHost final : public gui_forms::detail::GuestHost {
public:
    WindowsGuestHost(std::unique_ptr<Window> model, WindowsHostOptions options)
        : state_(std::move(model), std::move(options)) {
        state_.mark_guest();
    }
    ~WindowsGuestHost() override {}
    WindowsGuestHost(const WindowsGuestHost&) = delete;
    WindowsGuestHost& operator=(const WindowsGuestHost&) = delete;

    // Makes the hidden child under `parent` at `size`, attaches its session
    // and shows it painted. False when Windows or the session refuses; the
    // state then destroys whatever was made.
    [[nodiscard]] bool create(const HWND parent, const Size size) {
        size_ = size;
        const ThreadDpiScope dpi(parent);
        const double scale = query_scale(parent);
        const HWND window = CreateWindowExW(
            0, guest_class_name, L"", WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | WS_TABSTOP, 0, 0,
            guest_device_extent(size.width, scale), guest_device_extent(size.height, scale), parent, nullptr,
            guest_module_handle(), &state_);
        if (window == nullptr) {
            return false;
        }
        if (!state_.initialize(window) || !state_.will_show()) {
            return false;
        }
        // first-frame-show: the first frame is painted into the raster
        // before the child is shown (paint_before_show); no activation.
        state_.show_with(SW_SHOWNA);
        return state_.native_window() != nullptr;
    }

    GuestAttachStatus reattach(const GuestParent& parent) override {
        const HWND window = state_.native_window();
        if (window == nullptr || state_.destroyed() || IsWindow(window) == FALSE) {
            return GuestAttachStatus::surface_lost;
        }
        const HWND parent_window = guest_parent_window(parent);
        if (parent_window == nullptr || IsWindow(parent_window) == FALSE) {
            return GuestAttachStatus::wrong_parent;
        }
        const ThreadDpiScope dpi(parent_window);
        if (SetParent(window, parent_window) == nullptr) {
            return GuestAttachStatus::host_refused;
        }
        place(window);
        // first-frame-show: the window kept its painted raster while
        // detached; its first WM_PAINT under the new parent copies it.
        state_.show_with(SW_SHOWNA);
        return GuestAttachStatus::attached;
    }

    void detach() noexcept override {
        const HWND window = state_.native_window();
        if (window == nullptr || IsWindow(window) == FALSE) {
            return;
        }
        ShowWindow(window, SW_HIDE);
        // Out of the embedder's window, kept: the message-only parent.
        static_cast<void>(SetParent(window, HWND_MESSAGE));
    }

    void set_size(const Size size) override {
        size_ = size;
        const HWND window = state_.native_window();
        if (window == nullptr || IsWindow(window) == FALSE) {
            return;
        }
        place(window);
    }

    GuestPump pump() override {
        const GuestPump none{};
        return none;
    }

private:
    // Sizes the child to size_ at its parent's scale, at the parent's origin.
    // The resize reaches the model through WM_SIZE, laid out at the next
    // settle.
    void place(const HWND window) noexcept {
        const HWND parent = GetParent(window);
        const ThreadDpiScope dpi(parent);
        const double scale = query_scale(parent != nullptr ? parent : window);
        static_cast<void>(SetWindowPos(window, nullptr, 0, 0, guest_device_extent(size_.width, scale),
                                       guest_device_extent(size_.height, scale),
                                       SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER));
    }

    WindowsHostState state_;
    Size size_{};
};

gui_forms::detail::GuestHostMade make_windows_guest_host(std::unique_ptr<Window>& model, const GuestParent& parent,
                                                         const GuestOptions& options, const Size size) {
    static_cast<void>(options);
    gui_forms::detail::GuestHostMade made{};
    const HWND parent_window = guest_parent_window(parent);
    if (parent_window == nullptr || IsWindow(parent_window) == FALSE || !model) {
        made.status = GuestAttachStatus::wrong_parent;
        return made;
    }
    if (!register_guest_window_class()) {
        made.status = GuestAttachStatus::host_refused;
        return made;
    }
    WindowsHostOptions host_options{};
    host_options.initial_size = size;
    // The embedder's thread and loop: a closed guest never ends them.
    host_options.quit_thread_on_close = false;
    host_options.print_metrics_on_close = false;
    host_options.initially_visible = true;
    std::unique_ptr<WindowsGuestHost> host = std::make_unique<WindowsGuestHost>(std::move(model), std::move(host_options));
    if (!(*host).create(parent_window, size)) {
        // The host keeps the model (GuestSurface::window stays valid); the
        // guest is lost.
        made.status = GuestAttachStatus::host_refused;
        made.host = std::move(host);
        return made;
    }
    made.status = GuestAttachStatus::attached;
    made.host = std::move(host);
    return made;
}
