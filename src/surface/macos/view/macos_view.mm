// GUIFormsView's primary implementation (macos_view.hpp): construction and
// attach, the host session's reports, window lifecycle and shutdown, and
// the native entries. Each entry AppKit calls goes through the fail-fast
// boundary (call_failing_fast) to a named target below, which sends the
// entry's answer; the answers that are not lifecycle live in the categories.

#include "macos_view.hpp"
#include "../application/macos_bundled_fonts.hpp"
#include "../application/macos_main_work.hpp"
#include "../application/macos_values.hpp"
#include "macos_touch_source.hpp"
#include "../../../core/failure/fail_fast.hpp"

#include <atomic>

#if !defined(GUI_FORMS_HIGH_INTEGRITY)
#include "../services/appkit_drag_release.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#endif

// Main-queue work without Objective-C blocks (house style section 9, owner
// decision V2-1). Each posting allocates one named context on the heap and
// passes it to dispatch_async_f with a named dispatch_function_t; the
// function adopts the context (std::unique_ptr) and so deletes it whether or
// not its target still lives. Contexts hold their Objective-C objects as the
// blocks they replace captured them: __weak where the block re-checked a
// weak reference, strong (ARC's default) where it captured the object.

namespace {
// A view that may be gone by the time the work runs.
struct WeakViewWork final : gui_forms::LibraryAllocated {
    __weak GUIFormsView* view;
};

void drain_posted_work_on_main(void* context) {
    const std::unique_ptr<WeakViewWork> work(static_cast<WeakViewWork*>(context));
    GUIFormsView* const view = (*work).view;
    if (view != nil) {
        [view drainPostedWork];
    }
}

template<gui_forms::detail::FrameTurn Turn>
void collect_damage_on_main(void* context) {
    const std::unique_ptr<WeakViewWork> work(static_cast<WeakViewWork*>(context));
    GUIFormsView* const view = (*work).view;
    if (view != nil) {
        [view collectDamageForTurn:Turn];
    }
}

// The wake, posted by the wake timer's handler (scheduled_wake_fired).
void scheduled_wake_on_main(void* context) {
    const std::unique_ptr<WeakViewWork> work(static_cast<WeakViewWork*>(context));
    GUIFormsView* const view = (*work).view;
    if (view != nil) {
        [view scheduledWake];
    }
}

// The wake timer's event handler. Its context belongs to the dispatch
// source (dispatch_set_context) and is deleted by release_weak_view_work,
// the source's finalizer, when the source is released.
//
// It only posts the wake (post_main_work) and returns. The wake polls the
// frame schedule, which runs application code (a Timer's tick, an idle
// frame); run on the main dispatch queue, a nested event loop entered from
// that code (a modal window opened from a Timer, say) would hold the serial
// queue for its whole length, and no wake timer of any window would fire
// inside it: Timers, motion and the idle frames that make finish tiles
// would stall until the nested loop ended. A perform request is serviced
// at any depth.
void scheduled_wake_fired_steps(void* context) {
    const WeakViewWork& source = *static_cast<WeakViewWork*>(context);
    GUIFormsView* const view = source.view;
    if (view == nil) {
        return;
    }
    WeakViewWork* const work = new WeakViewWork{{}, view};
    post_main_work(work, &scheduled_wake_on_main);
}

// A dispatch callback: through the fail-fast boundary, as every AppKit
// entry is (it allocates the posted work).
void scheduled_wake_fired(void* context) {
    gui_forms::detail::call_failing_fast("macos.scheduled_wake_fired", &scheduled_wake_fired_steps, context);
}

void release_weak_view_work(void* context) {
    const std::unique_ptr<WeakViewWork> work(static_cast<WeakViewWork*>(context));
}
} // namespace

class DrainPostedWorkWake final {
public:
    explicit DrainPostedWorkWake(GUIFormsView* view) noexcept
        : view_(view) {}

    void operator()() const
    {
        WeakViewWork* const work = new WeakViewWork{{}, view_};
        post_main_work(work, &drain_posted_work_on_main);
    }

private:
    __weak GUIFormsView* view_;
};

template<gui_forms::detail::FrameTurn Turn>
class CollectDamageWake final {
public:
    explicit CollectDamageWake(GUIFormsView* view) noexcept
        : view_(view) {}

    void operator()() const
    {
        WeakViewWork* const work = new WeakViewWork{{}, view_};
        post_main_work(work, &collect_damage_on_main<Turn>);
    }

private:
    __weak GUIFormsView* view_;
};

namespace {
// The named targets the fail-fast boundary calls for GUIFormsView's native
// entries (call_failing_fast): each sends the entry's body message.
void run_display_link_tick(GUIFormsView* view) {
    [view answerDisplayLinkTick];
}
void run_posted_work(GUIFormsView* view) {
    [view answerDrainPostedWork];
}
void run_collect_damage(GUIFormsView* view) {
    [view collectDamageForTurn:gui_forms::detail::FrameTurn::schedule];
}
void run_draw_retained(GUIFormsView* view, NSRect dirty) {
    [view drawRetainedRect:dirty];
}
void run_view_accessibility_display_options_changed(GUIFormsView* object, NSNotification* notification) {
    [object answerAccessibilityDisplayOptionsChanged:notification];
}
void run_view_voice_over_changed(GUIFormsView* object) {
    [object answerVoiceOverChanged];
}
// The key-value observing context of voiceOverEnabled: its address only,
// never written (atomic, so the static is safe to share all the same).
std::atomic<char> voice_over_context{0};
void run_view_system_colours_changed(GUIFormsView* object, NSNotification* notification) {
    [object answerSystemColoursChanged:notification];
}
void run_view_application_activity_changed(GUIFormsView* object, NSNotification* notification) {
    [object answerApplicationActivityChanged:notification];
}
void run_view_view_did_change_effective_appearance(GUIFormsView* object) {
    [object answerViewDidChangeEffectiveAppearance];
}
NSRect run_view_accessibility_frame(GUIFormsView* object) {
    return [object answerAccessibilityFrame];
}
void run_view_screen_parameters_changed(GUIFormsView* object, NSNotification* notification) {
    [object answerScreenParametersChanged:notification];
}
BOOL run_view_become_first_responder(GUIFormsView* object) {
    return [object answerBecomeFirstResponder];
}
BOOL run_view_resign_first_responder(GUIFormsView* object) {
    return [object answerResignFirstResponder];
}
BOOL run_view_is_opaque(GUIFormsView* object) {
    return [object answerIsOpaque];
}
NSString* run_view_accessibility_label(GUIFormsView* object) {
    return [object answerAccessibilityLabel];
}
NSArray* run_view_accessibility_children(GUIFormsView* object) {
    return [object answerAccessibilityChildren];
}
id run_view_accessibility_focused_ui_element(GUIFormsView* object) {
    return [object answerAccessibilityFocusedUIElement];
}
NSArray* run_view_accessibility_children_in_navigation_order(GUIFormsView* object) {
    return [object answerAccessibilityChildrenInNavigationOrder];
}
NSArray* run_view_accessibility_visible_children(GUIFormsView* object) {
    return [object answerAccessibilityVisibleChildren];
}
NSRect run_view_accessibility_frame_for_semantic_bounds(GUIFormsView* object, GFRect bounds) {
    return [object answerAccessibilityFrameForSemanticBounds:bounds];
}
void run_view_view_did_move_to_window(GUIFormsView* object) {
    [object answerViewDidMoveToWindow];
}
void run_view_view_will_move_to_window(GUIFormsView* object, NSWindow* newWindow) {
    [object answerViewWillMoveToWindow:newWindow];
}
void run_view_dealloc(__unsafe_unretained GUIFormsView* object) {
    [object answerDealloc];
}
void run_view_set_frame_size(GUIFormsView* object, NSSize newSize) {
    [object answerSetFrameSize:newSize];
}
void run_view_update_tracking_areas(GUIFormsView* object) {
    [object answerUpdateTrackingAreas];
}
void run_view_invalidation_overlay_tick(GUIFormsView* object) {
    [object answerInvalidationOverlayTick];
}
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
// Drag and drop with other programs: not compiled in a high-integrity build
// (cmake/HighIntegrity.cmake).
NSDragOperation run_view_dragging_entered(GUIFormsView* object, id<NSDraggingInfo> sender) {
    return [object answerDraggingEntered:sender];
}
NSDragOperation run_view_dragging_updated(GUIFormsView* object, id<NSDraggingInfo> sender) {
    return [object answerDraggingUpdated:sender];
}
void run_view_dragging_exited(GUIFormsView* object, id<NSDraggingInfo> sender) {
    [object answerDraggingExited:sender];
}
BOOL run_view_prepare_for_drag_operation(GUIFormsView* object, id<NSDraggingInfo> sender) {
    return [object answerPrepareForDragOperation:sender];
}
BOOL run_view_perform_drag_operation(GUIFormsView* object, id<NSDraggingInfo> sender) {
    return [object answerPerformDragOperation:sender];
}
#endif
void run_view_cursor_update(GUIFormsView* object, NSEvent* event) {
    [object answerCursorUpdate:event];
}
void run_view_mouse_exited(GUIFormsView* object, NSEvent* event) {
    [object answerMouseExited:event];
}
void run_view_mouse_down(GUIFormsView* object, NSEvent* event) {
    [object answerMouseDown:event];
}
void run_view_mouse_up(GUIFormsView* object, NSEvent* event) {
    [object answerMouseUp:event];
}
void run_view_right_mouse_down(GUIFormsView* object, NSEvent* event) {
    [object answerRightMouseDown:event];
}
NSMenu* run_view_menu_for_event(GUIFormsView* object, NSEvent* event) {
    return [object answerMenuForEvent:event];
}
void run_view_right_mouse_up(GUIFormsView* object, NSEvent* event) {
    [object answerRightMouseUp:event];
}
void run_view_other_mouse_down(GUIFormsView* object, NSEvent* event) {
    [object answerOtherMouseDown:event];
}
void run_view_other_mouse_up(GUIFormsView* object, NSEvent* event) {
    [object answerOtherMouseUp:event];
}
void run_view_mouse_moved(GUIFormsView* object, NSEvent* event) {
    [object answerMouseMoved:event];
}
void run_view_mouse_dragged(GUIFormsView* object, NSEvent* event) {
    [object answerMouseDragged:event];
}
void run_view_right_mouse_dragged(GUIFormsView* object, NSEvent* event) {
    [object answerRightMouseDragged:event];
}
void run_view_other_mouse_dragged(GUIFormsView* object, NSEvent* event) {
    [object answerOtherMouseDragged:event];
}
void run_view_scroll_wheel(GUIFormsView* object, NSEvent* event) {
    [object answerScrollWheel:event];
}
void run_view_magnify(GUIFormsView* object, NSEvent* event) {
    [object answerMagnifyWithEvent:event];
}
void run_view_rotate(GUIFormsView* object, NSEvent* event) {
    [object answerRotateWithEvent:event];
}
void run_view_smart_magnify(GUIFormsView* object, NSEvent* event) {
    [object answerSmartMagnifyWithEvent:event];
}
void run_view_key_down(GUIFormsView* object, NSEvent* event) {
    [object answerKeyDown:event];
}
void run_view_key_up(GUIFormsView* object, NSEvent* event) {
    [object answerKeyUp:event];
}
void run_view_flags_changed(GUIFormsView* object, NSEvent* event) {
    [object answerFlagsChanged:event];
}
void run_view_insert_text(GUIFormsView* object, id string, NSRange replacementRange) {
    [object answerInsertText:string replacementRange:replacementRange];
}
void run_view_set_marked_text(GUIFormsView* object, id string, NSRange selectedRange, NSRange replacementRange) {
    [object answerSetMarkedText:string selectedRange:selectedRange replacementRange:replacementRange];
}
void run_view_unmark_text(GUIFormsView* object) {
    [object answerUnmarkText];
}
BOOL run_view_has_marked_text(GUIFormsView* object) {
    return [object answerHasMarkedText];
}
NSRange run_view_marked_range(GUIFormsView* object) {
    return [object answerMarkedRange];
}
NSRange run_view_selected_range(GUIFormsView* object) {
    return [object answerSelectedRange];
}
NSAttributedString* run_view_attributed_substring_for_proposed_range(
    GUIFormsView* object, NSRange range, NSRangePointer actualRange) {
    return [object answerAttributedSubstringForProposedRange:range actualRange:actualRange];
}
NSArray<NSAttributedStringKey>* run_view_valid_attributes_for_marked_text(GUIFormsView* object) {
    return [object answerValidAttributesForMarkedText];
}
NSRect run_view_first_rect_for_character_range(GUIFormsView* object, NSRange range, NSRangePointer actualRange) {
    return [object answerFirstRectForCharacterRange:range actualRange:actualRange];
}
void run_view_do_command_by_selector(GUIFormsView* object, SEL selector) {
    [object answerDoCommandBySelector:selector];
}
} // namespace

namespace gui_forms::host::detail {
void abandon_macos_marked_text(NSView* view) noexcept {
    if (![view isKindOfClass:[GUIFormsView class]]) {
        return;
    }
    [(GUIFormsView*)view answerAbandonMarkedText];
}
} // namespace gui_forms::host::detail

namespace gui_forms::host::macos {
// Pulls in the category units' archive members (see the link anchors in
// macos_view.hpp): without these references a program that links the host
// archive directly gets GUIFormsView without its categories.
void link_view_categories() noexcept {
    gui_forms_macos_view_scheduling_anchor();
    gui_forms_macos_view_drawing_anchor();
    gui_forms_macos_view_input_anchor();
    gui_forms_macos_view_accessibility_anchor();
    gui_forms_macos_view_diagnostics_anchor();
}
} // namespace gui_forms::host::macos

@implementation GUIFormsView

- (instancetype)initWithModel:(std::unique_ptr<Window>)model
       transparentFullSizeContent:(BOOL)transparentFullSizeContent
              windowDragRegionIds:(std::vector<std::string>)windowDragRegionIds {
    self = [super initWithFrame:NSMakeRect(0.0, 0.0, 980.0, 680.0)];
    if (self != nil) {
        _model = std::move(model);
        // The availability record (stage DP): AppKit clips each copy to the
        // rectangles being drawn, so the host presents a rectangle set.
        gui_forms::PresentationDeclaration presentation;
        presentation.contract_version = gui_forms::paint_contract_version;
        presentation.extensions.partial_present = true;
        (*_model).declare_presentation(presentation);
        _hostServices = gui_forms::host::make_macos_host_services();
        gui_forms::host::detail::bind_macos_backdrop_view(*_hostServices, self);
        _compositorGeneration = gui_forms::CompositorGeneration{};
        _hostSession = std::make_unique<HostSession>(
            *_model, gui_forms::host::macos_capabilities(), _hostServices.get());
        _nextHostSequence = 1;
        _hostAttached = NO;
        _lastSemanticGeneration = 0;
        _lastFocusedRuntimeId = 0U;
        _accessibilityCacheKey = MacAccessibilityTreeKey{};
        _initialHostOccluded = YES;
        _scheduledWakeCount = 0;
        _damageCollectionCount = 0;
        _nativeDrawCount = 0;
        _displayTickCount = 0;
        _rasterPreparePhase = {};
        _retainedPaintPhase = {};
        _rasterFinishPhase = {};
        _cgSetupPhase = {};
        _cgDrawPhase = {};
        _cgReleasePhase = {};
        _cpuAttribution = {};
        _causalTrace = nullptr;
        _lastNativeDirtyArea = 0.0;
        _lastFrameDamageBoundsArea = 0.0;
        _lastCGDestinationArea = 0.0;
        _lastCGClipBoundsArea = 0.0;
        _lastCGSourceBytes = 0U;
        _transparentFullSizeContent = transparentFullSizeContent;
        _windowDragRegionIds = std::move(windowDragRegionIds);
        _semanticAccessibilityChildren = nil;
        _publishesLiveRegion = NO;
        _publishesTextRanges = NO;
        _semanticAccessibilityElements = [[NSMutableDictionary alloc] init];
        _semanticAccessibilityElementsByStableId = [[NSMutableDictionary alloc] init];
        _accessibilityFocusedElement = nil;
        _accessibilityNotificationLog = nil;
        _markedText = [[NSMutableAttributedString alloc] init];
        _selectedRange = NSMakeRange(NSNotFound, 0);
        _displayLink = nil;
        _hostOccluded = NO;
        _appKitVisible = NO;
        _firstShowPhase = MacFirstShowPhase::none;
        _presentColorSpace = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        _displayRequestedCount = 0U;
        _displayRequestedWhole = NO;
        _drawRequestedCount = 0U;
        _drawRequestedWhole = YES;
        _presentClipCount = 0U;
        _wakeSource = dispatch_source_create(
            DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
        // dispatch_source_create answers NULL when it cannot make the
        // source; the view then runs without the wake timer, as every other
        // use of _wakeSource allows (STXC F6).
        if (_wakeSource != nil) {
            // The source owns its context; its finalizer deletes it.
            WeakViewWork* const wakeWork = new WeakViewWork{{}, self};
            dispatch_set_context(_wakeSource, wakeWork);
            dispatch_set_finalizer_f(_wakeSource, &release_weak_view_work);
            dispatch_source_set_event_handler_f(_wakeSource, &scheduled_wake_fired);
            dispatch_resume(_wakeSource);
            dispatch_source_set_timer(_wakeSource, DISPATCH_TIME_FOREVER,
                                      DISPATCH_TIME_FOREVER, 0);
        }
        (*_model).set_dispatch_wake_handler(DrainPostedWorkWake(self));
        (*_model).set_paint_wake_handler(CollectDamageWake<gui_forms::detail::FrameTurn::repaint>(self));
        // What this view reports to the window's draw trace: every
        // invalidation it asks of AppKit, and each drawRect: with its
        // rectangles and duration.
        gui_forms::DrawTraceHostReport drawReport{};
        drawReport.host = "macos";
        drawReport.invalidations = true;
        drawReport.draws = true;
        drawReport.draw_rectangles = true;
        drawReport.draw_durations = true;
        (*_model).declare_draw_trace_host(drawReport);
        // A frame request made outside this view's own wakes (a Timer
        // restarted from posted work or another window's callback, idle
        // frames armed while painting) re-arms the wake timer through a
        // damage collection, which polls and arms (armWakeTimer).
        (*_model).set_schedule_wake_handler(CollectDamageWake<gui_forms::detail::FrameTurn::schedule>(self));
        // The raster keeps its pixels between draws, so a scroll's pixels
        // can be moved instead of repainted (drawRetainedRect:).
        (*_model).set_scroll_copies_supported(true);
        (*_model).set_live_surface_idle_wake_handler(CollectDamageWake<gui_forms::detail::FrameTurn::repaint>(self));
        [self setWantsLayer:NO];
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
        // Not registered in a high-integrity build (cmake/HighIntegrity.cmake):
        // nothing is dropped from another program.
        [self registerForDraggedTypes:@[
            NSPasteboardTypeString, NSPasteboardTypeFileURL, @"public.data"]];
#endif
        const bool fonts_ready = _raster.register_bundled_fonts(bundle_font_set());
        (*_model).set_text_metrics_provider(fonts_ready ? &_raster : nullptr);
        // The outer band is composed at present time (owner ruling,
        // 2026-12-04; presentFrame:...), once the painter renders its strips.
        (*_model).set_band_presented(true);
        (*_model).set_framebuffer_painter(fonts_ready ? &_raster : nullptr);
        (*_model).metrics().set_renderer(
            fonts_ready
                ? "Skia CPU m152 · STXlib text · bundled fonts (optional Unicode fallback)"
                : "Skia CPU m152 · incomplete bundled font pack",
            true);
        [[NSNotificationCenter defaultCenter]
            addObserver:self
               selector:@selector(screenParametersChanged:)
                   name:NSApplicationDidChangeScreenParametersNotification
                 object:nil];
        // Posted on the workspace's own centre, never the default one.
        [NSWorkspace.sharedWorkspace.notificationCenter
            addObserver:self
               selector:@selector(accessibilityDisplayOptionsChanged:)
                   name:NSWorkspaceAccessibilityDisplayOptionsDidChangeNotification
                 object:nil];
        // VoiceOver turned on or off (CompositorState::assistive_technology):
        // NSWorkspace has no notification for it, only key-value observing.
        [NSWorkspace.sharedWorkspace addObserver:self
                                      forKeyPath:@"voiceOverEnabled"
                                         options:0
                                         context:&voice_over_context];
        _observingVoiceOver = YES;
        // The accent and highlight colours (System Settings, Appearance).
        [[NSNotificationCenter defaultCenter]
            addObserver:self
               selector:@selector(systemColoursChanged:)
                   name:NSSystemColorsDidChangeNotification
                 object:nil];
        // The application leaving or coming back to the front: the window's
        // activation and visibility follow on both edges, with no click
        // (applicationActivityChanged:).
        [[NSNotificationCenter defaultCenter]
            addObserver:self
               selector:@selector(applicationActivityChanged:)
                   name:NSApplicationDidResignActiveNotification
                 object:nil];
        [[NSNotificationCenter defaultCenter]
            addObserver:self
               selector:@selector(applicationActivityChanged:)
                   name:NSApplicationDidBecomeActiveNotification
                 object:nil];
    }
    return self;
}

- (BOOL)initializeHost {
    if (_hostAttached == YES) {
        return YES;
    }
    const NSRect bounds = self.bounds;
    const double scale = self.window == nil ? 1.0 : self.window.backingScaleFactor;
    const HostDispatchResult result = [self dispatchHostPayload:
        HostAttachEvent{GFSize{std::max(0.0, bounds.size.width),
                               std::max(0.0, bounds.size.height)}, scale}
                               timestampNanoseconds:host_now_nanoseconds()];
    if (!result.accepted()) {
        return NO;
    }
    _hostAttached = YES;
    [self reportInputSettings];
    // Initial ordering can precede attachment, when occlusion notifications
    // cannot enter the host session. Establish native state before scheduling.
    NSWindow* nativeWindow = self.window;
    const bool nativeVisible = nativeWindow != nil && nativeWindow.isVisible &&
        (nativeWindow.occlusionState & NSWindowOcclusionStateVisible) != 0;
    _initialHostOccluded = nativeVisible ? NO : YES;
    [self notifyOcclusion:_initialHostOccluded];
    [self notifyDisplaysChanged];
    [self reportCompositorState];
    [self notifyWindowState];
    [self collectDamage];
    [self startDisplayLinkIfNeeded];
    [self registerTouchSurface];
    return YES;
}

- (void)markGuestWithContent:(NSView*)content {
    _guest = YES;
    _guestContent = content;
}

- (BOOL)isGuest {
    return _guest;
}

- (void)setGuestLossCall:(GUIFormsGuestLossCall)call context:(void*)context {
    _guestLost = call;
    _guestLostContext = context;
    if (call == nullptr) {
        [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(guestLossCheck) object:nil];
        _guestLossCheckPosted = NO;
        [self observeGuestWindow:nil];
        return;
    }
    [self observeGuestWindow:self.window];
}

- (void)noteGuestDetaching:(BOOL)detaching {
    _guestDetaching = detaching;
}

// Follows `window`'s close (NSWindowWillCloseNotification) in place of the
// window followed before; nil follows none.
- (void)observeGuestWindow:(NSWindow*)window {
    NSWindow* const observed = _guestObservedWindow;
    if (observed == window) {
        return;
    }
    NSNotificationCenter* const center = [NSNotificationCenter defaultCenter];
    if (observed != nil) {
        [center removeObserver:self name:NSWindowWillCloseNotification object:observed];
    }
    _guestObservedWindow = window;
    if (window != nil && _guestLost != nullptr) {
        [center addObserver:self selector:@selector(guestWindowWillClose:) name:NSWindowWillCloseNotification
                     object:window];
    }
}

// One check on the main run loop's next turn, in its common modes, so that
// it runs inside the embedder's modal and tracking loops too.
- (void)postGuestLossCheck {
    if (_guestLossCheckPosted == YES || _guestLost == nullptr) {
        return;
    }
    _guestLossCheckPosted = YES;
    [self performSelector:@selector(guestLossCheck) withObject:nil afterDelay:0.0
                  inModes:@[ NSRunLoopCommonModes ]];
}

- (void)guestWindowWillClose:(NSNotification*)notification {
    static_cast<void>(notification);
    if (_guestDetaching == YES) {
        return;
    }
    _guestWindowClosing = YES;
    [self postGuestLossCheck];
}

// The view left its window, or its window closed, and the guest host did
// not take it out: the parent is gone (an embedder that moved its view to
// another window meanwhile has not lost it).
- (void)guestLossCheck {
    // A turn (core/failure/fail_fast.hpp, GuestTurnScope): an embedder that
    // destroys the guest in parent_lost frees it after this returns.
    const gui_forms::detail::GuestTurnScope turn{};
    _guestLossCheckPosted = NO;
    const BOOL closing = _guestWindowClosing;
    _guestWindowClosing = NO;
    if (_guest == NO || _guestDetaching == YES || _guestLost == nullptr) {
        return;
    }
    if (self.window != nil && closing == NO) {
        return;
    }
    _guestLost(_guestLostContext);
}

- (void)noteGuestVisible:(BOOL)visible {
    if (_guest == NO) {
        return;
    }
    [self notifyOcclusion:visible == YES ? NO : YES];
}

- (NSView*)hostContentView {
    const bool nonOpaque = _model != nullptr && (*_model).non_opaque_declared();
    NSView* const content = gui_forms::host::detail::make_macos_content_view(self, nonOpaque);
    return content;
}

- (void)accessibilityDisplayOptionsChanged:(NSNotification*)notification {
    gui_forms::detail::call_failing_fast(
        "macos.view.accessibilityDisplayOptionsChanged:",
        &run_view_accessibility_display_options_changed, self, notification);
}

- (void)observeValueForKeyPath:(NSString*)keyPath
                      ofObject:(id)object
                        change:(NSDictionary<NSKeyValueChangeKey, id>*)change
                       context:(void*)context {
    if (context != &voice_over_context) {
        [super observeValueForKeyPath:keyPath ofObject:object change:change context:context];
        return;
    }
    // Key-value observing calls on the thread that changed the value: the
    // report goes to the main thread, where the window lives.
    [self performSelectorOnMainThread:@selector(voiceOverChanged) withObject:nil waitUntilDone:NO];
}

- (void)voiceOverChanged {
    gui_forms::detail::call_failing_fast("macos.view.voiceOverChanged", &run_view_voice_over_changed, self);
}

- (void)answerVoiceOverChanged {
    if (!_observingVoiceOver) {
        return;
    }
    [self reportCompositorState];
}

- (void)stopObservingVoiceOver {
    if (!_observingVoiceOver) {
        return;
    }
    _observingVoiceOver = NO;
    [NSWorkspace.sharedWorkspace removeObserver:self forKeyPath:@"voiceOverEnabled" context:&voice_over_context];
}

- (void)answerAccessibilityDisplayOptionsChanged:(NSNotification*)notification {
    (void)notification;
    [self reportCompositorState];
    [self collectDamage];
}

- (void)applicationActivityChanged:(NSNotification*)notification {
    gui_forms::detail::call_failing_fast(
        "macos.view.applicationActivityChanged:", &run_view_application_activity_changed, self, notification);
}

// The application left or came back to the front. AppKit's key-window
// notifications do not always follow (leaving by a click on the desktop
// posted no resign, so the model stayed active, and coming back changed
// nothing it could see): the window's activation is reported from the
// application's state on both edges, and its visibility is read again,
// since the application switched to may have covered it and a missed
// occlusion report would leave it hidden. Reports equal to the model's
// state change nothing.
- (void)answerApplicationActivityChanged:(NSNotification*)notification {
    (void)notification;
    if (_hostAttached == NO || self.window == nil) {
        return;
    }
    NSWindow* const window = self.window;
    const BOOL holdsKeyboard = _guest == NO || window.firstResponder == self ? YES : NO;
    const BOOL active = NSApp.isActive && window.isKeyWindow && holdsKeyboard == YES ? YES : NO;
    [self notifyActivation:active];
    // A first show still under way owns visibility until AppKit reports.
    if (_firstShowPhase != MacFirstShowPhase::none) {
        return;
    }
    const BOOL visible = window.isVisible && (window.occlusionState & NSWindowOcclusionStateVisible) != 0 ? YES : NO;
    [self notifyOcclusion:visible == YES ? NO : YES];
}

- (void)systemColoursChanged:(NSNotification*)notification {
    gui_forms::detail::call_failing_fast(
        "macos.view.systemColoursChanged:", &run_view_system_colours_changed, self, notification);
}

- (void)answerSystemColoursChanged:(NSNotification*)notification {
    (void)notification;
    [self reportCompositorState];
    [self collectDamage];
}

// The system's Light or Dark reaches the view as a change of its effective
// appearance (the host sets no appearance of its own, so the view follows
// the application's): the state is read again, dark_scheme with it.
- (void)viewDidChangeEffectiveAppearance {
    gui_forms::detail::call_failing_fast(
        "macos.view.viewDidChangeEffectiveAppearance", &run_view_view_did_change_effective_appearance, self);
}

- (void)answerViewDidChangeEffectiveAppearance {
    [super viewDidChangeEffectiveAppearance];
    [self reportCompositorState];
    [self collectDamage];
}

// Reports the window server's state to the window (stage T5, C3): after
// attach, and whenever the accessibility display options, the system
// colours or the effective appearance (Light or Dark) change. A reading
// that differs from the window's last report only by its generation is not
// sent.
- (void)reportCompositorState {
    if (_hostAttached == NO || _model == nullptr) {
        return;
    }
    const gui_forms::CompositorGeneration next{_compositorGeneration.value + 1U};
    const gui_forms::CompositorState state = gui_forms::host::detail::read_macos_compositor_state(next);
    gui_forms::CompositorState unchanged = state;
    unchanged.generation = (*_model).compositor_state().generation;
    if (_compositorGeneration.value != 0U && unchanged == (*_model).compositor_state()) {
        return;
    }
    _compositorGeneration = next;
    static_cast<void>([self dispatchHostPayload:gui_forms::HostCompositorEvent{state}
                           timestampNanoseconds:host_now_nanoseconds()]);
}

- (void)installCloseRequestHandler:(std::function<void(HostCloseRequest&)>)handler {
    _closeRequestSubscription.disconnect();
    if (_hostSession != nullptr && handler) {
        _closeRequestSubscription = (*_hostSession).closing().subscribe(std::move(handler));
    }
}

- (HostDispatchResult)dispatchHostPayload:(HostEventPayload)payload
                         timestampNanoseconds:(std::uint64_t)timestamp {
    if (_hostSession == nullptr) {
        HostDispatchResult result;
        result.error = gui_forms::HostDispatchError::after_shutdown;
        return result;
    }
    HostEvent event;
    event.sequence = _nextHostSequence++;
    event.timestamp_nanoseconds = timestamp;
    event.payload = std::move(payload);
    return (*_hostSession).dispatch(std::move(event));
}

- (BOOL)requestCloseHiding:(BOOL)hiding reason:(HostCloseReason)reason {
    if (_hostAttached == NO) {
        return NO;
    }
    const HostDispatchResult result = [self dispatchHostPayload:
        HostCloseRequest{reason, false, hiding == YES}
                                           timestampNanoseconds:host_now_nanoseconds()];
    return result.accepted() && result.close_allowed;
}

- (BOOL)closeRefusedForReason:(HostCloseReason)reason {
    if (_hostAttached == NO) {
        return NO;
    }
    // Asked as a query: an agreeing window stays attached and closable if
    // another window then refuses the quit (A-gf-host-02-F1).
    const HostDispatchResult result = [self dispatchHostPayload:HostCloseRequest{reason, false, false, true}
                                           timestampNanoseconds:host_now_nanoseconds()];
    const BOOL refused = result.accepted() && !result.close_allowed ? YES : NO;
    return refused;
}

- (void)notifyClosed {
    [self notifyClosedWithReason:HostCloseReason::user];
}
- (void)notifyClosedWithReason:(HostCloseReason)reason {
    if (_hostAttached == NO) {
        return;
    }
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    // A drag from this window ends cancelled before the window reports its
    // close; AppKit's session then touches nothing of the closed window.
    if (_hostServices != nullptr) {
        gui_forms::host::detail::macos_drag_source_window_closed(*_hostServices);
    }
#endif
    static_cast<void>([self dispatchHostPayload:HostClosedEvent{reason}
                               timestampNanoseconds:host_now_nanoseconds()]);
}

// NSEvent.doubleClickInterval, reported after attach and again on each
// activation if it moved: AppKit posts no notification when the user changes
// it, and the user changes it in System Settings, outside this application.
- (void)reportInputSettings {
    if (_hostAttached == NO) {
        return;
    }
    const NSTimeInterval seconds = NSEvent.doubleClickInterval;
    const double milliseconds = std::isfinite(seconds) ? std::round(seconds * 1000.0) : 0.0;
    const double bounded = std::clamp(milliseconds, 1.0,
                                      static_cast<double>(gui_forms::maximum_double_click_milliseconds));
    const std::uint32_t interval = static_cast<std::uint32_t>(bounded);
    const gui_forms::CaretSettings caret = [self caretSettings];
    if (interval == _reportedDoubleClickMilliseconds && caret == _reportedCaret) {
        return;
    }
    gui_forms::HostInputSettingsEvent input{interval, gui_forms::SettingOrigin::host};
    input.caret = caret;
    const HostDispatchResult reported = [self dispatchHostPayload:input
                                             timestampNanoseconds:host_now_nanoseconds()];
    if (reported.accepted()) {
        _reportedDoubleClickMilliseconds = interval;
        _reportedCaret = caret;
    }
}

// The caret's blink phase (audit N75): the NSTextInsertionPointBlinkPeriodOn
// user default, in milliseconds, where set; a period above the maximum is
// the usual way to stop blinking and reports a caret that never blinks.
// Without the default, GUI.Forms' default with origin default_value.
- (gui_forms::CaretSettings)caretSettings {
    gui_forms::CaretSettings caret{};
    id stored = [NSUserDefaults.standardUserDefaults objectForKey:@"NSTextInsertionPointBlinkPeriodOn"];
    if (![stored isKindOfClass:NSNumber.class]) {
        return caret;
    }
    const double period = [(NSNumber*)stored doubleValue];
    if (!std::isfinite(period) || period <= 0.0) {
        return caret;
    }
    caret.origin = gui_forms::SettingOrigin::host;
    if (period > static_cast<double>(gui_forms::maximum_caret_blink_milliseconds)) {
        caret.blink_milliseconds = 0U;
        return caret;
    }
    const double rounded = std::max(1.0, std::round(period));
    caret.blink_milliseconds = static_cast<std::uint32_t>(rounded);
    return caret;
}

- (void)notifyActivation:(BOOL)active {
    // Resigning key ends a Control-click whose release another loop took
    // (A-gf-host-02-F16).
    if (active == NO) {
        _controlClickInProgress = NO;
    }
    if (_hostAttached == NO) {
        return;
    }
    if (active == YES) {
        [self reportInputSettings];
    }
    static_cast<void>([self dispatchHostPayload:HostActivationEvent{active == YES}
                               timestampNanoseconds:host_now_nanoseconds()]);
    [self collectDamage];
    if (active == YES) {
        [self setNeedsDisplay:YES];
    }
}

- (void)notifyFrameMoved {
    if (_hostAttached == NO || !_model) {
        return;
    }
    (*_model).report_frame_moved();
    // Closing a menu hides its Popup windows and gives the owner back its
    // focus: the owner repaints what changed.
    [self collectDamage];
}

- (void)notifyOcclusion:(BOOL)occluded {
    _appKitVisible = occluded == YES ? NO : YES;
    // An ordered first show ends with AppKit's next report, visible or not:
    // from then on AppKit's visibility is the window's.
    if (_firstShowPhase == MacFirstShowPhase::ordered) {
        _firstShowPhase = MacFirstShowPhase::none;
    }
    [self refreshOcclusion];
}

- (void)refreshOcclusion {
    if (_hostAttached == NO) {
        return;
    }
    // On screen: the first window that accepts touch opens the touch
    // screen, once for the process (macos_touch_source.hpp).
    if (_appKitVisible == YES) {
        gui_forms::host::macos::touch_surface_shown(_touchSurfaceToken);
    }
    const bool showing = _firstShowPhase == MacFirstShowPhase::waiting || _firstShowPhase == MacFirstShowPhase::due ||
                         _firstShowPhase == MacFirstShowPhase::ordered;
    const BOOL occluded = _appKitVisible == YES || showing ? NO : YES;
    if (occluded == _hostOccluded) {
        return;
    }
    const HostDispatchResult reported = [self dispatchHostPayload:HostOcclusionEvent{occluded == YES}
                                              timestampNanoseconds:host_now_nanoseconds()];
    // Refused (a closed session phase): the view keeps what the model has.
    if (!reported.accepted()) {
        return;
    }
    _hostOccluded = occluded;
    if (occluded == YES) {
        [self stopDisplayLink];
        [self armWakeTimer];
    } else {
        // What changed while hidden is in _pendingDamage (an occluded draw
        // keeps it, since the model declines to paint) or still in the model.
        // The raster holds the last presentation everywhere else.
        [self collectDamage];
        // AppKit may consume a display request while our model is still hidden.
        // Rearm native presentation even when no new model damage was produced;
        // with nothing owed, that draw copies the raster and paints nothing.
        [self setNeedsDisplay:YES];
        [self startDisplayLinkIfNeeded];
    }
}

- (void)notifyScaleChanged {
    if (_hostAttached == NO) {
        return;
    }
    const double scale = self.window == nil ? 1.0 : self.window.backingScaleFactor;
    static_cast<void>([self dispatchHostPayload:HostScaleEvent{scale}
                               timestampNanoseconds:host_now_nanoseconds()]);
    [self collectDamage];
}

// Reports the native window's state (HostWindowStateEvent; owner,
// 2026-11-08: the window outer band; 2026-12-04: derived whole from AppKit
// on each report) after attach and when AppKit miniaturizes, deminiaturizes,
// enters or leaves full screen: minimized while miniaturized, full_screen
// in full screen, else normal (AppKit's zoom is not reported as a
// placement: it reshapes no corner). The session then asks for the corners
// again, which macOS reports square in full screen and unknown in a titled
// window (apply_window_corners_impl). A refused report is tried again on
// the next change.
- (void)notifyWindowState {
    if (_hostAttached == NO || self.window == nil) {
        return;
    }
    NSWindow* const window = self.window;
    gui_forms::NativeWindowState state = gui_forms::NativeWindowState::normal;
    if (window.isMiniaturized) {
        state = gui_forms::NativeWindowState::minimized;
    } else if (([window styleMask] & NSWindowStyleMaskFullScreen) != 0) {
        state = gui_forms::NativeWindowState::full_screen;
    }
    if (_reportedWindowState == state) {
        return;
    }
    const HostDispatchResult reported = [self dispatchHostPayload:gui_forms::HostWindowStateEvent{state}
                                              timestampNanoseconds:host_now_nanoseconds()];
    if (!reported.accepted()) {
        return;
    }
    _reportedWindowState = state;
    [self notifySafeInsets];
    [self collectDamage];
}

- (void)notifySafeInsets {
    if (_hostAttached == NO || self.window == nil) {
        return;
    }
    gui_forms::SafeInsets insets{};
    const BOOL fullScreen = ([self.window styleMask] & NSWindowStyleMaskFullScreen) != 0 ? YES : NO;
    NSScreen* const screen = self.window.screen;
    if (fullScreen == YES && screen != nil) {
        if (@available(macOS 12.0, *)) {
            // In full screen the content view covers the screen, so the
            // screen's safe area is the client area's, in points.
            const NSEdgeInsets edges = screen.safeAreaInsets;
            insets = gui_forms::SafeInsets{static_cast<double>(edges.left), static_cast<double>(edges.top),
                                           static_cast<double>(edges.right), static_cast<double>(edges.bottom)};
        }
    }
    if (_safeInsetsReported == YES && _reportedSafeInsets == insets) {
        return;
    }
    const HostDispatchResult reported = [self dispatchHostPayload:gui_forms::HostSafeInsetsEvent{insets}
                                              timestampNanoseconds:host_now_nanoseconds()];
    if (!reported.accepted()) {
        return;
    }
    _safeInsetsReported = YES;
    _reportedSafeInsets = insets;
}

- (NSRect)accessibilityFrame {
    return gui_forms::detail::call_failing_fast("macos.view.accessibilityFrame", &run_view_accessibility_frame, self);
}

- (void)notifyDisplaysChanged {
    if (_hostAttached == NO || _hostServices == nullptr) {
        return;
    }
    HostMonitorResult monitors = (*_hostServices).query_monitors();
    if (!monitors.status.accepted()) {
        return;
    }
    static_cast<void>([self dispatchHostPayload:
        HostDisplayEvent{std::move(monitors.monitors)}
                               timestampNanoseconds:host_now_nanoseconds()]);
    [self notifySafeInsets];
}

- (void)screenParametersChanged:(NSNotification*)notification {
    gui_forms::detail::call_failing_fast(
        "macos.view.screenParametersChanged:", &run_view_screen_parameters_changed, self, notification);
}

- (void)answerScreenParametersChanged:(NSNotification*)notification {
    [self notifyDisplaysChanged];
}

- (BOOL)isFlipped {
    return YES;
}

- (BOOL)acceptsFirstResponder {
    return YES;
}

// Click-through (owner ruling, cp32): the first click on a window that is
// not key, or of an application that is not active, both activates it and
// acts on the control under the pointer, as on Windows. AppKit makes the
// window key (windowDidBecomeKey, GUI.Forms' activation) before it sends
// the press here, so activation comes first and the press, release and
// click follow in the usual input order. Covers popup panels too, whose
// content is this view.
- (BOOL)acceptsFirstMouse:(NSEvent*)event {
    static_cast<void>(event);
    return YES;
}

- (BOOL)becomeFirstResponder {
    return gui_forms::detail::call_failing_fast(
        "macos.view.becomeFirstResponder", &run_view_become_first_responder, self);
}

- (BOOL)answerBecomeFirstResponder {
    // A guest is never its window's whole content: it is active while it
    // holds the keyboard (no window delegate reports key status for it).
    if (_guest == YES) {
        [self notifyActivation:YES];
    }
    return YES;
}

- (BOOL)resignFirstResponder {
    return gui_forms::detail::call_failing_fast(
        "macos.view.resignFirstResponder", &run_view_resign_first_responder, self);
}

- (BOOL)answerResignFirstResponder {
    if (_guest == YES) {
        [self notifyActivation:NO];
    }
    return YES;
}

- (BOOL)isAccessibilityElement { return YES; }
- (NSString*)accessibilityRole { return NSAccessibilityGroupRole; }
- (NSString*)accessibilityLabel {
    return gui_forms::detail::call_failing_fast("macos.view.accessibilityLabel", &run_view_accessibility_label, self);
}

- (NSArray*)accessibilityChildren {
    return gui_forms::detail::call_failing_fast(
        "macos.view.accessibilityChildren", &run_view_accessibility_children, self);
}

// VoiceOver asks the application, then its key window, which asks its first
// responder (this view), for the focused element.
- (id)accessibilityFocusedUIElement {
    return gui_forms::detail::call_failing_fast(
        "macos.view.accessibilityFocusedUIElement", &run_view_accessibility_focused_ui_element, self);
}

- (NSArray*)accessibilityChildrenInNavigationOrder {
    return gui_forms::detail::call_failing_fast(
        "macos.view.accessibilityChildrenInNavigationOrder",
        &run_view_accessibility_children_in_navigation_order, self);
}

- (NSArray*)accessibilityVisibleChildren {
    return gui_forms::detail::call_failing_fast(
        "macos.view.accessibilityVisibleChildren", &run_view_accessibility_visible_children, self);
}

- (NSRect)accessibilityFrameForSemanticBounds:(GFRect)bounds {
    return gui_forms::detail::call_failing_fast(
        "macos.view.accessibilityFrameForSemanticBounds:",
        &run_view_accessibility_frame_for_semantic_bounds, self, bounds);
}

- (void)viewDidMoveToWindow {
    gui_forms::detail::call_failing_fast("macos.view.viewDidMoveToWindow", &run_view_view_did_move_to_window, self);
}

- (void)answerViewDidMoveToWindow {
    [super viewDidMoveToWindow];
    if (_guest == YES) {
        [self observeGuestWindow:self.window];
    }
    [self adoptWindowColorSpace];
    [self notifyScaleChanged];
    [self notifyDisplaysChanged];
    [self collectDamage];
    [self startDisplayLinkIfNeeded];
    // In a window, the view takes the touch screen's contacts that land on
    // it (macos_touch_source.hpp).
    [self registerTouchSurface];
}

- (void)adoptWindowColorSpace {
    NSWindow* const window = self.window;
    // A guest's window is the embedder's: its colour space stays theirs.
    if (window == nil || _presentColorSpace == nullptr || _guest == YES) {
        return;
    }
    NSColorSpace* const raster = NSColorSpace.sRGBColorSpace;
    if (![window.colorSpace isEqual:raster]) {
        window.colorSpace = raster;
    }
    // The window's own object, when it is the raster's space (a program
    // that set another keeps its own, and the images stay tagged sRGB).
    CGColorSpaceRef const backing = window.colorSpace.CGColorSpace;
    if (backing == nullptr || backing == _presentColorSpace || !CFEqual(backing, _presentColorSpace)) {
        return;
    }
    CGColorSpaceRetain(backing);
    CGColorSpaceRelease(_presentColorSpace);
    _presentColorSpace = backing;
}

- (void)viewWillMoveToWindow:(NSWindow*)newWindow {
    gui_forms::detail::call_failing_fast(
        "macos.view.viewWillMoveToWindow:", &run_view_view_will_move_to_window, self, newWindow);
}

- (void)answerViewWillMoveToWindow:(NSWindow*)newWindow {
    // A guest's view leaving its window by the embedder's hand (its view
    // removed or released, its window torn down): checked on the next turn.
    if (_guest == YES && newWindow == nil && _guestDetaching == NO) {
        [self postGuestLossCheck];
    }
    if (newWindow == nil && _wakeSource != nil) {
        dispatch_source_set_timer(_wakeSource, DISPATCH_TIME_FOREVER,
                                  DISPATCH_TIME_FOREVER, 0);
    }
    if (newWindow == nil) {
        [_displayLink invalidate];
        _displayLink = nil;
        [self stopInvalidationOverlayTimer];
        // Out of its window it takes no contacts; those it follows end as
        // lost, as the X11 host ends them at an unmap.
        [self withdrawTouchSurface];
    }
    [super viewWillMoveToWindow:newWindow];
}

- (void)dealloc {
    gui_forms::detail::call_failing_fast("macos.view.dealloc", &run_view_dealloc, self);
}

- (void)answerDealloc {
    [self forgetTouchSurface];
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [NSWorkspace.sharedWorkspace.notificationCenter removeObserver:self];
    [self stopObservingVoiceOver];
    [self stopDisplayLink];
    [_displayLink invalidate];
    _displayLink = nil;
    [self stopInvalidationOverlayTimer];
    if (_wakeSource != nil) {
        dispatch_source_cancel(_wakeSource);
        _wakeSource = nil;
    }
    // The shim goes first: it borrows the copy path.
    _presenter.reset();
    _copyPath.reset();
    if (_presentColorSpace != nullptr) {
        CGColorSpaceRelease(_presentColorSpace);
        _presentColorSpace = nullptr;
    }
    [self releaseBandStripBuffers];
    if (_hostSession != nullptr) {
        (*_hostSession).shutdown();
        _hostSession.reset();
    }
    if (_hostServices != nullptr) {
        (*_hostServices).shutdown();
        _hostServices.reset();
    }
    if (_model != nullptr) {
        (*_model).set_text_metrics_provider(nullptr);
        (*_model).set_framebuffer_painter(nullptr);
    }
    _model.reset();
}

- (HostDialogResult)showHostDialog:(const HostDialogRequest&)request {
    if (_hostServices == nullptr) {
        return {{HostServiceError::after_shutdown}, request.request_id,
                HostPathDialogResult{}};
    }
    return (*_hostServices).show_dialog(request);
}

- (HostClipboardTextResult)readHostClipboard {
    if (_hostServices == nullptr) {
        return {{HostServiceError::after_shutdown}, {}, 0, false};
    }
    return (*_hostServices).read_clipboard_text();
}

- (HostServiceStatus)writeHostClipboard:(std::string_view)text {
    if (_hostServices == nullptr) {
        return {HostServiceError::after_shutdown};
    }
    return (*_hostServices).write_clipboard_text(text);
}

- (void)setFrameSize:(NSSize)newSize {
    gui_forms::detail::call_failing_fast("macos.view.setFrameSize:", &run_view_set_frame_size, self, newSize);
}

- (void)answerSetFrameSize:(NSSize)newSize {
    [super setFrameSize:newSize];
    if (_hostSession) {
        static_cast<void>([self dispatchHostPayload:
            HostResizeEvent{GFSize{newSize.width, newSize.height}}
                                   timestampNanoseconds:host_now_nanoseconds()]);
        [self notifySafeInsets];
        [self collectDamage];
    }
}

- (void)updateTrackingAreas {
    gui_forms::detail::call_failing_fast("macos.view.updateTrackingAreas", &run_view_update_tracking_areas, self);
}

- (void)answerUpdateTrackingAreas {
    if (_trackingArea != nil) {
        [self removeTrackingArea:_trackingArea];
    }
    // An owned drop-down can keep the key in its opener for its
    // entire lifetime. Its pointer events must not depend on becoming
    // key. Ordinary document windows still track only while key.
    NSWindow* const window = self.window;
    const bool passive = window != nil && (window.styleMask & NSWindowStyleMaskNonactivatingPanel) != 0U &&
                         window.ignoresMouseEvents == NO;
    const NSTrackingAreaOptions tracking = passive ? NSTrackingActiveInActiveApp : NSTrackingActiveInKeyWindow;
    const NSTrackingAreaOptions options = NSTrackingMouseEnteredAndExited |
        NSTrackingMouseMoved | NSTrackingCursorUpdate | tracking | NSTrackingInVisibleRect;
    NSTrackingArea* const area = [[NSTrackingArea alloc] initWithRect:NSZeroRect
                                                              options:options
                                                                owner:self
                                                             userInfo:nil];
    _trackingArea = area;
    if (area != nil) {
        [self addTrackingArea:area];
    }
    [super updateTrackingAreas];
}

- (void)invalidationOverlayTick {
    gui_forms::detail::call_failing_fast(
        "macos.view.invalidationOverlayTick", &run_view_invalidation_overlay_tick, self);
}

- (void)displayLinkTick {
    gui_forms::detail::call_failing_fast("macos.display_link", &run_display_link_tick, self);
}

- (void)drainPostedWork {
    gui_forms::detail::call_failing_fast("macos.posted_work", &run_posted_work, self);
}

- (void)scheduledWake {
    std::optional<MacCausalWakeScope> causalScope{};
    if (_causalTrace && (*_causalTrace).enabled) {
        causalScope.emplace(*_causalTrace);
    }
    ++_scheduledWakeCount;
    // A libdispatch source's handler: the fail-fast boundary. On the 64-bit
    // runtime it catches an Objective-C exception as well as a C++ one.
    gui_forms::detail::call_failing_fast("macos.scheduled_wake", &run_collect_damage, self);
}

- (BOOL)acceptsWindowRequest {
    if (_hostSession == nullptr) {
        return NO;
    }
    const gui_forms::HostLifecyclePhase phase = (*_hostSession).snapshot().phase;
    const bool live = phase == gui_forms::HostLifecyclePhase::attached ||
                      phase == gui_forms::HostLifecyclePhase::close_authorized;
    const BOOL result = live ? YES : NO;
    return result;
}
- (void)prepareForShutdown {
    // A window closing before its first show is never shown: the wait ends
    // and a posted show finds nothing due (first_frame_show.hpp). The model
    // is not told of occlusion: its session is shutting down.
    static_cast<void>(_firstShow.cancel());
    _firstShowPhase = MacFirstShowPhase::none;
    [self stopDisplayLink];
    // The contacts the view follows end before the session does.
    [self withdrawTouchSurface];
    // No compositor report reaches a session that is shutting down.
    [NSWorkspace.sharedWorkspace.notificationCenter removeObserver:self];
    [self stopObservingVoiceOver];
    [[NSNotificationCenter defaultCenter] removeObserver:self name:NSSystemColorsDidChangeNotification object:nil];
    [[NSNotificationCenter defaultCenter] removeObserver:self name:NSApplicationDidResignActiveNotification object:nil];
    [[NSNotificationCenter defaultCenter] removeObserver:self name:NSApplicationDidBecomeActiveNotification object:nil];
    if (_wakeSource != nil) {
        dispatch_source_set_timer(_wakeSource, DISPATCH_TIME_FOREVER,
                                  DISPATCH_TIME_FOREVER, 0);
    }
    if (_model) {
        (*_model).set_live_surface_idle_wake_handler({});
        (*_model).set_paint_wake_handler({});
        (*_model).set_schedule_wake_handler({});
    }
    // The session's shutdown releases capture while the dispatcher still
    // accepts the work controls post about it, then shuts the dispatcher
    // down; without a session the dispatcher is shut down here.
    if (_hostSession) {
        static_cast<void>([self dispatchHostPayload:HostShutdownEvent{}
                                   timestampNanoseconds:host_now_nanoseconds()]);
    }
    if (_model) {
        (*_model).shutdown_dispatcher();
    }
}

#if !defined(GUI_FORMS_HIGH_INTEGRITY)
// Drag and drop with other programs: not compiled in a high-integrity build
// (cmake/HighIntegrity.cmake).
- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    return gui_forms::detail::call_failing_fast(
        "macos.view.draggingEntered:", &run_view_dragging_entered, self, sender);
}

- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)sender {
    return gui_forms::detail::call_failing_fast(
        "macos.view.draggingUpdated:", &run_view_dragging_updated, self, sender);
}

- (void)draggingExited:(id<NSDraggingInfo>)sender {
    gui_forms::detail::call_failing_fast("macos.view.draggingExited:", &run_view_dragging_exited, self, sender);
}

- (BOOL)prepareForDragOperation:(id<NSDraggingInfo>)sender {
    return gui_forms::detail::call_failing_fast(
        "macos.view.prepareForDragOperation:", &run_view_prepare_for_drag_operation, self, sender);
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    return gui_forms::detail::call_failing_fast(
        "macos.view.performDragOperation:", &run_view_perform_drag_operation, self, sender);
}
#endif

// Output goes out opaque: an opaque window's view is opaque, so AppKit
// keeps the layer's earlier pixels under a draw's dirty rectangle rather
// than clearing them, and a draw presents only the rectangles that changed
// (presentCopyClip:). A window granted a non-opaque backdrop (stage T5)
// presents alpha, and its view is not opaque.
- (BOOL)isOpaque {
    return gui_forms::detail::call_failing_fast("macos.view.isOpaque", &run_view_is_opaque, self);
}

- (BOOL)answerIsOpaque {
    return self.window == nil || self.window.opaque == YES;
}

// Every request the view makes is recorded for the next draw: AppKit
// coalesces a layer-backed view's requests into their bounding box, and
// the draw copies only what was asked for (presentCopyClip:).
- (void)setNeedsDisplayInRect:(NSRect)rect {
    if (_displayRequestedWhole == NO) {
        if (_displayRequestedCount < _displayRequested.size()) {
            _displayRequested[_displayRequestedCount] =
                GFRect{rect.origin.x, rect.origin.y, rect.size.width, rect.size.height};
            ++_displayRequestedCount;
        } else {
            _displayRequestedWhole = YES;
        }
    }
    [super setNeedsDisplayInRect:rect];
}

- (void)setNeedsDisplay:(BOOL)needsDisplay {
    if (needsDisplay) {
        _displayRequestedWhole = YES;
    }
    [super setNeedsDisplay:needsDisplay];
}

- (void)drawRect:(NSRect)dirtyRect {
    ++_nativeDrawCount;
    gui_forms::detail::call_failing_fast("macos.draw", &run_draw_retained, self, dirtyRect);
}

- (void)cursorUpdate:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.cursorUpdate:", &run_view_cursor_update, self, event);
}

- (void)mouseExited:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.mouseExited:", &run_view_mouse_exited, self, event);
}

- (void)mouseDown:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.mouseDown:", &run_view_mouse_down, self, event);
}

- (void)mouseUp:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.mouseUp:", &run_view_mouse_up, self, event);
}

- (void)rightMouseDown:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.rightMouseDown:", &run_view_right_mouse_down, self, event);
}

- (NSMenu*)menuForEvent:(NSEvent*)event {
    return gui_forms::detail::call_failing_fast("macos.view.menuForEvent:", &run_view_menu_for_event, self, event);
}

- (void)rightMouseUp:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.rightMouseUp:", &run_view_right_mouse_up, self, event);
}

- (void)otherMouseDown:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.otherMouseDown:", &run_view_other_mouse_down, self, event);
}

- (void)otherMouseUp:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.otherMouseUp:", &run_view_other_mouse_up, self, event);
}

- (void)mouseMoved:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.mouseMoved:", &run_view_mouse_moved, self, event);
}

- (void)mouseDragged:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.mouseDragged:", &run_view_mouse_dragged, self, event);
}

- (void)rightMouseDragged:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.rightMouseDragged:", &run_view_right_mouse_dragged, self, event);
}

- (void)otherMouseDragged:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.otherMouseDragged:", &run_view_other_mouse_dragged, self, event);
}

- (void)scrollWheel:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.scrollWheel:", &run_view_scroll_wheel, self, event);
}

- (void)magnifyWithEvent:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.magnifyWithEvent:", &run_view_magnify, self, event);
}

- (void)rotateWithEvent:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.rotateWithEvent:", &run_view_rotate, self, event);
}

- (void)smartMagnifyWithEvent:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.smartMagnifyWithEvent:", &run_view_smart_magnify, self,
                                         event);
}

- (void)keyDown:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.keyDown:", &run_view_key_down, self, event);
}

- (void)keyUp:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.keyUp:", &run_view_key_up, self, event);
}

- (void)flagsChanged:(NSEvent*)event {
    gui_forms::detail::call_failing_fast("macos.view.flagsChanged:", &run_view_flags_changed, self, event);
}

- (void)insertText:(id)string replacementRange:(NSRange)replacementRange {
    gui_forms::detail::call_failing_fast(
        "macos.view.insertText:replacementRange:", &run_view_insert_text, self, string, replacementRange);
}

- (void)setMarkedText:(id)string
         selectedRange:(NSRange)selectedRange
       replacementRange:(NSRange)replacementRange {
    gui_forms::detail::call_failing_fast(
        "macos.view.setMarkedText:selectedRange:replacementRange:",
        &run_view_set_marked_text, self, string, selectedRange, replacementRange);
}

- (void)unmarkText {
    gui_forms::detail::call_failing_fast("macos.view.unmarkText", &run_view_unmark_text, self);
}

- (BOOL)hasMarkedText {
    return gui_forms::detail::call_failing_fast("macos.view.hasMarkedText", &run_view_has_marked_text, self);
}

- (NSRange)markedRange {
    return gui_forms::detail::call_failing_fast("macos.view.markedRange", &run_view_marked_range, self);
}

- (NSRange)selectedRange {
    return gui_forms::detail::call_failing_fast("macos.view.selectedRange", &run_view_selected_range, self);
}

- (nullable NSAttributedString*)attributedSubstringForProposedRange:(NSRange)range
                                                        actualRange:(nullable NSRangePointer)actualRange {
    return gui_forms::detail::call_failing_fast(
        "macos.view.attributedSubstringForProposedRange:actualRange:",
        &run_view_attributed_substring_for_proposed_range, self, range, actualRange);
}

- (NSArray<NSAttributedStringKey>*)validAttributesForMarkedText {
    return gui_forms::detail::call_failing_fast(
        "macos.view.validAttributesForMarkedText", &run_view_valid_attributes_for_marked_text, self);
}

- (NSRect)firstRectForCharacterRange:(NSRange)range
                          actualRange:(nullable NSRangePointer)actualRange {
    return gui_forms::detail::call_failing_fast(
        "macos.view.firstRectForCharacterRange:actualRange:",
        &run_view_first_rect_for_character_range, self, range, actualRange);
}

- (NSUInteger)characterIndexForPoint:(NSPoint)point {
    return NSNotFound;
}

- (void)doCommandBySelector:(SEL)selector {
    gui_forms::detail::call_failing_fast(
        "macos.view.doCommandBySelector:", &run_view_do_command_by_selector, self, selector);
}

@end
