#pragma once

// The authority of the tree's node over the root it is attached to (B10):
// attaching, detaching, disposing and forgetting subtrees; the dirty marks
// and the settle and layout reads behind them; the eligibility, availability
// and tooltip-text notices; the containing-block registrations; the opaque
// cover note; the thread check and the lifecycle-notification guard; and the
// focus moves a command activation makes; and whether the root has seen a
// pointer event (Control::pointer_location); and, for the tests and the
// cover benchmark, the automatic opaque cover switch.
//
// Holder: Control (the cover switch: tests and benchmarks).
//
// Stale use: a control reaches its root only through its record's segment
// link (Control::attached_root: the segment's owner, by root_of), which the
// root sets at attach and clears at detach (or forgets in
// forget_destroyed_subtree), so a control never calls into a root it is not
// attached to; every call site checks the pointer first. The functions are
// static and keep nothing.

#include "gui_forms/surface_root/surface_root.hpp"

#include <span>
#include <string_view>

namespace gui_forms::detail {

class SurfaceTreeAccess final {
public:
    SurfaceTreeAccess() = delete;

    // The surface root a segment's owner is: the one named downcast from a
    // tracker::SegmentOwner. Every SegmentOwner is a SurfaceRoot's base
    // (its constructor is protected and nothing else names it as a base),
    // so the downcast is exact.
    [[nodiscard]] static SurfaceRoot& root_of(tracker::SegmentOwner& owner) noexcept {
        SurfaceRoot& root = static_cast<SurfaceRoot&>(owner);
        return root;
    }
    [[nodiscard]] static const SurfaceRoot& root_of(const tracker::SegmentOwner& owner) noexcept {
        const SurfaceRoot& root = static_cast<const SurfaceRoot&>(owner);
        return root;
    }
    // The window that presents `root`, or null for a root presented some
    // other way (a sub-surface): Control::window()'s answer, read through
    // the control's segment.
    [[nodiscard]] static Window* presenting_window(const SurfaceRoot& root) noexcept {
        Window* const window = root.presenting_window_;
        return window;
    }

    // std::logic_error naming `operation` off the root's thread.
    // Whether the root has dispatched a pointer event: before one, a
    // control's pointer_location is all zero, as its window's is.
    [[nodiscard]] static bool pointer_seen(const SurfaceRoot& root) noexcept {
        const bool seen = root.pointer_seen();
        return seen;
    }
    static void require_root_thread(SurfaceRoot& root, std::string_view operation) {
        root.require_root_thread(operation);
    }
    // The root's style rows, made on first use, and its style generation,
    // a fact of its segment's header (style_place.hpp).
    [[nodiscard]] static StyleRows& style_rows(const SurfaceRoot& root);
    [[nodiscard]] static std::uint64_t style_generation(const SurfaceRoot& root) noexcept {
        const std::uint64_t generation = root.segment_.style_generation();
        return generation;
    }
    static void advance_style_generation(const SurfaceRoot& root) noexcept {
        root.segment_.advance_style_generation();
    }
    // Whether the root's resolution writing scope is open: a frame sequence
    // runs on it (detail::FrameState::resolution_writing), or the root is
    // settling its marks or laying out (settle_dirty, the layout flush),
    // wherever they run from. The resolver keeps what it resolves for the
    // root's controls only then. The settle is where GUI.Forms decides: the
    // damage bounds a paint mark places read the control's outsets, and a
    // layout measures with its fonts, so what those reads resolve is what
    // the settle writes, between frames too (an input's hit test, a
    // metrics read and a geometry read each settle first).
    [[nodiscard]] static bool resolution_writing(const SurfaceRoot& root) noexcept {
        if (root.frame_.resolution_writing > 0U) {
            return true;
        }
        const bool settling = root.frame_phases_.within(detail::FramePhase::settling) ||
                              root.frame_phases_.within(detail::FramePhase::laying_out);
        return settling;
    }
    // Counts a read of `root`'s control that found no resolution the settle
    // wrote (MetricsSnapshot::fresh_resolutions); true when the count
    // reached a new power of two, where the caller reports the key
    // (report_fresh_resolution).
    [[nodiscard]] static bool note_fresh_resolution(const SurfaceRoot& root) noexcept {
        const bool report = root.metrics_.record_fresh_resolution();
        return report;
    }
    static void report_fresh_resolution(const SurfaceRoot& root, const std::string_view kind,
                                        const std::string_view control, const std::string_view key) noexcept {
        root.metrics_.report_fresh_resolution(kind, control, key);
    }
    // Whether the root is in a paint pass (paint, or a capture's lease): the
    // specification pass and presenting, where published states are read in
    // place of the virtual (Control::published_anatomy_states).
    [[nodiscard]] static bool painting(const SurfaceRoot& root) noexcept {
        const bool result = root.routines_running();
        return result;
    }
    // The window's draw order changed (D-2): a child list reordered, a
    // content effect set (Control).
    static void draw_order_changed(SurfaceRoot& root) noexcept { root.mark_draw_order_stale(); }
    // A control's own content effect was set (Control::set_content_effect):
    // what the group spreads over is damaged (SurfaceRoot::damage_content_effect).
    static void content_effect_changed(SurfaceRoot& root, const Control& control) {
        root.damage_content_effect(control);
    }
    // A control ended its initialization (Control::end_init): what was
    // deferred for it while it was initializing is owed again (E-3).
    static void end_initialization(SurfaceRoot& root, Control& control) noexcept { root.restore_deferred(control); }
    // Whether the root is presenting (stage C, 2.3): after the handover, where
    // no control code may run (Control::check_not_presenting).
    [[nodiscard]] static bool presenting(const SurfaceRoot& root) noexcept {
        const bool result = root.presenting_now();
        return result;
    }
    // Whether the root is telling controls of an attach or a detach, when the
    // tree may not change.
    [[nodiscard]] static bool in_lifecycle_notification(const SurfaceRoot& root) noexcept {
        const bool result = root.frame_phases_.within(FramePhase::lifecycle_notification);
        return result;
    }

    static void validate_subtree_registration(const SurfaceRoot& root, const Control& control) {
        root.validate_subtree_registration(control);
    }
    static void attach_subtree(SurfaceRoot& root, const Control::Ptr& control, const Control::WeakPtr& parent) {
        root.attach_subtree(control, parent);
    }
    static void detach_subtree(SurfaceRoot& root, const Control::Ptr& control) { root.detach_subtree(control); }
    static void dispose_subtree(SurfaceRoot& root, const Control::Ptr& control) noexcept {
        root.dispose_subtree(control);
    }
    // The backstop for a control destroyed while still attached (~Control).
    static void forget_destroyed_subtree(SurfaceRoot& root, Control& control) noexcept {
        root.forget_destroyed_subtree(control);
    }
    // Control::set_gesture_input's report (SurfaceRoot::gesture_input_requested).
    static void note_gesture_input_change(SurfaceRoot& root, const Control& control) noexcept {
        root.note_gesture_input_change(control);
    }
    static void refresh_ancestor_summaries(SurfaceRoot& root, Control& first) noexcept {
        root.refresh_ancestor_summaries(first);
    }

    static void mark_dirty(SurfaceRoot& root, Control& control, Dirty dirty) { root.mark_dirty(control, dirty); }
    static void mark_paint_dirty(SurfaceRoot& root, Control& control, Rect local_damage) {
        root.mark_paint_dirty(control, local_damage);
    }
    static void mark_subtree_dirty(SurfaceRoot& root, Control& control, Dirty dirty,
                                   tracker::StateOnlyMark states_only) {
        root.mark_subtree_dirty(control, dirty, states_only);
    }
    // Control::invalidate_states (stage C, 2.6): a state mark, decided at the settle.
    static void mark_states(SurfaceRoot& root, Control& control) { root.mark_states(control); }
    // Control::mark_items_moved (stage C, 2.9).
    static void mark_items_moved(SurfaceRoot& root, Control& control) { root.mark_items_moved(control); }
    // Control::scroll_content (stage C, 2.9): its copy moved the control's
    // pixels; the bands it marks next are the copy's (null when done).
    static void note_scroll_copied(SurfaceRoot& root, Control& control) { root.note_scroll_copied(control); }
    static void set_scroll_bands(SurfaceRoot& root, const Control* control) noexcept { root.scroll_bands_ = control; }
    static void owe_scroll_copy(SurfaceRoot& root, Control& scroller, Point moved) {
        root.owe_scroll_copy(scroller, moved);
    }
    static void mark_child_layout_slot(SurfaceRoot& root, Control& control, bool moved_only) {
        root.mark_child_layout_slot(control, moved_only);
    }
    // SurfaceRoot::refuse_arrange_outside_slot: Control::arrange and
    // arrange_self ask it first and change nothing when it refuses.
    [[nodiscard]] static bool refuse_arrange_outside_slot(SurfaceRoot& root, const Control& control) noexcept {
        const bool refused = root.refuse_arrange_outside_slot(control);
        return refused;
    }
    // Layout liveness (SurfaceRoot::report_layout_liveness): records `code`
    // against `control` once when the layout pass is arranging it now, and
    // returns whether it was. ScrollableControl asks it when its position
    // moves, the one holder besides Control.
    static bool report_if_arranging(SurfaceRoot& root, const Control& control, LayoutDiagnosticCode code) noexcept {
        if (!root.arranging_in_layout_pass(control)) {
            return false;
        }
        root.report_layout_liveness(control, code);
        return true;
    }
    static void change_paint_plane(SurfaceRoot& root, Control& control, PaintPlane plane) {
        root.change_paint_plane(control, plane);
    }
    static void note_content_gather(SurfaceRoot& root, Control& control) { root.note_content_gather(control); }
    static void note_opaque_cover(SurfaceRoot& root, const Control& control, const Painter& painter,
                                  Rect local) noexcept {
        root.note_opaque_cover(control, painter, local);
    }
    // Automatic opaque covers on or off (SurfaceRoot::automatic_covers_):
    // for the tests and the benchmark that compare a paint with and without
    // them. Chunks recorded before keep the covers they were recorded with.
    static void set_automatic_covers(SurfaceRoot& root, bool automatic) noexcept {
        root.automatic_covers_ = automatic;
    }
    static void list_layout_deferred(SurfaceRoot& root, Control& control) noexcept {
        root.list_layout_deferred(control);
    }
    // The one settle behind a control's reads (stage C, 2.4; SurfaceRoot::settle_for_read).
    static void settle_for_read(SurfaceRoot& root, ReadSettle kind) { root.settle_for_read(kind); }
    [[nodiscard]] static Rect absolute_bounds_of(const SurfaceRoot& root, const Control& control) {
        const Rect result = root.absolute_bounds_of(control);
        return result;
    }
    [[nodiscard]] static ScaleFrame local_frame_of(const SurfaceRoot& root, const Control& control) {
        const ScaleFrame result = root.local_frame_of(control);
        return result;
    }

    static void note_containing_block(SurfaceRoot& root, const Control& child, const Control& ancestor) {
        root.note_containing_block(child, ancestor);
    }
    static void set_containing_block_dependencies(SurfaceRoot& root, Control& dependent,
                                                  std::span<const RuntimeId> watched) {
        root.set_containing_block_dependencies(dependent, watched);
    }
    static void mark_containing_block_dependents(SurfaceRoot& root, Control& watched) {
        root.mark_containing_block_dependents(watched);
    }

    static void on_eligibility_changed(SurfaceRoot& root, const Control::Ptr& control) {
        root.on_eligibility_changed(control);
    }
    static void on_eligibility_restored(SurfaceRoot& root, const Control::Ptr& control) {
        root.on_eligibility_restored(control);
    }
    static void on_enabled_withdrawn(SurfaceRoot& root, const Control::Ptr& control) {
        root.on_enabled_withdrawn(control);
    }
    static void refresh_focus_ring(SurfaceRoot& root) { root.refresh_focus_ring(); }
    static void on_hit_test_transparency_changed(SurfaceRoot& root, const Control::Ptr& control) {
        root.on_hit_test_transparency_changed(control);
    }
    static void publish_control_availability(SurfaceRoot& root, Control& control) {
        root.publish_control_availability(control);
    }
    static void tool_tip_text_changed(SurfaceRoot& root, Control& control) { root.tool_tip_text_changed(control); }

    [[nodiscard]] static bool validate_command_activation(SurfaceRoot& root, const Control::Ptr& destination) {
        const bool result = root.validate_command_activation(destination);
        return result;
    }
    [[nodiscard]] static bool move_focus_after(SurfaceRoot& root, const Control::Ptr& origin) {
        const bool result = root.move_focus_after(origin);
        return result;
    }
    [[nodiscard]] static Control::Ptr focus_target_after(const SurfaceRoot& root, const Control& origin) {
        Control::Ptr target = root.focus_target_after(origin);
        return target;
    }
};

} // namespace gui_forms::detail
