#pragma once

// The frame sequence the presenting surfaces share (layer order, ruling D):
// paint and take_damage, the captures, prepare_frame and the three engines,
// written once for Window and SubSurface, which forward their frame entry
// points here (window_frame.cpp, sub_surface_frame.cpp). It reaches the
// root's state only through SurfaceFrameAccess: the root's paint and frame
// state (detail::FrameState) and the root's primitives the sequence calls.
//
// What differs between the two surfaces stays with them: Window alone
// installs the framebuffer painter (set_framebuffer_painter, which tells
// its live surfaces) and offers the captures (snapshot_control,
// capture_window, capture_control, written here over the same steps);
// a SubSurface reaches the sequence only through paint and take_damage.
//
// Lifetime: a FrameSequence is made for one call by its surface's entry
// point (FrameSequence(*this).paint(...)) and does not outlive it; it
// borrows the surface and the surface's frame state and keeps nothing.
// Root thread only, as the entry points check.
//
// The resolution writing scope (detail::FrameState::resolution_writing):
// open while a FrameSequence lives, so that the resolver keeps what the
// settle and the frame resolve, and only then. Making one also installs
// the resolve pass of a read's settle (settle_resolution.hpp,
// resolve_for_read).

#include "gui_forms/surface_root/surface_root.hpp"
#include "../../surface_root/access/surface_frame_access.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include <stxlib/optional.hpp>

namespace gui_forms::detail {

class FrameSequence final {
public:
    explicit FrameSequence(SurfaceRoot& surface) noexcept;
    FrameSequence(const FrameSequence&) = delete;
    FrameSequence& operator=(const FrameSequence&) = delete;
    FrameSequence(FrameSequence&&) = delete;
    FrameSequence& operator=(FrameSequence&&) = delete;
    ~FrameSequence();

    // The resolve pass of a read's settle (SurfaceRoot::settle_for_read,
    // through settle_resolution.hpp): the resolve engine over what is
    // marked. Inside a frame being prepared, painted or described, or while
    // routines run, it returns at once: the frame's own resolve engine
    // writes them.
    static void resolve_for_read(SurfaceRoot& surface);

    // The surfaces' frame entry points (Window::paint and take_damage,
    // SubSurface's), as they document them.
    stxlib::Optional<PaintReceipt> paint(Painter& painter, Rect requested_damage);
    stxlib::Optional<PaintReceipt> paint(Painter& painter, std::span<const Rect> requested_damage);
    [[nodiscard]] DamageRegion take_damage();
    [[nodiscard]] DamageRegion take_damage(PaintPlane plane);
    // Window's captures (Window::snapshot_control, capture_window,
    // capture_control), as Window documents them.
    [[nodiscard]] stxlib::Optional<ControlSnapshot> snapshot_control(const Control::Ptr& control, double scale);
    [[nodiscard]] std::optional<WindowCapture> capture_window(const WindowCaptureOptions& options);
    [[nodiscard]] std::optional<WindowCapture> capture_control(const Control::Ptr& control,
                                                             const ControlCaptureOptions& options);

private:
    using Access = SurfaceFrameAccess;
    using CapturePaintLease = SurfaceFrameAccess::CapturePaintLease;
    using DescribeUnwind = SurfaceFrameAccess::DescribeUnwind;
    using EngineDamage = SurfaceFrameAccess::EngineDamage;
    using ExplicitRegions = SurfaceFrameAccess::ExplicitRegions;
    using SnapshotUnwind = SurfaceFrameAccess::SnapshotUnwind;

    // The root's thread check, made once by each entry point for
    // everything it reaches (manifests/handover_points.toml).
    void require_root_thread(const std::string_view operation) { Access::require_root_thread(surface_, operation); }

    // The backplane readers this frame's descriptions damaged, presented again
    // in the same frame, after the plane's descriptions, so glass shows the
    // backplane as drawn (E9-B); `again` runs the engines once more for them.
    void present_backplane_readers(bool again);
    stxlib::Optional<PaintReceipt> paint_rectangles_in_frame(Painter& painter, std::span<const Rect> rectangles,
                                                          bool explicit_request);
    // A capture at the surface's own scale in retained presenting (E-4):
    // every control under `roots` (a subtree and the overlays it owns, or
    // the root and the window's overlays) that is not hidden and owes a
    // description (owed or deferred: shown is forced for what the capture
    // shows), has none, or has one at another size or frame scale, is
    // described through the describe engine's path, its region collected.
    void describe_for_capture(std::span<const Control::Ptr> roots);
    void refresh_frame_plan();
    // The frame's planes and overlays drawn from the kept draw order
    // (retained presenting; the reference path walks the tree instead):
    // the covers decided per rectangle from the lists, the backplane where
    // none covers, each plane's list scanned once (draw_entries), the wash,
    // the veil, then the overlays' segments in order, all into the frame
    // batch (`direct` as the emit_ calls take it). A capture leaves out the
    // wash and the veil unless `with_sign`, and the overlays unless
    // `with_overlays` (WindowCaptureOptions); a frame draws both.
    void draw_from_order(Painter* direct, std::span<const Rect> painted, bool explicit_request,
                         const SurfaceMaterial& backplane, bool starts_clear, Rect paint_bounds,
                         std::uint64_t& scanned, std::uint64_t& painted_controls, bool with_sign,
                         bool with_overlays);
    // prepare_frame inside a paint-pass shadow frame (take_damage's).
    void prepare_frame_in_shadow_frame();
    // The three engines (E-3). prepare_frame runs, in order: the settle
    // (which resolves what is marked, SurfaceRoot::settle_dirty); the
    // resolve engine over resolve_owed; layout; and, in retained presenting,
    // the describe engine over describe_owed and the present engine over
    // present_owed, each collecting its controls' regions. take_damage and
    // paint run it first. A frame already being prepared, painted or
    // described returns at once.
    void prepare_frame();
    // Each control owing its resolution: its kept resolutions written for
    // what its parts are made of now (product::make_current).
    void run_resolve_engine();
    // Each control owing its description, in slot order: not shown or being
    // initialized, it is deferred (describe_deferred); else its routines
    // specify it (specify_display_chunk, inputs from its record) and collect
    // takes its region.
    void run_describe_engine();
    // Each control owing a presentation from its specification, not shown or
    // described this frame: recorded again (present_again), its region
    // collected.
    void run_present_engine();
    // Describes one control (E-3): its previous chunk, committed size,
    // frame scale and plane read from its record, specify_display_chunk,
    // collect_region. A routine that throws leaves its old chunk, its paint
    // bit and describe_owed on `slot` (the slot it held before), then the
    // exception goes on. False when a routine took it from its place. The
    // describe engine and describe_for_capture both describe through here.
    [[nodiscard]] bool describe_control(Control& control, tracker::Slot slot, bool invalidated);
    // Published checking's test of a localized description (E-3 fix): the
    // old and the new chunk draw the same outside `area` (the union of the
    // localized rectangles, in the control's coordinates); a difference
    // fails fast naming the control, whose invalidate(Rect) understated its
    // change.
    void check_localized_claim(const Control& control, const DisplayChunk& previous, const DisplayChunk& current,
                               Rect area);
    // The handover of a capture at the surface's own scale: the subtrees in
    // `roots` described (describe_for_capture), the veil gathered when
    // `with_veil`, the check, presenting. A capture at another scale
    // records as it paints and does not present.
    void settle_capture_for_presenting(std::span<const Control::Ptr> roots, bool with_veil);
    // paint_rectangles timed against the paint budget
    // (HousekeepingExpectation::paint_within_budget).
    stxlib::Optional<PaintReceipt> paint_timed(Painter& painter, std::span<const Rect> rectangles,
                                            bool explicit_request);
    // One paint pass over `rectangles` (window coordinates, disjoint after
    // merging). With `explicit_request`, every plane paints each rectangle;
    // otherwise each plane paints only where it holds damage.
    stxlib::Optional<PaintReceipt> paint_rectangles(Painter& painter, std::span<const Rect> rectangles,
                                                 bool explicit_request);

    SurfaceRoot& surface_;
    FrameState& frame_;
};

} // namespace gui_forms::detail
