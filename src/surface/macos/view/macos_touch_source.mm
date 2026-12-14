// The Mac's touch screen for every GUIFormsView (macos_touch_source.hpp):
// IOKit's HID manager, the panel's reports as contacts
// (touch_digitizer.hpp), each contact routed to the view it landed on
// (touch_surface_routes.hpp), and the views' receiveTouchContact:.

#include "macos_touch_source.hpp"
#include "macos_view.hpp"
#include "../application/macos_values.hpp"

#import <IOKit/hid/IOHIDKeys.h>
#import <IOKit/hid/IOHIDManager.h>

#include <cmath>
#include <cstdio>
#include <optional>
#include <span>
#include <vector>

namespace gui_forms::host::macos {

namespace touch = gui_forms::host::touch_detail;

namespace {

// The HID usages a touch screen declares (HID Usage Tables, Digitizers).
constexpr int digitizer_usage_page = 0x0D;
constexpr int touch_screen_usage = 0x04;

// A view registered as a touch surface. The view is observed, never kept:
// a view that went away routes nothing.
struct MacTouchSurface final {
    touch::TouchSurfaceToken token{};
    __weak GUIFormsView* view{nil};
};

// A device property read as a number; 0 when absent or not a number.
std::uint32_t device_number(IOHIDDeviceRef device, CFStringRef key) {
    const CFTypeRef value = IOHIDDeviceGetProperty(device, key);
    if (value == nullptr || CFGetTypeID(value) != CFNumberGetTypeID()) {
        return 0U;
    }
    std::int32_t number = 0;
    if (!CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberSInt32Type, &number) || number < 0) {
        return 0U;
    }
    return static_cast<std::uint32_t>(number);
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
    // accepts touch opens the device, once for the process.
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
                surfaces_.erase(surfaces_.begin() + static_cast<std::ptrdiff_t>(index));
                break;
            }
        }
    }

    [[nodiscard]] bool echoes(NSEvent* event) const {
        if (manager_ == nullptr || event == nil) {
            return false;
        }
        NSWindow* const window = event.window;
        const NSPoint screen = window != nil ? [window convertPointToScreen:event.locationInWindow]
                                             : event.locationInWindow;
        const bool echo = touch::touch_echoes_mouse(echoes_, gui_forms::Point{screen.x, screen.y},
                                                    host_now_nanoseconds());
        return echo;
    }

    // A touch screen appeared (or was there when the manager opened).
    void device_matched(IOHIDDeviceRef device) {
        if (device == nullptr || device == device_) {
            return;
        }
        if (device_ != nullptr) {
            report_once(reported_second_, "GUI.Forms touch: a second touch screen is left to the system\n");
            return;
        }
        const std::uint32_t vendor = device_number(device, CFSTR(kIOHIDVendorIDKey));
        const std::uint32_t product = device_number(device, CFSTR(kIOHIDProductIDKey));
        const touch::TouchDigitizerLayout* const layout = touch::touch_digitizer_layout_for(vendor, product);
        if (layout == nullptr) {
            // Nowhere to report a failed write to standard error.
            static_cast<void>(std::fprintf(stderr,
                "GUI.Forms touch: touch screen %04x:%04x has no known report layout; left to the system\n",
                vendor, product));
            return;
        }
        static_cast<void>(CFRetain(device));
        device_ = device;
        device_vendor_ = vendor;
        device_product_ = product;
        layout_ = layout;
        contacts_ = touch::TouchDigitizerContacts{};
        static_cast<void>(std::fprintf(stderr, "GUI.Forms touch: touch screen %04x:%04x read\n", vendor, product));
    }

    // A touch screen went away: the one read ends its contacts as lost.
    void device_removed(IOHIDDeviceRef device) {
        if (device == nullptr || device != device_) {
            return;
        }
        const touch::TouchDigitizerSamples lost = touch::touch_digitizer_lost(contacts_);
        forget_device();
        deliver(lost);
    }

    // One input report from a touch screen.
    void report(IOHIDDeviceRef sender, std::uint32_t report_id, std::span<const std::uint8_t> bytes) {
        if (sender == nullptr || sender != device_ || layout_ == nullptr) {
            return;
        }
        const std::optional<touch::TouchDigitizerReport> read =
            touch::read_touch_digitizer_report(*layout_, report_id, bytes);
        if (!read.has_value()) {
            return;
        }
        const touch::TouchDigitizerSamples samples = touch::touch_digitizer_report(contacts_, *layout_, *read);
        deliver(samples);
    }

private:
    static void report_once(bool& reported, const char* text) {
        if (reported) {
            return;
        }
        reported = true;
        static_cast<void>(std::fputs(text, stderr));
    }

    void open_once();
    void close();

    void forget_device() {
        if (device_ != nullptr) {
            CFRelease(device_);
            device_ = nullptr;
        }
        device_vendor_ = 0U;
        device_product_ = 0U;
        layout_ = nullptr;
        contacts_ = touch::TouchDigitizerContacts{};
    }

    // The display the panel covers (match_touch_panel_display): its EDID
    // codes first, the panel's resolution only when exactly one display has
    // it. The rule that decided, and the display, are logged whenever they
    // change, with every display's EDID codes when none decided.
    [[nodiscard]] NSScreen* panel_screen() {
        if (layout_ == nullptr) {
            return nil;
        }
        NSArray<NSScreen*>* const screens = NSScreen.screens;
        std::vector<touch::TouchDisplayCandidate>& candidates = display_candidates_;
        std::vector<CGDirectDisplayID>& identities = display_identities_;
        candidates.clear();
        identities.clear();
        for (NSScreen* screen in screens) {
            NSNumber* const number = screen.deviceDescription[@"NSScreenNumber"];
            const CGDirectDisplayID display = number != nil ? number.unsignedIntValue : kCGNullDirectDisplay;
            const NSSize size = screen.frame.size;
            const double scale = screen.backingScaleFactor;
            touch::TouchDisplayCandidate candidate{};
            candidate.edid_vendor = display != kCGNullDirectDisplay ? CGDisplayVendorNumber(display) : 0U;
            candidate.edid_model = display != kCGNullDirectDisplay ? CGDisplayModelNumber(display) : 0U;
            candidate.width_points = size.width;
            candidate.height_points = size.height;
            candidate.width_pixels = size.width * scale;
            candidate.height_pixels = size.height * scale;
            candidates.push_back(candidate);
            identities.push_back(display);
        }
        const touch::TouchDisplayMatch match = touch::match_touch_panel_display(
            *layout_, device_vendor_, device_product_,
            std::span<const touch::TouchDisplayCandidate>{candidates.data(), candidates.size()});
        const CGDirectDisplayID chosen =
            match.rule == touch::TouchDisplayRule::none ? kCGNullDirectDisplay : identities[match.index];
        if (!logged_match_ || match.rule != logged_rule_ || chosen != logged_display_) {
            logged_match_ = true;
            logged_rule_ = match.rule;
            logged_display_ = chosen;
            log_match(match, chosen);
        }
        if (match.rule == touch::TouchDisplayRule::none) {
            return nil;
        }
        NSScreen* const screen = screens[match.index];
        return screen;
    }

    void log_match(const touch::TouchDisplayMatch& match, CGDirectDisplayID chosen) const {
        const char* const rule = touch::touch_display_rule_name(match.rule);
        if (match.rule != touch::TouchDisplayRule::none) {
            static_cast<void>(std::fprintf(stderr, "GUI.Forms touch: the touch screen is display %u, by %s\n",
                                           static_cast<unsigned>(chosen), rule));
            return;
        }
        static_cast<void>(std::fprintf(stderr,
            "GUI.Forms touch: no display matches the touch screen; contacts are refused. Displays:\n"));
        for (std::size_t index = 0U; index < display_candidates_.size(); ++index) {
            const touch::TouchDisplayCandidate& candidate = display_candidates_[index];
            static_cast<void>(std::fprintf(stderr, "  display %u: EDID vendor 0x%04x model 0x%04x, %.0f x %.0f pixels\n",
                                           static_cast<unsigned>(display_identities_[index]), candidate.edid_vendor,
                                           candidate.edid_model, candidate.width_pixels, candidate.height_pixels));
        }
    }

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

    // Each sample to the view its contact belongs to, in order.
    void deliver(const touch::TouchDigitizerSamples& samples) {
        if (samples.count == 0U) {
            return;
        }
        NSScreen* const screen = panel_screen();
        const std::uint64_t now = host_now_nanoseconds();
        for (std::size_t index = 0U; index < samples.count; ++index) {
            const touch::TouchDigitizerSample& sample = samples.samples[index];
            NSPoint point = NSZeroPoint;
            if (screen != nil) {
                const NSRect frame = screen.frame;
                point = NSMakePoint(NSMinX(frame) + sample.x_fraction * NSWidth(frame),
                                    NSMaxY(frame) - sample.y_fraction * NSHeight(frame));
            }
            const bool lands = sample.action == touch::TouchSampleAction::down && screen != nil;
            const touch::TouchSurfaceToken landed = lands ? surface_at(point) : 0U;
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
            touch::TouchSampleAction action = sample.action;
            if (screen == nil) {
                // The display went away under a contact: it ends as lost.
                action = touch::TouchSampleAction::capture_lost;
            } else {
                touch::note_touch_echo(echoes_, action, sample.identity, gui_forms::Point{point.x, point.y}, now);
            }
            [view receiveTouchContact:action identity:sample.identity screenPoint:point timestamp:now];
        }
    }

    IOHIDManagerRef manager_{nullptr};
    // Opened (or tried) once for the process: a refusal is never retried.
    bool opened_once_{false};
    // The touch screen read (retained), its USB identities, its layout and
    // its contacts.
    IOHIDDeviceRef device_{nullptr};
    std::uint32_t device_vendor_{0U};
    std::uint32_t device_product_{0U};
    const touch::TouchDigitizerLayout* layout_{nullptr};
    touch::TouchDigitizerContacts contacts_{};
    touch::TouchRoutes routes_{};
    touch::TouchEchoes echoes_{};
    std::vector<MacTouchSurface> surfaces_;
    touch::TouchSurfaceToken next_token_{1U};
    // Scratch for panel_screen, kept between reports; and what it last logged.
    std::vector<touch::TouchDisplayCandidate> display_candidates_;
    std::vector<CGDirectDisplayID> display_identities_;
    bool logged_match_{false};
    touch::TouchDisplayRule logged_rule_{touch::TouchDisplayRule::none};
    CGDirectDisplayID logged_display_{kCGNullDirectDisplay};
    bool reported_second_{false};
    bool reported_open_{false};
};

MacTouchSource& touch_source() {
    static MacTouchSource source;
    return source;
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

// The callbacks as IOKit declares their types: a mismatch fails to compile.
constexpr IOHIDDeviceCallback touch_device_matched_callback = &touch_device_matched;
constexpr IOHIDDeviceCallback touch_device_removed_callback = &touch_device_removed;
constexpr IOHIDReportCallback touch_report_callback = &touch_report;

void MacTouchSource::open_once() {
    if (opened_once_) {
        return;
    }
    opened_once_ = true;
    IOHIDManagerRef const manager = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
    if (manager == nullptr) {
        report_once(reported_open_, "GUI.Forms touch: no HID manager; touch screens are left to the system\n");
        return;
    }
    // Every touch screen, opened without an exclusive claim: the system
    // keeps whatever it does with the panel; device_matched picks the
    // panels whose reports are known.
    NSDictionary* const matching = @{
        @kIOHIDDeviceUsagePageKey : @(digitizer_usage_page),
        @kIOHIDDeviceUsageKey : @(touch_screen_usage),
    };
    IOHIDManagerSetDeviceMatching(manager, (__bridge CFDictionaryRef)matching);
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
    forget_device();
    routes_ = touch::TouchRoutes{};
    echoes_ = touch::TouchEchoes{};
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

bool touch_echoes_mouse_event(NSEvent* event) {
    const bool echo = touch_source().echoes(event);
    return echo;
}

} // namespace gui_forms::host::macos
