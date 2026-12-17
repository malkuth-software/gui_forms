// The program's own icon in the dock outside a bundle (macos_host_start.hpp,
// apply_identity_dock_icon).

#import <AppKit/AppKit.h>

#include "macos_host_start.hpp"

#include "gui_forms/application/application_identity/application_identity.hpp"

#include <atomic>

namespace gui_forms::host {
namespace {

// Set by the first call: the icon is given to AppKit once.
std::atomic<bool>& dock_icon_applied() noexcept {
    static std::atomic<bool> applied{false};
    return applied;
}

} // namespace

void apply_identity_dock_icon() noexcept {
    if (dock_icon_applied().exchange(true, std::memory_order_relaxed)) {
        return;
    }
    const ApplicationIdentity& identity = application_identity();
    if (identity.icon.empty()) {
        return;
    }
    @autoreleasepool {
        NSBundle* bundle = [NSBundle mainBundle];
        id named = [bundle objectForInfoDictionaryKey:@"CFBundleIconFile"];
        if (named != nil) {
            return;
        }
        // One image with a representation per embedded size; AppKit picks
        // the one nearest the dock's.
        NSImage* image = [[NSImage alloc] initWithSize:NSZeroSize];
        NSSize largest = NSZeroSize;
        for (const ApplicationIconImage& size : identity.icon) {
            NSData* data = [NSData dataWithBytes:size.png.data() length:size.png.size()];
            NSBitmapImageRep* representation = [NSBitmapImageRep imageRepWithData:data];
            if (representation == nil) {
                continue;
            }
            const CGFloat side = static_cast<CGFloat>(size.side);
            [representation setSize:NSMakeSize(side, side)];
            [image addRepresentation:representation];
            largest = NSMakeSize(side, side);
        }
        if ([[image representations] count] == 0U) {
            return;
        }
        [image setSize:largest];
        [[NSApplication sharedApplication] setApplicationIconImage:image];
    }
}

} // namespace gui_forms::host
