// The AppKit host's start at Application::create (macos_host_start.hpp).

#import <AppKit/AppKit.h>

#include "macos_host_start.hpp"
#include "application_menu.hpp"
#include "../../../core/failure/fail_fast.hpp"

#include <pthread.h>

#include <atomic>

namespace gui_forms::host {
namespace {

// The standby window, held as a retained Core Foundation reference so the
// slot is trivially destructible (an atomic pointer, never released at
// exit). Main thread only; atomic for the lifetime checks' sake.
std::atomic<void*>& standby_slot() noexcept {
    static std::atomic<void*> slot{nullptr};
    return slot;
}

// The menu bar connect installed, compared by identity only (not retained).
std::atomic<const void*>& connected_menu() noexcept {
    static std::atomic<const void*> menu{nullptr};
    return menu;
}

// The style of the run's plain windows before their own choices: titled,
// closable, resizable and minimizable. A window that wants another takes
// the standby and sets its own (setStyleMask:).
constexpr NSWindowStyleMask standby_style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                            NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;

} // namespace

void connect_macos_host() noexcept {
    if (pthread_main_np() == 0) {
        return;
    }
    @autoreleasepool {
        NSApplication* application = [NSApplication sharedApplication];
        [application setActivationPolicy:NSApplicationActivationPolicyRegular];
        apply_identity_dock_icon();
        if (!macos_connected_menu_current()) {
            gui_forms::detail::call_failing_fast("macos.install_application_menu", &detail::install_application_menu);
            connected_menu().store((__bridge const void*)[application mainMenu], std::memory_order_relaxed);
        }
        if (standby_slot().load(std::memory_order_relaxed) == nullptr) {
            // Made with its frame and shadow now (defer:NO), so the window
            // server's work and the titlebar's assets are done here; never
            // ordered in until the run's first frame is painted on it.
            NSWindow* standby = [[NSWindow alloc] initWithContentRect:NSMakeRect(0.0, 0.0, 640.0, 480.0)
                                                            styleMask:standby_style
                                                              backing:NSBackingStoreBuffered
                                                                defer:NO];
            [standby setReleasedWhenClosed:NO];
            standby_slot().store(const_cast<void*>(CFBridgingRetain(standby)), std::memory_order_relaxed);
        }
    }
}

NSWindow* take_macos_standby_window() noexcept {
    void* const held = standby_slot().exchange(nullptr, std::memory_order_relaxed);
    if (held == nullptr) {
        return nil;
    }
    NSWindow* const window = CFBridgingRelease(held);
    return window;
}

void release_macos_host() noexcept {
    if (pthread_main_np() == 0) {
        return;
    }
    @autoreleasepool {
        NSWindow* const unused = take_macos_standby_window();
        static_cast<void>(unused);
    }
}

bool macos_connected_menu_current() noexcept {
    const void* const installed = connected_menu().load(std::memory_order_relaxed);
    if (installed == nullptr) {
        return false;
    }
    const bool current = (__bridge const void*)[NSApp mainMenu] == installed;
    return current;
}

} // namespace gui_forms::host
