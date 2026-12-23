#pragma once

// GUIFormsView: the NSView that hosts one GUI.Forms Window, its host
// session and its CPU raster. One class, implemented across these units:
//
//   macos_view.mm                the primary implementation: construction,
//                                attach, the host session's reports, window
//                                lifecycle, shutdown, and every native entry
//                                AppKit calls, each through the fail-fast
//                                boundary (call_failing_fast) to its answer;
//   macos_view_scheduling.mm     (Scheduling) damage collection, the display
//                                link, posted work and the wake timer;
//   macos_view_drawing.mm        (Drawing) the retained draw and its
//                                presentation, live surface reports, the
//                                invalidation overlay and frame capture;
//   macos_view_input.mm          (Input) pointer, keyboard, text input and
//                                drag destination;
//   macos_view_accessibility.mm  (Accessibility) the view's own element and
//                                the semantic queries its elements make;
//   macos_view_diagnostics.mm    (Diagnostics) metrics, host JSON and the
//                                private CPU and causal traces.
//
// Every message is sent on the main thread.

#include "../application/macos_host_private.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../../core/host/windowing/frame_turn.hpp"
#include "../accessibility/macos_accessibility_element.hpp"
#include "macos_view_diagnostics.hpp"
#include "macos_presentation.hpp"
#include "../../../host/touch/touch_digitizer.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace gui_forms::host::macos {

// One band strip's pixels, lent to the CGImage a band layer shows
// (presentBandLayers:areas:) and reused once Core Animation releases the
// image: no strip allocates, clears or copies its bytes again per frame.
// Owned by the view and by each image it is lent to; the last owner frees
// it (the view may go while a layer's image is still held).
struct MacBandStripBuffer final : LibraryAllocated {
    std::vector<std::byte, LibraryAllocator<std::byte>> bytes{};
    std::atomic<bool> lent{false};
    std::atomic<std::uint32_t> owners{1U};
};

} // namespace gui_forms::host::macos

// Where the first-frame show stands (THROW_INVENTORY W6), one value in
// place of the due flag beside the gate: none (no show under way, or it
// ended), waiting (the gate holds the window off screen while the model
// draws it), due (the gate released it and the view has not ordered it
// front yet), ordered (ordered front, AppKit has not yet reported it
// visible). While waiting, due or ordered the model draws the window
// whatever AppKit's occlusion says (refreshOcclusion).
enum class MacFirstShowPhase : std::uint8_t {
    none,
    waiting,
    due,
    ordered,
};

// How many display requests a view keeps between draws (its own
// setNeedsDisplayInRect: calls); past it the next draw copies everything
// AppKit asks for.
inline constexpr std::size_t maximum_recorded_display_requests = 32U;

// Nullability: every object pointer in the declarations below is non-null
// unless marked nullable. The pointer ivars are nil until the view sets
// them up and again once it releases them (the runtime zeroes ivars), so
// each is marked _Nullable.
NS_ASSUME_NONNULL_BEGIN

// A guest's report that its parent went (macos_guest.mm): a plain function
// and its context, called on the main thread.
using GUIFormsGuestLossCall = void (*)(void* context) noexcept;

@interface GUIFormsView : NSView <NSTextInputClient, NSDraggingDestination> {
    std::unique_ptr<Window> _model;
    std::unique_ptr<HostSession> _hostSession;
    std::unique_ptr<HostServices> _hostServices;
    // The last compositor report's generation; 0 before the first (T5).
    gui_forms::CompositorGeneration _compositorGeneration;
    gui_forms::SubscriptionToken _closeRequestSubscription;
    std::uint64_t _nextHostSequence;
    BOOL _hostAttached;
    // The double-click interval last reported, in milliseconds; 0 (as the
    // runtime zeroes ivars) before the first report.
    std::uint32_t _reportedDoubleClickMilliseconds;
    // The caret settings last reported (audit N75).
    gui_forms::CaretSettings _reportedCaret;
    SkiaRaster _raster;
    BOOL _rasterHasContent;
    DamageRegion _pendingDamage;
    // Scroll copies taken from the model and not yet applied to the raster,
    // in order (SurfaceRoot::take_scroll_copies); scratch for the take; the
    // clips of copies the current draw applied, damaged again if its frame
    // is not presented.
    std::vector<gui_forms::ScrollCopy> _pendingCopies;
    std::vector<gui_forms::ScrollCopy> _takenCopies;
    std::vector<GFRect> _appliedCopyClips;
    NSMutableAttributedString* _Nullable _markedText;
    NSRange _selectedRange;
    NSTrackingArea* _Nullable _trackingArea;
    dispatch_source_t _Nullable _wakeSource;
    // The sRGB colour space every present tags the raster with: immutable,
    // made once per view instead of once per draw, released in dealloc.
    CGColorSpaceRef _Nullable _presentColorSpace;
    // The presentation shim (docs/user/presentation.md), made with the
    // first present: the copy path it borrows, declared first so that it
    // is destroyed last; the shim; and a present's device rectangles,
    // reused.
    std::unique_ptr<gui_forms::host::macos::MacViewCopyPath> _copyPath;
    std::unique_ptr<gui_forms::host::presentation::PresentationShim> _presenter;
    std::vector<gui_forms::host::presentation::PresentRect> _presentRects;
    std::unique_ptr<MacDisplayLinkTrace> _displayTrace;
    // The draw trace (live resize probe); null, recording nothing, unless a
    // probe enabled it.
    std::unique_ptr<MacDrawTrace> _drawTrace;
    CADisplayLink* _Nullable _displayLink;
    // The occlusion the session last accepted (refreshOcclusion): written
    // only from an accepted dispatch, so the view never believes the model
    // occluded when the session refused to tell it.
    BOOL _hostOccluded;
    // AppKit's visibility as last notified (windowDidChangeOcclusionState:,
    // and attach): the one input occlusion is derived from, with the first
    // show's phase.
    BOOL _appKitVisible;
    // The window state the session last accepted (notifyWindowState).
    std::optional<gui_forms::NativeWindowState> _reportedWindowState;
    // The safe insets the session last accepted (notifySafeInsets; stage VA).
    BOOL _safeInsetsReported;
    gui_forms::SafeInsets _reportedSafeInsets;
    std::vector<LiveSurfacePresentation> _pendingLivePresentations;
    // drawRetainedRect: is running (gui_forms::host::DrawReentryGuard).
    bool _drawing;
    // Objective-C++ constructs these vectors empty with the view. Reuse storage
    // across ticks; immutable leases survive producer reconfiguration until
    // this pass has finished consuming their pixels.
    std::vector<gui_forms::LiveSurfaceFrame> _liveFrames;
    std::vector<GFRect> _opaqueLiveClips;
    // Per pending presentation: the index of the frame it draws (fragments of
    // one surface share one acquisition) and the part of its clip to copy.
    std::vector<std::size_t> _liveFrameSources;
    std::vector<GFRect> _liveRegions;
    // The rectangles the current draw flushes (decideDrawReuse:).
    std::vector<GFRect> _flushedRects;
    // Per acquired frame (indexed like _liveFrames): its generation, kept
    // after the frames are released so that a presented pass can report
    // what it showed (LiveSurface::notify_presented); 0 for no frame.
    std::vector<std::uint64_t> _liveFrameGenerations;
    std::vector<GFRect> _uncoveredDamage;
    // The rectangles this view asked AppKit to draw since its last draw
    // (setNeedsDisplayInRect:), and whether a request named the whole view
    // or outgrew the list; taken at each draw's start (the _drawRequested
    // copy), so requests made inside a draw are the next draw's.
    std::array<GFRect, maximum_recorded_display_requests> _displayRequested;
    std::size_t _displayRequestedCount;
    BOOL _displayRequestedWhole;
    std::array<GFRect, maximum_recorded_display_requests> _drawRequested;
    std::size_t _drawRequestedCount;
    BOOL _drawRequestedWhole;
    // This draw's own clip for the copy (presentCopyClip:): the rectangles
    // the view asked for, when AppKit's request is only their coalesced
    // bounding box; a count of zero copies everything AppKit asked for.
    std::array<CGRect, maximum_recorded_display_requests> _presentClip;
    std::size_t _presentClipCount;
    // Per drawRect: on a reusable raster, the pending live presentations'
    // destinations and the parts of the uncovered damage inside them.
    std::vector<GFRect> _liveDestinations;
    std::vector<GFRect> _liveExposure;
    // A presentation region was taken but its pixels never reached a
    // presented raster. The next pass copies complete clips.
    BOOL _liveRegionLost;
    // The surface epoch of the receipt the raster's front presents; 0 before
    // the first presented frame.
    std::uint64_t _frontSurfaceEpoch;
    std::uint64_t _lastSemanticGeneration;
    // The runtime identity of the control that held keyboard focus at the
    // last damage collection; 0 for none. A focus move that the semantic
    // generation does not reflect still republishes the tree.
    std::uint64_t _lastFocusedRuntimeId;
    // The key the cached accessibility children were built under; read only
    // while _semanticAccessibilityChildren is not nil.
    MacAccessibilityTreeKey _accessibilityCacheKey;
    // Whether the last published tree held a live region: a semantic change
    // then republishes the tree at once, so that a changed announcement is
    // posted when it changes rather than when a client next reads.
    BOOL _publishesLiveRegion;
    // Whether the last published tree held a text node with text ranges: a
    // semantic change then republishes the tree at once, so that its
    // element posts a changed value or selection when it changes.
    BOOL _publishesTextRanges;
    BOOL _initialHostOccluded;
    std::uint64_t _scheduledWakeCount;
    std::uint64_t _damageCollectionCount;
    std::uint64_t _nativeDrawCount;
    std::uint64_t _displayTickCount;
    MacPaintPhase _rasterPreparePhase;
    MacPaintPhase _retainedPaintPhase;
    MacPaintPhase _rasterFinishPhase;
    MacPaintPhase _cgSetupPhase;
    MacPaintPhase _cgDrawPhase;
    MacPaintPhase _cgReleasePhase;
    MacCpuAttribution _cpuAttribution;
    std::unique_ptr<MacCausalTrace> _causalTrace;
    double _lastNativeDirtyArea;
    double _lastFrameDamageBoundsArea;
    double _lastCGDestinationArea;
    double _lastCGClipBoundsArea;
    std::size_t _lastCGSourceBytes;
    NSArray* _Nullable _semanticAccessibilityChildren;
    // The published elements by accessibility_element_key, and the first
    // element for each stable identity (the tab-to-panel relation).
    NSMutableDictionary<NSString*, GUIFormsAccessibilityElement*>* _Nullable
        _semanticAccessibilityElements;
    NSMutableDictionary<NSString*, GUIFormsAccessibilityElement*>* _Nullable
        _semanticAccessibilityElementsByStableId;
    // The element of the published tree whose node holds keyboard focus, as
    // of the last rebuild; nil when none does or before the first. A
    // FocusedUIElementChanged notification was posted for it when it became
    // focused (accessibilityFocusedUIElement answers it).
    GUIFormsAccessibilityElement* _Nullable _accessibilityFocusedElement;
    // Tests only (recordAccessibilityNotificationsInto:): every notification the
    // view and its elements post is appended as @[element, name]; nil,
    // recording nothing, otherwise.
    NSMutableArray<NSArray*>* _Nullable _accessibilityNotificationLog;
    BOOL _transparentFullSizeContent;
    std::vector<std::string> _windowDragRegionIds;
    // A Control-click is AppKit's context-menu request, not a press: its
    // drags and release are not dispatched either.
    BOOL _controlClickInProgress;
    // Portable frame capture (capture_path host option). Completed once,
    // after the first presented frame whose dirty rect covers the view.
    std::string _frameCapturePath;
    BOOL _frameCaptureCompleted;
    BOOL _frameCaptureSaved;
    // The invalidation overlay's present-time storage (gui_forms/diagnostics/
    // invalidation_overlay), reused: the scratch frame the outlines are
    // composited in (sized on first use), the device areas they cover now,
    // those they covered at the last fade tick, and the fade timer, nil
    // while nothing shows. The timer retains a weak proxy, not the view.
    std::vector<std::byte> _overlayScratch;
    // The copy path's compact box (copyFramePixels:): a drawn box's rows,
    // packed, when they are narrow against the raster's stride.
    std::vector<std::byte> _presentCompact;
    // The outer band's and the focus ring's own layers
    // (presentBandLayers:areas:): one per strip and one per piece of the
    // ring's outline (SurfaceRoot::present_areas), above the view's drawing, each holding its area's pixels
    // (the raster beneath with the band and the focus ring composed over
    // it), opaque in an opaque window. A change of either sets their contents
    // and draws nothing in the view, so AppKit never merges the strips
    // into one rectangle with each other or with content. Made when
    // either is first composed at present time; hidden while neither is.
    NSArray<CALayer*>* _Nullable _bandLayers;
    // Whether the layers show now; the device rectangles they were composed
    // for; the strip buffers, each lent to one layer's image until Core
    // Animation releases it; and the areas (logical) the view's own draw
    // composed before the layers showed.
    BOOL _bandLayersShown;
    std::array<gui_forms::DevicePixelRect, gui_forms::SurfaceRoot::PresentAreas::capacity()> _bandLayerDevices;
    gui_forms::DamageRegion _composedInView;
    std::vector<gui_forms::host::macos::MacBandStripBuffer*> _bandStripBuffers;
    // The device boxes of the rectangles a present draws, when it composes
    // in the scratch frame (the overlay, the heat map, the band), reused.
    std::vector<gui_forms::DevicePixelRect> _presentBoxes;
    std::vector<gui_forms::DevicePixelRect> _overlayRegions;
    std::vector<gui_forms::DevicePixelRect> _overlayDrawn;
    // The logical areas the overlay's last fade tick asked AppKit to draw
    // (answerInvalidationOverlayTick): a draw inside them presents the
    // overlay again and paints nothing (overlay_fade_draw).
    std::vector<GFRect> _overlayFadeAreas;
    NSTimer* _Nullable _overlayTimer;
    // The focus ring's timer (armFocusRingTimer) and the step it is dated
    // for; nil while the ring is still or hidden.
    NSTimer* _Nullable _focusRingTimer;
    gui_forms::FrameTime _focusRingTimerDue;
    // Whether a draw ran since the last fade tick asked for its areas.
    // Until one does those areas stay owed and the ticks go on: an outline
    // that expired while no draw came (a window not yet shown, paint first)
    // otherwise stayed in the presented front at full strength.
    BOOL _overlayFadeAnswered;
    // Whether outlines showed at the last fade tick: the tick after the
    // last one faded asks for their areas, and the one after that stops.
    BOOL _overlayShowedLastTick;
    // The first-frame show gate (gui_forms/host/windowing/first_frame_show.hpp):
    // the window stays off screen until a frame is presented or the ceiling
    // passes. What the show does, fixed by the request: make the window key
    // (else only order it front), activate the application, and the owner
    // the window is re-attached to as a child before it is ordered front
    // (observing; nil for none). _firstShowPhase: where the show stands
    // (MacFirstShowPhase); _firstShowDisplaying: the view is inside its own
    // display of the hidden window, so a present there leaves the show to
    // that display's caller (a reentry guard of that call, not a state of
    // the show).
    gui_forms::FirstFrameShowGate _firstShow;
    BOOL _firstShowTakesKey;
    BOOL _firstShowActivates;
    __weak NSWindow* _Nullable _firstShowParent;
    MacFirstShowPhase _firstShowPhase;
    BOOL _firstShowDisplaying;
    // Touch screen contacts (macos_touch_source.hpp): the view's
    // registration as a touch surface (0 while it has none), the shared
    // touch rules' state for the contacts routed to it, and the hold wake a
    // pending contact asked for (TouchReport::arm_hold), nil when none.
    std::uint64_t _touchSurfaceToken;
    gui_forms::host::touch_detail::TouchTracker _touchTracker;
    CFRunLoopTimerRef _Nullable _touchHoldTimer;
    // A held mouse event is being delivered (replayHeldMouseEvent:): the
    // touch source has already judged it the mouse's.
    BOOL _replayingHeldMouse;
    // The view observes NSWorkspace's voiceOverEnabled (key-value
    // observing; CompositorState::assistive_technology) until dealloc or
    // shutdown removes it.
    BOOL _observingVoiceOver;
    // A guest's view (macos_guest.mm): a subview of another program's view,
    // in a window that program owns. Its first show reveals its content
    // (alpha 1) instead of ordering a window; activation follows the first
    // responder; an unhandled key goes up the responder chain; NSApp and
    // the window are never changed. Set before initializeHost.
    BOOL _guest;
    // The guest's outermost view (hostContentView's answer), which the
    // first show reveals. Weak: the guest host holds it.
    __weak NSView* _Nullable _guestContent;
    // The guest's loss watch (setGuestLossCall:context:): the view left its
    // window, or the window began to close, without the guest host's own
    // removal (_guestDetaching); one check is posted to the main run loop,
    // which reports when the view is still out of a window or the window
    // closed.
    GUIFormsGuestLossCall _Nullable _guestLost;
    void* _Nullable _guestLostContext;
    BOOL _guestDetaching;
    BOOL _guestLossCheckPosted;
    BOOL _guestWindowClosing;
    // The window whose NSWindowWillCloseNotification the view observes.
    __weak NSWindow* _Nullable _guestObservedWindow;
}
- (instancetype)initWithModel:(std::unique_ptr<Window>)model
       transparentFullSizeContent:(BOOL)transparentFullSizeContent
              windowDragRegionIds:(std::vector<std::string>)windowDragRegionIds;
- (BOOL)initializeHost;
// A guest's view (the _guest ivar): `content` is its outermost view, kept
// transparent (alpha 0) until the first show.
- (void)markGuestWithContent:(NSView*)content;
- (BOOL)isGuest;
// A guest's view under a new parent, or out of one: its visibility is
// its window's (no window delegate reports it).
- (void)noteGuestVisible:(BOOL)visible;
// The guest's loss report (nil call: none, and the watch ends).
- (void)setGuestLossCall:(GUIFormsGuestLossCall _Nullable)call context:(void* _Nullable)context;
// Around the guest host's own removal of its content (detach, destruction),
// which is never a loss.
- (void)noteGuestDetaching:(BOOL)detaching;
// The posted check, and the observed window's close.
- (void)guestLossCheck;
- (void)guestWindowWillClose:(NSNotification*)notification;
- (void)observeGuestWindow:(NSWindow* _Nullable)window;
- (void)postGuestLossCheck;
- (void)installCloseRequestHandler:(std::function<void(HostCloseRequest&)>)handler;
- (HostDispatchResult)dispatchHostPayload:(HostEventPayload)payload
                         timestampNanoseconds:(std::uint64_t)timestamp;
- (BOOL)requestCloseHiding:(BOOL)hiding reason:(HostCloseReason)reason;
// Whether the closing handler refuses a close for `reason`, asked without
// closing (audit P2). A detached host, or a request nothing accepted,
// refuses nothing, as in the headless host's session end.
- (BOOL)closeRefusedForReason:(HostCloseReason)reason;
- (void)notifyClosed;
- (void)notifyClosedWithReason:(HostCloseReason)reason;
- (void)notifyActivation:(BOOL)active;
// What the first-responder and opacity entries answer, behind the fail-fast
// boundary.
- (BOOL)answerBecomeFirstResponder;
- (BOOL)answerResignFirstResponder;
- (BOOL)answerIsOpaque;
// AppKit's occlusion changed (or attach read it): the input the model's
// occlusion is derived from (refreshOcclusion).
- (void)notifyOcclusion:(BOOL)occluded;
// Derives the model's occlusion from AppKit's visibility and the first
// show's phase and reports it when it differs from what the session last
// accepted.
- (void)refreshOcclusion;
// The native window moved on the screen, or began a move or a live resize:
// what is placed against it from outside (a menu's Popup windows) closes
// (SurfaceRoot::report_frame_moved). The window delegate decides when; a
// passive popup's or a Splash's delegate never calls it.
- (void)notifyFrameMoved;
- (void)notifyScaleChanged;
- (void)notifyWindowState;
// Reports the client area's safe insets (HostSafeInsetsEvent; stage VA):
// in full screen on macOS 12 and later the screen's safe area (the notch
// and rounded corners, in points), zero otherwise. Called after attach,
// with each full-screen change, resize and display change; an unchanged
// report is not sent again, and a refused one is tried again at the next.
- (void)notifySafeInsets;
- (void)notifyDisplaysChanged;
- (void)screenParametersChanged:(NSNotification*)notification;
// Stage T5: the accessibility display options changed (reduce
// transparency); the compositor state is reported again.
- (void)accessibilityDisplayOptionsChanged:(NSNotification*)notification;
- (void)systemColoursChanged:(NSNotification*)notification;
- (void)applicationActivityChanged:(NSNotification*)notification;
- (void)reportCompositorState;
// The view the native window shows: this view, or the backdrop container
// holding it for a window declared non-opaque (make_macos_content_view).
// Called once, when the window is made.
- (NSView*)hostContentView;
- (void)drainPostedWork;
- (void)scheduledWake;
- (void)displayLinkTick;
- (void)invalidationOverlayTick;
- (void)prepareForShutdown;
- (BOOL)acceptsWindowRequest;
- (HostDialogResult)showHostDialog:(const HostDialogRequest&)request;
- (HostClipboardTextResult)readHostClipboard;
- (HostServiceStatus)writeHostClipboard:(std::string_view)text;
- (NSRect)accessibilityFrameForSemanticBounds:(GFRect)bounds;
// The bodies of this class's native entries (the AppKit overrides and
// targets below): each entry calls its answer through the fail-fast
// boundary (call_failing_fast). The answers that live in a category are
// declared with it.
- (void)answerAccessibilityDisplayOptionsChanged:(NSNotification*)notification;
- (void)answerVoiceOverChanged;
- (void)stopObservingVoiceOver;
- (void)answerSystemColoursChanged:(NSNotification*)notification;
- (void)answerApplicationActivityChanged:(NSNotification*)notification;
- (void)answerViewDidChangeEffectiveAppearance;
- (void)answerScreenParametersChanged:(NSNotification*)notification;
- (void)answerViewDidMoveToWindow;
// newWindow is nil when the view leaves its window.
- (void)answerViewWillMoveToWindow:(nullable NSWindow*)newWindow;
- (void)answerDealloc;
- (void)answerSetFrameSize:(NSSize)newSize;
- (void)answerUpdateTrackingAreas;
// Declares the window's backing store sRGB, the raster's own space, and
// tags the view's images with the window's own colour space object, so
// that Core Graphics and Core Animation copy them into the backing and the
// layers instead of converting each to the screen's profile on the CPU
// (b77: vImage conversion under the band layers' and the copy path's
// images). The window server matches the window to the display.
- (void)adoptWindowColorSpace;

@end

// Damage collection, the display link, posted work and the wake timer
// (macos_view_scheduling.mm).
@interface GUIFormsView (Scheduling)
- (void)collectDamage;
- (void)collectDamageForTurn:(gui_forms::detail::FrameTurn)turn;
- (void)takeScrollCopies;
- (void)armWakeTimer;
- (void)startDisplayLinkIfNeeded;
- (void)stopDisplayLink;
- (void)restDisplayLink;
- (void)reportDisplayTiming;
- (void)setDisplayTraceEnabled:(BOOL)enabled;
- (MacDisplayLinkTrace)displayTraceSnapshot;
- (void)answerDisplayLinkTick;
- (void)answerDrainPostedWork;
// The first-frame show (macos_view_scheduling.mm; first_frame_show.hpp).
// Sets the gate's ceiling; zero turns it off (no window asks for that).
- (void)setFirstFrameShowCeiling:(gui_forms::FrameInterval)ceiling;
// Asks for the window to be shown: at once when the gate says so (a frame
// already presented, a window shown before, a zero ceiling), else after
// the model's first frame is painted and presented while the window is off
// screen, or at the ceiling. `parent`, when not nil, is the owner the
// window is attached to as a child as it is shown.
- (void)requestFirstShowTakingKey:(BOOL)takesKey
                       activating:(BOOL)activates
                           parent:(NSWindow* _Nullable)parent;
// The window is hidden (or closing) before its show: the wait ends, the
// window is never ordered front by it, and the model is told it is
// occluded again. Nothing when no wait is under way.
- (void)cancelFirstShow;
// A frame was presented (drawRetainedRect:): reported to the gate.
- (void)noteFramePresentedForFirstShow;
// Performs a show the gate returned and the view has not performed.
- (void)performDueFirstShow;
- (gui_forms::FirstFrameShowSnapshot)firstShowSnapshot;
// Draws the hidden window now (displayIfNeeded), marking the draw as the
// view's own, so that a present inside it leaves the show to the caller.
- (void)displayAwaitingFirstShow;
// Marks the show due and posts its performance (performDueFirstShow).
- (void)postFirstShow;
// The gate's force_paint (first_frame_show.hpp): the ceiling passed without
// a first frame. Posts performForcedFirstPaint.
- (void)postForcedFirstPaint;
// Paints one complete frame of the hidden window at once, then shows the
// window with it, or without a frame when the paint presents nothing
// (logged: first_frame_show_log.hpp).
- (void)performForcedFirstPaint;
@end

// The retained draw and its presentation, the invalidation overlay and frame
// capture (macos_view_drawing.mm).
@interface GUIFormsView (Drawing)
- (void)installFrameCapturePath:(std::string)path;
// The band's and the focus ring's layers (_bandLayers): composes again each
// area that moved or meets one of `areas` (logical; `all` for every area)
// from the raster, and sets it as its layer's contents. Hides them while
// nothing is composed at present time or the raster holds nothing.
- (void)presentBandLayers:(BOOL)all areas:(std::span<const GFRect>)areas;
- (void)hideBandLayers;
// A strip buffer of at least `size` bytes, free of any image, lent (its
// owners counted) to the image about to be made from it.
- (gui_forms::host::macos::MacBandStripBuffer*)lendBandStripBuffer:(std::size_t)size;
// Releases the view's hold on the strip buffers (dealloc).
- (void)releaseBandStripBuffers;
// The draw trace (MacDrawTrace), a private probe: enabling starts an empty
// trace that captures frames into `directory` (empty for none), one every
// `stride` presented frames, at most `limit`; disabling drops it. Reading
// copies its records into `records` (cleared first) and returns whether
// the bounded trace overflowed.
- (void)setDrawTraceEnabled:(BOOL)enabled
           captureDirectory:(std::string)directory
                     stride:(std::size_t)stride
                      limit:(std::size_t)limit;
- (BOOL)readDrawTrace:(std::vector<MacDrawRecord>&)records;
- (void)recordDrawTrace:(NSRect)dirtyRect
                started:(std::chrono::steady_clock::time_point)started
           presentation:(BOOL)presented
               duration:(std::uint64_t)durationNanoseconds;
- (BOOL)frameCaptureSaved;
- (void)completeFrameCaptureIfDue:(NSRect)dirtyRect presented:(BOOL)presented;
- (void)drawRetainedRect:(NSRect)dirtyRect;
// The copy path's draw (MacViewCopyPath::copy): `pixels`, laid out as the
// raster, drawn at `presentationSize` points into the current AppKit
// context with the CG setup, draw and release phases recorded. Returns
// whether the image was drawn; `copyNanoseconds` is the draw's duration.
- (BOOL)copyFramePixels:(const void*)pixels
       presentationSize:(GFSize)presentationSize
        copyNanoseconds:(std::uint64_t&)copyNanoseconds;
// The view's presentation shim, made on first use (macos_presentation.hpp).
- (gui_forms::host::presentation::PresentationShim&)presenter;
- (void)armInvalidationOverlayTimer;
- (void)stopInvalidationOverlayTimer;
- (void)armFocusRingTimer;
- (void)stopFocusRingTimer;
// The timer's tick: takes the pulse's step and shows the areas it returns
// through the ring's layers.
- (void)stepFocusRing;
- (void)answerInvalidationOverlayTick;
@end

// Pointer, keyboard, text input and drag destination (macos_view_input.mm).
@interface GUIFormsView (Input)
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
// Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).
// sender may be nil (AppKit's draggingExited: allows it); its fields then read as zero.
- (DragEvent)dragEventFor:(nullable id<NSDraggingInfo>)sender action:(DragAction)action;
#endif
// macOS's own keyboard context request (owner's ruling, 2026-11-08): the
// accessibility show-menu action (NSAccessibilityShowMenuAction, VoiceOver
// VO+Shift+M) on an element with no menu of its own, reported to the
// window as a keyboard HostContextRequestEvent after the element's control
// took focus. Returns whether a control handled it.
- (BOOL)dispatchKeyboardContextRequest;
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
- (NSDragOperation)answerDraggingEntered:(id<NSDraggingInfo>)sender;
- (NSDragOperation)answerDraggingUpdated:(id<NSDraggingInfo>)sender;
- (void)answerDraggingExited:(nullable id<NSDraggingInfo>)sender;
- (BOOL)answerPrepareForDragOperation:(id<NSDraggingInfo>)sender;
- (BOOL)answerPerformDragOperation:(id<NSDraggingInfo>)sender;
#endif
- (void)answerCursorUpdate:(NSEvent*)event;
- (void)answerMouseExited:(NSEvent*)event;
- (void)answerMouseDown:(NSEvent*)event;
- (void)answerMouseUp:(NSEvent*)event;
- (void)answerRightMouseDown:(NSEvent*)event;
- (nullable NSMenu*)answerMenuForEvent:(NSEvent*)event;
- (void)answerRightMouseUp:(NSEvent*)event;
- (void)answerOtherMouseDown:(NSEvent*)event;
- (void)answerOtherMouseUp:(NSEvent*)event;
- (void)answerMouseMoved:(NSEvent*)event;
- (void)answerMouseDragged:(NSEvent*)event;
- (void)answerRightMouseDragged:(NSEvent*)event;
- (void)answerOtherMouseDragged:(NSEvent*)event;
- (void)answerScrollWheel:(NSEvent*)event;
// The touchpad gestures (gesture_events.hpp): a pinch, a two-finger turn
// and a two-finger double tap, each dispatched as a GestureEvent.
- (void)answerMagnifyWithEvent:(NSEvent*)event;
- (void)answerRotateWithEvent:(NSEvent*)event;
- (void)answerSmartMagnifyWithEvent:(NSEvent*)event;
- (void)answerKeyDown:(NSEvent*)event;
- (void)answerKeyUp:(NSEvent*)event;
- (void)answerFlagsChanged:(NSEvent*)event;
- (void)answerInsertText:(id)string replacementRange:(NSRange)replacementRange;
- (void)answerSetMarkedText:(id)string selectedRange:(NSRange)selectedRange replacementRange:(NSRange)replacementRange;
- (void)answerUnmarkText;
- (void)answerAbandonMarkedText;
- (BOOL)answerHasMarkedText;
- (NSRange)answerMarkedRange;
- (NSRange)answerSelectedRange;
- (nullable NSAttributedString*)answerAttributedSubstringForProposedRange:(NSRange)range
        actualRange:(nullable NSRangePointer)actualRange;
- (NSArray<NSAttributedStringKey>*)answerValidAttributesForMarkedText;
- (NSRect)answerFirstRectForCharacterRange:(NSRange)range actualRange:(nullable NSRangePointer)actualRange;
- (void)answerDoCommandBySelector:(SEL)selector;
// Touch screen and pen contacts (macos_touch_source.hpp), touch kept
// apart from the mouse. The touch source sends each contact routed to
// this view (a pen's hover goes to the view under it), at `point` in
// screen points (unread for a lost contact); the view runs the
// shared touch rules (touch_contact_rules.hpp) on it and dispatches what
// they return, as the Linux and Windows hosts do: pointer events on the
// contact's own pointer, the gesture, the hold ring, the context request.
// A window a modal session disables drops them (a ring shown still
// closes); the rules follow the contacts regardless.
- (void)receiveTouchContact:(const gui_forms::host::touch_detail::TouchDigitizerSample&)contact
                screenPoint:(NSPoint)point
                  timestamp:(std::uint64_t)nanoseconds;
// The hold wake came (the timer receiveTouchContact: armed).
- (void)answerTouchHoldElapsed;
// Registers the view as a touch surface once it is in a window; shown
// (refreshOcclusion), it may open the process's touch source.
- (void)registerTouchSurface;
// Withdraws the view as a touch surface: the contacts it follows end as
// lost (a pressed button released, a pan cancelled, the ring closed) and
// the hold wake stops.
- (void)withdrawTouchSurface;
// Withdraws it without dispatching anything (the view is going away).
- (void)forgetTouchSurface;
// Whether a mouse event is not mouse input now: a touch or pen contact's
// echo, or held by the touch source until it knows (touch_echoes_mouse_event).
- (BOOL)mouseEventEchoesTouch:(NSEvent*)event;
// Its answer, behind the fail-fast boundary mouseEventEchoesTouch: keeps.
- (BOOL)answerMouseEventEchoesTouch:(NSEvent*)event;
// A mouse event the touch source held and then found to be the mouse's:
// delivered as AppKit would have, without being judged again.
- (void)replayHeldMouseEvent:(NSEvent*)event;
@end

// The view's own accessibility element and the semantic queries its
// published elements make (macos_view_accessibility.mm).
@interface GUIFormsView (Accessibility)
- (NSRect)answerAccessibilityFrame;
- (NSString*)answerAccessibilityLabel;
- (NSArray*)answerAccessibilityChildren;
- (NSArray*)answerAccessibilityChildrenInNavigationOrder;
- (NSArray*)answerAccessibilityVisibleChildren;
// The focused element of the published tree (rebuilt first when stale), or
// the view itself when no node holds focus.
- (id)answerAccessibilityFocusedUIElement;
// Whether an accessibility client has read the published tree: the
// elements are kept from then on, and a semantic change rebuilds the tree
// at once so its focus, selection and value changes are posted. This and
// recordAccessibilityNotificationsInto: are the library's own calls, named
// outside AppKit's accessibility* selectors: AppKit never sends them, so
// they are not native entries (tools/check_native_boundaries.py).
- (BOOL)semanticTreePublished;
// Posts the notifications one rebuild of the published tree owes
// (MacAccessibilityChanges) and records the focused element.
- (void)postAccessibilityChanges:(const MacAccessibilityChanges&)changes;
// Posts `name` for `element` (this view or one of its elements), appending
// it to the notification log first when one is installed.
- (void)postAccessibilityNotification:(NSAccessibilityNotificationName)name element:(id)element;
// Installs (or, with nil, removes) the notification log: a test's private
// probe of what VoiceOver is told, read on the main thread.
- (void)recordAccessibilityNotificationsInto:(nullable NSMutableArray<NSArray*>*)log;
- (NSRect)answerAccessibilityFrameForSemanticBounds:(GFRect)bounds;
// Performs `action` on a published node named as the shared routing API
// names it: the runtime identity of its control and, for a virtual child,
// the child's stable identity (empty for the control's own node). A virtual
// child with no exposed control above it (control 0) is named by its stable
// identity alone.
- (BOOL)performSemanticAction:(SemanticAction)action
                      control:(std::uint64_t)control
                 virtualChild:(const std::string&)virtualChild
                     stableId:(const std::string&)stableId
                        value:(nullable NSString*)value;
- (nullable id)semanticAccessibilityElementForStableId:(nullable NSString*)stableId;
// The text queries of owner decision A-T1 for the control `control`
// (Window::semantic_text_layout and Window::set_semantic_text_selection).
// Each returns NO when the window has gone or the control refuses.
- (BOOL)readSemanticTextLayout:(std::uint64_t)control layout:(SemanticTextLayout&)layout;
- (BOOL)selectSemanticText:(std::uint64_t)control selection:(SemanticTextSelection)selection;
// The window's accessibility tree key now (read_accessibility_tree_key);
// NO when the window has gone.
- (BOOL)readAccessibilityTreeKey:(MacAccessibilityTreeKey&)key;
// A point in screen coordinates (AppKit's, origin at the bottom left) in
// the view's semantic coordinates.
- (NSPoint)semanticPointForScreenPoint:(NSPoint)point;
@end

// The metrics and host JSON a run prints and snapshots, and the private CPU
// attribution and causal wake trace (macos_view_diagnostics.mm).
@interface GUIFormsView (Diagnostics)
- (std::string)metricsJSON;
- (std::string)hostJSON;
- (BOOL)setCpuAttributionEnabled:(const BOOL)enabled;
- (std::array<std::uint64_t, 13>)cpuAttributionSnapshot;
- (MacCausalSnapshot)cpuCausalTraceSnapshot;
@end

NS_ASSUME_NONNULL_END

// Link anchors. A static archive member is linked only when something
// references one of its symbols, and an object file that holds only an
// Objective-C category defines none a program refers to by name: a
// program linking libgui_forms_host_macos.a directly would get
// GUIFormsView without these categories and fail with an unrecognized
// selector at run time. Each category unit defines its empty anchor, and
// link_view_categories (macos_view.mm, the primary implementation, which
// every program using GUIFormsView links) references all of them, so the
// categories always come with the class. No linker flag (-ObjC,
// -force_load) is needed. A new category unit adds its anchor here.
namespace gui_forms::host::macos {
void gui_forms_macos_view_scheduling_anchor() noexcept;
void gui_forms_macos_view_drawing_anchor() noexcept;
void gui_forms_macos_view_input_anchor() noexcept;
void gui_forms_macos_view_accessibility_anchor() noexcept;
void gui_forms_macos_view_diagnostics_anchor() noexcept;
// References every anchor above; external so the compiler keeps it and
// its references. Never needs to be called.
void link_view_categories() noexcept;
} // namespace gui_forms::host::macos
