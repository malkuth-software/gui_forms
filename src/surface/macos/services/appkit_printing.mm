#import <AppKit/AppKit.h>

#include "appkit_printing.hpp"
#include "appkit_clipboard_image.hpp"
#include "../../../core/failure/fail_fast.hpp"

#include <cmath>
#include <cstddef>

#if !defined(GUI_FORMS_HIGH_INTEGRITY)

namespace {
// Device pixels a logical unit (96 a inch) for 300 dots an inch.
constexpr double print_scale = 300.0 / 96.0;
} // namespace

// The sheets as AppKit's print system pages them: page N (from 1) is sheet
// N - 1, laid out one under another, each the request's sheet size.
@interface GUIFormsPrintSheetsView : NSView
- (instancetype)initWithRequest:(const gui_forms::HostPrintRequest*)request;
@property(nonatomic, readonly) BOOL failed;
- (void)answerDrawRect;
@end

namespace {
// The fail-fast boundary's target for drawRect: (call_failing_fast).
void run_print_sheets_draw(GUIFormsPrintSheetsView* view) {
    [view answerDrawRect];
}
} // namespace

@implementation GUIFormsPrintSheetsView {
    const gui_forms::HostPrintRequest* request_;
    std::size_t count_;
    BOOL failed_;
}

- (instancetype)initWithRequest:(const gui_forms::HostPrintRequest*)request {
    const std::size_t count = (*(*request).source).sheet_count();
    const NSRect frame = NSMakeRect(0.0, 0.0, (*request).sheet.width,
                                    (*request).sheet.height * static_cast<double>(count));
    self = [super initWithFrame:frame];
    if (self != nil) {
        request_ = request;
        count_ = count;
        failed_ = NO;
    }
    return self;
}

- (BOOL)failed {
    return failed_;
}

- (BOOL)isFlipped {
    return YES;
}

- (BOOL)knowsPageRange:(NSRangePointer)range {
    (*range).location = 1;
    (*range).length = static_cast<NSUInteger>(count_);
    return YES;
}

- (NSRect)rectForPage:(NSInteger)page {
    const double height = (*request_).sheet.height;
    return NSMakeRect(0.0, height * static_cast<double>(page - 1), (*request_).sheet.width, height);
}

- (void)drawRect:(NSRect)dirty {
    static_cast<void>(dirty);
    gui_forms::detail::call_failing_fast("macos.print_sheets_view.drawRect", &run_print_sheets_draw, self);
}

// Draws the sheet AppKit's print operation is on.
- (void)answerDrawRect {
    NSPrintOperation* const operation = [NSPrintOperation currentOperation];
    if (operation == nil) {
        return;
    }
    const NSInteger page = [operation currentPage];
    if (page < 1 || static_cast<std::size_t>(page) > count_) {
        return;
    }
    const std::size_t sheet = static_cast<std::size_t>(page - 1);
    gui_forms::HostImage image{};
    if (!(*(*request_).source).render_sheet(sheet, print_scale, image)) {
        failed_ = YES;
        return;
    }
    NSBitmapImageRep* const bitmap = gui_forms::host::detail::host_image_representation(image.view());
    if (bitmap == nil) {
        failed_ = YES;
        return;
    }
    [bitmap drawInRect:[self rectForPage:page]
              fromRect:NSZeroRect
             operation:NSCompositingOperationSourceOver
              fraction:1.0
        respectFlipped:YES
                 hints:nil];
}

@end

namespace gui_forms::host::detail {

HostPrintResult print_appkit_sheets(const HostPrintRequest& request) {
    HostPrintResult result{};
    GUIFormsPrintSheetsView* const view = [[GUIFormsPrintSheetsView alloc] initWithRequest:&request];
    NSPrintInfo* const info = [[NSPrintInfo sharedPrintInfo] copy];
    [info setHorizontalPagination:NSPrintingPaginationModeFit];
    [info setVerticalPagination:NSPrintingPaginationModeAutomatic];
    [info setHorizontallyCentered:YES];
    [info setVerticallyCentered:YES];
    NSPrintOperation* const operation = [NSPrintOperation printOperationWithView:view printInfo:info];
    if (operation == nil) {
        result.status.error = HostServiceError::backend_failure;
        return result;
    }
    NSString* const title = [[NSString alloc] initWithBytes:request.title.data()
                                                     length:request.title.size()
                                                   encoding:NSUTF8StringEncoding];
    [operation setJobTitle:(title != nil && [title length] > 0U) ? title : @"Document"];
    [operation setShowsPrintPanel:YES];
    [operation setShowsProgressPanel:YES];
    const BOOL completed = [operation runOperation];
    if ([view failed]) {
        result.status.error = HostServiceError::backend_failure;
        return result;
    }
    result.completed = completed == YES;
    return result;
}

HostPrintResult run_appkit_page_setup() {
    HostPrintResult result{};
    const NSInteger answer = [[NSPageLayout pageLayout] runModalWithPrintInfo:[NSPrintInfo sharedPrintInfo]];
    result.completed = answer == NSModalResponseOK;
    return result;
}

} // namespace gui_forms::host::detail

#endif
