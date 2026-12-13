// Opt-in adapter for the 1280 x 800 WS170120 on the demonstration Mac.
// One device, one foreground window. No event tap, cursor warping, global
// input posting or exclusive claim. Only this demo links the adapter.
#import <AppKit/AppKit.h>
#import <IOKit/hid/IOHIDManager.h>

#include "../../../host/touch/touch_contact_rules.hpp"
#include "gui_forms/application.hpp"
#include "gui_forms/window.hpp"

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
    void cancel() {
        if (!active_) { return; }
        active_ = false;
        tracker_ = {};
        if (gf::Window* model = window_.get()) { (*model).release_pointer(); }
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
        sample.timestamp_nanoseconds = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
        const touch::TouchSampleAction action = !active_ ? touch::TouchSampleAction::down :
            tip ? touch::TouchSampleAction::update : touch::TouchSampleAction::up;
        if (!active_) { std::fprintf(stderr,"WS170120 contact started\n"); }
        contact_ = id;
        active_ = tip;
        const touch::TouchReport routed = touch::touch_sample(tracker_,{},action,sample,gf::Modifier::none);
        for (std::size_t i=0; i<routed.pointer_count; ++i) {
            gf::Window* const model = window_.get();
            if (!model) { return; }
            static_cast<void>((*model).dispatch_pointer(routed.pointers[i]));
        }
        if (routed.pointer_count) { [view setNeedsDisplay:YES]; }
        if (!tip) { std::fprintf(stderr,"WS170120 lifted, events=%zu\n",routed.pointer_count); }
    }
    gf::WindowRef window_{};
    IOHIDManagerRef manager_{};
    touch::TouchTracker tracker_{};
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
