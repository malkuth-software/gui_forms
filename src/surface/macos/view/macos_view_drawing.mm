// GUIFormsView (Drawing): the retained draw AppKit asks for in drawRect:
// and its presentation, the live surfaces' presentation reports, the
// invalidation overlay and frame capture.
//
// drawRetainedRect: is the main sequence. It runs five stages in order, each
// a method below: prepareRasterForDraw: sizes the raster to the view;
// decideDrawReuse: decides what the raster still holds and what this draw
// owes (MacDrawPlan); paintFrame:started: paints the owed damage and the live
// frames into the raster; presentFrame:... copies the raster to AppKit's
// context and settles what the presentation validated; recordDrawMetrics:...
// reports what was copied (stage DP).

#include "macos_view.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "stxlib/rounding.hpp"
#include "../../../host/draw/draw_reentry_guard.hpp"
#include "../application/macos_main_work.hpp"
#include "../application/macos_values.hpp"

// NSTimer retains its target: this proxy observes the view weakly, so the
// invalidation overlay's fade timer and the focus ring's timer cannot keep a
// closed window's view alive, and a tick after the view is gone stops the
// timer.
@interface GUIFormsOverlayTimerTarget : NSObject {
    __weak GUIFormsView* _view;
}
- (instancetype)initWithView:(GUIFormsView*)view;
- (void)tick:(NSTimer*)sender;
- (void)focusRingTick:(NSTimer*)sender;
// The bodies of this class's native entries (the AppKit overrides and
// targets below): each entry calls its answer through the fail-fast
// boundary (call_failing_fast).
- (void)answerTick:(NSTimer*)sender;
- (void)answerFocusRingTick:(NSTimer*)sender;
@end

namespace {
// The named targets the fail-fast boundary (call_failing_fast) calls for
// GUIFormsOverlayTimerTarget's native entries: each sends the entry's answer message.
void run_overlay_timer_tick(GUIFormsOverlayTimerTarget* object, NSTimer* sender) {
    [object answerTick:sender];
}

void run_focus_ring_timer_tick(GUIFormsOverlayTimerTarget* object, NSTimer* sender) {
    [object answerFocusRingTick:sender];
}

#if !defined(GUI_FORMS_HIGH_INTEGRITY)
// The front raster as a PNG (frame files and the frame capture): through the
// raster's own encoder, or, while the window composes its outer band or its
// focus ring at present time (owner ruling, 2026-12-04), with them composed
// over a copy, as presentFrame:... showed it.
std::vector<std::byte> encode_presented_raster(gui_forms::Window* model, const SkiaRaster& raster, double scale) {
    if (model == nullptr || !(*model).composes_at_present() || raster.pixels() == nullptr || raster.pixel_width() == 0U ||
        raster.pixel_height() == 0U) {
        return raster.encode_png();
    }
    gui_forms::image::PngEncodeInput input{};
    input.width = raster.pixel_width();
    input.height = raster.pixel_height();
    input.row_bytes = raster.row_bytes();
    input.pixels = std::span<const std::byte>(static_cast<const std::byte*>(raster.pixels()), raster.byte_size());
    input.order = gui_forms::image::PngChannelOrder::bgra;
    input.alpha = gui_forms::image::PngSourceAlpha::premultiplied;
    return gui_forms::host::detail::encode_presented_frame(*model, scale, input);
}
#endif
} // namespace

@implementation GUIFormsOverlayTimerTarget
- (instancetype)initWithView:(GUIFormsView*)view {
    self = [super init];
    if (self != nil) {
        _view = view;
    }
    return self;
}
- (void)tick:(NSTimer*)sender {
    gui_forms::detail::call_failing_fast("macos.overlay_timer.tick:", &run_overlay_timer_tick, self, sender);
}

- (void)answerTick:(NSTimer*)sender {
    GUIFormsView* view = _view;
    if (view == nil) {
        [sender invalidate];
        return;
    }
    [view invalidationOverlayTick];
}

- (void)focusRingTick:(NSTimer*)sender {
    gui_forms::detail::call_failing_fast("macos.focus_ring_timer.tick:", &run_focus_ring_timer_tick, self, sender);
}

- (void)answerFocusRingTick:(NSTimer*)sender {
    GUIFormsView* view = _view;
    if (view == nil) {
        [sender invalidate];
        return;
    }
    [view stepFocusRing];
}
@end

namespace gui_forms::host::macos {

// The view's extent for one draw (prepareRasterForDraw:).
struct MacDrawExtent final {
    double scale{1.0};
    GFSize logical_size{};
    // AppKit's dirty rectangle, in view coordinates.
    GFRect native_damage{};
};

// What one draw reuses and owes (decideDrawReuse:), read by the stages
// after it. The live presentations' frames, regions and the damage the draw
// paints are the view's own storage (_liveFrames, _liveRegions,
// _pendingDamage); this record carries the decisions about them.
struct MacDrawPlan final {
    MacDrawExtent extent{};
    // The raster still holds the last presentation and the window is
    // visible: AppKit's rectangles are copies outside the owed damage.
    bool reusable_raster{false};
    // Nothing owed and no live frame: the draw paints nothing and copies the
    // raster as it stands.
    bool copy_only{false};
    // Nothing retained is owed: only live frames change pixels.
    bool live_only{false};
    // A live region was narrowed to its frame's damage.
    bool narrowed_any{false};
    // A presentation region was taken from a live surface.
    bool regions_taken{false};
    // The rectangles AppKit is drawing (getRectsBeingDrawn:count:). AppKit
    // owns them; they stay valid until drawRect: returns.
    const NSRect* drawn_rects{nullptr};
    NSInteger drawn_count{0};
#if defined(GUI_FORMS_PREPARED_TEXT)
    // The receipt of the front the raster presented before this draw.
    PaintReceipt previous_receipt{};
#endif
};

// What paintFrame:started: left for presentation.
struct MacPaintedFrame final {
    // The model's receipt for the retained paint; none when nothing retained
    // was painted, the frame was not begun or the candidate was aborted.
    stxlib::Optional<PaintReceipt> receipt{};
    bool live_draws_succeeded{true};
#if defined(GUI_FORMS_PREPARED_TEXT)
    // The prepared candidate became the front.
    bool committed{false};
#endif
};

// What presentFrame:... copied (stage DP).
struct MacPresentedFrame final {
    bool presented{false};
    // Presented with its live frames committed: each surface shown has been
    // told the generation it showed.
    bool live_presented{false};
    // The CGContextDrawImage copy.
    std::uint64_t copy_nanoseconds{0};
    // From the start of drawRetainedRect: to the end of the copy.
    std::uint64_t elapsed_nanoseconds{0};
};

} // namespace gui_forms::host::macos

using gui_forms::host::macos::MacDrawExtent;
using gui_forms::host::macos::MacDrawPlan;
using gui_forms::host::macos::MacPaintedFrame;
using gui_forms::host::macos::MacPresentedFrame;

namespace {

// A box of the copy path's draw, in device pixels of the raster.
struct PresentBox final {
    std::size_t left{};
    std::size_t top{};
    std::size_t width{};
    std::size_t height{};
};

// Adds `rect` (view points; the view is flipped, so it runs down the
// raster's rows) to `boxes` outward to whole device pixels. An unbounded
// rectangle stands for the whole raster: it replaces the boxes and ends the
// list (returns false).
bool add_present_box(const CGRect rect, const double scaleX, const double scaleY, const std::size_t fullWidth,
                     const std::size_t fullHeight, std::array<PresentBox, 8>& boxes, std::size_t& count) {
    if (CGRectIsNull(rect) || CGRectIsInfinite(rect)) {
        boxes[0] = PresentBox{0U, 0U, fullWidth, fullHeight};
        count = 1U;
        return false;
    }
    const double width = static_cast<double>(fullWidth);
    const double height = static_cast<double>(fullHeight);
    const double boxLeft = std::clamp(std::floor(CGRectGetMinX(rect) * scaleX), 0.0, width);
    const double boxTop = std::clamp(std::floor(CGRectGetMinY(rect) * scaleY), 0.0, height);
    const double boxRight = std::clamp(std::ceil(CGRectGetMaxX(rect) * scaleX), boxLeft, width);
    const double boxBottom = std::clamp(std::ceil(CGRectGetMaxY(rect) * scaleY), boxTop, height);
    if (boxRight > boxLeft && boxBottom > boxTop && count < boxes.size()) {
        const std::size_t left = static_cast<std::size_t>(boxLeft);
        const std::size_t top = static_cast<std::size_t>(boxTop);
        boxes[count] = PresentBox{left, top, static_cast<std::size_t>(boxRight) - left,
                                  static_cast<std::size_t>(boxBottom) - top};
        ++count;
    }
    return true;
}

// Core Animation is done with a strip image's bytes: the buffer may be lent
// again, and is freed when the view has gone. Any thread.
void release_band_strip(void* info, const void*, std::size_t) {
    gui_forms::host::macos::MacBandStripBuffer* const buffer =
        static_cast<gui_forms::host::macos::MacBandStripBuffer*>(info);
    (*buffer).lent.store(false, std::memory_order_release);
    if ((*buffer).owners.fetch_sub(1U, std::memory_order_acq_rel) == 1U) {
        delete buffer;
    }
}

} // namespace

@implementation GUIFormsView (Drawing)

- (void)drawRetainedRect:(NSRect)dirtyRect {
    if (!_model) {
        return;
    }
    // A nested event loop inside the draw would replace the lists this draw
    // indexes (audit M4): the second entry fails fast.
    const gui_forms::host::DrawReentryGuard reentry(_drawing, "macos.draw_retained_rect");
    // The requests this draw answers; those made from here on (inside the
    // draw) are the next draw's.
    _drawRequested = _displayRequested;
    _drawRequestedCount = _displayRequestedCount;
    _drawRequestedWhole = _displayRequestedWhole;
    _displayRequestedCount = 0U;
    _displayRequestedWhole = NO;
    std::optional<MacCpuScope> cpuScope{};
    if (_cpuAttribution.enabled) {
        cpuScope.emplace(_cpuAttribution, 0U);
    }
    const std::chrono::steady_clock::time_point started =
        std::chrono::steady_clock::now();
    if (_causalTrace && (*_causalTrace).enabled) {
        (*_causalTrace).record_draw_entry(started);
    }
    const MacDrawExtent extent = [self prepareRasterForDraw:dirtyRect];
    const MacDrawPlan plan = [self decideDrawReuse:extent];
    const MacPaintedFrame painted = [self paintFrame:plan started:started];
    const MacPresentedFrame presentation = [self presentFrame:dirtyRect
                                                         plan:plan
                                                      painted:painted
                                                      started:started];
    [self recordDrawMetrics:plan painted:painted presentation:presentation];
    if (_drawTrace) {
        [self recordDrawTrace:dirtyRect
                      started:started
                 presentation:presentation.presented ? YES : NO
                     duration:presentation.elapsed_nanoseconds];
    }
    // The band's and the focus ring's layers show the raster beneath them:
    // a draw that reached one composes it again, so new content and the ring
    // over it reach the screen together. All of them the first time, and one
    // whose place changed.
    if (presentation.presented && (*_model).composes_at_present()) {
        const NSRect* drawnRects = nullptr;
        NSInteger drawnCount = 0;
        [self getRectsBeingDrawn:&drawnRects count:&drawnCount];
        std::array<GFRect, 8> drawnAreas{};
        std::size_t areaCount = 0U;
        const bool listed = drawnRects != nullptr && drawnCount > 0 &&
                            static_cast<std::size_t>(drawnCount) <= drawnAreas.size();
        if (listed) {
            for (NSInteger index = 0; index < drawnCount; ++index) {
                const NSRect rect = drawnRects[index];
                drawnAreas[areaCount] = GFRect{rect.origin.x, rect.origin.y, rect.size.width, rect.size.height};
                ++areaCount;
            }
        } else {
            drawnAreas[0] = GFRect{dirtyRect.origin.x, dirtyRect.origin.y, dirtyRect.size.width, dirtyRect.size.height};
            areaCount = 1U;
        }
        [self presentBandLayers:NO areas:std::span<const GFRect>(drawnAreas.data(), areaCount)];
    } else if (_bandLayersShown == YES && !(*_model).composes_at_present()) {
        [self hideBandLayers];
    }
    // The window's draw trace (MCP inspect "draw"): AppKit's dirty
    // rectangle, the rectangles it is drawing and the draw's duration.
    if ((*_model).draw_traced()) {
        gui_forms::DrawTraceDraw traced{};
        traced.kind = gui_forms::DrawTraceDrawKind::platform_paint;
        traced.started = started;
        traced.bounds = GFRect{dirtyRect.origin.x, dirtyRect.origin.y, dirtyRect.size.width, dirtyRect.size.height};
        const NSRect* tracedRects = nullptr;
        NSInteger tracedCount = 0;
        [self getRectsBeingDrawn:&tracedRects count:&tracedCount];
        for (NSInteger index = 0; index < tracedCount; ++index) {
            const NSRect rect = tracedRects[index];
            traced.rectangles.push_back(GFRect{rect.origin.x, rect.origin.y, rect.size.width, rect.size.height});
        }
        traced.duration_nanoseconds = presentation.elapsed_nanoseconds;
        traced.presented = presentation.presented;
        (*_model).note_draw(traced);
    }
    [self completeFrameCaptureIfDue:dirtyRect
                          presented:(presentation.presented && painted.receipt.present()) ? YES : NO];
    // The first-frame show (first_frame_show.hpp): a presented frame
    // releases a window waiting off screen. The show itself is never
    // performed inside this draw (noteFramePresentedForFirstShow).
    if (presentation.presented) {
        [self noteFramePresentedForFirstShow];
    }
    // Do not collect the next model invalidation from inside AppKit's paint
    // transaction. setNeedsDisplayInRect: may leave the view dirty without
    // enqueueing a second draw when invoked synchronously by drawRect:, which
    // lets animation callbacks advance while the last raster remains frozen.
    // The retained deadline source owns the next poll; arm it after presenting
    // and collect damage from its main-queue callback.
    [self armWakeTimer];
    if (_cpuAttribution.enabled) {
        const std::array<double, 4> extents{
            _lastNativeDirtyArea, _lastFrameDamageBoundsArea,
            _lastCGDestinationArea, _lastCGClipBoundsArea};
        const std::uint64_t wallNs = host_now_nanoseconds();
        _cpuAttribution.record_draw(wallNs, extents, _lastCGSourceBytes);
    }
    if (_causalTrace && (*_causalTrace).enabled) {
        (*_causalTrace).record_draw_exit(gui_forms::FrameClock::now());
    }
}

// The view's extent for this draw. Clears the last draw's extents, and
// resizes the ordinary raster to the view.
- (MacDrawExtent)prepareRasterForDraw:(NSRect)dirtyRect {
    MacDrawExtent extent{};
    extent.scale = self.window == nil ? 1.0 : self.window.backingScaleFactor;
    extent.logical_size = GFSize{self.bounds.size.width, self.bounds.size.height};
    _lastNativeDirtyArea = std::max(0.0, dirtyRect.size.width) *
        std::max(0.0, dirtyRect.size.height);
    _lastFrameDamageBoundsArea = 0.0;
    _lastCGDestinationArea = 0.0;
    _lastCGClipBoundsArea = 0.0;
    _lastCGSourceBytes = 0U;
#if !defined(GUI_FORMS_PREPARED_TEXT)
    // At an unchanged scale the raster keeps its pixels where the old and
    // new extents overlap, and the window damaged what the resize exposed
    // (Window::resize); otherwise it starts clear and is painted whole.
    if (_raster.resize(extent.logical_size, extent.scale) && !_raster.carried_on_resize()) {
        _rasterHasContent = NO;
        _pendingDamage.add(GFRect{0.0, 0.0, extent.logical_size.width, extent.logical_size.height});
    }
#endif
    extent.native_damage = GFRect{dirtyRect.origin.x, dirtyRect.origin.y,
                                  dirtyRect.size.width, dirtyRect.size.height};
    return extent;
}

// Decides what the raster still holds and what this draw owes: drops scroll
// copies a raster that lost its presentation cannot apply, acquires the live
// frames and their regions (_liveFrames, _liveFrameSources, _liveRegions,
// _opaqueLiveClips), and gathers the retained damage into _pendingDamage.
- (MacDrawPlan)decideDrawReuse:(const MacDrawExtent&)extent {
    const double scale = extent.scale;
    const GFSize logicalSize = extent.logical_size;
    const GFRect nativeDamage = extent.native_damage;
    MacDrawPlan plan{};
    plan.extent = extent;
    const gui_forms::PaintLeaseSnapshot drawLease = (*_model).paint_lease_snapshot();
    gui_forms::detail::FrontReuse reuse{};
    reuse.raster_has_content = _rasterHasContent == YES;
#if defined(GUI_FORMS_PREPARED_TEXT)
    reuse.front_matches_extent = _raster.prepared_front_matches(logicalSize, scale);
    plan.previous_receipt = _raster.prepared_front_receipt();
#else
    // The ordinary raster was resized to the view above (keeping the pixels
    // it carried, if any).
    static_cast<void>(logicalSize);
    reuse.front_matches_extent = true;
#endif
    reuse.front_surface_epoch = _frontSurfaceEpoch;
    reuse.surface_epoch = drawLease.surface_epoch;
    reuse.lease_clean = drawLease.state == gui_forms::PaintLeaseState::clean;
    reuse.live_region_lost = _liveRegionLost == YES;
    // The raster still holds the last presentation, at this size and scale,
    // in the model's current surface epoch.
    const bool frontHeld = gui_forms::detail::front_held(reuse);
    const bool reusableRaster = frontHeld && _hostOccluded == NO;
    // Scroll copies move pixels of a raster that still holds the last
    // presentation; otherwise their clips are repainted.
    if (!reusableRaster && !_pendingCopies.empty()) {
        for (const gui_forms::ScrollCopy& copy : _pendingCopies) {
            _pendingDamage.add(copy.clip);
        }
        _pendingCopies.clear();
    }
    const bool copiesPending = !_pendingCopies.empty();
    // While hidden the model declines to paint. AppKit's rectangles then ask
    // for a copy (an exposure or a snapshot); kept as retained damage, they
    // would be repainted by the first visible frame. Live frames still
    // compose while hidden, so a pending one keeps the ordinary path.
    const bool occludedCopy = frontHeld && _hostOccluded == YES && _pendingLivePresentations.empty();
    // Copying only a presentation region needs a raster that still holds the
    // previous presentation of that placement.
    // A scroll copy can move a live surface's previous pixels: copy whole clips.
    const bool regionsUsable = reusableRaster && _liveRegionLost == NO && !copiesPending;
    _liveFrames.clear();
    _opaqueLiveClips.clear();
    _liveFrameSources.clear();
    _liveRegions.clear();
    _liveFrames.reserve(_pendingLivePresentations.size());
    _opaqueLiveClips.reserve(_pendingLivePresentations.size());
    _liveFrameSources.reserve(_pendingLivePresentations.size());
    _liveRegions.reserve(_pendingLivePresentations.size());
    bool regionsTaken{false};
    bool narrowedAny{false};
    // The rectangles this flush draws: a live frame whose changed region
    // they do not cover whole is not shown in it (see below).
    const NSRect* flushedRects = nullptr;
    NSInteger flushedCount = 0;
    [self getRectsBeingDrawn:&flushedRects count:&flushedCount];
    _flushedRects.clear();
    for (NSInteger index = 0; index < flushedCount; ++index) {
        const NSRect rect = flushedRects[index];
        _flushedRects.push_back(GFRect{rect.origin.x, rect.origin.y, rect.size.width, rect.size.height});
    }
    if (flushedCount == 0) {
        _flushedRects.push_back(nativeDamage);
    }
    for (std::size_t index = 0; index < _pendingLivePresentations.size(); ++index) {
        const LiveSurfacePresentation& update = _pendingLivePresentations[index];
        // Overlay fragments of one surface share one frame and its one region.
        std::size_t source = index;
        for (std::size_t earlier = 0; earlier < index; ++earlier) {
            if (_pendingLivePresentations[earlier].surface == update.surface) {
                source = _liveFrameSources[earlier];
                break;
            }
        }
        gui_forms::LiveSurfaceFrame frame{};
        if (source == index && update.surface) {
            // Takes the frame and clears its invalid region in one step.
            frame = (*update.surface).acquire_for_presentation((__bridge const void*)self);
            if (frame) {
                regionsTaken = true;
            }
        }
        const gui_forms::LiveSurfaceFrame& drawn = source == index ? frame : _liveFrames[source];
        GFRect region = update.clip;
        if (regionsUsable && update.damage_limited && drawn && drawn.opaque()) {
            // Outside the region the frame equals what this raster holds.
            const GFRect changed = gui_forms::detail::live_damage_in_window(
                drawn.damage(), update.destination, drawn.width(), drawn.height(), scale);
            region = update.copy_region(changed);
            narrowedAny = true;
            // The display link requested the folded damage it saw; a
            // publication that landed since, or a draw AppKit asked for on its
            // own, can reach outside this flush. Copying the frame there would
            // show it inside the flush beside the last frame outside it, one
            // present carrying two frames. The frame this fragment took is
            // given back instead (decline_presentation) and its whole region
            // requested for the next flush, which shows it, or a newer one,
            // whole; the raster keeps the frame it shows.
            // Judged once, by the fragment that took the frame, over every
            // fragment of its surface (overlay fragments share one frame).
            if (source == index) {
                const std::span<const GFRect> flushRects(_flushedRects.data(), _flushedRects.size());
                bool flushed = true;
                for (std::size_t later = index; later < _pendingLivePresentations.size(); ++later) {
                    const LiveSurfacePresentation& fragment = _pendingLivePresentations[later];
                    if (fragment.surface != update.surface) {
                        continue;
                    }
                    const GFRect share = fragment.copy_region(changed);
                    flushed = flushed && gui_forms::detail::live_region_flushed(share, flushRects);
                }
                if (!flushed) {
                    (*update.surface).decline_presentation((__bridge const void*)self, frame);
                    frame = gui_forms::LiveSurfaceFrame{};
                    const GFRect whole = gui_forms::detail::align_damage_outward(
                        GFRect::intersection(update.destination, changed), scale);
                    [self setNeedsDisplayInRect:NSMakeRect(whole.x, whole.y, whole.width, whole.height)];
                    region = GFRect{};
                }
            }
        }
        if (drawn && drawn.opaque()) {
            const GFRect covered = gui_forms::detail::opaque_live_clip(
                GFRect::intersection(update.clip, update.destination), scale);
            if (!covered.empty()) {
                _opaqueLiveClips.push_back(covered);
            }
        }
        _liveFrameSources.push_back(source);
        _liveRegions.push_back(region);
        _liveFrames.push_back(std::move(frame));
    }
    // Use the rectangles AppKit is drawing, not their bounding box. Live
    // fragments around an overlay leave only the overlay's share to retained
    // painting; a bounding box would repaint the whole surface beneath it.
    const NSRect* drawnRects = nullptr;
    NSInteger drawnCount = 0;
    [self getRectsBeingDrawn:&drawnRects count:&drawnCount];
    _uncoveredDamage.clear();
    for (NSInteger index = 0; index < drawnCount && !occludedCopy; ++index) {
        const NSRect rect = drawnRects[index];
        const GFRect dirty{rect.origin.x, rect.origin.y, rect.size.width, rect.size.height};
        if (reusableRaster) {
            gui_forms::detail::append_uncovered_live_damage(dirty, scale, _opaqueLiveClips, _uncoveredDamage);
        } else {
            _uncoveredDamage.push_back(dirty);
        }
    }
    if (drawnCount == 0 && !occludedCopy) {
        _uncoveredDamage.push_back(nativeDamage);
    }
    // Nothing owed and no live frame: AppKit's request is a copy of the raster
    // as it stands, and this draw prepares and paints nothing. A resize, a
    // scale change, a reallocated backing or a discarded candidate fails the
    // predicate and repaints.
    // A draw the overlay's fade asked for presents the overlay again over
    // the front: it paints nothing, so it neither costs a paint nor records
    // the outlines it fades as fresh exposes.
    bool withinFade = !_overlayFadeAreas.empty() && !occludedCopy;
    for (NSInteger index = 0; index < drawnCount && withinFade; ++index) {
        const NSRect rect = drawnRects[index];
        const GFRect dirty{rect.origin.x, rect.origin.y, rect.size.width, rect.size.height};
        withinFade = gui_forms::detail::inside_overlay_fade(
            dirty, std::span<const GFRect>(_overlayFadeAreas.data(), _overlayFadeAreas.size()));
    }
    if (drawnCount == 0) {
        withinFade = withinFade &&
                     gui_forms::detail::inside_overlay_fade(
                         nativeDamage, std::span<const GFRect>(_overlayFadeAreas.data(), _overlayFadeAreas.size()));
    }
    const bool damagePending = !_pendingDamage.empty() || copiesPending;
    const bool livePending = !_pendingLivePresentations.empty();
    const bool copyOnly = gui_forms::detail::copy_only_draw(reuse, damagePending, livePending) ||
                          gui_forms::detail::overlay_fade_draw(reuse, damagePending, livePending, withinFade);
    // A fade draw that must paint after all (the front is not held) still
    // records no outline of its own: the window is told which areas the
    // fade asked for.
    if (withinFade && !copyOnly) {
        for (const GFRect area : _overlayFadeAreas) {
            (*_model).note_overlay_redraw(area);
        }
    }
    // Once the ticks have stopped, the last tick's areas have been drawn.
    _overlayFadeAnswered = YES;
    if (_overlayTimer == nil) {
        _overlayFadeAreas.clear();
    }
    if (copyOnly) {
        _uncoveredDamage.clear();
    }
    if (reusableRaster && !copyOnly) {
        // Paint the gathered set, not AppKit's coalesced request: outside the
        // model's damage (already in _pendingDamage) and the live surfaces,
        // the raster holds this frame's pixels, which AppKit copies unchanged.
        _liveDestinations.clear();
        for (const LiveSurfacePresentation& update : _pendingLivePresentations) {
            _liveDestinations.push_back(update.destination);
        }
        _liveExposure.clear();
        gui_forms::detail::append_within_live_destinations(_uncoveredDamage, _liveDestinations, _liveExposure);
        bool livePending{false};
        for (const GFRect region : _liveRegions) {
            if (!region.empty()) {
                livePending = true;
            }
        }
        // Live frames narrowed to nothing leave nothing to paint, and empty
        // frame damage would mean the whole raster (a prepared frame clears its
        // candidate). Keep AppKit's rectangles then, as the host did before.
        if (!_pendingDamage.empty() || !_liveExposure.empty() || livePending) {
            _uncoveredDamage.swap(_liveExposure);
        }
    }
    for (const GFRect rectangle : _uncoveredDamage) {
        _pendingDamage.add(rectangle);
    }
    const bool liveOnly = _pendingDamage.empty();
    if (narrowedAny && !liveOnly) {
        // Retained painting can reach beneath live clips; copy those pixels too.
        const GFRect retainedBounds = _pendingDamage.bounds();
        for (std::size_t index = 0; index < _liveRegions.size(); ++index) {
            const GFRect beneath = GFRect::intersection(
                _pendingLivePresentations[index].clip, retainedBounds);
            _liveRegions[index] = GFRect::united(_liveRegions[index], beneath);
        }
    }
    plan.reusable_raster = reusableRaster;
    plan.copy_only = copyOnly;
    plan.live_only = liveOnly;
    plan.narrowed_any = narrowedAny;
    plan.regions_taken = regionsTaken;
    plan.drawn_rects = drawnRects;
    plan.drawn_count = drawnCount;
    return plan;
}

// Begins the frame the plan owes (none for a copy-only draw), applies the
// pending scroll copies, paints the retained damage and the live frames into
// the raster and ends the frame; a prepared frame is committed or aborted.
// Records the raster prepare, retained paint and raster finish phases,
// measured from `started`.
- (MacPaintedFrame)paintFrame:(const MacDrawPlan&)plan
                      started:(std::chrono::steady_clock::time_point)started {
    const double scale = plan.extent.scale;
    const GFSize logicalSize = plan.extent.logical_size;
    const bool reusableRaster = plan.reusable_raster;
    bool liveOnly = plan.live_only;
    const bool narrowedAny = plan.narrowed_any;
    MacPaintedFrame painted{};
#if defined(GUI_FORMS_PREPARED_TEXT)
    const bool imagesReady = _raster.synchronize_images((*_model).image_resources());
#else
    static_cast<void>(scale);
    static_cast<void>(logicalSize);
    static_cast<void>(reusableRaster);
    static_cast<void>(_raster.synchronize_images((*_model).image_resources()));
#endif
    DamageRegion frameDamage = _pendingDamage;
    for (const GFRect region : _liveRegions) {
        frameDamage.add(region);
    }
    if (narrowedAny && frameDamage.empty()) {
        // Nothing changed, but empty frame damage means the whole raster.
        for (std::size_t index = 0; index < _liveRegions.size(); ++index) {
            _liveRegions[index] = _pendingLivePresentations[index].clip;
            frameDamage.add(_liveRegions[index]);
        }
    }
    // A copy-only draw begins no frame: the front is presented as it stands,
    // with no candidate, receipt or acknowledgement.
    bool frameReady{!plan.copy_only};
#if defined(GUI_FORMS_PREPARED_TEXT)
    gui_forms::PreparedTextStatus admission = gui_forms::PreparedTextStatus::success;
    if (frameReady) {
        admission = imagesReady
            ? _raster.begin_prepared_frame(logicalSize, scale, frameDamage)
            : gui_forms::PreparedTextStatus::resource_failure;
    }
    frameReady = frameReady && admission == gui_forms::PreparedTextStatus::success;
    if (frameReady) {
        // Admission clears the candidate instead of copying the presented
        // front when damage spans the raster (resize, revocation, full live
        // damage). Then live surfaces draw complete clips and retained
        // painting fills what they leave uncovered. Keep that damage until
        // this exact candidate reaches native presentation.
        const GFRect extent{0.0, 0.0, logicalSize.width, logicalSize.height};
        if (frameDamage.bounds().contains(extent)) {
            for (std::size_t index = 0; index < _liveRegions.size(); ++index) {
                _liveRegions[index] = _pendingLivePresentations[index].clip;
            }
            _uncoveredDamage.clear();
            if (reusableRaster) {
                gui_forms::detail::append_uncovered_live_damage(extent, scale, _opaqueLiveClips, _uncoveredDamage);
            } else {
                _uncoveredDamage.push_back(extent);
            }
            for (const GFRect rectangle : _uncoveredDamage) {
                _pendingDamage.add(rectangle);
            }
            liveOnly = _pendingDamage.empty();
        }
    }
#else
    if (frameReady) {
        _raster.begin_frame(frameDamage);
    }
#endif
    // The scroll copies move the begun frame's pixels before its damage is
    // painted. A frame not begun repaints their clips later; a copy the
    // raster refuses (it cannot, after the model checked the alignment)
    // drops this frame and repaints the clips in the next.
    _appliedCopyClips.clear();
    if (!_pendingCopies.empty()) {
        bool applied = frameReady;
        for (const gui_forms::ScrollCopy& copy : _pendingCopies) {
            if (applied) {
                applied = _raster.scroll_copy(copy.clip, copy.offset);
            }
            _appliedCopyClips.push_back(copy.clip);
        }
        _pendingCopies.clear();
        if (!applied) {
            for (const GFRect clip : _appliedCopyClips) {
                _pendingDamage.add(clip);
            }
            if (frameReady) {
                _raster.end_frame();
                frameReady = false;
                for (const GFRect clip : _appliedCopyClips) {
                    [self setNeedsDisplayInRect:NSMakeRect(clip.x, clip.y, clip.width, clip.height)];
                }
            }
            _appliedCopyClips.clear();
        }
    }
    _lastFrameDamageBoundsArea = frameDamage.bounds().area();
    const std::chrono::steady_clock::time_point preparedAt =
        std::chrono::steady_clock::now();
    _rasterPreparePhase.record(started, preparedAt);
    stxlib::Optional<PaintReceipt> receipt{};
    if (frameReady && !_pendingDamage.empty()) {
        const std::chrono::steady_clock::time_point paintStarted =
            std::chrono::steady_clock::now();
        // Clip to the damaged rectangles, not their bounds: overlays in
        // opposite corners cost their own areas, not the strip between them.
        _raster.save();
        _raster.clip_damage(_pendingDamage);
#if defined(GUI_FORMS_PREPARED_TEXT)
        // A control's exception is not caught here (the fail-fast boundary
        // ends the process); core's typed prepared-text refusal (a stale or
        // cancelled layout) is an expected alternative: no receipt, so the
        // candidate is aborted below and the presented front stays.
        try {
            receipt = (*_model).paint(_raster, _pendingDamage.rectangles());
        } catch (const gui_forms::detail::PreparedTextPaintFailure&) {
            receipt.reset();
        }
#else
        receipt = (*_model).paint(_raster, _pendingDamage.rectangles());
#endif
        _raster.restore();
        const std::chrono::steady_clock::time_point paintEnded =
            std::chrono::steady_clock::now();
        _retainedPaintPhase.record(paintStarted, paintEnded);
    }
    const std::chrono::steady_clock::time_point finishStarted =
        std::chrono::steady_clock::now();
    bool liveDrawsSucceeded{true};
    if (frameReady) {
        for (std::size_t index = 0; index < _pendingLivePresentations.size(); ++index) {
            const LiveSurfacePresentation& update = _pendingLivePresentations[index];
            // Reconfiguration can retire the last frame before a replacement
            // is published. Its clip granted no opaque coverage above.
            const gui_forms::LiveSurfaceFrame& frame = _liveFrames[_liveFrameSources[index]];
            if (!frame) {
                continue;
            }
            // Empty: this fragment's region holds no published change.
            if (_liveRegions[index].empty()) {
                continue;
            }
            _raster.save();
            _raster.clip_rect(_liveRegions[index]);
            liveDrawsSucceeded = _raster.draw_live_surface_frame(
                frame, update.destination, 1.0);
            _raster.restore();
            if (!liveDrawsSucceeded) {
                break;
            }
            (*_model).note_live_surface_presented(update, _liveRegions[index]);
        }
        _raster.end_frame();
    }
#if defined(GUI_FORMS_PREPARED_TEXT)
    bool committed{false};
    if (frameReady && liveDrawsSucceeded && (receipt.present() || liveOnly)) {
        // Live-only pixels retain the same coherent retained-tree revision.
        // Do not manufacture or acknowledge another model paint transaction.
        const PaintReceipt publicationReceipt = receipt.present() ? *receipt.value() : plan.previous_receipt;
        const gui_forms::PreparedTextStatus publication = _raster.commit_prepared_frame(publicationReceipt);
        committed = publication == gui_forms::PreparedTextStatus::success;
    }
    if (!committed) {
        _raster.abort_prepared_frame();
        receipt.reset();
    }
    painted.committed = committed;
#else
    static_cast<void>(liveOnly);
#endif
    // A frame that moved pixels and was not presented repaints the clips.
    if (receipt.absent()) {
        for (const GFRect clip : _appliedCopyClips) {
            _pendingDamage.add(clip);
        }
    }
    _appliedCopyClips.clear();
    _liveFrameGenerations.clear();
    _liveFrameGenerations.reserve(_liveFrames.size());
    for (const gui_forms::LiveSurfaceFrame& frame : _liveFrames) {
        _liveFrameGenerations.push_back(frame ? frame.generation() : 0U);
    }
    _liveFrames.clear();
    const std::chrono::steady_clock::time_point finishEnded =
        std::chrono::steady_clock::now();
    _rasterFinishPhase.record(finishStarted, finishEnded);
    painted.receipt = receipt;
    painted.live_draws_succeeded = liveDrawsSucceeded;
    return painted;
}

// Copies the raster (through the invalidation overlay's scratch frame while
// outlines show) into AppKit's context, then settles what the presentation
// validated: the live surfaces shown learn their generations, the overlay's
// fade timer is armed, presented live presentations are released and a
// taken region is validated or marked lost. Records the CG setup, draw and
// release phases.
- (MacPresentedFrame)presentFrame:(NSRect)dirtyRect
                             plan:(const MacDrawPlan&)plan
                          painted:(const MacPaintedFrame&)painted
                          started:(std::chrono::steady_clock::time_point)started {
    const GFSize logicalSize = plan.extent.logical_size;
    const stxlib::Optional<PaintReceipt>& receipt = painted.receipt;
    const bool liveDrawsSucceeded = painted.live_draws_succeeded;
    MacPresentedFrame presentation{};
    if (receipt.present()) {
        _rasterHasContent = YES;
        _frontSurfaceEpoch = (*receipt.value()).surface_epoch;
    }
    GFSize presentationSize = logicalSize;
#if defined(GUI_FORMS_PREPARED_TEXT)
    _rasterHasContent = _raster.prepared_front_receipt() ? YES : NO;
    if (_rasterHasContent == YES) {
        const double frontScale = _raster.prepared_front_scale();
        presentationSize = {
            static_cast<double>(_raster.pixel_width()) / frontScale,
            static_cast<double>(_raster.pixel_height()) / frontScale};
    }
#endif
    bool presented = false;
    std::uint64_t copyNanoseconds = 0U;
    const void* pixels = _raster.pixels();
    // The invalidation overlay at present time: the pixels of the
    // rectangles AppKit draws are copied into a scratch frame and the
    // outlines composited there, and that frame is drawn instead of the
    // raster. AppKit clips the draw to those rectangles, so the scratch
    // frame's pixels outside them are never shown. The raster is never drawn
    // on, so the overlay damages nothing. Off, this is one relaxed load.
    gui_forms::InvalidationOverlay* const overlay = (*_model).invalidation_overlay();
    // The blend study's heat map (blend_study.hpp) is composited the same
    // way, beneath the outlines; off, its view's mode is off.
    const gui_forms::BlendHeatMapView heatMap = (*_model).blend_heat_map();
    const bool showsHeatMap = heatMap.mode == gui_forms::BlendStudyMode::overdraw_heat_map ||
                              heatMap.mode == gui_forms::BlendStudyMode::blend_heat_map;
    // The outer band and the focus ring too (owner rulings, 2026-12-04 and
    // 2026-12-15): the paint leaves them out of the raster, and a draw that
    // reaches them composes them, beneath the heat map and the outlines.
    // While their own layers show them (presentBandLayers:areas:), they
    // cover these areas: the view's draw composes nothing beneath them.
    const bool composesBand = (*_model).composes_at_present() && _bandLayersShown == NO;
    if ((overlay != nullptr || showsHeatMap || composesBand) && pixels != nullptr && _rasterHasContent == YES &&
        presentationSize.width > 0.0) {
        const std::size_t frameBytes = _raster.byte_size();
        const std::int32_t frameWidth = static_cast<std::int32_t>(_raster.pixel_width());
        const std::int32_t frameHeight = static_cast<std::int32_t>(_raster.pixel_height());
        const std::size_t rowBytes = _raster.row_bytes();
        const double frameScale = static_cast<double>(frameWidth) / presentationSize.width;
        // Each rectangle AppKit draws in device pixels, outward (the view is
        // flipped, so its rows are the raster's); the dirty rectangle when
        // AppKit names none. Not their bounding box: a band's four strips
        // span the whole window.
        _presentBoxes.clear();
        const NSInteger drawnCount = plan.drawn_count;
        const NSInteger boxCount = drawnCount == 0 ? 1 : drawnCount;
        for (NSInteger index = 0; index < boxCount; ++index) {
            const NSRect rect = drawnCount == 0 ? dirtyRect : plan.drawn_rects[index];
            gui_forms::DevicePixelRect box{};
            const double left = std::floor(rect.origin.x * frameScale);
            const double top = std::floor(rect.origin.y * frameScale);
            const double right = std::ceil((rect.origin.x + rect.size.width) * frameScale);
            const double bottom = std::ceil((rect.origin.y + rect.size.height) * frameScale);
            box.left = std::clamp<std::int32_t>(gui_forms::detail::saturating_cast<std::int32_t>(left), 0, frameWidth);
            box.top = std::clamp<std::int32_t>(gui_forms::detail::saturating_cast<std::int32_t>(top), 0, frameHeight);
            const std::int32_t rightPixel = gui_forms::detail::saturating_cast<std::int32_t>(right);
            const std::int32_t bottomPixel = gui_forms::detail::saturating_cast<std::int32_t>(bottom);
            box.right = std::clamp<std::int32_t>(rightPixel, box.left, frameWidth);
            box.bottom = std::clamp<std::int32_t>(bottomPixel, box.top, frameHeight);
            if (box.right > box.left && box.bottom > box.top) {
                _presentBoxes.push_back(box);
            }
        }
        // The band and the ring need the scratch frame only where a box
        // reaches one of their areas; elsewhere the raster is drawn as it is.
        bool needsScratch = overlay != nullptr || showsHeatMap;
        if (!needsScratch && composesBand) {
            const gui_forms::SurfaceRoot::PresentAreas strips = (*_model).present_areas(
                frameScale, static_cast<std::uint32_t>(frameWidth), static_cast<std::uint32_t>(frameHeight));
            for (const gui_forms::DevicePixelRect& box : _presentBoxes) {
                for (const gui_forms::DevicePixelRect& strip : strips) {
                    const bool meets = strip.right > strip.left && strip.bottom > strip.top &&
                                       box.left < strip.right && strip.left < box.right &&
                                       box.top < strip.bottom && strip.top < box.bottom;
                    needsScratch = needsScratch || meets;
                }
            }
        }
        if (needsScratch && !_presentBoxes.empty()) {
            if (_overlayScratch.size() != frameBytes) {
                _overlayScratch.assign(frameBytes, std::byte{0});
            }
            gui_forms::InvalidationOverlayTarget target{};
            target.pixels = std::span<std::byte>(_overlayScratch);
            target.width = static_cast<std::uint32_t>(frameWidth);
            target.height = static_cast<std::uint32_t>(frameHeight);
            target.row_bytes = rowBytes;
            const std::byte* const source = static_cast<const std::byte*>(pixels);
            const gui_forms::InvalidationClock::time_point now = gui_forms::InvalidationClock::now();
            if (overlay != nullptr) {
                (*overlay).expire(now);
            }
            for (const gui_forms::DevicePixelRect& box : _presentBoxes) {
                const std::size_t rowOffset = static_cast<std::size_t>(box.left) * 4U;
                const std::size_t rowLength = static_cast<std::size_t>(box.right - box.left) * 4U;
                for (std::int32_t y = box.top; y < box.bottom; ++y) {
                    const std::size_t offset = static_cast<std::size_t>(y) * rowBytes + rowOffset;
                    std::memcpy(_overlayScratch.data() + offset, source + offset, rowLength);
                }
                if (composesBand) {
                    (*_model).compose_band(target, frameScale, box);
                    // This draw's pixels hold the band and the ring until
                    // the view draws there again (hideBandLayers).
                    _composedInView.add(GFRect{static_cast<double>(box.left) / frameScale,
                                               static_cast<double>(box.top) / frameScale,
                                               static_cast<double>(box.right - box.left) / frameScale,
                                               static_cast<double>(box.bottom - box.top) / frameScale});
                }
                if (showsHeatMap) {
                    gui_forms::compose_blend_heat_map(target, heatMap, box);
                }
                if (overlay != nullptr) {
                    (*overlay).compose(target, frameScale, now, box);
                }
            }
            pixels = _overlayScratch.data();
        }
    }
    // Native exposure/snapshot callbacks can precede unocclusion. The model
    // intentionally declines painting then; the last complete raster is still
    // valid and must be copied into AppKit's newly supplied backing context.
    // The copy goes through the presentation shim; its copy path is the
    // CoreGraphics draw below (copyFramePixels:), which AppKit clips to the
    // rectangles being drawn, so the whole raster is named as the damage.
    if (_rasterHasContent == YES && pixels != nullptr && liveDrawsSucceeded) {
        [self decidePresentClip:dirtyRect plan:plan];
        gui_forms::host::presentation::PresentationShim& presenter = [self presenter];
        gui_forms::host::presentation::PresentFrame frame{};
        frame.source.pixels = static_cast<const std::byte*>(pixels);
        frame.source.row_bytes = _raster.row_bytes();
        frame.source.extent = gui_forms::host::presentation::PresentExtent{_raster.pixel_width(),
                                                                            _raster.pixel_height()};
        _presentRects.clear();
        _presentRects.push_back(gui_forms::host::presentation::present_extent_rect(frame.source.extent));
        frame.damage = _presentRects;
        (*_copyPath).presentation_width = presentationSize.width;
        (*_copyPath).presentation_height = presentationSize.height;
        (*_copyPath).copy_nanoseconds = 0U;
        const gui_forms::host::presentation::PresentReport report = presenter.present(frame);
        presented = report.outcome == gui_forms::host::presentation::PresentOutcome::presented;
        copyNanoseconds = (*_copyPath).copy_nanoseconds;
    }
    const std::chrono::duration<long long, std::ratio<1, 1000000000>> elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now() - started);
#if defined(GUI_FORMS_PREPARED_TEXT)
    const bool livePresented = presented && painted.committed;
#else
    const bool livePresented = presented;
#endif
    // Each surface shown learns the generation it showed and the display
    // timing of this pass (threaded sub-surfaces design note sections 7 and
    // 8), once per pass, before the presentations are released.
    if (livePresented) {
        [self reportLivePresentations];
    }
    // Outlines recorded by this draw may reach outside its dirty rectangles
    // (labels, the legend, the counters card): the fade timer's first tick
    // presents them. An overlay just turned off leaves its last areas to
    // present from the raster. The counters card alone arms nothing, so a
    // tick's own copy-only draw does not arm the next.
    if ((overlay != nullptr && !(*overlay).empty()) || (overlay == nullptr && !_overlayDrawn.empty())) {
        [self armInvalidationOverlayTimer];
    }
    if (presented) {
#if defined(GUI_FORMS_PREPARED_TEXT)
        if (painted.committed) {
            _pendingLivePresentations.clear();
        }
#else
        _pendingLivePresentations.clear();
#endif
    }
    // A taken region is validated only by a presented raster, as EndPaint
    // validates an update region. Otherwise the next pass copies everything.
    if (plan.regions_taken) {
        _liveRegionLost = livePresented ? NO : YES;
    }
    presentation.presented = presented;
    presentation.live_presented = livePresented;
    presentation.copy_nanoseconds = copyNanoseconds;
    presentation.elapsed_nanoseconds = static_cast<std::uint64_t>(elapsed.count());
    return presentation;
}

// The copy path's draw: the raster's pixels (or the overlay's scratch frame
// in the same layout) drawn into the current context, box by box.
//
// Only the device pixels AppKit draws are made into images: one image per
// rectangle AppKit is drawing (getRectsBeingDrawn:count:), each outward to
// whole device pixels. CoreGraphics snapshots an image's bytes for the
// deferred, accelerated backing-store draw
// (CGImageCreateCopyWithProtectedDataProvider), and CoreAnimation wraps
// those bytes in a Metal buffer to upload them (copy_image_to_texture). An
// image of the whole raster therefore cost a whole-window copy and upload
// on every frame, even for a focus ring pulse of a few thousand pixels
// (RING_COST.md part 3).
//
// A box narrow against the raster's row stride is packed into
// _presentCompact first: the snapshot then copies the box's bytes, not
// whole raster rows. A box wider than half the raster draws its rows in
// place, where packing would only add a copy. With no rectangles, AppKit's
// clip bounds stand for them.
- (void)hideBandLayers {
    if (_bandLayers == nil || _bandLayersShown == NO) {
        return;
    }
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    for (CALayer* layer in _bandLayers) {
        layer.hidden = YES;
        layer.contents = nil;
    }
    [CATransaction commit];
    _bandLayersShown = NO;
    // What the view itself composed there, before the layers took over, is
    // copied from the raster again. Elsewhere the view shows the raster.
    for (const GFRect& area : _composedInView.rectangles()) {
        [self setNeedsDisplayInRect:NSMakeRect(area.x, area.y, area.width, area.height)];
    }
    _composedInView.clear();
}

- (gui_forms::host::macos::MacBandStripBuffer*)lendBandStripBuffer:(std::size_t)size {
    gui_forms::host::macos::MacBandStripBuffer* free = nullptr;
    for (gui_forms::host::macos::MacBandStripBuffer* const buffer : _bandStripBuffers) {
        if (!(*buffer).lent.load(std::memory_order_acquire)) {
            free = buffer;
            break;
        }
    }
    if (free == nullptr) {
        // Every buffer is still shown or held: one more, kept for reuse
        // (each area holds one until its next contents commit).
        free = new gui_forms::host::macos::MacBandStripBuffer();
        _bandStripBuffers.push_back(free);
    }
    if ((*free).bytes.size() < size) {
        (*free).bytes.resize(size);
    }
    (*free).lent.store(true, std::memory_order_relaxed);
    (*free).owners.fetch_add(1U, std::memory_order_relaxed);
    return free;
}

- (void)releaseBandStripBuffers {
    for (gui_forms::host::macos::MacBandStripBuffer* const buffer : _bandStripBuffers) {
        if ((*buffer).owners.fetch_sub(1U, std::memory_order_acq_rel) == 1U) {
            delete buffer;
        }
    }
    _bandStripBuffers.clear();
}

- (void)presentBandLayers:(BOOL)all areas:(std::span<const GFRect>)areas {
    const void* const raster = _raster.pixels();
    const std::uint32_t frameWidth = _raster.pixel_width();
    const std::uint32_t frameHeight = _raster.pixel_height();
    const NSSize viewSize = self.bounds.size;
    const bool composable = _model && (*_model).composes_at_present() && _rasterHasContent == YES && raster != nullptr &&
                            frameWidth != 0U && frameHeight != 0U && viewSize.width > 0.0 && viewSize.height > 0.0;
    if (!composable) {
        [self hideBandLayers];
        return;
    }
    CALayer* const host = self.layer;
    if (host == nil) {
        return;
    }
    const double frameScale = static_cast<double>(frameWidth) / viewSize.width;
    const double pointsPerPixel = viewSize.width / static_cast<double>(frameWidth);
    // The band's strips, then the focus ring's pieces: a later layer lies
    // over an earlier one. The slots past the count stay hidden.
    std::array<gui_forms::DevicePixelRect, gui_forms::SurfaceRoot::PresentAreas::capacity()> devices{};
    const gui_forms::SurfaceRoot::PresentAreas presentAreas =
        (*_model).present_areas(frameScale, frameWidth, frameHeight);
    std::copy(presentAreas.begin(), presentAreas.end(), devices.begin());
    if (_bandLayers == nil) {
        NSMutableArray<CALayer*>* const made = [NSMutableArray arrayWithCapacity:devices.size()];
        // No implicit animation of what the band shows or where.
        NSDictionary<NSString*, id<CAAction>>* const still = @{
            @"contents" : NSNull.null, @"bounds" : NSNull.null, @"position" : NSNull.null, @"hidden" : NSNull.null
        };
        for (std::size_t index = 0U; index < devices.size(); ++index) {
            CALayer* const layer = [CALayer layer];
            layer.actions = still;
            layer.hidden = YES;
            layer.zPosition = 1000.0;
            layer.contentsGravity = kCAGravityResize;
            [host addSublayer:layer];
            [made addObject:layer];
        }
        _bandLayers = made;
        _bandLayersShown = NO;
    }
    // Every area when they are not showing yet.
    const bool whole = all == YES || _bandLayersShown == NO;
    // An opaque window's layers are opaque, as the view's copy is (our
    // buffers go out opaque); alpha only with a granted backdrop (T5).
    const bool windowOpaque = self.window == nil || self.window.opaque == YES;
    const CGImageAlphaInfo alphaInfo = windowOpaque ? kCGImageAlphaNoneSkipFirst : kCGImageAlphaPremultipliedFirst;
    const CGBitmapInfo bitmapInfo = static_cast<CGBitmapInfo>(static_cast<CGBitmapInfo>(alphaInfo) |
                                                              static_cast<CGBitmapInfo>(kCGBitmapByteOrder32Little));
    const std::size_t rowBytes = _raster.row_bytes();
    const std::byte* const source = static_cast<const std::byte*>(raster);
    const double backing = self.window == nil ? frameScale : self.window.backingScaleFactor;
    // A flipped host layer flips its sublayers' contents: each band layer
    // flips back, so a strip's first row shows at its top.
    const BOOL hostFlipped = host.contentsAreFlipped;
    const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    std::array<GFRect, gui_forms::SurfaceRoot::PresentAreas::capacity()> composed{};
    std::size_t composedCount = 0U;
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    for (std::size_t index = 0U; index < devices.size(); ++index) {
        const gui_forms::DevicePixelRect& device = devices[index];
        CALayer* const layer = _bandLayers[index];
        if (device.right <= device.left || device.bottom <= device.top) {
            layer.hidden = YES;
            layer.contents = nil;
            continue;
        }
        const GFRect logical{static_cast<double>(device.left) * pointsPerPixel,
                             static_cast<double>(device.top) * pointsPerPixel,
                             static_cast<double>(device.right - device.left) * pointsPerPixel,
                             static_cast<double>(device.bottom - device.top) * pointsPerPixel};
        // One that moved is composed at its new place.
        bool meets = whole || !(device == _bandLayerDevices[index]);
        for (const GFRect& area : areas) {
            meets = meets || !GFRect::intersection(area, logical).empty();
        }
        if (!meets) {
            continue;
        }
        // The raster's rows under the strip, then the band and the ring
        // over them (compose_band_region), into the strip's own pixels.
        const std::size_t columns = static_cast<std::size_t>(device.right - device.left);
        const std::size_t rows = static_cast<std::size_t>(device.bottom - device.top);
        const std::size_t stripRow = columns * 4U;
        const std::size_t stripBytes = stripRow * rows;
        gui_forms::host::macos::MacBandStripBuffer* const buffer = [self lendBandStripBuffer:stripBytes];
        std::byte* const pixels = (*buffer).bytes.data();
        for (std::size_t row = 0U; row < rows; ++row) {
            // Row `row` of the strip: inside the raster (present_areas
            // clips to the frame) and inside the bytes sized above.
            // index: a strip row, within both buffers.
            std::memcpy(pixels + row * stripRow,
                        source + (static_cast<std::size_t>(device.top) + row) * rowBytes +
                            static_cast<std::size_t>(device.left) * 4U,
                        stripRow);
        }
        gui_forms::InvalidationOverlayTarget region{};
        region.pixels = std::span<std::byte>(pixels, stripBytes);
        region.width = static_cast<std::uint32_t>(columns);
        region.height = static_cast<std::uint32_t>(rows);
        region.row_bytes = stripRow;
        (*_model).compose_band_region(region, device, frameWidth, frameHeight, frameScale);
        // The image reads the lent buffer in place; Core Animation's release
        // of the image returns it (release_band_strip).
        CGDataProviderRef provider = CGDataProviderCreateWithData(buffer, pixels, stripBytes, &release_band_strip);
        if (provider == nullptr) {
            release_band_strip(buffer, pixels, stripBytes);
        }
        CGImageRef image = provider != nullptr
            ? CGImageCreate(columns, rows, 8, 32, stripRow, _presentColorSpace, bitmapInfo, provider, nullptr, false,
                            kCGRenderingIntentDefault)
            : nullptr;
        if (image != nullptr) {
            layer.contents = (__bridge id)image;
            layer.contentsScale = backing;
            layer.opaque = windowOpaque ? YES : NO;
            layer.geometryFlipped = hostFlipped;
            const CGFloat y = host.geometryFlipped == YES ? logical.y
                                                          : viewSize.height - logical.y - logical.height;
            layer.frame = CGRectMake(logical.x, y, logical.width, logical.height);
            layer.hidden = NO;
            composed[composedCount] = logical;
            ++composedCount;
            CGImageRelease(image);
        }
        if (provider != nullptr) {
            CGDataProviderRelease(provider);
        }
    }
    [CATransaction commit];
    _bandLayerDevices = devices;
    _bandLayersShown = YES;
    // The window's draw trace: the strips presented with no drawRect:.
    if (composedCount != 0U && (*_model).draw_traced()) {
        gui_forms::DrawTraceDraw traced{};
        traced.kind = gui_forms::DrawTraceDrawKind::host_present;
        traced.started = started;
        gui_forms::DamageRegion bounds{};
        for (std::size_t index = 0U; index < composedCount; ++index) {
            traced.rectangles.push_back(composed[index]);
            bounds.add(composed[index]);
        }
        traced.bounds = bounds.bounds();
        const std::chrono::nanoseconds spent = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - started);
        traced.duration_nanoseconds = static_cast<std::uint64_t>(spent.count());
        traced.presented = true;
        (*_model).note_draw(traced);
    }
}

- (BOOL)copyFramePixels:(const void*)pixels
       presentationSize:(GFSize)presentationSize
        copyNanoseconds:(std::uint64_t&)copyNanoseconds {
    const std::chrono::steady_clock::time_point setupStarted =
        std::chrono::steady_clock::now();
    CGContextRef context = NSGraphicsContext.currentContext.CGContext;
    const std::size_t fullWidth = _raster.pixel_width();
    const std::size_t fullHeight = _raster.pixel_height();
    const std::size_t rowBytes = _raster.row_bytes();
    if (context == nullptr || pixels == nullptr || fullWidth == 0U || fullHeight == 0U ||
        !(presentationSize.width > 0.0) || !(presentationSize.height > 0.0)) {
        return NO;
    }
    const double scaleX = static_cast<double>(fullWidth) / presentationSize.width;
    const double scaleY = static_cast<double>(fullHeight) / presentationSize.height;
    // The boxes, in device pixels, outward. The view is flipped, so its
    // rectangles run down the raster's rows.
    const NSRect* drawnRects = nullptr;
    NSInteger drawnCount = 0;
    [self getRectsBeingDrawn:&drawnRects count:&drawnCount];
    const CGRect clipBounds = CGContextGetClipBoundingBox(context);
    std::array<PresentBox, 8> boxes{};
    std::size_t boxCount = 0U;
    // Only what this view asked for, where AppKit's rectangles are its
    // coalesced bounding box (decidePresentClip:plan:): the layer keeps its
    // pixels elsewhere.
    if (_presentClipCount > 0U && _presentClipCount <= boxes.size()) {
        for (std::size_t index = 0U; index < _presentClipCount; ++index) {
            if (!add_present_box(_presentClip[index], scaleX, scaleY, fullWidth, fullHeight, boxes, boxCount)) {
                break;
            }
        }
    } else if (drawnRects != nullptr && drawnCount > 0 && static_cast<std::size_t>(drawnCount) <= boxes.size()) {
        for (NSInteger index = 0; index < drawnCount; ++index) {
            if (!add_present_box(NSRectToCGRect(drawnRects[index]), scaleX, scaleY, fullWidth, fullHeight, boxes,
                                 boxCount)) {
                break;
            }
        }
    } else {
        static_cast<void>(add_present_box(clipBounds, scaleX, scaleY, fullWidth, fullHeight, boxes, boxCount));
    }
    if (boxCount == 0U) {
        return NO;
    }
    // An opaque window presents opaque pixels, as the other hosts do (our
    // buffers go out opaque): the frame's alpha reaches the window server
    // only while a non-opaque backdrop is granted (stage T5).
    const bool windowOpaque = self.window == nil || self.window.opaque == YES;
    const CGImageAlphaInfo alphaInfo =
        windowOpaque ? kCGImageAlphaNoneSkipFirst : kCGImageAlphaPremultipliedFirst;
    // The raster is premultiplied BGRA8 (SK2): read as 32-bit
    // little-endian words with alpha first, the window server's own
    // order, so the copy into the backing store needs no swizzle.
    const CGBitmapInfo bitmapInfo = static_cast<CGBitmapInfo>(
        static_cast<CGBitmapInfo>(alphaInfo) |
        static_cast<CGBitmapInfo>(kCGBitmapByteOrder32Little));
    const double pointsX = presentationSize.width / static_cast<double>(fullWidth);
    const double pointsY = presentationSize.height / static_cast<double>(fullHeight);
    std::size_t sourceBytes = 0U;
    BOOL drawn = NO;
    const std::chrono::steady_clock::time_point setupEnded =
        std::chrono::steady_clock::now();
    _cgSetupPhase.record(setupStarted, setupEnded);
    const std::chrono::steady_clock::time_point drawStarted =
        std::chrono::steady_clock::now();
    CGContextSaveGState(context);
    if (_presentClipCount > boxes.size()) {
        CGContextClipToRects(context, _presentClip.data(), _presentClipCount);
    }
    CGContextSetBlendMode(context, kCGBlendModeCopy);
    CGContextTranslateCTM(context, 0.0, presentationSize.height);
    CGContextScaleCTM(context, 1.0, -1.0);
    for (std::size_t index = 0U; index < boxCount; ++index) {
        const PresentBox box = boxes[index];
        const std::byte* const first = static_cast<const std::byte*>(pixels) + box.top * rowBytes + box.left * 4U;
        const std::size_t boxRow = box.width * 4U;
        // Packed when the box's rows are under half the raster's stride.
        const bool packed = boxRow * 2U < rowBytes;
        const std::byte* source = first;
        std::size_t stride = rowBytes;
        if (packed) {
            _presentCompact.resize(boxRow * box.height);
            for (std::size_t row = 0U; row < box.height; ++row) {
                // index: row `row` of the packed box, inside the boxRow * box.height bytes sized above.
                std::memcpy(_presentCompact.data() + row * boxRow, first + row * rowBytes, boxRow);
            }
            source = _presentCompact.data();
            stride = boxRow;
        }
        const std::size_t imageBytes = (box.height - 1U) * stride + boxRow;
        CGDataProviderRef provider = CGDataProviderCreateWithData(nullptr, source, imageBytes, nullptr);
        CGImageRef image = provider != nullptr
            ? CGImageCreate(box.width, box.height, 8, 32, stride, _presentColorSpace, bitmapInfo, provider,
                            nullptr, false, kCGRenderingIntentDefault)
            : nullptr;
        if (image != nullptr) {
            // The box in points, where the whole raster's image would put it.
            const CGRect destination = CGRectMake(
                static_cast<double>(box.left) * pointsX,
                presentationSize.height - static_cast<double>(box.top + box.height) * pointsY,
                static_cast<double>(box.width) * pointsX, static_cast<double>(box.height) * pointsY);
            // The draw snapshots the bytes it reads before it returns, so the
            // packed buffer is free for the next box.
            CGContextDrawImage(context, destination, image);
            sourceBytes += imageBytes;
            drawn = YES;
            CGImageRelease(image);
        }
        if (provider != nullptr) {
            CGDataProviderRelease(provider);
        }
    }
    CGContextRestoreGState(context);
    const std::chrono::steady_clock::time_point drawEnded =
        std::chrono::steady_clock::now();
    _cgDrawPhase.record(drawStarted, drawEnded);
    copyNanoseconds = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(drawEnded - drawStarted).count());
    _lastCGClipBoundsArea = std::max(0.0, clipBounds.size.width) * std::max(0.0, clipBounds.size.height);
    _lastCGDestinationArea = presentationSize.width * presentationSize.height;
    _lastCGSourceBytes = sourceBytes;
    const std::chrono::steady_clock::time_point releaseEnded =
        std::chrono::steady_clock::now();
    _cgReleasePhase.record(drawEnded, releaseEnded);
    return drawn;
}

// This draw's clip for the copy (_presentClip): the rectangles the view
// asked for since the last draw, when AppKit's request is only their
// coalesced bounding box (a layer-backed view's requests are coalesced) over
// a raster and a layer that hold the last presentation; none, which copies
// all AppKit asked for, otherwise.
- (void)decidePresentClip:(NSRect)dirtyRect plan:(const MacDrawPlan&)plan {
    _presentClipCount = 0U;
    // The layer keeps its earlier pixels only when the view is opaque; the
    // raster holds the last presentation only when it was reusable. A
    // whole-view request (the view's own, or AppKit's: an exposure, a new
    // backing, a capture) copies everything.
    const NSRect bounds = self.bounds;
    if (!self.opaque || !plan.reusable_raster || _drawRequestedWhole == YES || _drawRequestedCount == 0U ||
        NSContainsRect(dirtyRect, bounds)) {
        return;
    }
    const double scale = plan.extent.scale;
    // Each request outward to whole device pixels, as AppKit draws them.
    GFRect requestedBounds{};
    for (std::size_t index = 0U; index < _drawRequestedCount; ++index) {
        const GFRect aligned = gui_forms::detail::align_damage_outward(_drawRequested[index], scale);
        _presentClip[index] = CGRectMake(aligned.x, aligned.y, aligned.width, aligned.height);
        requestedBounds = index == 0U ? aligned : GFRect::united(requestedBounds, aligned);
    }
    // AppKit asks for no more than the requests' bounding box (within a
    // device pixel) when it only coalesced them; a rectangle outside it is
    // AppKit's own, and the draw copies everything.
    const double pixel = scale > 0.0 ? 1.0 / scale : 1.0;
    const NSRect box = NSMakeRect(requestedBounds.x - pixel, requestedBounds.y - pixel,
                                  requestedBounds.width + 2.0 * pixel, requestedBounds.height + 2.0 * pixel);
    const NSInteger drawnCount = plan.drawn_count;
    const NSInteger checkedCount = drawnCount == 0 ? 1 : drawnCount;
    for (NSInteger index = 0; index < checkedCount; ++index) {
        const NSRect drawn = drawnCount == 0 ? dirtyRect : plan.drawn_rects[index];
        if (!NSContainsRect(box, drawn)) {
            return;
        }
    }
    _presentClipCount = _drawRequestedCount;
}

// The shim with the copy path, the macOS host's only path (the IOSurface
// direct path was retired: docs/user/presentation.md).
- (gui_forms::host::presentation::PresentationShim&)presenter {
    if (_presenter) {
        return *_presenter;
    }
    _copyPath = std::make_unique<gui_forms::host::macos::MacViewCopyPath>(self);
    _presenter = std::make_unique<gui_forms::host::presentation::PresentationShim>(_copyPath.get(), nullptr, nullptr);
    return *_presenter;
}

// What this flush copied to the screen (stage DP). AppKit clips the copy
// to the rectangles being drawn; the live frames' regions are reported as
// live and the rest as retained, and the duration is split between them
// by area. A surface's clip arrives as fragments around overlays: each
// surface frame is one live frame, its fragments its rectangles. An
// acknowledged retained report clears the damage the frame painted.
- (void)recordDrawMetrics:(const MacDrawPlan&)plan
                  painted:(const MacPaintedFrame&)painted
             presentation:(const MacPresentedFrame&)presentation {
    const double scale = plan.extent.scale;
    const GFRect nativeDamage = plan.extent.native_damage;
    const NSRect* const drawnRects = plan.drawn_rects;
    const NSInteger drawnCount = plan.drawn_count;
    const stxlib::Optional<PaintReceipt>& receipt = painted.receipt;
    const bool presented = presentation.presented;
    const bool livePresented = presentation.live_presented;
    const std::uint64_t copyNanoseconds = presentation.copy_nanoseconds;
    gui_forms::PresentedArea retainedCopied;
    std::uint64_t liveFramesCopied = 0U;
    double liveArea = 0.0;
    double drawnArea = 0.0;
    const double devicePixelsPerPoint = scale * scale;
    if (presented) {
        for (NSInteger index = 0; index < drawnCount; ++index) {
            drawnArea += drawnRects[index].size.width * drawnRects[index].size.height;
        }
        if (drawnCount == 0) {
            drawnArea = nativeDamage.width * nativeDamage.height;
        }
        if (livePresented) {
            for (std::size_t index = 0; index < _liveRegions.size(); ++index) {
                if (_liveRegions[index].empty()) {
                    continue;
                }
                liveArea += _liveRegions[index].width * _liveRegions[index].height;
                bool firstOfFrame = true;
                for (std::size_t earlier = 0; earlier < index; ++earlier) {
                    if (_liveFrameSources[earlier] == _liveFrameSources[index] &&
                        !_liveRegions[earlier].empty()) {
                        firstOfFrame = false;
                    }
                }
                if (firstOfFrame) {
                    ++liveFramesCopied;
                }
            }
        }
        const double retainedArea = std::max(0.0, drawnArea - liveArea);
        retainedCopied.device_pixels =
            static_cast<std::uint64_t>(stxlib::round_to_i64_saturated(retainedArea * devicePixelsPerPoint));
        retainedCopied.rectangles =
            drawnCount > 0 ? static_cast<std::uint64_t>(drawnCount) : 1U;
        // The window records the copy time with the retained report; a
        // live-only flush reports it with its first live frame.
        if (receipt.present()) {
            retainedCopied.copy_nanoseconds = copyNanoseconds;
        }
    }
    std::uint64_t unreportedCopy = receipt.present() ? 0U : copyNanoseconds;
    const std::uint64_t elapsedNanoseconds = presentation.elapsed_nanoseconds;
    const double copiedArea = std::max(drawnArea, liveArea);
    const std::uint64_t liveElapsed = copiedArea <= 0.0 ? 0U :
        static_cast<std::uint64_t>(static_cast<double>(elapsedNanoseconds) * liveArea / copiedArea);
    if (presented) {
        if (receipt.present()) {
            const bool accepted = (*_model).notify_presented(*receipt.value(), elapsedNanoseconds - liveElapsed,
                                                             retainedCopied);
            const gui_forms::PaintLeaseSnapshot lease = (*_model).paint_lease_snapshot();
            if (gui_forms::detail::presented_paint_settles(accepted, (*receipt.value()).rendered_revision,
                                                           (*receipt.value()).surface_epoch,
                                                           lease.presented_revision, lease.surface_epoch)) {
                _pendingDamage.clear();
            }
        }
    }
    if (liveFramesCopied != 0U) {
        const std::uint64_t liveDuration =
            (receipt.present() ? liveElapsed : elapsedNanoseconds) / liveFramesCopied;
        for (std::size_t index = 0; index < _liveRegions.size(); ++index) {
            // One report per surface frame, at its first fragment.
            if (_liveFrameSources[index] != index) {
                continue;
            }
            gui_forms::PresentedArea liveCopied;
            for (std::size_t fragment = index; fragment < _liveRegions.size(); ++fragment) {
                if (_liveFrameSources[fragment] != index || _liveRegions[fragment].empty()) {
                    continue;
                }
                const GFRect region = _liveRegions[fragment];
                liveCopied.device_pixels += static_cast<std::uint64_t>(
                    stxlib::round_to_i64_saturated(region.width * region.height * devicePixelsPerPoint));
                ++liveCopied.rectangles;
            }
            if (liveCopied.rectangles == 0U) {
                continue;
            }
            liveCopied.copy_nanoseconds = unreportedCopy;
            unreportedCopy = 0U;
            (*_model).notify_live_presented(liveDuration, liveCopied);
        }
    }
}

- (void)setDrawTraceEnabled:(BOOL)enabled
           captureDirectory:(std::string)directory
                     stride:(std::size_t)stride
                      limit:(std::size_t)limit {
    _drawTrace.reset();
    if (enabled == NO) {
        return;
    }
    _drawTrace = std::make_unique<MacDrawTrace>();
    MacDrawTrace& trace = *_drawTrace;
    trace.capture_directory = std::move(directory);
    trace.capture_stride = stride == 0U ? 1U : stride;
    trace.capture_limit = limit;
}

- (BOOL)readDrawTrace:(std::vector<MacDrawRecord>&)records {
    records.clear();
    if (!_drawTrace) {
        return NO;
    }
    const MacDrawTrace& trace = *_drawTrace;
    records.reserve(trace.count);
    for (std::size_t index = 0U; index < trace.count; ++index) {
        records.push_back(trace.records[index]);
    }
    return trace.overflow ? YES : NO;
}

// Appends one record to the enabled draw trace and, for a presented frame
// the capture stride selects, writes the front raster as a PNG.
- (void)recordDrawTrace:(NSRect)dirtyRect
                started:(std::chrono::steady_clock::time_point)started
           presentation:(BOOL)presented
               duration:(std::uint64_t)durationNanoseconds {
    MacDrawTrace& trace = *_drawTrace;
    if (trace.count < trace.records.size()) {
        MacDrawRecord& record = trace.records[trace.count];
        const std::chrono::nanoseconds since = std::chrono::duration_cast<std::chrono::nanoseconds>(
            started.time_since_epoch());
        record.started_ns = static_cast<std::uint64_t>(since.count());
        record.duration_ns = durationNanoseconds;
        record.width = self.bounds.size.width;
        record.height = self.bounds.size.height;
        record.dirty_x = dirtyRect.origin.x;
        record.dirty_y = dirtyRect.origin.y;
        record.dirty_width = dirtyRect.size.width;
        record.dirty_height = dirtyRect.size.height;
        record.presented = presented == YES;
        record.live_resize = self.inLiveResize == YES;
        ++trace.count;
    } else {
        trace.overflow = true;
    }
    if (presented == NO) {
        return;
    }
    ++trace.presented;
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    // The frame files: Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).
    if (trace.capture_directory.empty() || trace.captured >= trace.capture_limit) {
        return;
    }
    if ((trace.presented - 1U) % trace.capture_stride != 0U) {
        return;
    }
    char name[32]{};
    // The buffer fits the longest text this format writes.
    static_cast<void>(std::snprintf(name, sizeof name, "/frame_%04zu.png", trace.captured));
    const std::string path = trace.capture_directory + name;
    const double captureScale = self.window == nil ? 1.0 : self.window.backingScaleFactor;
    const std::vector<std::byte> encoded = encode_presented_raster(_model.get(), _raster, captureScale);
    if (gui_forms::host::detail::complete_frame_capture(path, encoded, captureScale)) {
        ++trace.captured;
    }
#endif
}

- (void)installFrameCapturePath:(std::string)path {
    _frameCapturePath = std::move(path);
    _frameCaptureCompleted = NO;
    _frameCaptureSaved = NO;
}
- (BOOL)frameCaptureSaved {
    return _frameCaptureSaved;
}
- (void)completeFrameCaptureIfDue:(NSRect)dirtyRect presented:(BOOL)presented {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    // Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).
    static_cast<void>(dirtyRect);
    static_cast<void>(presented);
#else
    if (_frameCaptureCompleted || _frameCapturePath.empty() || presented == NO ||
        !NSContainsRect(dirtyRect, self.bounds) || NSIsEmptyRect(self.bounds)) {
        return;
    }
    _frameCaptureCompleted = YES;
    // The front raster is the presented framebuffer: premultiplied BGRA8 that
    // CGContextDrawImage copied above. Encode it through the private Skia
    // adapter seam and report through the shared portable contract.
    const double captureScale = self.window == nil ? 1.0 : self.window.backingScaleFactor;
    const std::vector<std::byte> encoded = encode_presented_raster(_model.get(), _raster, captureScale);
    _frameCaptureSaved = gui_forms::host::detail::complete_frame_capture(
        _frameCapturePath, encoded, captureScale) ? YES : NO;
    post_perform_close(self.window);
#endif
}
// The display timing of the display link's last tick, in FrameClock time:
// its vertical blank and refresh period. Empty (source none) before the
// link first ticked or while it has no link.
- (gui_forms::LiveDisplayTiming)liveDisplayTiming {
    gui_forms::LiveDisplayTiming timing{};
    if (_displayLink == nil) {
        return timing;
    }
    const CFTimeInterval vblank = _displayLink.timestamp;
    const CFTimeInterval period = _displayLink.duration;
    if (vblank <= 0.0 || period <= 0.0) {
        return timing;
    }
    // CADisplayLink times are CACurrentMediaTime seconds; carry the age of
    // the vertical blank over to the steady clock.
    const CFTimeInterval age = std::max(0.0, CACurrentMediaTime() - vblank);
    const gui_forms::FrameTime now = gui_forms::FrameClock::now();
    timing.refresh_period = std::chrono::duration_cast<gui_forms::FrameInterval>(
        std::chrono::duration<double>(period));
    timing.last_vblank = now - std::chrono::duration_cast<gui_forms::FrameInterval>(
        std::chrono::duration<double>(age));
    timing.source = gui_forms::LiveTimingSource::display_phased;
    return timing;
}

// Reports each surface this pass presented to its LiveSurface, once per
// surface (its fragments share one frame), with the generation shown. Reads
// _pendingLivePresentations, _liveFrameSources, _liveRegions and
// _liveFrameGenerations as the pass left them.
- (void)reportLivePresentations {
    const gui_forms::LiveDisplayTiming timing = [self liveDisplayTiming];
    for (std::size_t index = 0; index < _pendingLivePresentations.size(); ++index) {
        if (index >= _liveRegions.size() || index >= _liveFrameSources.size()) {
            break;
        }
        if (_liveRegions[index].empty() || !_pendingLivePresentations[index].surface) {
            continue;
        }
        const std::size_t source = _liveFrameSources[index];
        if (source >= _liveFrameGenerations.size() || _liveFrameGenerations[source] == 0U) {
            continue;
        }
        bool first = true;
        for (std::size_t earlier = 0; earlier < index; ++earlier) {
            if (_liveFrameSources[earlier] == source && !_liveRegions[earlier].empty()) {
                first = false;
            }
        }
        if (!first) {
            continue;
        }
        (*_pendingLivePresentations[index].surface).notify_presented(_liveFrameGenerations[source], timing);
    }
}

// The invalidation overlay's fade (invalidation_overlay.hpp): while outlines
// show, every tick asks AppKit to draw the areas they cover now and those
// they covered at the last tick. With nothing owed, such a draw is a copy of
// the raster (copy_only_draw), composited at present time, so the overlay
// causes no paint of its own; a faded outline leaves the raster's pixels.
// The timer stops once nothing shows. UI thread.
- (void)armInvalidationOverlayTimer {
    if (_overlayTimer != nil || self.window == nil) {
        return;
    }
    GUIFormsOverlayTimerTarget* proxy = [[GUIFormsOverlayTimerTarget alloc] initWithView:self];
    // A local, as _overlayTimer is nullable and addTimer: is not (STXC F6).
    NSTimer* const timer = [NSTimer timerWithTimeInterval:(1.0 / 30.0)
                                                   target:proxy
                                                 selector:@selector(tick:)
                                                 userInfo:nil
                                                  repeats:YES];
    _overlayTimer = timer;
    [[NSRunLoop currentRunLoop] addTimer:timer forMode:NSRunLoopCommonModes];
}

- (void)stopInvalidationOverlayTimer {
    if (_overlayTimer == nil) {
        return;
    }
    [_overlayTimer invalidate];
    _overlayTimer = nil;
}

// The focus ring's pulse (SurfaceRoot::next_focus_ring_step): one timer,
// dated for the next step, apart from the view's wake source and the display
// link, so the pulse polls nothing, collects nothing and draws nothing in
// the view. UI thread.
- (void)armFocusRingTimer {
    const stxlib::Optional<gui_forms::FrameTime> due =
        _model && self.window != nil ? (*_model).next_focus_ring_step() : stxlib::Optional<gui_forms::FrameTime>::none();
    if (due.absent()) {
        [self stopFocusRingTimer];
        return;
    }
    if (_focusRingTimer != nil && _focusRingTimerDue == *due.value()) {
        return;
    }
    if (_focusRingTimer == nil) {
        GUIFormsOverlayTimerTarget* proxy = [[GUIFormsOverlayTimerTarget alloc] initWithView:self];
        // Repeating only so that it can be dated again; each step dates the
        // next.
        NSTimer* const timer = [NSTimer timerWithTimeInterval:3600.0
                                                       target:proxy
                                                     selector:@selector(focusRingTick:)
                                                     userInfo:nil
                                                      repeats:YES];
        _focusRingTimer = timer;
        [[NSRunLoop currentRunLoop] addTimer:timer forMode:NSRunLoopCommonModes];
    }
    _focusRingTimerDue = *due.value();
    const std::chrono::duration<double> remaining = _focusRingTimerDue - gui_forms::FrameClock::now();
    _focusRingTimer.fireDate = [NSDate dateWithTimeIntervalSinceNow:std::max(remaining.count(), 0.0)];
}

- (void)stopFocusRingTimer {
    if (_focusRingTimer == nil) {
        return;
    }
    [_focusRingTimer invalidate];
    _focusRingTimer = nil;
}

- (void)stepFocusRing {
    if (!_model) {
        [self stopFocusRingTimer];
        return;
    }
    const gui_forms::DamageRegion areas = (*_model).step_focus_ring(gui_forms::FrameClock::now());
    if (!areas.empty() && _rasterHasContent == YES) {
        [self presentBandLayers:NO areas:areas.rectangles()];
    }
    [self armFocusRingTimer];
}

- (void)answerInvalidationOverlayTick {
    if (!_model) {
        [self stopInvalidationOverlayTimer];
        return;
    }
    const double scale = self.window == nil ? 1.0 : self.window.backingScaleFactor;
    const double width = std::max(0.0, self.bounds.size.width) * scale;
    const double height = std::max(0.0, self.bounds.size.height) * scale;
    _overlayRegions.clear();
    gui_forms::InvalidationOverlay* const overlay = (*_model).invalidation_overlay();
    if (overlay != nullptr) {
        (*overlay).expire(gui_forms::InvalidationClock::now());
        (*overlay).fill_regions(scale, gui_forms::detail::saturating_cast<std::uint32_t>(std::ceil(width)),
                                gui_forms::detail::saturating_cast<std::uint32_t>(std::ceil(height)), _overlayRegions);
    }
    // The areas asked for are kept, so that the draws they cause present
    // the overlay again and paint nothing (decideDrawReuse:).
    _overlayFadeAreas.clear();
    for (const gui_forms::DevicePixelRect& region : _overlayRegions) {
        const NSRect area = NSMakeRect(region.left / scale, region.top / scale, (region.right - region.left) / scale,
                                       (region.bottom - region.top) / scale);
        _overlayFadeAreas.push_back(GFRect{area.origin.x, area.origin.y, area.size.width, area.size.height});
        [self setNeedsDisplayInRect:area];
    }
    for (const gui_forms::DevicePixelRect& region : _overlayDrawn) {
        const NSRect area = NSMakeRect(region.left / scale, region.top / scale, (region.right - region.left) / scale,
                                       (region.bottom - region.top) / scale);
        _overlayFadeAreas.push_back(GFRect{area.origin.x, area.origin.y, area.size.width, area.size.height});
        [self setNeedsDisplayInRect:area];
    }
    // Areas asked for and not yet drawn stay owed with the new ones (a
    // window not yet shown draws nothing), bounded by one rectangle round
    // them all.
    const BOOL answered = _overlayFadeAnswered;
    _overlayFadeAnswered = NO;
    if (answered == YES) {
        _overlayDrawn.swap(_overlayRegions);
    } else {
        _overlayDrawn.insert(_overlayDrawn.end(), _overlayRegions.begin(), _overlayRegions.end());
        if (_overlayDrawn.size() > 256U) {
            gui_forms::DevicePixelRect all = _overlayDrawn.front();
            for (const gui_forms::DevicePixelRect& region : _overlayDrawn) {
                all.left = std::min(all.left, region.left);
                all.top = std::min(all.top, region.top);
                all.right = std::max(all.right, region.right);
                all.bottom = std::max(all.bottom, region.bottom);
            }
            _overlayDrawn.assign(1U, all);
        }
    }
    // With no outline left nothing fades once the tick that asked for the
    // last outlines' areas was answered by a draw (the counters card is
    // presented again with the next paint), so the ticks stop. A hidden
    // view stops at once: shown again, it is drawn whole (refreshOcclusion).
    const bool nothing_shows = overlay == nullptr || (*overlay).empty();
    const BOOL showed = _overlayShowedLastTick;
    _overlayShowedLastTick = nothing_shows ? NO : YES;
    const bool settled = answered == YES && showed == NO;
    if (nothing_shows && (settled || _hostOccluded == YES)) {
        [self stopInvalidationOverlayTimer];
    }
}

@end

// This unit's link anchor (macos_view.hpp): referenced from
// link_view_categories in macos_view.mm so that the archive member holding
// the Drawing category is linked wherever GUIFormsView is.
namespace gui_forms::host::macos {
void gui_forms_macos_view_drawing_anchor() noexcept {}
} // namespace gui_forms::host::macos

namespace gui_forms::host::macos {

bool MacViewCopyPath::scroll(const presentation::PresentScrollPlan& plan) {
    static_cast<void>(plan);
    return false;
}

presentation::PresentOutcome MacViewCopyPath::copy(const presentation::PresentSourcePixels& source,
                                                   std::span<const presentation::PresentRect> rects) {
    static_cast<void>(rects);
    const GFSize size{presentation_width, presentation_height};
    const BOOL drawn = [view_ copyFramePixels:source.pixels presentationSize:size copyNanoseconds:copy_nanoseconds];
    if (drawn == YES) {
        return presentation::PresentOutcome::presented;
    }
    return presentation::PresentOutcome::failed;
}

} // namespace gui_forms::host::macos
