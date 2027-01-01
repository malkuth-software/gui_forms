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
// (HWND_MESSAGE); attach moves it under the new parent and shows it. While
// attached, the parent and each ancestor on the guest's thread are watched
// through comctl32's window subclassing (SetWindowSubclass, loaded at run
// time by ordinal, as comctl32 5 and 6 both export it): the first WM_DESTROY
// among them, which Windows sends before it destroys any child, detaches
// the guest as detach does and reports it (GuestOptions::parent_lost), so
// the window and its session live on for the next attach. An ancestor on
// another thread or in another process cannot be watched; one destroyed
// there still takes the window with it (attach then answers surface_lost).
//
// The vertical-blank thread (WindowsVBlankClock) is the module's: one for
// all its guests, started by the first and stopped with the last
// (GuestVBlankUse), never one per guest window.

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

struct GuestWindowClass final {
    wchar_t name[guest_class_prefix_length + 2U * sizeof(std::uintptr_t) + 1U]{};
    bool registered{false};
};
using HeldGuestWindowClass = gui_forms::detail::ProcessStatic<GuestWindowClass>;
static_assert(std::is_trivially_destructible_v<HeldGuestWindowClass>);
constinit HeldGuestWindowClass guest_window_class{};

void name_guest_class(const HMODULE module) noexcept {
    constexpr wchar_t digits[] = L"0123456789abcdef";
    GuestWindowClass& held = guest_window_class.get();
    std::size_t place = 0;
    while (place < guest_class_prefix_length) {
        held.name[place] = guest_class_prefix[place];
        place = place + 1U;
    }
    const std::uintptr_t address = reinterpret_cast<std::uintptr_t>(module);
    constexpr std::size_t nibbles = 2U * sizeof(std::uintptr_t);
    for (std::size_t index = 0; index < nibbles; ++index) {
        const std::size_t shift = (nibbles - 1U - index) * 4U;
        held.name[place] = digits[(address >> shift) & 0xfU];
        place = place + 1U;
    }
    held.name[place] = L'\0';
}

// The module's last guest (guest_module.cpp): its class goes with it. Every
// guest window is destroyed by then.
void unregister_guest_window_class() noexcept {
    GuestWindowClass& held = guest_window_class.get();
    if (!held.registered) {
        return;
    }
    const HMODULE module = guest_module_handle();
    if (module != nullptr) {
        static_cast<void>(UnregisterClassW(held.name, module));
    }
    held.registered = false;
}

// Registers the guest class in this module, once until the module's last
// guest unregisters it; false when Windows refuses.
bool register_guest_window_class() noexcept {
    GuestWindowClass& held = guest_window_class.get();
    if (held.registered) {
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
    native_class.lpszClassName = held.name;
    if (RegisterClassExW(&native_class) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }
    held.registered = true;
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

// ---- the parent chain's watch -------------------------------------------------------

// comctl32's subclassing calls, by ordinal (410 SetWindowSubclass, 412
// RemoveWindowSubclass, 413 DefSubclassProc): exported by name only from
// version 6, which needs an activation context the embedder may not have.
// commctrl.h's declarations give the types only: calling one by name would
// import comctl32.
using GuestSetSubclass = decltype(&::SetWindowSubclass);
using GuestRemoveSubclass = decltype(&::RemoveWindowSubclass);
using GuestForwardSubclass = decltype(&::DefSubclassProc);

struct GuestSubclassing final {
    HMODULE library{};
    GuestSetSubclass set{};
    GuestRemoveSubclass remove{};
    GuestForwardSubclass forward{};
    bool loaded{};
    // The library's release is registered for the module's last guest.
    bool release_registered{};
    // Parent subclass dispatches on the stack (guest_parent_subclass):
    // comctl32's dispatcher is then a frame below this module's.
    std::uint32_t dispatching{};
};

// The module's comctl32 calls: loaded by the first watch, freed by the
// module's last guest. UI thread.
using HeldGuestSubclassing = gui_forms::detail::ProcessStatic<GuestSubclassing>;
static_assert(std::is_trivially_destructible_v<HeldGuestSubclassing>);
constinit HeldGuestSubclassing guest_subclassing{};

void release_guest_subclassing() noexcept {
    GuestSubclassing& calls = guest_subclassing.get();
    calls.release_registered = false;
    if (calls.dispatching != 0U) {
        // The last guest went inside a parent's subclass dispatch (its
        // WM_DESTROY): comctl32's dispatcher is on the stack, and freeing
        // the library here would return into unmapped code. It stays loaded
        // with its calls; a next guest's watch registers the release again,
        // and without one the reference stays with the process.
        return;
    }
    if (calls.library != nullptr) {
        static_cast<void>(FreeLibrary(calls.library));
    }
    calls = GuestSubclassing{};
}

// The calls, or null when comctl32 or one of them is missing (the parent is
// then not watched).
const GuestSubclassing* guest_subclass_calls() noexcept {
    GuestSubclassing& calls = guest_subclassing.get();
    if (!calls.loaded) {
        calls.loaded = true;
        const HMODULE library = LoadLibraryExW(L"comctl32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (library != nullptr) {
            calls.library = library;
            calls.set = load_function<GuestSetSubclass>(library, MAKEINTRESOURCEA(410));
            calls.remove = load_function<GuestRemoveSubclass>(library, MAKEINTRESOURCEA(412));
            calls.forward = load_function<GuestForwardSubclass>(library, MAKEINTRESOURCEA(413));
        }
    }
    if (calls.library != nullptr && !calls.release_registered) {
        calls.release_registered = true;
        gui_forms::detail::guest_module_on_release(&release_guest_subclassing);
    }
    const bool complete = calls.set != nullptr && calls.remove != nullptr && calls.forward != nullptr;
    return complete ? &calls : nullptr;
}

class WindowsGuestHost;
LRESULT CALLBACK guest_parent_subclass(HWND window, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id,
                                       DWORD_PTR data);

// ---- the module's vertical-blank clock ----------------------------------------------

// One clock for every guest of the module, made and started by the first
// user and stopped and freed by the last. UI thread.
struct GuestVBlankShare final {
    windows_detail::WindowsVBlankClock* clock{};
    std::size_t users{};
};

using HeldGuestVBlankShare = gui_forms::detail::ProcessStatic<GuestVBlankShare>;
static_assert(std::is_trivially_destructible_v<HeldGuestVBlankShare>);
constinit HeldGuestVBlankShare guest_vblank_share{};

// One guest's share of the module's clock, for the guest's whole life: made
// before its WindowsHostState and gone after it, which forgets itself on the
// clock as it goes. clock() is null when the clock could not be made; the
// window then keeps a clock of its own.
class GuestVBlankUse final {
public:
    GuestVBlankUse() noexcept {
        GuestVBlankShare& share = guest_vblank_share.get();
        if (share.clock == nullptr) {
            share.clock = new (std::nothrow) windows_detail::WindowsVBlankClock();
            if (share.clock == nullptr) {
                return;
            }
        }
        share.users = share.users + 1U;
        clock_ = share.clock;
        static_cast<void>((*clock_).start());
    }
    ~GuestVBlankUse() {
        if (clock_ == nullptr) {
            return;
        }
        GuestVBlankShare& share = guest_vblank_share.get();
        share.users = share.users - 1U;
        if (share.users != 0U) {
            return;
        }
        // The last guest: its thread joined before the module can go.
        (*share.clock).stop();
        delete share.clock;
        share.clock = nullptr;
    }
    GuestVBlankUse(const GuestVBlankUse&) = delete;
    GuestVBlankUse& operator=(const GuestVBlankUse&) = delete;

    [[nodiscard]] windows_detail::WindowsVBlankClock* clock() const noexcept { return clock_; }

private:
    windows_detail::WindowsVBlankClock* clock_{};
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
    // The most ancestors watched: deeper chains are watched up to here.
    static constexpr std::size_t maximum_watched_ancestors = 32U;

    WindowsGuestHost(std::unique_ptr<Window> model, WindowsHostOptions options)
        : state_(std::move(model), std::move(options)) {
        state_.mark_guest();
        if (vblank_.clock() != nullptr) {
            state_.use_vblank_clock(*vblank_.clock());
        }
    }
    ~WindowsGuestHost() override { unwatch_parent_chain(); }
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
            0, guest_window_class.get().name, L"", WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | WS_TABSTOP, 0, 0,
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
        if (state_.native_window() == nullptr) {
            return false;
        }
        watch_parent_chain(parent);
        return true;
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
        watch_parent_chain(parent_window);
        return GuestAttachStatus::attached;
    }

    void detach() noexcept override {
        unwatch_parent_chain();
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

    // An ancestor's WM_DESTROY (guest_parent_subclass), before Windows
    // destroys its children: out of the chain, as detach, then reported.
    void parent_destroying() noexcept {
        // A chooser owned by the parent's top-level window goes first: the
        // system does not destroy an owned window of another thread.
        state_.close_guest_chooser();
        detach();
        parent_lost();
    }

private:
    // Subclasses `parent` and each of its ancestors on this thread, up to
    // the desktop, under this host's identity (one subclass per guest, so
    // that two guests in one parent each hear it).
    void watch_parent_chain(const HWND parent) noexcept {
        unwatch_parent_chain();
        const GuestSubclassing* const calls = guest_subclass_calls();
        if (calls == nullptr) {
            return;
        }
        const DWORD thread = GetCurrentThreadId();
        const HWND desktop = GetDesktopWindow();
        HWND ancestor = parent;
        while (ancestor != nullptr && ancestor != desktop && watched_count_ < maximum_watched_ancestors) {
            if (GetWindowThreadProcessId(ancestor, nullptr) != thread) {
                break;
            }
            if ((*calls).set(ancestor, &guest_parent_subclass, reinterpret_cast<UINT_PTR>(this),
                             reinterpret_cast<DWORD_PTR>(this)) != FALSE) {
                watched_[watched_count_] = ancestor;
                watched_count_ = watched_count_ + 1U;
            }
            ancestor = GetAncestor(ancestor, GA_PARENT);
        }
    }

    // Removes every subclass watch_parent_chain set; also from inside one
    // of them (comctl32 allows it).
    void unwatch_parent_chain() noexcept {
        const GuestSubclassing* const calls = watched_count_ != 0U ? guest_subclass_calls() : nullptr;
        for (std::size_t index = 0U; index < watched_count_; ++index) {
            if (calls != nullptr && IsWindow(watched_[index]) != FALSE) {
                static_cast<void>((*calls).remove(watched_[index], &guest_parent_subclass,
                                                  reinterpret_cast<UINT_PTR>(this)));
            }
            watched_[index] = nullptr;
        }
        watched_count_ = 0U;
    }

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

    // Before state_: the clock outlives the window that forgets itself on it.
    GuestVBlankUse vblank_{};
    WindowsHostState state_;
    Size size_{};
    std::array<HWND, maximum_watched_ancestors> watched_{};
    std::size_t watched_count_{};
};

// Each watched ancestor's subclass: its WM_DESTROY detaches the guest
// before its children go; every message then goes on down the chain.
// The forward is read once, before the guest hears of it: a guest destroyed
// in parent_lost goes at the end of the gate's turn, after the forward.
LRESULT answer_guest_parent_subclass(const HWND window, const UINT message, const WPARAM wparam,
                                     const LPARAM lparam, const DWORD_PTR data) {
    const GuestForwardSubclass forward = guest_subclassing.get().forward;
    if (message == WM_DESTROY) {
        (*reinterpret_cast<WindowsGuestHost*>(data)).parent_destroying();
    }
    const LRESULT result = forward(window, message, wparam, lparam);
    return result;
}

// Counts the dispatch for its whole length, the gate's turn inside it, so
// that a module release at the turn's end (the last guest) keeps comctl32
// (release_guest_subclassing).
class GuestSubclassDispatch final {
public:
    GuestSubclassDispatch() noexcept {
        GuestSubclassing& calls = guest_subclassing.get();
        calls.dispatching = calls.dispatching + 1U;
    }
    ~GuestSubclassDispatch() {
        GuestSubclassing& calls = guest_subclassing.get();
        calls.dispatching = calls.dispatching - 1U;
    }
    GuestSubclassDispatch(const GuestSubclassDispatch&) = delete;
    GuestSubclassDispatch& operator=(const GuestSubclassDispatch&) = delete;
};

LRESULT CALLBACK guest_parent_subclass(const HWND window, const UINT message, const WPARAM wparam,
                                       const LPARAM lparam, const UINT_PTR id, const DWORD_PTR data) {
    static_cast<void>(id);
    const GuestSubclassDispatch dispatch{};
    return gui_forms::detail::call_failing_fast("windows.guest_parent_subclass", &answer_guest_parent_subclass, window,
                                                message, wparam, lparam, data);
}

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
