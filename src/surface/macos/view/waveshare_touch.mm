// Opt-in adapter for the 1280 x 800 WS170120 on the demonstration Mac.
// One device, one foreground window. No event tap, cursor warping, global
// input posting or exclusive claim. Only this demo links the adapter.
#import <AppKit/AppKit.h>
#import <IOKit/hid/IOHIDManager.h>

#include "../../../host/touch/touch_contact_rules.hpp"
#include "../../../host/touch/touch_hold_ring_dispatch.hpp"
#include "gui_forms/application.hpp"
#include "gui_forms/window.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <memory>
#include <string_view>

namespace bridge {
namespace gf = gui_forms;
namespace touch = gui_forms::host::touch_detail;
namespace {

class PanelInput final {
public:
    explicit PanelInput(gf::Window& model) : window_(model.window_ref()) {}
    PanelInput(const PanelInput&) = delete;
    PanelInput& operator=(const PanelInput&) = delete;

    bool begin() {
        manager_ = IOHIDManagerCreate(kCFAllocatorDefault,kIOHIDOptionsTypeNone);
        if (!manager_) { return false; }
        NSDictionary* match = @{@"VendorID":@3823, @"ProductID":@5,
                                 @"PrimaryUsagePage":@13, @"PrimaryUsage":@4, @"Product":@"WS170120"};
        IOHIDManagerSetDeviceMatching(manager_, (__bridge CFDictionaryRef)match);
        IOHIDManagerRegisterInputReportCallback(manager_,report,this);
        IOHIDManagerRegisterDeviceRemovalCallback(manager_,removed,this);
        IOHIDManagerScheduleWithRunLoop(manager_,CFRunLoopGetMain(),kCFRunLoopCommonModes);
        const IOReturn opened = IOHIDManagerOpen(manager_,kIOHIDOptionsTypeNone);
        CFSetRef devices = IOHIDManagerCopyDevices(manager_);
        const CFIndex count = devices ? CFSetGetCount(devices) : 0;
        if (devices) { CFRelease(devices); }
        std::fprintf(stderr,"WS170120 open=%x connected=%ld\n",opened,count);
        return opened == kIOReturnSuccess && count == 1;
    }
    ~PanelInput() {
        stop_hold();
        if (manager_) {
            IOHIDManagerUnscheduleFromRunLoop(manager_,CFRunLoopGetMain(),kCFRunLoopCommonModes);
            IOHIDManagerClose(manager_,kIOHIDOptionsTypeNone);
            CFRelease(manager_);
        }
    }

private:
    static void removed(void* context, IOReturn, void*, IOHIDDeviceRef) noexcept {
        (*static_cast<PanelInput*>(context)).cancel();
    }
    static void report(void* context, IOReturn status, void*, IOHIDReportType type, std::uint32_t report_id,
                       std::uint8_t* data, CFIndex length) noexcept {
        if (status != kIOReturnSuccess || type != kIOHIDReportTypeInput || report_id != 1) { return; }
        // The report ID is also present in the 11-byte form. The payload
        // is tip, contact ID, pressure, X, Y, scan time, contact count.
        if (length == 11 && data[0] == 1) { ++data; }
        else if (length != 10) { return; }
        PanelInput& self = *static_cast<PanelInput*>(context);
        self.receive(data);
    }
    static std::uint64_t now_nanoseconds() noexcept {
        return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    // The rules' hold wake (TouchReport::arm_hold): a one-shot run-loop
    // timer at the deadline, replacing any armed before; cancel_hold or a
    // lost contact stops it.
    void arm_hold(std::uint64_t deadline_nanoseconds) {
        stop_hold();
        const std::uint64_t now = now_nanoseconds();
        const std::uint64_t left = deadline_nanoseconds > now ? deadline_nanoseconds - now : 0U;
        CFRunLoopTimerContext context{0, this, nullptr, nullptr, nullptr};
        hold_timer_ = CFRunLoopTimerCreate(kCFAllocatorDefault,
                                           CFAbsoluteTimeGetCurrent() + static_cast<double>(left) / 1.0e9,
                                           0.0, 0, 0, hold_fired, &context);
        if (hold_timer_) { CFRunLoopAddTimer(CFRunLoopGetMain(), hold_timer_, kCFRunLoopCommonModes); }
    }
    void stop_hold() noexcept {
        if (!hold_timer_) { return; }
        CFRunLoopTimerInvalidate(hold_timer_);
        CFRelease(hold_timer_);
        hold_timer_ = nullptr;
    }
    static void hold_fired(CFRunLoopTimerRef, void* context) noexcept {
        PanelInput& self = *static_cast<PanelInput*>(context);
        self.stop_hold();
        const touch::TouchReport held = touch::touch_hold_elapsed(self.tracker_, now_nanoseconds());
        self.deliver(held);
    }
    // One report's events in the rules' order: pointers, gesture, hold
    // ring, context request; then its hold wake.
    void deliver(const touch::TouchReport& routed) {
        gf::Window* const model = window_.get();
        if (!model) {
            stop_hold();
            return;
        }
        for (std::size_t i=0; i<routed.pointer_count; ++i) {
            static_cast<void>((*model).dispatch_pointer(routed.pointers[i]));
        }
        if (routed.has_gesture) { static_cast<void>((*model).dispatch_gesture(routed.gesture)); }
        touch::dispatch_touch_hold_ring(*model, routed);
        if (routed.has_context) {
            static_cast<void>((*model).dispatch_context_request(gf::ContextRequestOrigin::pointer,
                                                                routed.context_position));
        }
        if (routed.cancel_hold) { stop_hold(); }
        if (routed.arm_hold) { arm_hold(routed.hold_deadline_nanoseconds); }
        if (routed.pointer_count || routed.has_gesture || routed.has_context ||
            routed.ring_phase != touch::TouchRingPhase::none) {
            NSView* view = NSApp.keyWindow.contentView;
            if (view) { [view setNeedsDisplay:YES]; }
        }
    }
    void cancel() {
        stop_hold();
        if (!active_) { return; }
        active_ = false;
        tracker_ = {};
        if (gf::Window* model = window_.get()) {
            (*model).close_touch_hold_ring();
            (*model).release_pointer();
        }
    }
    void receive(const std::uint8_t* bytes) {
        const bool tip = (bytes[0] & 1U) != 0;
        const unsigned id = bytes[1];
        if (active_ && id != contact_) { return; }
        if (!tip) { blocked_[id] = false; }
        if ((!tip && !active_) || blocked_[id]) { return; }
        NSWindow* host = NSApp.keyWindow;
        NSView* view = host.contentView;
        NSScreen* screen = host.screen;
        if (!NSApp.active || !host || !view || !screen || host.miniaturized ||
            NSScreen.screens.count != 1 || !window_.get()) {
            blocked_[id] = tip;
            cancel();
            return;
        }
        const unsigned x = bytes[3] | (static_cast<unsigned>(bytes[4]) << 8);
        const unsigned y = bytes[5] | (static_cast<unsigned>(bytes[6]) << 8);
        const NSRect desktop = screen.frame;
        const NSPoint physical = NSMakePoint(NSMinX(desktop) + x * desktop.size.width / 1280.0,
                                             NSMaxY(desktop) - y * desktop.size.height / 800.0);
        const NSPoint local = [view convertPoint:[host convertPointFromScreen:physical] fromView:nil];
        if (!active_ && !NSPointInRect(local,view.bounds)) {
            blocked_[id] = true;
            return;
        }
        touch::TouchContactSample sample{};
        sample.position = {local.x,view.isFlipped ? local.y : view.bounds.size.height-local.y};
        sample.pointer_id = id;
        sample.in_contact = tip;
        sample.timestamp_nanoseconds = now_nanoseconds();
        const touch::TouchSampleAction action = !active_ ? touch::TouchSampleAction::down :
            tip ? touch::TouchSampleAction::update : touch::TouchSampleAction::up;
        if (!active_) { std::fprintf(stderr,"WS170120 contact started\n"); }
        contact_ = id;
        active_ = tip;
        gf::Window* const model = window_.get();
        // The rules' touch measures, the double tap's interval at least the
        // platform's double-click interval; the window says whether a pinch
        // is a magnify gesture.
        touch::TouchSettings settings{};
        const std::uint64_t double_click = static_cast<std::uint64_t>(NSEvent.doubleClickInterval * 1.0e9);
        settings.double_tap_nanoseconds = std::max(touch::touch_double_tap_nanoseconds, double_click);
        settings.gestures_requested = (*model).gesture_input_requested();
        // A first contact's touch-action, settled once by the window as it
        // goes down (SurfaceRoot::settle_touch_action); the rules read it
        // for the rest of the contact.
        if (touch::touch_contact_settles(tracker_, action, sample)) {
            sample.touch_action = (*model).settle_touch_action(sample.position);
        }
        const touch::TouchReport routed = touch::touch_sample(tracker_,settings,action,sample,gf::Modifier::none);
        deliver(routed);
        if (!tip) { std::fprintf(stderr,"WS170120 lifted, events=%zu\n",routed.pointer_count); }
    }
    gf::WindowRef window_{};
    IOHIDManagerRef manager_{};
    touch::TouchTracker tracker_{};
    CFRunLoopTimerRef hold_timer_{};
    std::array<bool,256> blocked_{};
    bool active_{};
    unsigned contact_{};
};
}

int run_touch(gf::Application& app, std::unique_ptr<gf::Window> model,
              gf::ApplicationWindowOptions options, std::string_view& status) {
    PanelInput input(*model);
    status = input.begin() ? "USB ready" : "Check USB";
    const gf::ApplicationResult result = app.run(std::move(model),std::move(options));
    return result.accepted() ? 0 : 3;
}
} // namespace bridge
