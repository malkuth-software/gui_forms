// The AppKit host's entry points: the host's capabilities and run_macos, the
// single-window run. The application-scope run (run_macos_application) is
// macos_application_run.mm; the view, its input, drawing and accessibility
// are under ../view and ../accessibility (macos_view.hpp lists the units).

#include "../../../core/application/application_state.hpp"
#if defined(GUI_FORMS_MCP_BUILT) && !defined(GUI_FORMS_HIGH_INTEGRITY)
#include "../../../runtime/automation/automation_run.hpp"
#endif
#include "macos_host_private.hpp"
#include "macos_host_start.hpp"
#include "macos_main_work.hpp"
#include "macos_window_delegates.hpp"
#include "macos_window_requests.hpp"
#include "../view/macos_view.hpp"
#include "../locale/macos_locale.hpp"
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
#include "../services/appkit_desktop_notifications.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#endif

#include <cstdio>
#include <optional>

namespace gui_forms::host {

bool window_server_reachable() noexcept {
    const CFDictionaryRef session = CGSessionCopyCurrentDictionary();
    if (session == nullptr) {
        std::fputs("GUI.Forms: no window server is reachable (no graphical login session), so the program cannot "
                   "open its windows\n",
                   stderr);
        std::fflush(stderr);
        return false;
    }
    CFRelease(session);
    return true;
}

// The macOS convention for the named keyboard commands (owner decision
// DK-30, interview G5-1): Cmd+W closes a document; every other command keeps
// the PC convention's keys, Ctrl among them (Ctrl+Tab, Ctrl+PageDown).
static KeyMap macos_key_map() {
    KeyMap map = pc_key_map();
    map.set_binding(KeyCommand::close_document, {{PhysicalKey::w, Modifier::meta}, {}});
    return map;
}

// accessibility: NSAccessibility publication of the semantic tree,
// including editable text attributes, verified by
// gui_forms_macos_accessibility_tests and the AXUIElement client (stage A).
HostCapabilities macos_capabilities() {
    HostCapabilities capabilities{HostCapabilities::current_protocol_version,
            "appkit-macos",
            HostCapability::lifecycle |
                HostCapability::accessibility |
                HostCapability::frame_capture |
                HostCapability::scale_notifications |
                HostCapability::occlusion |
                HostCapability::scheduled_wake |
                HostCapability::pointer_input |
                HostCapability::keyboard_input |
                HostCapability::text_composition |
                HostCapability::monitor_geometry |
                HostCapability::pointer_capture |
                HostCapability::cursor |
                HostCapability::clipboard |
                HostCapability::clipboard_images |
                HostCapability::typed_drag_destination |
                // Drags to other programs (AppKitHostServices::start_drag_impl).
                HostCapability::typed_drag_source |
                HostCapability::dialogs |
                HostCapability::sound_cues |
                HostCapability::notification_area |
                HostCapability::notification_area_menus |
                HostCapability::runtime_windows |
                HostCapability::window_frames |
                HostCapability::screen_pointer |
                HostCapability::window_at_point |
                HostCapability::window_ordering |
                HostCapability::transparent_windows |
                HostCapability::window_backdrops |
                HostCapability::compositor_notifications |
                HostCapability::presentation_preferences |
                HostCapability::accessibility_preferences |
                HostCapability::transient_surfaces |
                // Corners are reported, never shaped: AppKit has no public
                // corner API, so the report is square in full screen and for
                // a borderless window, and rounded by the release's known
                // radius for a titled one (apply_window_corners_impl in
                // appkit_host_services.mm).
                HostCapability::window_corners |
                HostCapability::window_state_reports |
                // The screen's safe area in full screen (macOS 12 and
                // later; zero before, and outside full screen).
                HostCapability::safe_insets |
                // Relative pointer mode (services/appkit_relative_pointer.hpp);
                // no raw_pointer_motion: AppKit's deltas are accelerated.
                HostCapability::relative_pointer |
                HostCapability::pointer_confinement |
                HostCapability::pointer_warp |
                // Addresses open through NSWorkspace (open_url_impl).
                HostCapability::open_url |
                // AppKit's print system and its panels (appkit_printing.mm).
                HostCapability::printing | HostCapability::print_dialog,
            macos_key_map()};
    capabilities.window_corner_shapes = WindowCornerShapes{true, true};
    // locale: the user's locale and calendar from CoreFoundation, the
    // formats chosen in System Settings included (read_macos_locale).
    // A high-integrity build reads none of the user's settings
    // (cmake/HighIntegrity.cmake): the host reports no locale, the controls
    // start from portable_host_locale(), and the program sets its own formats.
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    const std::optional<HostLocale> locale = read_macos_locale();
    if (locale.has_value()) {
        capabilities.locale = *locale;
        capabilities.available = capabilities.available | HostCapability::locale;
    }
    // Presentation (docs/user/presentation.md): the copy path only. No
    // direct buffers (the IOSurface path was retired) and no host scroll
    // (the view passes no scrolls yet).
    // Desktop notifications in an application bundle, where the
    // notification center serves the process
    // (services/appkit_desktop_notifications.hpp).
    if (gui_forms::host::detail::AppKitDesktopNotifications::available()) {
        capabilities.available = capabilities.available | HostCapability::desktop_notifications;
    }
#endif
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    // Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).
    capabilities.available = without_capability(capabilities.available,
                                                high_integrity_compiled_out_capabilities);
#endif
#if defined(GUI_FORMS_GUEST_BUILD)
    // Nothing outside the guest's rectangle (guest_withheld_capabilities).
    capabilities.available = without_capability(capabilities.available, guest_withheld_capabilities);
#endif
    return capabilities;
}

namespace {
// run_macos's test close: up to `attempts` performClose: while visible.
struct RepeatedCloseWork final : gui_forms::LibraryAllocated {
    NSWindow* window;
    std::uint32_t attempts;
};

void repeated_close_on_main(void* context) {
    const std::unique_ptr<RepeatedCloseWork> work(static_cast<RepeatedCloseWork*>(context));
    for (std::uint32_t attempt = 0; attempt < (*work).attempts && (*work).window.isVisible; ++attempt) {
        [(*work).window performClose:nil];
    }
}
} // namespace

namespace {

// A single-window run's end (MacRunEnd's context): borrowed from run_macos,
// which outlives every use.
struct SingleWindowRunEnd final {
    GUIFormsView* view{};
    NSWindow* window{};
    MacHostOptions* options{};
    int* exit_code{};
};

void end_single_window_run(void* context) {
    SingleWindowRunEnd& end = *static_cast<SingleWindowRunEnd*>(context);
    MacHostOptions& options = *end.options;
    [NSApp setDelegate:nil];
    const std::string metrics = [end.view metricsJSON];
    const std::string host = [end.view hostJSON];
    if (options.print_metrics_on_close) {
        // Nowhere to report a failed write to standard output; its reader sees the line missing.
        static_cast<void>(std::fprintf(stdout, "{\"window\":%s,\"host\":%s}\n",
                                       metrics.c_str(), host.c_str()));
        static_cast<void>(std::fflush(stdout));
    }
    if (options.final_snapshot) {
        options.final_snapshot(metrics, host);
    }
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    // Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).
    // Portable contract: a requested capture that was never saved (no
    // covering frame before close, or an encode/write failure) fails the
    // process.
    if (!options.capture_path.empty() && [end.view frameCaptureSaved] == NO) {
        *end.exit_code = 6;
    }
#endif
    [end.view prepareForShutdown];
    [end.window setDelegate:nil];
    [end.window setContentView:nil];
}

} // namespace

int run_macos(std::unique_ptr<Window> model, MacHostOptions options) {
    if (!model || !options.initially_visible || options.hide_on_close) {
        return 2;
    }
    std::vector<std::string> windowDragRegionIds;
    if (!options.window_drag_region_id.empty()) {
        windowDragRegionIds.push_back(options.window_drag_region_id);
    }
    windowDragRegionIds.insert(windowDragRegionIds.end(),
                               options.window_drag_region_ids.begin(),
                               options.window_drag_region_ids.end());
    if (!validate_window_chrome_drag_regions(
            *model, windowDragRegionIds).accepted()) {
        return 2;
    }
#if defined(GUI_FORMS_MCP_BUILT) && !defined(GUI_FORMS_HIGH_INTEGRITY)
    // The automation (--mcp-shared, --mcp-fcfs, --mcp-script) as Application::run starts it; it
    // ends after the window's model and the window's state below.
    gui_forms::automation::AutomationRunScope automation{};
    {
        // Help flags never start the native host.
        std::vector<gui_forms::automation::HelpWindow> named{};
        named.push_back(gui_forms::automation::HelpWindow{model.get(), "main"});
        automation.answer_help_before_host(named);
    }
#endif
    // The window joins the automation once the host is ready
    // (gui_forms::detail::DirectRunWindow); nothing happens without one.
    gui_forms::detail::DirectRunWindow direct_window{};
    gui_forms::detail::adopt_opening_title(*model, options.title);
    options.host_ready = direct_window.wrap(*model, "main", std::move(options.host_ready));
    if (!window_server_reachable()) {
        return 4;
    }
    int exitCode = 0;
    @autoreleasepool {
        NSApplication* application = [NSApplication sharedApplication];
        [application setActivationPolicy:NSApplicationActivationPolicyRegular];
        apply_identity_dock_icon();
        // The menu bar Application::create installed is left as it is
        // (macos_host_start.hpp).
        if (!macos_connected_menu_current()) {
            detail::install_application_menu();
        }

        const Size initialSize = options.capture_size.present()
            ? (*options.capture_size.value()) : options.initial_size;
        const NSRect frame = NSMakeRect(0.0, 0.0,
                                        initialSize.width,
                                        initialSize.height);
        const bool transparentFullSizeContent =
            options.titlebar_presentation ==
            MacTitlebarPresentation::transparent_full_size_content;
        NSWindowStyleMask style = NSWindowStyleMaskTitled |
            NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable |
            NSWindowStyleMaskResizable;
        if (transparentFullSizeContent) {
            style |= NSWindowStyleMaskFullSizeContentView;
        }
        NSWindow* nativeWindow = [[NSWindow alloc]
            initWithContentRect:frame
                      styleMask:style
                        backing:NSBackingStoreBuffered
                          defer:NO];
        // ARC owns this local for the complete run loop. AppKit's historical
        // self-release-on-close policy would otherwise release the same window
        // a second time when the autorelease pool drains.
        [nativeWindow setReleasedWhenClosed:NO];
        GUIFormsView* view = [[GUIFormsView alloc]
            initWithModel:std::move(model)
            transparentFullSizeContent:transparentFullSizeContent
            windowDragRegionIds:std::move(windowDragRegionIds)];
        [view installCloseRequestHandler:std::move(options.close_request)];
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
        // Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).
        if (!options.capture_path.empty()) {
            [view installFrameCapturePath:options.capture_path];
        }
#endif
        GUIFormsWindowDelegate* delegate =
            [[GUIFormsWindowDelegate alloc] initWithView:view
                                 stopsApplicationOnClose:YES
                                             hideOnClose:NO
                                            closedHandler:std::move(options.closed)];
        [nativeWindow setDelegate:delegate];
        [delegate rememberFrameOriginOf:nativeWindow];
        // A title that is not UTF-8 shows as empty; setTitle: refuses nil (STXC F6).
        NSString* const title = [NSString stringWithUTF8String:options.title.c_str()];
        [nativeWindow setTitle:title != nil ? title : @""];
        if (transparentFullSizeContent) {
            [nativeWindow setTitlebarAppearsTransparent:YES];
            [nativeWindow setTitleVisibility:NSWindowTitleHidden];
        }
        [nativeWindow setContentMinSize:NSMakeSize(options.minimum_size.width,
                                            options.minimum_size.height)];
        [nativeWindow setContentView:[view hostContentView]];
        [nativeWindow center];
        if ([view initializeHost] == NO) {
            [view prepareForShutdown];
            [nativeWindow setDelegate:nil];
            [nativeWindow setContentView:nil];
            return 5;
        }
        if (options.host_ready) {
            const std::function<void()> dispatchPending = options.dispatch_pending;
            options.host_ready(
                DispatchAndCollectWake(view, dispatchPending),
                RequestNativeClose(nativeWindow),
                ShowNativeDialog(view),
                ReadNativeClipboard(view),
                WriteNativeClipboard(view));
        }
        if (options.full_screen_ready) {
            options.full_screen_ready(RequestNativeFullScreen(nativeWindow));
        }
        if (options.title_ready) {
            options.title_ready(RequestNativeTitle(nativeWindow, view));
        }
        if (options.client_size_ready) {
            options.client_size_ready(RequestNativeClientSize(nativeWindow, view));
        }
        if (options.visibility_ready) {
            options.visibility_ready(RequestNativeShow(nativeWindow, view),
                                     RequestNativeHide(nativeWindow, view));
        }
        // Match every host: one FIFO initialization turn runs after portable
        // attach/service publication and before first visible presentation.
        [view drainPostedWork];
        if (options.dispatch_pending) {
            options.dispatch_pending();
        }
        [view collectDamage];
        // Shown, made key and the application activated once the first
        // frame is presented off screen, at most the ceiling later
        // (first_frame_show.hpp); the deadline wakes from the run loop.
        [view setFirstFrameShowCeiling:std::chrono::duration_cast<gui_forms::FrameInterval>(
                                           options.first_frame_show_ceiling)];
        [view requestFirstShowTakingKey:YES activating:YES parent:nil];
        if (options.close_after_launch_for_testing) {
            const std::uint32_t closeAttempts =
                std::max<std::uint32_t>(1, options.close_attempts_for_testing);
            RepeatedCloseWork* const work = new RepeatedCloseWork{{}, nativeWindow, closeAttempts};
            post_main_work(work, &repeated_close_on_main);
        }
        SingleWindowRunEnd ending{view, nativeWindow, &options, &exitCode};
        MacRunEnd end{&end_single_window_run, &ending, false};
        // NSApp holds its delegate weakly; this local keeps it to the end,
        // and end_single_window_run clears it.
        GUIFormsTerminationDelegate* termination = [[GUIFormsTerminationDelegate alloc] initWithEnd:&end];
        [application setDelegate:termination];
        [application run];
        finish_run(end);
    }
    return exitCode;
}

} // namespace gui_forms::host
