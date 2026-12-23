// The guest's macOS host (gui_forms/guest/guest_surface.hpp), built in a
// guest build only (GUI_FORMS_GUEST_BUILD).
//
// A guest's view is a GUIFormsView marked as a guest (markGuestWithContent:),
// its outermost view (hostContentView) a subview of the embedder's view:
// - the loop is the embedder's AppKit loop: the view's wake is a dispatch
//   source on the main queue, its display link and timers are in the main
//   run loop's common modes, so they run inside the embedder's modal and
//   tracking loops too; nothing here runs or nests a loop;
// - paint first: the content stays transparent (alpha 0, still drawn)
//   until its first frame is presented, then the first show reveals it
//   (performDueFirstShow) instead of ordering a window;
// - an unhandled key that types no text goes up the responder chain
//   (answerKeyDown:), and activation follows the first responder;
// - NSApp is never changed (no activation, delegate, menu or policy), and
//   neither is the embedder's window (its colour space, order, key status).
//
// Detach removes the content from its superview, which stops the view's
// display link and timers (viewWillMoveToWindow:); attach adds it to the
// new parent, which starts them (viewDidMoveToWindow). When the embedder
// takes the parent away before detach (its view leaves its window, or the
// window closes), the view sees it (viewWillMoveToWindow: nil, or
// NSWindowWillCloseNotification) and checks on the main run loop's next
// turn; the host then removes the content as detach does and reports the
// loss (GuestOptions::parent_lost). The view and its session are the
// host's, so attach places them again. The classes are
// renamed per build (macos_objc_names.h), so that two modules with
// GUI.Forms in one process register different classes; dyld never unloads
// an image that registered Objective-C classes, so a guest module is not
// unmapped at dlclose, and nothing of it runs after its last guest.

#include "../../../host/guest/guest_host.hpp"
#include "../view/macos_view.hpp"

#include <algorithm>
#include <chrono>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace gui_forms::host {
namespace {

NSView* guest_parent_view(const GuestParent& parent) noexcept {
    const GuestMacParent* const mac = std::get_if<GuestMacParent>(&parent);
    if (mac == nullptr || (*mac).view == nullptr) {
        return nil;
    }
    NSView* const view = (__bridge NSView*)(*mac).view;
    return view;
}

// The guest's size in points, at least one.
NSSize guest_points(const Size size) noexcept {
    const NSSize points = NSMakeSize(std::max(size.width, 1.0), std::max(size.height, 1.0));
    return points;
}

// Every call the embedder makes into the guest has an autorelease pool of its
// own: the embedder may call from code that has none, and a view left in the
// embedder's pool would outlive the guest that closed (and Skia's shutdown
// with the last one).
class MacGuestHost final : public gui_forms::detail::GuestHost {
public:
    MacGuestHost(GUIFormsView* view, NSView* content, const GuestOptions& options) noexcept
        : view_(view), content_(content), ceiling_(options.first_frame_show_ceiling) {}
    ~MacGuestHost() override {
        // The session ends first (its timers, display link and observers),
        // then the content leaves the embedder's view.
        @autoreleasepool {
            [view_ setGuestLossCall:nullptr context:nullptr];
            [view_ prepareForShutdown];
            [view_ noteGuestDetaching:YES];
            [content_ removeFromSuperview];
            content_ = nil;
            view_ = nil;
        }
    }
    MacGuestHost(const MacGuestHost&) = delete;
    MacGuestHost& operator=(const MacGuestHost&) = delete;

    // Places the content (transparent) in `parent` at `size` and attaches
    // the session; false when the session refuses.
    [[nodiscard]] bool create(NSView* const parent, const Size size) {
        [content_ setFrame:NSMakeRect(0.0, 0.0, guest_points(size).width, guest_points(size).height)];
        content_.autoresizingMask = NSViewNotSizable;
        content_.wantsLayer = YES;
        // first-frame-show: drawn, not shown, until the first frame.
        content_.alphaValue = 0.0;
        [view_ markGuestWithContent:content_];
        [parent addSubview:content_];
        [view_ setGuestLossCall:&MacGuestHost::parent_went context:this];
        if ([view_ initializeHost] == NO) {
            return false;
        }
        // One initialization turn before the first frame, as every host.
        [view_ drainPostedWork];
        [view_ collectDamage];
        show();
        return true;
    }

    GuestAttachStatus reattach(const GuestParent& parent) override {
        @autoreleasepool {
            NSView* const parent_view = guest_parent_view(parent);
            if (parent_view == nil) {
                return GuestAttachStatus::wrong_parent;
            }
            [parent_view addSubview:content_];
            show();
        }
        return GuestAttachStatus::attached;
    }

    void detach() noexcept override {
        @autoreleasepool {
            [view_ cancelFirstShow];
            [view_ noteGuestDetaching:YES];
            [content_ removeFromSuperview];
            [view_ noteGuestDetaching:NO];
            [view_ noteGuestVisible:NO];
        }
    }

    void set_size(const Size size) override {
        // The view reports the new size (answerSetFrameSize:), laid out at
        // the next settle.
        @autoreleasepool {
            [content_ setFrameSize:guest_points(size)];
        }
    }

    GuestPump pump() override {
        const GuestPump none{};
        return none;
    }

private:
    // The view's loss report (guestLossCheck): out as detach, then said.
    static void parent_went(void* const context) noexcept {
        MacGuestHost& host = *static_cast<MacGuestHost*>(context);
        host.detach();
        host.parent_lost();
    }

    // The first-frame gate's show: revealed once a frame is presented, at
    // most the ceiling later; at once when the view kept its frame.
    void show() {
        [view_ setFirstFrameShowCeiling:std::chrono::duration_cast<gui_forms::FrameInterval>(ceiling_)];
        [view_ requestFirstShowTakingKey:NO activating:NO parent:nil];
    }

    GUIFormsView* view_;
    NSView* content_;
    std::chrono::milliseconds ceiling_;
};

} // namespace
} // namespace gui_forms::host

namespace gui_forms::detail {

// guest_host.hpp: the macOS guest.
GuestHostMade make_guest_host(std::unique_ptr<Window>& model, const GuestParent& parent, const GuestOptions& options,
                              const Size size) {
    GuestHostMade made{};
    if ([NSThread isMainThread] == NO) {
        made.status = GuestAttachStatus::wrong_thread;
        return made;
    }
    @autoreleasepool {
        NSView* const parent_view = host::guest_parent_view(parent);
        if (parent_view == nil || !model) {
            made.status = GuestAttachStatus::wrong_parent;
            return made;
        }
        GUIFormsView* const view = [[GUIFormsView alloc] initWithModel:std::move(model)
                                            transparentFullSizeContent:NO
                                                   windowDragRegionIds:std::vector<std::string>{}];
        if (view == nil) {
            made.status = GuestAttachStatus::host_refused;
            return made;
        }
        NSView* const content = [view hostContentView];
        std::unique_ptr<host::MacGuestHost> host = std::make_unique<host::MacGuestHost>(view, content, options);
        made.status = (*host).create(parent_view, size) ? GuestAttachStatus::attached : GuestAttachStatus::host_refused;
        // Refused after the view took the model: the host keeps both (the guest
        // is lost, GuestSurface::window still valid).
        made.host = std::move(host);
    }
    return made;
}

} // namespace gui_forms::detail
