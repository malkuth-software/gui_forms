// The Mac's touch screens and pens for every GUIFormsView
// (macos_touch_source.hpp): IOKit's HID manager, each device's reports
// read by its own descriptor (touch_hid_descriptor.hpp,
// touch_digitizer.hpp), placed on the desktop by what the system's own
// pointer shows (touch_glass_mapping.hpp), each contact routed to the view
// it landed on (touch_surface_routes.hpp), and the views'
// receiveTouchContact:.

#include "macos_touch_source.hpp"
#include "macos_view.hpp"
#include "../application/macos_values.hpp"
#include "../../../host/touch/touch_glass_mapping.hpp"
#include "gui_forms/detail/process_static.hpp"

#import <IOKit/hid/IOHIDKeys.h>
#import <IOKit/hid/IOHIDManager.h>

#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace gui_forms::host::macos {

namespace touch = gui_forms::host::touch_detail;

namespace {

// The HID usages a touch screen and a pen declare (HID Usage Tables,
// Digitizers).
constexpr int digitizer_usage_page = 0x0D;
constexpr int pen_usage = 0x02;
constexpr int touch_screen_usage = 0x04;
// The devices read at once; another is left to the system.
constexpr std::size_t device_capacity = 8U;

// A view registered as a touch surface. The view is observed, never kept:
// a view that went away routes nothing.
struct MacTouchSurface final {
    touch::TouchSurfaceToken token{};
    __weak GUIFormsView* view{nil};
};

// Which device a mapping belongs to, so a device unplugged and plugged
// back keeps its last transform for its first contact.
struct MacTouchDeviceKey final {
    std::uint32_t vendor{};
    std::uint32_t product{};
    std::uint32_t location{};
};

bool same_key(const MacTouchDeviceKey& left, const MacTouchDeviceKey& right) {
    return left.vendor == right.vendor && left.product == right.product && left.location == right.location;
}

// One device read: retained, its descriptor, contacts and mapping.
struct MacTouchDevice final {
    IOHIDDeviceRef device{nullptr};
    MacTouchDeviceKey key{};
    touch::TouchDigitizerDescriptor descriptor{};
    touch::TouchDigitizerContacts contacts{};
    touch::TouchDeviceMapping mapping{};
};

// A mouse event held while a press waits for a report to explain it.
struct MacHeldMouseEvent final {
    NSEvent* event{nil};
    __weak GUIFormsView* view{nil};
};

// The mouse events held behind one press.
constexpr std::size_t held_mouse_capacity = 64U;

// A device's transform kept after it went away.
struct MacKeptTransform final {
    MacTouchDeviceKey key{};
    touch::TouchGlassLearning learning{};
};

// A device property read as a number; 0 when absent or not a number.
std::uint32_t device_number(IOHIDDeviceRef device, CFStringRef key) {
    const CFTypeRef value = IOHIDDeviceGetProperty(device, key);
    if (value == nullptr || CFGetTypeID(value) != CFNumberGetTypeID()) {
        return 0U;
    }
    std::int64_t number = 0;
    if (!CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberSInt64Type, &number) || number < 0) {
        return 0U;
    }
    return static_cast<std::uint32_t>(number);
}

// The device's report descriptor bytes; empty when it gives none.
std::span<const std::uint8_t> descriptor_bytes(IOHIDDeviceRef device) {
    const CFTypeRef value = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDReportDescriptorKey));
    if (value == nullptr || CFGetTypeID(value) != CFDataGetTypeID()) {
        return {};
    }
    const CFDataRef data = static_cast<CFDataRef>(value);
    const CFIndex length = CFDataGetLength(data);
    if (length <= 0) {
        return {};
    }
    return std::span<const std::uint8_t>{CFDataGetBytePtr(data), static_cast<std::size_t>(length)};
}

class MacTouchSource final {
public:
    MacTouchSource() = default;
    MacTouchSource(const MacTouchSource&) = delete;
    MacTouchSource& operator=(const MacTouchSource&) = delete;
    ~MacTouchSource() { close(); }

    touch::TouchSurfaceToken register_surface(GUIFormsView* view) {
        const touch::TouchSurfaceToken token = next_token_;
        ++next_token_;
        MacTouchSurface surface{};
        surface.token = token;
        surface.view = view;
        surfaces_.push_back(surface);
        return token;
    }

    // A registered view's window is on screen: the first such window that
    // accepts touch opens the HID manager, once for the process.
    void surface_shown(touch::TouchSurfaceToken token) {
        if (opened_once_) {
            return;
        }
        GUIFormsView* const view = view_of(token);
        NSWindow* const window = view != nil ? view.window : nil;
        if (window == nil || !window.visible || window.ignoresMouseEvents) {
            return;
        }
        open_once();
    }

    void withdraw_surface(touch::TouchSurfaceToken token) {
        if (token == 0U) {
            return;
        }
        static_cast<void>(touch::withdraw_touch_routes(routes_, token));
        for (std::size_t index = 0U; index < surfaces_.size(); ++index) {
            if (surfaces_[index].token == token) {
                // index: index < size(), the loop's test; the search found it there.
                surfaces_.erase(surfaces_.begin() + static_cast<std::ptrdiff_t>(index));
                break;
            }
        }
    }

    // A mouse event: whether it is a device's echo, or held until one is
    // known to be.
    [[nodiscard]] bool echoes(NSEvent* event, GUIFormsView* view) {
        if (manager_ == nullptr || event == nil || devices_.empty()) {
            return false;
        }
        NSWindow* const window = event.window;
        const NSPoint screen = window != nil ? [window convertPointToScreen:event.locationInWindow]
                                             : event.locationInWindow;
        const gui_forms::Point desktop{screen.x, screen.y};
        const std::uint64_t now = host_now_nanoseconds();
        if (press_.pending) {
            // Behind a held press, in order.
            if (held_mouse_.size() < held_mouse_capacity) {
                MacHeldMouseEvent held{};
                held.event = event;
                held.view = view;
                held_mouse_.push_back(held);
                return true;
            }
            // Too many to hold: the press is the mouse's, and so is this.
            press_.pending = false;
            replay_held_mouse();
            return false;
        }
        MacTouchDevice* echoed = nullptr;
        for (MacTouchDevice& device : devices_) {
            if (echoed == nullptr && touch::touch_mapping_expects_echo(device.mapping)) {
                echoed = &device;
            }
        }
        for (MacTouchDevice& device : devices_) {
            if (echoed == nullptr && touch::touch_mapping_echoes_mouse(device.mapping, desktop, now)) {
                echoed = &device;
            }
        }
        if (echoed != nullptr) {
            if (event.type == NSEventTypeLeftMouseDown) {
                const touch::TouchMappedSamples released = echo_for(*echoed, desktop, now);
                deliver(released);
                arm_wait();
            }
            return true;
        }
        if (event.type != NSEventTypeLeftMouseDown || !press_may_echo(desktop, now)) {
            return false;
        }
        // A press a device could have made, no report explaining it yet:
        // held for one.
        touch::hold_touch_press(press_, desktop, now);
        held_mouse_.clear();
        MacHeldMouseEvent held{};
        held.event = event;
        held.view = view;
        held_mouse_.push_back(held);
        arm_wait();
        return true;
    }

    // A touch screen or pen appeared (or was there when the manager
    // opened): read by its own descriptor.
    void device_matched(IOHIDDeviceRef device) {
        if (device == nullptr || device_of(device) != nullptr) {
            return;
        }
        MacTouchDeviceKey key{};
        key.vendor = device_number(device, CFSTR(kIOHIDVendorIDKey));
        key.product = device_number(device, CFSTR(kIOHIDProductIDKey));
        key.location = device_number(device, CFSTR(kIOHIDLocationIDKey));
        if (devices_.size() >= device_capacity) {
            log_device(key, "is past the devices read at once; left to the system");
            return;
        }
        std::optional<touch::TouchDigitizerDescriptor> descriptor =
            touch::read_touch_hid_descriptor(descriptor_bytes(device));
        if (!descriptor.has_value()) {
            log_device(key, "declares no touch or pen layout GUI.Forms reads; left to the system");
            return;
        }
        static_cast<void>(CFRetain(device));
        MacTouchDevice read{};
        read.device = device;
        read.key = key;
        read.descriptor = std::move(*descriptor);
        for (const MacKeptTransform& kept : kept_) {
            if (same_key(kept.key, key)) {
                read.mapping.learning = kept.learning;
            }
        }
        devices_.push_back(std::move(read));
        log_device(key, "read");
    }

    // A device went away: its contacts end as lost, its transform kept.
    void device_removed(IOHIDDeviceRef device) {
        MacTouchDevice* const known = device_of(device);
        if (known == nullptr) {
            return;
        }
        const std::uint64_t now = host_now_nanoseconds();
        MacTouchDevice& removed = *known;
        // What waits is released by what is known, then the losses.
        const touch::TouchMappedSamples held = touch::touch_mapping_wait_elapsed(
            removed.mapping, removed.mapping.waiting_since + touch::touch_echo_wait_nanoseconds);
        const touch::TouchDigitizerSamples lost = touch::touch_digitizer_lost(removed.contacts);
        const touch::TouchMappedSamples mapped = touch::map_touch_samples(removed.mapping, lost, now);
        keep_transform(removed);
        CFRelease(removed.device);
        for (std::size_t index = 0U; index < devices_.size(); ++index) {
            if (&devices_[index] == known) {
                // index: index < size(), the loop's test; the search found it there.
                devices_.erase(devices_.begin() + static_cast<std::ptrdiff_t>(index));
                break;
            }
        }
        deliver(held);
        deliver(mapped);
        arm_wait();
    }

    // One input report from a device.
    void report(IOHIDDeviceRef sender, std::uint32_t report_id, std::span<const std::uint8_t> bytes) {
        MacTouchDevice* const known = device_of(sender);
        if (known == nullptr) {
            return;
        }
        MacTouchDevice& device = *known;
        const std::uint64_t now = host_now_nanoseconds();
        // Every state change first, then the deliveries: a view's dispatch
        // may run a nested loop that changes the devices. A wait that ran
        // out goes first, in order.
        const touch::TouchMappedSamples released = touch::touch_mapping_wait_elapsed(device.mapping, now);
        const std::optional<touch::TouchDigitizerReading> reading =
            touch::read_touch_report(device.descriptor, report_id, bytes);
        touch::TouchDigitizerSamples samples{};
        if (reading.has_value()) {
            samples = touch::touch_digitizer_report(device.contacts, identities_, *reading);
        }
        const touch::TouchMappedSamples mapped = touch::map_touch_samples(device.mapping, samples, now);
        // A primary landing explains a press held just before it: its echo,
        // consumed with what was held behind it.
        touch::TouchMappedSamples explained{};
        if (device.mapping.waiting) {
            const std::optional<gui_forms::Point> press = touch::claim_touch_press(press_, now);
            if (press.has_value()) {
                held_mouse_.clear();
                explained = echo_for(device, *press, now);
            }
        }
        deliver(released);
        deliver(mapped);
        deliver(explained);
        arm_wait();
    }

    // The wait timer fired: every wait that ran out releases, and a press
    // no report explained is the mouse's.
    void wait_elapsed() {
        const std::uint64_t now = host_now_nanoseconds();
        if (touch::touch_press_elapsed(press_, now)) {
            replay_held_mouse();
        }
        for (std::size_t index = 0U; index < devices_.size(); ++index) {
            const touch::TouchMappedSamples released = touch::touch_mapping_wait_elapsed(devices_[index].mapping, now);
            deliver(released);
        }
        arm_wait();
    }

private:
    static void log_device(const MacTouchDeviceKey& key, const char* what) {
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(stderr, "GUI.Forms touch: HID device %04x:%04x at 0x%08x %s\n", key.vendor,
                                       key.product, key.location, what));
    }

    void open_once();
    void close();

    // The system's press at `desktop` is `device`'s primary's echo.
    [[nodiscard]] touch::TouchMappedSamples echo_for(MacTouchDevice& device, gui_forms::Point desktop,
                                                     std::uint64_t now) {
        refresh_display_frames();
        const touch::TouchMappedSamples released = touch::touch_mapping_echo(
            device.mapping, desktop,
            std::span<const touch::TouchDisplayFrame>{display_frames_.data(), display_frames_.size()},
            touch::TouchDesktopAxis::y_up, now);
        return released;
    }

    // Whether any device could have made a press at `desktop` now.
    [[nodiscard]] bool press_may_echo(gui_forms::Point desktop, std::uint64_t now) const {
        for (const MacTouchDevice& device : devices_) {
            if (touch::touch_press_may_echo(device.mapping, desktop, now)) {
                return true;
            }
        }
        return false;
    }

    // The held mouse events back to their views, in order, each the
    // original NSEvent and, while its view handles it, the event the
    // AppKit paths start from (delivering_mouse_event). Taken out first: a
    // view's dispatch may come back here.
    void replay_held_mouse() {
        std::vector<MacHeldMouseEvent> held;
        held.swap(held_mouse_);
        for (const MacHeldMouseEvent& entry : held) {
            GUIFormsView* const view = entry.view;
            if (view == nil) {
                continue;
            }
            const ReplayingMouseEvent replaying(entry.event);
            [view replayHeldMouseEvent:entry.event];
        }
    }

    [[nodiscard]] MacTouchDevice* device_of(IOHIDDeviceRef device) {
        if (device == nullptr) {
            return nullptr;
        }
        for (MacTouchDevice& known : devices_) {
            if (known.device == device) {
                return &known;
            }
        }
        return nullptr;
    }

    void keep_transform(const MacTouchDevice& device) {
        if (!device.mapping.learning.transform.known) {
            return;
        }
        for (MacKeptTransform& kept : kept_) {
            if (same_key(kept.key, device.key)) {
                kept.learning = device.mapping.learning;
                return;
            }
        }
        if (kept_.size() >= device_capacity) {
            kept_.erase(kept_.begin());
        }
        MacKeptTransform kept{};
        kept.key = device.key;
        kept.learning = device.mapping.learning;
        kept_.push_back(kept);
    }

    // The displays as the desktop has them now, in screen points (y up),
    // into display_frames_.
    void refresh_display_frames() {
        display_frames_.clear();
        for (NSScreen* screen in NSScreen.screens) {
            const NSRect frame = screen.frame;
            touch::TouchDisplayFrame display{};
            display.x = NSMinX(frame);
            display.y = NSMinY(frame);
            display.width = NSWidth(frame);
            display.height = NSHeight(frame);
            display_frames_.push_back(display);
        }
    }

    // The timer wakes at the earliest wait's end; none waiting, it sleeps.
    void arm_wait() {
        std::optional<std::uint64_t> earliest = touch::touch_press_deadline(press_);
        for (const MacTouchDevice& device : devices_) {
            const std::optional<std::uint64_t> deadline = touch::touch_mapping_deadline(device.mapping);
            if (deadline.has_value() && (!earliest.has_value() || *deadline < *earliest)) {
                earliest = deadline;
            }
        }
        if (!earliest.has_value()) {
            if (wait_timer_ != nullptr) {
                CFRunLoopTimerSetNextFireDate(wait_timer_, CFAbsoluteTimeGetCurrent() + 3.15e7);
            }
            return;
        }
        if (wait_timer_ == nullptr) {
            CFRunLoopTimerContext context{};
            context.info = this;
            wait_timer_ = CFRunLoopTimerCreate(kCFAllocatorDefault, CFAbsoluteTimeGetCurrent() + 3.15e7, 3.15e7, 0, 0,
                                               touch_wait_callback(), &context);
            if (wait_timer_ == nullptr) {
                return;
            }
            CFRunLoopAddTimer(CFRunLoopGetMain(), wait_timer_, kCFRunLoopCommonModes);
        }
        const std::uint64_t now = host_now_nanoseconds();
        const std::uint64_t left = *earliest > now ? *earliest - now : 0U;
        CFRunLoopTimerSetNextFireDate(wait_timer_,
                                      CFAbsoluteTimeGetCurrent() + static_cast<double>(left) / 1'000'000'000.0);
    }

    static CFRunLoopTimerCallBack touch_wait_callback();

    // The registered view under `point` (screen points): the frontmost
    // window there must be its window, and the point inside the view.
    [[nodiscard]] touch::TouchSurfaceToken surface_at(NSPoint point) const {
        const NSInteger number = [NSWindow windowNumberAtPoint:point belowWindowWithWindowNumber:0];
        for (const MacTouchSurface& surface : surfaces_) {
            GUIFormsView* const view = surface.view;
            if (view == nil || view.hiddenOrHasHiddenAncestor) {
                continue;
            }
            NSWindow* const window = view.window;
            if (window == nil || window.windowNumber != number || !window.visible || window.miniaturized) {
                continue;
            }
            const NSPoint local = [view convertPoint:[window convertPointFromScreen:point] fromView:nil];
            if (NSPointInRect(local, view.bounds)) {
                return surface.token;
            }
        }
        return 0U;
    }

    [[nodiscard]] GUIFormsView* view_of(touch::TouchSurfaceToken token) const {
        for (const MacTouchSurface& surface : surfaces_) {
            if (surface.token == token) {
                GUIFormsView* const view = surface.view;
                return view;
            }
        }
        return nil;
    }

    // Each sample to the view its contact belongs to, in order. A down
    // lands where it is placed; one not placed lands on nothing.
    void deliver(const touch::TouchMappedSamples& mapped) {
        for (std::size_t index = 0U; index < mapped.count; ++index) {
            const touch::TouchMappedSample& entry = mapped.samples[index];
            touch::TouchDigitizerSample sample = entry.sample;
            const NSPoint point = NSMakePoint(entry.desktop.x, entry.desktop.y);
            const bool lands = sample.action == touch::TouchSampleAction::down ||
                               (sample.kind == touch::TouchContactKind::pen && !sample.in_contact);
            const touch::TouchSurfaceToken landed = lands && entry.placed ? surface_at(point) : 0U;
            const touch::TouchSurfaceToken surface = touch::route_touch_sample(routes_, sample, landed);
            if (surface == 0U) {
                continue;
            }
            // Held strongly for the dispatch: what it runs may close the
            // view's window.
            GUIFormsView* const view = view_of(surface);
            if (view == nil) {
                continue;
            }
            if (!entry.placed) {
                sample.action = touch::TouchSampleAction::capture_lost;
            }
            [view receiveTouchContact:sample screenPoint:point timestamp:entry.nanoseconds];
        }
    }

    IOHIDManagerRef manager_{nullptr};
    // Opened (or tried) once for the process: a refusal is never retried.
    bool opened_once_{false};
    std::vector<MacTouchDevice> devices_;
    std::vector<MacKeptTransform> kept_;
    touch::TouchIdentities identities_{};
    touch::TouchRoutes routes_{};
    std::vector<MacTouchSurface> surfaces_;
    touch::TouchSurfaceToken next_token_{1U};
    std::vector<touch::TouchDisplayFrame> display_frames_;
public:
    // The held event a view is handling now; nil outside a replay.
    NSEvent* replaying_event{nil};

private:
    // A press waiting for a report, and the events held behind it.
    touch::TouchPressWait press_{};
    std::vector<MacHeldMouseEvent> held_mouse_;
    CFRunLoopTimerRef wait_timer_{nullptr};
    bool reported_open_{false};
};

// The process's one source, never destroyed: the HID manager and its
// devices stay open to the process's end.
MacTouchSource& touch_source() {
    static gui_forms::detail::ProcessStatic<MacTouchSource> source{};
    return source.get();
}

// The HID manager's callbacks: foreign entries, each through the fail-fast
// boundary to its steps.
void device_matched_steps(void* context, IOHIDDeviceRef device) {
    (*static_cast<MacTouchSource*>(context)).device_matched(device);
}

void device_removed_steps(void* context, IOHIDDeviceRef device) {
    (*static_cast<MacTouchSource*>(context)).device_removed(device);
}

void report_steps(void* context, void* sender, std::uint32_t report_id, const std::uint8_t* report,
                  CFIndex length) {
    if (report == nullptr || length <= 0) {
        return;
    }
    const std::span<const std::uint8_t> bytes{report, static_cast<std::size_t>(length)};
    (*static_cast<MacTouchSource*>(context)).report(static_cast<IOHIDDeviceRef>(sender), report_id, bytes);
}

void touch_device_matched(void* context, IOReturn result, void*, IOHIDDeviceRef device) noexcept {
    if (result != kIOReturnSuccess || context == nullptr) {
        return;
    }
    gui_forms::detail::call_failing_fast("macos.touch.device_matched", &device_matched_steps, context, device);
}

void touch_device_removed(void* context, IOReturn, void*, IOHIDDeviceRef device) noexcept {
    if (context == nullptr) {
        return;
    }
    gui_forms::detail::call_failing_fast("macos.touch.device_removed", &device_removed_steps, context, device);
}

void touch_report(void* context, IOReturn result, void* sender, IOHIDReportType type, std::uint32_t report_id,
                  std::uint8_t* report, CFIndex length) noexcept {
    if (result != kIOReturnSuccess || type != kIOHIDReportTypeInput || context == nullptr) {
        return;
    }
    const std::uint8_t* const bytes = report;
    gui_forms::detail::call_failing_fast("macos.touch.report", &report_steps, context, sender, report_id, bytes,
                                         length);
}

void wait_timer_steps(void* info) {
    (*static_cast<MacTouchSource*>(info)).wait_elapsed();
}

void touch_wait_fired(CFRunLoopTimerRef, void* info) noexcept {
    if (info == nullptr) {
        return;
    }
    gui_forms::detail::call_failing_fast("macos.touch.wait", &wait_timer_steps, info);
}

// The callbacks as IOKit and CoreFoundation declare their types: a
// mismatch fails to compile.
constexpr IOHIDDeviceCallback touch_device_matched_callback = &touch_device_matched;
constexpr IOHIDDeviceCallback touch_device_removed_callback = &touch_device_removed;
constexpr IOHIDReportCallback touch_report_callback = &touch_report;
constexpr CFRunLoopTimerCallBack touch_wait_timer_callback = &touch_wait_fired;

CFRunLoopTimerCallBack MacTouchSource::touch_wait_callback() {
    return touch_wait_timer_callback;
}

void MacTouchSource::open_once() {
    if (opened_once_) {
        return;
    }
    opened_once_ = true;
    IOHIDManagerRef const manager = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
    if (manager == nullptr) {
        static_cast<void>(std::fputs("GUI.Forms touch: no HID manager; touch screens are left to the system\n", stderr));
        return;
    }
    // Every touch screen and pen, opened without an exclusive claim: the
    // system keeps whatever it does with them (its pointer is what places
    // their contacts); device_matched reads those whose descriptors
    // declare a layout.
    NSArray* const matching = @[
        @{@kIOHIDDeviceUsagePageKey : @(digitizer_usage_page), @kIOHIDDeviceUsageKey : @(touch_screen_usage)},
        @{@kIOHIDDeviceUsagePageKey : @(digitizer_usage_page), @kIOHIDDeviceUsageKey : @(pen_usage)},
    ];
    IOHIDManagerSetDeviceMatchingMultiple(manager, (__bridge CFArrayRef)matching);
    IOHIDManagerRegisterDeviceMatchingCallback(manager, touch_device_matched_callback, this);
    IOHIDManagerRegisterDeviceRemovalCallback(manager, touch_device_removed_callback, this);
    IOHIDManagerRegisterInputReportCallback(manager, touch_report_callback, this);
    IOHIDManagerScheduleWithRunLoop(manager, CFRunLoopGetMain(), kCFRunLoopCommonModes);
    const IOReturn opened = IOHIDManagerOpen(manager, kIOHIDOptionsTypeNone);
    if (opened != kIOReturnSuccess) {
        IOHIDManagerUnscheduleFromRunLoop(manager, CFRunLoopGetMain(), kCFRunLoopCommonModes);
        CFRelease(manager);
        if (!reported_open_) {
            reported_open_ = true;
            static_cast<void>(std::fprintf(stderr,
                "GUI.Forms touch: the HID manager did not open (0x%x); touch screens are left to the system\n",
                static_cast<unsigned>(opened)));
        }
        return;
    }
    manager_ = manager;
}

void MacTouchSource::close() {
    if (manager_ == nullptr) {
        return;
    }
    IOHIDManagerRef const manager = manager_;
    manager_ = nullptr;
    for (MacTouchDevice& device : devices_) {
        CFRelease(device.device);
    }
    devices_.clear();
    routes_ = touch::TouchRoutes{};
    if (wait_timer_ != nullptr) {
        CFRunLoopTimerInvalidate(wait_timer_);
        CFRelease(wait_timer_);
        wait_timer_ = nullptr;
    }
    IOHIDManagerUnscheduleFromRunLoop(manager, CFRunLoopGetMain(), kCFRunLoopCommonModes);
    static_cast<void>(IOHIDManagerClose(manager, kIOHIDOptionsTypeNone));
    CFRelease(manager);
}

} // namespace

touch_detail::TouchSurfaceToken register_touch_surface(GUIFormsView* view) {
    if (view == nil) {
        return 0U;
    }
    return touch_source().register_surface(view);
}

void withdraw_touch_surface(touch_detail::TouchSurfaceToken token) {
    touch_source().withdraw_surface(token);
}

void touch_surface_shown(touch_detail::TouchSurfaceToken token) {
    if (token == 0U) {
        return;
    }
    touch_source().surface_shown(token);
}

NSEvent* delivering_mouse_event() {
    NSEvent* const replaying = touch_source().replaying_event;
    if (replaying != nil) {
        return replaying;
    }
    NSEvent* const current = [NSApp currentEvent];
    return current;
}

ReplayingMouseEvent::ReplayingMouseEvent(NSEvent* event) : previous_(touch_source().replaying_event) {
    touch_source().replaying_event = event;
}

ReplayingMouseEvent::~ReplayingMouseEvent() {
    touch_source().replaying_event = previous_;
}

bool touch_echoes_mouse_event(NSEvent* event, GUIFormsView* view) {
    const bool echo = touch_source().echoes(event, view);
    return echo;
}

} // namespace gui_forms::host::macos
