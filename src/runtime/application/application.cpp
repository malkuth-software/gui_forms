#include "gui_forms/application.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../core/application/application_state.hpp"
#include "../../core/application/function_trace.hpp"
#include "../../core/application/splashscreen_surface.hpp"
#include "../../core/failure/fail_fast.hpp"
#include "../../core/resources/fonts/core_font_start.hpp"
#include "../../core/application/host_start.hpp"
#include "gui_forms/detail/fail_fast_gate.hpp"
#if defined(GUI_FORMS_MCP_BUILT)
#include "../automation/automation_run.hpp"
#include "../../host/headless/application/headless_application.hpp"
#endif

#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>

#if defined(GUI_FORMS_APPLICATION_MACOS)
#include "gui_forms/platform/macos_host.hpp"
#include "../../surface/macos/application/macos_host_start.hpp"
#include <stxlib/result.hpp>
#include <stxlib/threads.hpp>
#elif defined(GUI_FORMS_APPLICATION_WINDOWS)
#include "gui_forms/platform/windows_host.hpp"
#include "../../surface/windows/application/windows_host_start.hpp"
#elif defined(GUI_FORMS_APPLICATION_LINUX)
#include "gui_forms/platform/linux_host.hpp"
#include "../../surface/linux/application/linux_host_start.hpp"
#elif defined(GUI_FORMS_APPLICATION_WEB)
#include "gui_forms/platform/web_host.hpp"
#endif

#if defined(GUI_FORMS_APPLICATION_SKIA)
#include "skia_raster.hpp"
#endif

#if defined(GUI_FORMS_APPLICATION_HOSTED)
#include "gui_forms/platform/surface_host.hpp"
#include "../../host/hosted/hosted_host.hpp"
#endif

#if defined(GUI_FORMS_APPLICATION_FRAMEBUFFER)
#include "gui_forms/platform/surface_host.hpp"
#include "../../host/framebuffer/framebuffer_host.hpp"
#endif
#if defined(GUI_FORMS_APPLICATION_HAIKU)
#include "gui_forms/platform/surface_host.hpp"
#include "../../host/haiku/haiku_host.hpp"
#endif

#if defined(GUI_FORMS_APPLICATION_MACOS) || defined(GUI_FORMS_APPLICATION_WINDOWS) || \
    defined(GUI_FORMS_APPLICATION_LINUX) || defined(GUI_FORMS_APPLICATION_FRAMEBUFFER_ONLY) || \
    defined(GUI_FORMS_APPLICATION_HAIKU)
#include "../../host/offscreen_font_lookup.hpp"
#include "../../render/skia/executor/sealed_pages.hpp"
#endif

namespace gui_forms {
namespace {

#if defined(GUI_FORMS_APPLICATION_MACOS)
// AppKit's run and shutdown belong to the process's initial thread. STXlib
// answers with pthread_main_np on macOS (stxlib::is_main_thread); a refused
// answer counts as the wrong thread.
bool on_main_thread() noexcept {
    const stxlib::OperationResult<bool> answer = stxlib::is_main_thread();
    if (answer.failed()) {
        return false;
    }
    const bool result = *answer.value();
    return result;
}
#endif
#if defined(GUI_FORMS_APPLICATION_MACOS) || defined(GUI_FORMS_APPLICATION_WINDOWS) || \
    defined(GUI_FORMS_APPLICATION_LINUX) || defined(GUI_FORMS_APPLICATION_FRAMEBUFFER_ONLY) || \
    defined(GUI_FORMS_APPLICATION_HAIKU)
// The application's bundled font set as its host's run finds it (the
// host's source, the same set the run then holds), for the core fonts'
// start at Application::create (core_font_start.hpp).
std::shared_ptr<detail::BundledFontSet> application_font_set() {
#if defined(_WIN32)
    const detail::SealedPageFunctions pages = host::windows_sealed_pages();
#else
    const detail::SealedPageFunctions pages = host::posix_sealed_pages();
#endif
    const detail::BundledFontLocation location = host::offscreen_bundled_font_location();
    std::shared_ptr<detail::BundledFontSet> set = detail::shared_bundled_font_set(location, pages);
    return set;
}

// The source, taken in a constant initializer: installing it passes a
// pointer and calls nothing, so what the source throws stays with its call
// in CoreFontStart::start (Application::create), never with this noexcept
// install.
constexpr detail::CoreFontSource application_font_source = &application_font_set;

// Installs application_font_set before main, so Application::create finds
// it: this unit is linked wherever the program calls Application::run.
// Const, written once at static initialisation.
[[nodiscard]] bool install_application_font_source() noexcept {
    detail::install_core_font_source(application_font_source);
    return true;
}
[[maybe_unused]] const bool core_font_source_installed = install_application_font_source();
#endif
// Installs the host's start before main, so Application::create connects
// to the host (host_start.hpp): this unit is linked wherever the program
// calls Application::run. Const, written once at static initialisation.
#if defined(GUI_FORMS_APPLICATION_MACOS) || defined(GUI_FORMS_APPLICATION_WINDOWS) || defined(GUI_FORMS_APPLICATION_LINUX)
[[nodiscard]] bool install_application_host_start() noexcept {
#if defined(GUI_FORMS_APPLICATION_MACOS)
    detail::install_host_start(detail::HostStart{&host::connect_macos_host, &host::release_macos_host});
#elif defined(GUI_FORMS_APPLICATION_WINDOWS)
    detail::install_host_start(detail::HostStart{&host::connect_windows_host, &host::release_windows_host});
#else
    detail::install_host_start(detail::HostStart{&host::connect_linux_host, &host::release_linux_host});
#endif
    return true;
}
[[maybe_unused]] const bool host_start_installed = install_application_host_start();
#endif
std::atomic_flag running = ATOMIC_FLAG_INIT;
// Set once by Application::shutdown. Read and written only while `running`
// is held, so the flag orders it; atomic so a refused caller on another
// thread never races the store.
std::atomic<bool> shut_down{false};

class RunningScope final {
public:
    RunningScope() noexcept : acquired_(!running.test_and_set()) {}
    RunningScope(const RunningScope&) = delete;
    RunningScope& operator=(const RunningScope&) = delete;
    ~RunningScope() { if (acquired_) {
            running.clear();
        }
    }
    [[nodiscard]] bool acquired() const noexcept { return acquired_; }
private:
    bool acquired_;
};
struct CallbackFailure final {
    std::exception_ptr exception{};
    std::weak_ptr<detail::ApplicationWindowState> primary{};

    void stop() noexcept {
        const std::shared_ptr<detail::ApplicationWindowState> state = primary.lock();
        if (!state || (*state).closed() || !(*state).request_close) {
            return;
        }
        // Failure shutdown consumes this request. Swap into an active owner
        // without allocating; a synchronous close may clear the stored slot.
        std::function<void()> request_close{};
        request_close.swap((*state).request_close);
        try {
            request_close();
        } catch (...) {
            // Native delivery may fail. Preserve a retry only while the same
            // open state has no replacement request; never revive closed state.
            if (!(*state).closed() && !(*state).request_close) {
                request_close.swap((*state).request_close);
            }
        }
    }
    void capture() noexcept {
        if (!exception) {
            exception = std::current_exception();
        }
        stop();
    }
};
// A floating window's show and hide, routed to the run's floating policy
// (VisibilityReady, behind the fail-fast gate: wrapping them can only run
// out of memory).
void route_to_floating_policy(const std::shared_ptr<detail::ApplicationWindowState>& state) {
    (*state).show = detail::PolicyVisibility{state, true};
    (*state).hide = detail::PolicyVisibility{state, false};
}

// The host's show and hide (VisibilityReady, behind the fail-fast gate:
// moving them in can only run out of memory).
void adopt_host_visibility(const std::shared_ptr<detail::ApplicationWindowState>& state,
                           std::function<void()>& show, std::function<void()>& hide) {
    (*state).show = detail::HostVisibility{state, true, std::move(show)};
    (*state).hide = detail::HostVisibility{state, false, std::move(hide)};
}

struct WindowBridge final {
    std::shared_ptr<detail::ApplicationWindowState> state{};
    std::shared_ptr<CallbackFailure> failure{};
    Window* model{};
    ApplicationWindowOptions options{};
    // A floating window's show and hide go to the run's floating policy.
    bool floating{};
    bool host_ready{};
    bool visibility_ready{};
    bool notified{};

    void notify() noexcept {
        if (notified || !host_ready || !visibility_ready) {
            return;
        }
        notified = true;
        (*state).mark_ready();
        try {
            // The window's identity in the run, for frames and ordering.
            detail::register_run_window(state);
        } catch (...) { (*failure).capture(); }
        detail::attach_application_window(*model, state);
        if ((*failure).exception) { (*failure).stop(); return; }
        try {
            if (options.ready) {
                const ApplicationWindowHandle handle = detail::ApplicationHandleAccess::make(state);
                options.ready(*model, handle);
            }
        } catch (...) { (*failure).capture(); }
    }
};
struct HostReady final {
    std::shared_ptr<WindowBridge> bridge{};
    void operator()(std::function<void()> wake, std::function<void()> request_close,
                    std::function<HostDialogResult(const HostDialogRequest&)>,
                    std::function<HostClipboardTextResult()>,
                    std::function<HostServiceStatus(std::string_view)>) const noexcept {
        (*(*bridge).state).request_close = std::move(request_close);
        (*bridge).host_ready = true;
        try {
            if ((*bridge).options.wake_ready) {
                (*bridge).options.wake_ready(std::move(wake));
            }
        } catch (...) { (*(*bridge).failure).capture(); }
        (*bridge).notify();
    }
};
struct DispatchPending final {
    std::shared_ptr<WindowBridge> bridge{};
    void operator()() const noexcept {
        if ((*(*bridge).state).closed() || (*(*bridge).failure).exception) {
            return;
        }
        try {
            if ((*bridge).options.dispatch_pending) {
                (*bridge).options.dispatch_pending();
            }
        } catch (...) { (*(*bridge).failure).capture(); }
    }
};
struct FullScreenReady final {
    std::shared_ptr<WindowBridge> bridge{};
    void operator()(std::function<void()> toggle) const noexcept {
        (*(*bridge).state).toggle_full_screen = std::move(toggle);
    }
};
struct VisibilityReady final {
    std::shared_ptr<WindowBridge> bridge{};
    void operator()(std::function<void()> show, std::function<void()> hide) const noexcept {
        if ((*bridge).floating) {
            detail::call_failing_fast("application.floating_visibility", &route_to_floating_policy, (*bridge).state);
        } else {
            detail::call_failing_fast("application.host_visibility", &adopt_host_visibility, (*bridge).state, show,
                                      hide);
        }
        (*bridge).visibility_ready = true;
        (*bridge).notify();
    }
};
struct TitleReady final {
    std::shared_ptr<WindowBridge> bridge{};
    void operator()(std::function<HostServiceStatus(std::string_view)> update) const noexcept {
        (*(*bridge).state).set_title = std::move(update);
    }
};
// The model while its window is open; nothing once it has closed.
struct RestoreFocus final {
    std::shared_ptr<WindowBridge> bridge{};
    void operator()() const {
        if ((*(*bridge).state).closed() || (*bridge).model == nullptr) {
            return;
        }
        static_cast<void>((*(*bridge).model).restore_focus());
    }
};
struct ClientSizeReady final {
    std::shared_ptr<WindowBridge> bridge{};
    void operator()(std::function<HostServiceStatus(Size)> request) const noexcept {
        (*(*bridge).state).request_client_size = std::move(request);
    }
};
// Reached through the run's frame router (detail::attach_run_windowing).
struct FrameChanged final {
    std::shared_ptr<WindowBridge> bridge{};
    void operator()(const HostWindowFrameEvent& event) const noexcept {
        if ((*(*bridge).state).closed() || (*(*bridge).failure).exception) {
            return;
        }
        try {
            if ((*bridge).options.frame_changed) {
                (*bridge).options.frame_changed(event);
            }
        } catch (...) { (*(*bridge).failure).capture(); }
    }
};
struct Closing final {
    std::shared_ptr<WindowBridge> bridge{};
    void operator()(HostCloseRequest& request) const noexcept {
        if ((*(*bridge).failure).exception) { request.cancel = false; return; }
        try {
            if ((*bridge).options.closing) {
                (*bridge).options.closing(request);
            }
        } catch (...) {
            request.cancel = false;
            (*(*bridge).failure).capture();
        }
    }
};
struct Closed final {
    std::shared_ptr<WindowBridge> bridge{};
    void operator()() const noexcept {
        if ((*(*bridge).state).closed()) {
            return;
        }
        detail::unregister_run_window(*(*bridge).state);
        detail::revoke_window_state(*(*bridge).state);
        try {
            if ((*bridge).options.closed) {
                (*bridge).options.closed();
            }
        } catch (...) { (*(*bridge).failure).capture(); }
    }
};
struct BridgeScope final {
public:
    BridgeScope() = default;
    BridgeScope(const BridgeScope&) = delete;
    BridgeScope& operator=(const BridgeScope&) = delete;
    ~BridgeScope() {
        for (std::size_t index = 0U; index < windows.size(); ++index) {
            detail::revoke_window_state(*(*windows[index]).state);
        }
    }
    // Drops the bridges of closed windows. Each native callback holds its own
    // bridge, so a closed window's late callbacks still find theirs.
    void prune() noexcept {
        for (std::size_t index = windows.size(); index > 0U; --index) {
            if (!(*(*windows[index - 1U]).state).closed()) {
                continue;
            }
            windows.erase(windows.begin() + static_cast<std::ptrdiff_t>(index - 1U));
        }
    }
    std::vector<std::shared_ptr<WindowBridge>> windows{};
};

// The first-frame show gate's ceiling, for the hosts that carry it out
// (macOS, Linux X11). One overload per host's options: the others show at
// once, and the surface manager paints a window before its first present.
#if defined(GUI_FORMS_APPLICATION_MACOS)
void adopt_show_ceiling(host::MacHostOptions& options, std::chrono::milliseconds ceiling) noexcept {
    options.first_frame_show_ceiling = ceiling;
}
#elif defined(GUI_FORMS_APPLICATION_LINUX)
void adopt_show_ceiling(host::LinuxHostOptions& options, std::chrono::milliseconds ceiling) noexcept {
    options.first_frame_show_ceiling = ceiling;
}
#elif defined(GUI_FORMS_APPLICATION_WINDOWS)
void adopt_show_ceiling(host::WindowsHostOptions& options, std::chrono::milliseconds ceiling) noexcept {
    static_cast<void>(options);
    static_cast<void>(ceiling);
}
#endif
#if defined(GUI_FORMS_APPLICATION_HOSTED) || defined(GUI_FORMS_APPLICATION_WEB) || \
    defined(GUI_FORMS_APPLICATION_FRAMEBUFFER) || defined(GUI_FORMS_APPLICATION_HAIKU)
void adopt_show_ceiling(host::SurfaceHostOptions& options, std::chrono::milliseconds ceiling) noexcept {
    static_cast<void>(options);
    static_cast<void>(ceiling);
}
#endif

// Builds the native entry for one window and records its bridge. The model
// and options are consumed from `source`.
template <typename NativeWindow>
NativeWindow prepare_one(ApplicationWindow& source, BridgeScope& scope,
                         const std::shared_ptr<CallbackFailure>& failure,
                         const std::shared_ptr<detail::ApplicationRunState>& run) {
    const bool primary = detail::primary_window_entry(source);
    const std::shared_ptr<WindowBridge> bridge = gui_forms::detail::make_library_shared<WindowBridge>();
    (*bridge).state = gui_forms::detail::make_library_shared<detail::ApplicationWindowState>();
    (*bridge).failure = failure;
    (*bridge).model = source.model.get();
    (*bridge).options = std::move(source.options);
    (*bridge).floating = source.floating != HostWindowFloating::none;
    detail::ApplicationWindowState& state = *(*bridge).state;
    state.can_hide = !primary;
    state.passive_popup = source.popup.present() && ((*source.popup.value())).focus == HostPopupFocus::passive;
    state.stable_id = source.stable_id;
    state.run = run;
    if ((*bridge).options.frame_changed) {
        state.frame_changed = FrameChanged{bridge};
    }
    state.restore_focus = RestoreFocus{bridge};
    if (primary) {
        (*failure).primary = (*bridge).state;
    }
    scope.windows.push_back(bridge);
    NativeWindow entry{};
    entry.stable_id = std::move(source.stable_id);
    entry.owner_id = std::move(source.owner_id);
    entry.tool_window = source.tool_window;
    entry.outside_modality = source.outside_modality;
    entry.floating = source.floating;
    entry.popup = source.popup;
    entry.model = std::move(source.model);
    detail::adopt_opening_title(*entry.model, (*bridge).options.title);
    // One key map for the application's windows, floating ones included
    // (owner decision DK-44).
    (*entry.model).set_key_bindings((*run).key_bindings);
    entry.options.title = (*bridge).options.title;
    entry.options.initial_size = (*bridge).options.initial_size;
    entry.options.minimum_size = (*bridge).options.minimum_size;
    entry.options.initially_visible = (*bridge).options.initially_visible;
    entry.options.hide_on_close = (*bridge).options.hide_on_close;
    entry.options.minimizable = (*bridge).options.minimizable;
    // The macOS and Linux X11 hosts carry out the first-frame show gate; the
    // other hosts' options have no ceiling and show at once.
    adopt_show_ceiling(entry.options, (*bridge).options.first_frame_show_ceiling);
    entry.options.print_metrics_on_close = (*bridge).options.print_metrics_on_close;
    entry.options.host_ready = HostReady{bridge};
    entry.options.dispatch_pending = DispatchPending{bridge};
    entry.options.visibility_ready = VisibilityReady{bridge};
    entry.options.full_screen_ready = FullScreenReady{bridge};
    entry.options.title_ready = TitleReady{bridge};
    entry.options.client_size_ready = ClientSizeReady{bridge};
    entry.options.close_request = Closing{bridge};
    entry.options.closed = Closed{bridge};
    return entry;
}

template <typename NativeWindow>
void prepare(std::vector<ApplicationWindow>& windows, BridgeScope& scope,
             const std::shared_ptr<CallbackFailure>& failure,
             const std::shared_ptr<detail::ApplicationRunState>& run,
             std::vector<NativeWindow>& native) {
    // Both destinations are fresh storage owned by this run. The native host
    // owns model lifetimes during dispatch; bridge callbacks borrow those
    // models only while the host is active. BridgeScope revokes handles on exit.
    native.reserve(windows.size());
    scope.windows.reserve(HostWindowing::maximum_windows);
    for (std::size_t index = 0U; index < windows.size(); ++index) {
        native.push_back(prepare_one<NativeWindow>(windows[index], scope, failure, run));
    }
}

// Why the run refuses to open `entry` during the run, before any native
// request: invalid_argument for an entry Application::validate would refuse,
// a primary entry, an owner that is not live, a floating entry not owned by
// the primary window itself, or a stable id already live; too_large beyond
// maximum_windows live windows or maximum_floating_windows floating ones.
// HostServiceError::none when the entry may be opened. Reads `entry` only.
HostServiceError runtime_entry_refusal(const ApplicationWindow& entry, const HostWindowing& windowing) {
    if (!detail::valid_window_entry(entry) || !(*entry.model).check_access()) {
        return HostServiceError::invalid_argument;
    }
    if (detail::primary_window_entry(entry)) {
        return HostServiceError::invalid_argument;
    }
    // A host that opens no popup windows refuses a popup before any native
    // request (HostWindowing::supports_popup_windows).
    if (entry.popup.present() && !windowing.supports_popup_windows()) {
        return HostServiceError::unsupported;
    }
    if (entry.popup.present() && host_transient_is_splash(((*entry.popup.value())).kind) &&
        !windowing.supports_splash_windows()) {
        return HostServiceError::unsupported;
    }
    stxlib::Optional<HostWindowId> owner{};
    if (!entry.owner_id.empty()) {
        owner = windowing.find(entry.owner_id);
        if (owner.absent()) {
            return HostServiceError::invalid_argument;
        }
    }
    const bool floating = entry.floating != HostWindowFloating::none;
    // A floating window is owned by the primary window itself.
    if (floating && !(owner == stxlib::Optional<HostWindowId>::of(windowing.primary()))) {
        return HostServiceError::invalid_argument;
    }
    if (windowing.find(entry.stable_id).present()) {
        return HostServiceError::invalid_argument;
    }
    if (windowing.window_count() >= HostWindowing::maximum_windows) {
        return HostServiceError::too_large;
    }
    const bool floating_full =
        floating && windowing.floating_window_count() >= HostWindowing::maximum_floating_windows;
    if (floating_full) {
        return HostServiceError::too_large;
    }
    return HostServiceError::none;
}

// The run's open operation (ApplicationWindows::open_window). Refusals found
// before the native request leave the entry unchanged; HostWindowing::admit
// applies the same rules again in the adapter.
// Hands the prepared entry to the host's open request by move; the relaying
// gate passes on what the request throws to the open call's caller.
template <typename NativeWindow>
struct NativeOpenCall final {
    const std::function<HostWindowAdmission(NativeWindow)>* open{};
    NativeWindow* window{};

    HostWindowAdmission operator()() const {
        return (*open)(std::move(*window));
    }
};

template <typename NativeWindow>
struct RuntimeOpen final {
    // Borrowed: BridgeScope lives in Application::run's frame, which outlives
    // the native run and therefore every call of this operation.
    BridgeScope* scope{};
    std::shared_ptr<CallbackFailure> failure{};
    std::weak_ptr<detail::ApplicationRunState> run{};
    std::function<HostWindowAdmission(NativeWindow)> native_open{};

    ApplicationWindowOpenResult operator()(ApplicationWindow&& entry) const {
        ApplicationWindowOpenResult result;
        const std::shared_ptr<detail::ApplicationRunState> state = run.lock();
        if (!state || (*state).closed || (*state).windowing == nullptr || !native_open) {
            result.status.error = HostServiceError::after_shutdown;
            return result;
        }
        const HostServiceError refusal = runtime_entry_refusal(entry, *(*state).windowing);
        if (refusal != HostServiceError::none) {
            result.status.error = refusal;
            return result;
        }
        (*scope).prune();
        // The entry is consumed from here, whatever the native request says.
        NativeWindow native = prepare_one<NativeWindow>(entry, *scope, failure, state);
        result.consumed = true;
        const std::shared_ptr<detail::ApplicationWindowState> window = (*(*scope).windows.back()).state;
        const NativeOpenCall<NativeWindow> open{&native_open, &native};
        // The runtime outlives the open (held).
        const HostWindowAdmission admission = detail::call_out_held_relaying("application.native_open", open);
        if (!admission.status.accepted()) {
            detail::revoke_window_state(*window);
            result.status = admission.status;
            return result;
        }
        result.window = detail::ApplicationHandleAccess::make(window);
        return result;
    }
};

// Published by the native host once its windowing exists.
template <typename NativeWindow>
struct WindowingReady final {
    BridgeScope* scope{};
    std::shared_ptr<CallbackFailure> failure{};
    std::shared_ptr<detail::ApplicationRunState> run{};
    void operator()(HostWindowing& windowing,
                    std::function<HostWindowAdmission(NativeWindow)> open) const {
        RuntimeOpen<NativeWindow> operation{scope, failure, run, std::move(open)};
        detail::attach_run_windowing(run, windowing, std::move(operation));
    }
};
struct WindowingEnded final {
    std::shared_ptr<detail::ApplicationRunState> run{};
    void operator()() const noexcept { detail::detach_run_windowing(*run); }
};

#if defined(GUI_FORMS_APPLICATION_MACOS)
// The host's open-files requests (macOS Finder), handed to the running
// application. The application outlives its run. Only the macOS host asks.
struct OpenFilesRequested final {
    Application* application{};
    void operator()(std::vector<std::string> paths) const {
        static_cast<void>((*application).request_open_files(std::move(paths)));
    }
};
#endif
}

// The platform half of the splashscreen: validated and checked against the
// one that shows before the host is asked for a window.
SplashscreenResult Splashscreen::show(SplashscreenOptions options) {
    SplashscreenResult checked = Splashscreen::show_on(options, nullptr);
    if (checked.error != SplashscreenError::unsupported) {
        return checked;
    }
    std::unique_ptr<detail::SplashscreenSurface> surface{};
#if defined(GUI_FORMS_APPLICATION_MACOS) || defined(GUI_FORMS_APPLICATION_WINDOWS) || \
    defined(GUI_FORMS_APPLICATION_LINUX)
    // Valid here: show_on checked the artwork before refusing the null surface.
    const std::optional<Size> size = detail::splashscreen_size(options);
    // A help launch (--mcp-help, --mcp, --help) never starts the native host:
    // no panel, so on macOS no sharedApplication before the help is
    // answered. The splashscreen is refused as unsupported.
#if defined(GUI_FORMS_MCP_BUILT)
    const automation::AutomationLaunch launch = automation::read_automation_launch();
    const bool help = launch.print_mcp_help || launch.print_help;
#else
    const bool help = false;
#endif
    if (size.has_value() && !help) {
        surface = host::open_platform_splashscreen(*size);
    }
#endif
    SplashscreenResult result = Splashscreen::show_on(std::move(options), std::move(surface));
    return result;
}

HostCapabilities Application::capabilities() {
#if defined(GUI_FORMS_APPLICATION_FRAMEBUFFER) && !defined(GUI_FORMS_APPLICATION_FRAMEBUFFER_ONLY)
    // A run on the framebuffer offers the framebuffer's, not X11's.
    if (host::framebuffer_requested()) {
        const HostCapabilities framebuffer = host::framebuffer_capabilities();
        return framebuffer;
    }
#endif
#if defined(GUI_FORMS_APPLICATION_HAIKU)
    const HostCapabilities result = host::haiku_capabilities();
#elif defined(GUI_FORMS_APPLICATION_FRAMEBUFFER_ONLY)
    const HostCapabilities result = host::framebuffer_capabilities();
#elif defined(GUI_FORMS_APPLICATION_MACOS)
    const HostCapabilities result = host::macos_capabilities();
#elif defined(GUI_FORMS_APPLICATION_WINDOWS)
    const HostCapabilities result = host::windows_capabilities();
#elif defined(GUI_FORMS_APPLICATION_LINUX)
    const HostCapabilities result = host::linux_capabilities();
#elif defined(GUI_FORMS_APPLICATION_WEB)
    const HostCapabilities result = host::web_capabilities();
#else
    const HostCapabilities result{HostCapabilities::current_protocol_version, "unsupported", HostCapability::none};
#endif
    return result;
}

HostLocale Application::host_locale() {
    const HostCapabilities offered = capabilities();
    HostLocale locale = offered.supports(HostCapability::locale) ? offered.locale : portable_host_locale();
    return locale;
}

ApplicationResult Application::run(std::unique_ptr<Window> window, ApplicationWindowOptions options) {
    std::vector<ApplicationWindow> windows{};
    ApplicationWindow entry{};
    entry.stable_id = "main";
    entry.model = std::move(window);
    entry.options = std::move(options);
    windows.push_back(std::move(entry));
    const ApplicationResult result = run(std::move(windows));
    return result;
}

ApplicationResult Application::run(std::vector<ApplicationWindow> windows) {
#if defined(GUI_FORMS_APPLICATION_MACOS)
    if (!on_main_thread()) {
        return {ApplicationError::wrong_thread};
    }
#endif
    detail::begin_requested_function_trace();
    const RunningScope running_scope{};
    if (!running_scope.acquired()) {
        return {ApplicationError::already_running};
    }
    if (shut_down.load()) {
        return {ApplicationError::after_shutdown};
    }
    ApplicationResult result = validate(windows);
    if (!result.accepted()) {
        return result;
    }
#if defined(GUI_FORMS_MCP_BUILT)
    // The automation (src/runtime/automation): with --mcp-shared, --mcp-fcfs
    // or --mcp-script it joins every window as it becomes ready, and ends after the windowing.
    automation::AutomationRunScope automation_scope{};
    if (automation_scope.help_requested()) {
        // Help flags never start the native host. The windows run on the
        // headless host instead, whose ready callbacks register the
        // program's tools as a native run's would; the help is printed and
        // the process ends, before NSApplication, X11, Wayland or Win32 is
        // touched. Windows the headless host refuses leave the built-in
        // tools to describe.
        try {
            const host::HeadlessApplication headless(std::move(windows));
            automation_scope.answer_help_before_host({});
        } catch (const std::invalid_argument&) {
            automation_scope.answer_help_before_host({});
        }
        // The windows went to the headless host: nothing is left to run.
        return result;
    }
#endif
    // The core fonts' decode, published at create, ends here, before the
    // host's windows: the run's first layout finds the faces decoded, and
    // the shared pool is free for the run's frames.
    if (core_fonts_ != nullptr) {
        (*core_fonts_).finish();
    }
    // Before any native window exists (stage T5).
    for (ApplicationWindow& entry : windows) {
        if (entry.options.non_opaque) {
            static_cast<void>((*entry.model).declare_non_opaque());
        }
    }
    BridgeScope bridges{};
    const std::shared_ptr<CallbackFailure> failure = gui_forms::detail::make_library_shared<CallbackFailure>();
    const std::shared_ptr<detail::ApplicationRunState> run_state =
        gui_forms::detail::make_library_shared<detail::ApplicationRunState>();
    (*run_state).key_bindings = key_bindings_;
    // A program a frame program started as one of its documents runs its
    // windows as the frame's layers (src/host/hosted), opening no native
    // window; every other run takes the platform's host.
    bool ran_hosted = false;
#if defined(GUI_FORMS_APPLICATION_HOSTED)
    if (host::hosted_program_requested()) {
        std::vector<host::SurfaceApplicationWindow> hosted{};
        prepare(windows, bridges, failure, run_state, hosted);
        host::SurfaceApplicationOptions application{};
        application.windowing_ready =
            WindowingReady<host::SurfaceApplicationWindow>{&bridges, failure, run_state};
        application.windowing_ended = WindowingEnded{run_state};
        result.native_exit_code = host::run_hosted_application(std::move(hosted), std::move(application));
        ran_hosted = true;
    }
#endif
#if defined(GUI_FORMS_APPLICATION_FRAMEBUFFER)
    // The framebuffer, the Application's only host or asked for
    // (GUI_FORMS_HOST=framebuffer) where the X11 host is built beside it.
#if defined(GUI_FORMS_APPLICATION_FRAMEBUFFER_ONLY)
    const bool framebuffer_run = !ran_hosted;
#else
    const bool framebuffer_run = !ran_hosted && host::framebuffer_requested();
#endif
    if (framebuffer_run) {
        std::vector<host::SurfaceApplicationWindow> surface_windows{};
        prepare(windows, bridges, failure, run_state, surface_windows);
        host::SurfaceApplicationOptions application{};
        application.windowing_ready =
            WindowingReady<host::SurfaceApplicationWindow>{&bridges, failure, run_state};
        application.windowing_ended = WindowingEnded{run_state};
        result.native_exit_code =
            host::run_framebuffer_application(std::move(surface_windows), std::move(application));
        ran_hosted = true;
    }
#endif
#if defined(GUI_FORMS_APPLICATION_HAIKU)
    // Haiku: the window manager in one Application Kit window, the
    // Application's only host (src/host/haiku).
    if (!ran_hosted) {
        std::vector<host::SurfaceApplicationWindow> surface_windows{};
        prepare(windows, bridges, failure, run_state, surface_windows);
        host::SurfaceApplicationOptions application{};
        application.windowing_ready =
            WindowingReady<host::SurfaceApplicationWindow>{&bridges, failure, run_state};
        application.windowing_ended = WindowingEnded{run_state};
        result.native_exit_code = host::run_haiku_application(std::move(surface_windows), std::move(application));
        ran_hosted = true;
    }
#endif
    if (!ran_hosted) {
#if defined(GUI_FORMS_APPLICATION_MACOS)
        std::vector<host::MacApplicationWindow> native{};
        prepare(windows, bridges, failure, run_state, native);
        host::MacApplicationOptions application{};
        application.windowing_ready =
            WindowingReady<host::MacApplicationWindow>{&bridges, failure, run_state};
        application.windowing_ended = WindowingEnded{run_state};
        application.open_files = OpenFilesRequested{this};
        result.native_exit_code = host::run_macos_application(std::move(native), std::move(application));
#elif defined(GUI_FORMS_APPLICATION_WINDOWS)
        std::vector<host::WindowsApplicationWindow> native{};
        prepare(windows, bridges, failure, run_state, native);
        host::WindowsApplicationOptions application{};
        application.windowing_ready =
            WindowingReady<host::WindowsApplicationWindow>{&bridges, failure, run_state};
        application.windowing_ended = WindowingEnded{run_state};
        result.native_exit_code = host::run_windows_application(std::move(native), std::move(application));
#elif defined(GUI_FORMS_APPLICATION_LINUX)
        std::vector<host::LinuxApplicationWindow> native{};
        prepare(windows, bridges, failure, run_state, native);
        host::LinuxApplicationOptions application{};
        application.windowing_ready =
            WindowingReady<host::LinuxApplicationWindow>{&bridges, failure, run_state};
        application.windowing_ended = WindowingEnded{run_state};
        result.native_exit_code = host::run_linux_application(std::move(native), std::move(application));
#elif defined(GUI_FORMS_APPLICATION_WEB)
        // The browser's program thread (PROXY_TO_PTHREAD's main); the page's
        // main thread is refused by the host (exit code 3).
        std::vector<host::WebApplicationWindow> native{};
        prepare(windows, bridges, failure, run_state, native);
        host::WebApplicationOptions application{};
        application.windowing_ready =
            WindowingReady<host::WebApplicationWindow>{&bridges, failure, run_state};
        application.windowing_ended = WindowingEnded{run_state};
        result.native_exit_code = host::run_web_application(std::move(native), std::move(application));
#else
        result.error = ApplicationError::unsupported;
#endif
    }
    // The native host normally ends the windowing itself; this covers a
    // host that returned early.
    detail::detach_run_windowing(*run_state);
    // The run held the fonts the core start decoded; they are released with
    // it, so a later run takes a set of its own and shutdown finds none.
    core_fonts_.reset();
    if ((*failure).exception) {
        result.error = ApplicationError::callback_failure;
        result.callback_exception = (*failure).exception;
    } else if (result.native_exit_code != 0) {
        result.error = ApplicationError::backend_failure;
    }
#if defined(GUI_FORMS_APPLICATION_WEB)
    if (!(*failure).exception && result.native_exit_code == 3) {
        result.error = ApplicationError::wrong_thread;
    }
#endif
    return result;
}

ApplicationResult Application::shutdown() {
#if defined(GUI_FORMS_APPLICATION_MACOS)
    if (!on_main_thread()) {
        return {ApplicationError::wrong_thread};
    }
#endif
    // Holding the run flag keeps a run from starting while the library ends.
    const RunningScope running_scope{};
    if (!running_scope.acquired()) {
        return {ApplicationError::already_running};
    }
    if (shut_down.load()) {
        return {ApplicationError::after_shutdown};
    }
    shut_down.store(true);
    // An application still current keeps no fonts past the library's end.
    Application* const current_application = current();
    if (current_application != nullptr) {
        (*current_application).core_fonts_.reset();
    }
    // Every run has returned, so its windows, rasters and fonts are destroyed
    // (the window models are consumed by run, and handles are weak).
#if defined(GUI_FORMS_APPLICATION_SKIA)
    render::shutdown_skia_library();
#endif
    const ApplicationResult result{};
    return result;
}
} // namespace gui_forms
