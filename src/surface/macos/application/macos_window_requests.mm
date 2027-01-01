// The named host-service targets for one window (macos_window_requests.hpp).

#include "macos_window_requests.hpp"
#include "macos_main_work.hpp"
#include "macos_window_delegates.hpp"
#include "macos_values.hpp"
#include "../view/macos_view.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms::host {

namespace {
// The pending-dispatch callback and the view it collects damage on, both
// kept until the work runs, as the replaced block captured them.
struct DispatchAndCollectWork final : gui_forms::LibraryAllocated {
    // Observed, as the wake observes it: the work is made on any thread.
    __weak GUIFormsView* view;
    std::function<void()> dispatch_pending;
};

void dispatch_and_collect_on_main(void* context) {
    const std::unique_ptr<DispatchAndCollectWork> work(static_cast<DispatchAndCollectWork*>(context));
    if ((*work).dispatch_pending) {
        (*work).dispatch_pending();
    }
    GUIFormsView* const view = (*work).view;
    if (view != nil) {
        [view collectDamage];
    }
}

// A show or hide for one window and its view, which may be gone by the
// time the work runs (the window is kept alive, as before).
struct WindowViewWork final : gui_forms::LibraryAllocated {
    NSWindow* window;
    __weak GUIFormsView* view;
};

void make_key_and_activate_on_main(void* context) {
    const std::unique_ptr<WindowViewWork> work(static_cast<WindowViewWork*>(context));
    GUIFormsView* const view = (*work).view;
    if (view == nil) {
        // first-frame-show: no view is left to paint or gate: the window
        // keeps the frame it last showed.
        [(*work).window makeKeyAndOrderFront:nil];
        mac_confirm_window_shown((*work).window);
        [NSApp activateIgnoringOtherApps:YES];
        return;
    }
    [view requestFirstShowTakingKey:YES activating:YES parent:nil];
}

void toggle_full_screen_on_main(void* context) {
    const std::unique_ptr<WindowWork> work(static_cast<WindowWork*>(context));
    [(*work).window toggleFullScreen:nil];
}

// The program's close request for one window. Every window the hosts make
// has a GUIFormsWindowDelegate; a window without one is asked as its close
// box asks it (performClose:).
void request_close_on_main(void* context) {
    const std::unique_ptr<WindowWork> work(static_cast<WindowWork*>(context));
    NSWindow* const window = (*work).window;
    const id<NSWindowDelegate> delegate = window.delegate;
    if (![delegate isKindOfClass:[GUIFormsWindowDelegate class]]) {
        [window performClose:nil];
        return;
    }
    GUIFormsWindowDelegate* const windowDelegate = (GUIFormsWindowDelegate*)delegate;
    [windowDelegate requestCloseForApplication:window];
}

void order_out_on_main(void* context) {
    const std::unique_ptr<WindowViewWork> work(static_cast<WindowViewWork*>(context));
    GUIFormsView* const view = (*work).view;
    if (view != nil) {
        [view cancelFirstShow];
    }
    [(*work).window orderOut:nil];
    mac_confirm_window_shown((*work).window);
}

} // namespace

void DispatchAndCollectWake::operator()() const
{
    DispatchAndCollectWork* const work = new DispatchAndCollectWork{{}, view_, dispatch_pending_};
    post_main_work(work, &dispatch_and_collect_on_main);
}

void RequestNativeClose::operator()() const
{
    WindowWork* const work = new WindowWork{{}, window_};
    post_main_work(work, &request_close_on_main);
}

void RequestNativeShow::operator()() const
{
    WindowViewWork* const work = new WindowViewWork{{}, window_, view_};
    post_main_work(work, &make_key_and_activate_on_main);
}

HostServiceStatus RequestNativeTitle::operator()(const std::string_view title) const {
    if (![NSThread isMainThread]) {
        return {HostServiceError::wrong_thread};
    }
    try {
        @try {
            NSWindow* const window = window_;
            GUIFormsView* const view = view_;
            if (window == nil || view == nil || ![view acceptsWindowRequest]) {
                return {HostServiceError::after_shutdown};
            }
            if (title.size() > 65536U || title.find('\0') != std::string_view::npos ||
                !validate_utf8(title).valid()) {
                return {HostServiceError::invalid_argument};
            }
            NSString* const text = native_string(title);
            if (text == nil) {
                return {HostServiceError::backend_failure};
            }
            [window setTitle:text];
            return {};
        } @catch (NSException* failure) {
            static_cast<void>(failure);
            return {HostServiceError::backend_failure};
        }
    } catch (...) { return {HostServiceError::backend_failure}; }
}

HostServiceStatus RequestNativeClientSize::operator()(const GFSize clientSize) const {
    if (![NSThread isMainThread]) {
        return {HostServiceError::wrong_thread};
    }
    try {
        @try {
            NSWindow* const window = window_;
            GUIFormsView* const view = view_;
            if (window == nil || view == nil || ![view acceptsWindowRequest]) {
                return {HostServiceError::after_shutdown};
            }
            if (!std::isfinite(clientSize.width) || !std::isfinite(clientSize.height) ||
                clientSize.width > 32768.0 || clientSize.height > 32768.0) {
                return {HostServiceError::invalid_argument};
            }
            const NSSize minimum = [window contentMinSize];
            if (clientSize.width < std::max(1.0, static_cast<double>(minimum.width)) ||
                clientSize.height < std::max(1.0, static_cast<double>(minimum.height))) {
                return {HostServiceError::invalid_argument};
            }
            const bool fullScreen = ([window styleMask] & NSWindowStyleMaskFullScreen) != 0;
            if (fullScreen || [window isMiniaturized] || [window isZoomed]) {
                return {HostServiceError::unsupported};
            }
            [window setContentSize:NSMakeSize(clientSize.width, clientSize.height)];
            return {};
        } @catch (NSException* failure) {
            static_cast<void>(failure);
            return {HostServiceError::backend_failure};
        }
    } catch (...) { return {HostServiceError::backend_failure}; }
}

void RequestNativeFullScreen::operator()() const {
    WindowWork* const work = new WindowWork{{}, window_};
    post_main_work(work, &toggle_full_screen_on_main);
}

void RequestNativeHide::operator()() const
{
    WindowViewWork* const work = new WindowViewWork{{}, window_, view_};
    post_main_work(work, &order_out_on_main);
}

HostDialogResult ShowNativeDialog::operator()(const HostDialogRequest& request) const
{
    return [view_ showHostDialog:request];
}

HostClipboardTextResult ReadNativeClipboard::operator()() const
{
    return [view_ readHostClipboard];
}

HostServiceStatus WriteNativeClipboard::operator()(std::string_view text) const
{
    return [view_ writeHostClipboard:text];
}

} // namespace gui_forms::host
