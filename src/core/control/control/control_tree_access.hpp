#pragma once

// The authority of a control's root over the control (R2 of the 1.1
// restructure, roadmap RESTRUCTURE_PLAN_R1_R5.md section 3.3; it mirrors
// SurfaceTreeAccess, the control's authority over its root): exactly the
// control state and hooks the root reads, writes and raises while it
// attaches, lays out, paints, routes input and focus, publishes changes,
// restyles and dispatches, and nothing else of Control's private parts.
//
// Holder: SurfaceRoot (src/core/surface_root/**), Window (its
// presentation's reads of the tree, src/core/window/presentation/) and the
// style resolver (a control's tracker record, and the inherited generation,
// section "Style resolution" below).
//
// Rights: a field function returns the field itself, by reference, so the
// holder reads and writes it as it did through friendship; a hook function
// calls the hook, virtually where it is virtual. The holder keeps no
// reference past the call that made it, except where the root already owns
// the state it names (the control's slot, its display chunk), as before.
//
// Stale use: the holder reaches only controls attached to it (it checks
// indexed_by against its own segment first, as every call site does), or a
// control it is attaching or detaching under its lifecycle guard.
// surface_root_ answers from the control's tracker record: the owner of the
// segment that indexes it. The
// functions are static, inline, one call each and keep nothing: Release
// builds inline every call, so the generated code is the code friendship
// gave (section 3.4, checked with compare_codegen.py).
//
// The input hooks are forwarded here, not through ControlInputAccess,
// which stays the entry for code that hands one control an event directly.

#include "gui_forms/control/control/control.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string_view>
#include <utility>

namespace gui_forms::detail {

// Published checking's switch (set_published_checking, control.cpp), read
// inline on the root's walks: one relaxed load.
extern std::atomic<bool> published_checking_flag;

class ControlTreeAccess final {
public:
    ControlTreeAccess() = delete;

    // Presenting's guard (stage C, 2.3): under published checking, a hook below that runs control code fails
    // fast when the control's root is presenting (after the handover). One relaxed load when checking is off.
    static void guard_presenting(const Control& control, std::string_view hook) noexcept {
        if (published_checking_flag.load(std::memory_order_relaxed)) {
            control.check_not_presenting(hook);
        }
    }
    // Whether the control is being initialized (begin_init without its end_init): the specification pass leaves
    // it at its last specification until end_init (stage C, 2.3).
    [[nodiscard]] static bool initializing(const Control& control) noexcept { return control.initializing(); }

    // --- The tracker record: the control's record (a private base of Control), and the control a record
    // belongs to. control_of is the one named downcast from a record: every Record is a Control's base (its
    // other constructions are the tests' own records, which never reach a surface), so the downcast is exact
    // for a record a segment indexes.
    [[nodiscard]] static tracker::Record& record(Control& control) noexcept { return control; }
    [[nodiscard]] static const tracker::Record& record(const Control& control) noexcept { return control; }
    [[nodiscard]] static Control& control_of(tracker::Record& record) noexcept {
        Control& control = static_cast<Control&>(record);
        return control;
    }
    [[nodiscard]] static const Control& control_of(const tracker::Record& record) noexcept {
        const Control& control = static_cast<const Control&>(record);
        return control;
    }

    // --- Tree links: the control's root, parent and children, its slot in the root's segment,
    // and its identities.
    using ChildList = Control::ChildList;
    // The root whose segment indexes the control's record, or null: read through the record's link. The root
    // writes the link (attach, detach, forget), never this answer.
    [[nodiscard]] static SurfaceRoot* indexing_root(const Control& control) noexcept { return control.attached_root(); }
    // The control's type constants, inline and by reference to the record's sampled ones; the slow path
    // (Control::checked_type_constants, out of line) only while not yet sampled or with published checking
    // on. And the root's sampling of them when a segment first indexes the control.
    [[nodiscard]] static const tracker::TypeConstants& type_constants(const Control& control) noexcept {
        const tracker::Own& own = tracker::own_facts(record(control));
        if (own.sampled && !published_checking_flag.load(std::memory_order_relaxed)) {
            return own.constants;
        }
        return control.checked_type_constants();
    }
    static void sample_type_constants(Control& control) noexcept { control.sample_type_constants(); }
    // The published states (stage B, 2.5): the root samples them at the settle of a paint mark, before the
    // control's paint damage bounds are computed (visual_outsets may resolve from them), and at its hover and
    // focus changes that mark no paint; the engine and the resolver read them (in the paint pass, the sample;
    // elsewhere, the virtual: Control::published_anatomy_states).
    static void sample_published_states(Control& control) {
        guard_presenting(control, " states sampled while presenting");
        control.sample_published_states();
    }
    [[nodiscard]] static AnatomyStateSet published_states(const Control& control) {
        return control.published_anatomy_states();
    }
    static void adopt_published_states(Control& control, AnatomyStateSet states) noexcept {
        control.adopt_published_states(states);
    }
    // The control's whole-control paint marks taken (tracker::StyleMarks::paint_marks), by which following
    // (stage B, 2.6) tells whether any mark but the one it made came since it last looked.
    [[nodiscard]] static std::uint64_t paint_mark_count(const Control& control) noexcept {
        return tracker::style_marks(record(control)).paint_marks;
    }
    // Membership by segment identity, one load: whether `segment` indexes the control's record (the root's
    // guard, with its own segment), and whether any segment does (the control is attached somewhere).
    [[nodiscard]] static bool indexed_by(const Control& control, const tracker::Segment& segment) noexcept {
        const tracker::Segment* const indexing = tracker::link_of(record(control)).segment;
        return indexing == &segment;
    }
    [[nodiscard]] static bool indexed(const Control& control) noexcept {
        const tracker::Segment* const indexing = tracker::link_of(record(control)).segment;
        return indexing != nullptr;
    }
    [[nodiscard]] static BorrowedPointer<SurfaceRoot> surface_root(const Control& control) noexcept {
        return control.surface_root();
    }
    static Control::WeakPtr& parent_(Control& control) noexcept { return control.parent_; }
    static const Control::WeakPtr& parent_(const Control& control) noexcept { return control.parent_; }
    static Control*& parent_link_(Control& control) noexcept { return control.parent_link_; }
    static Control* const& parent_link_(const Control& control) noexcept { return control.parent_link_; }
    static Control::ChildList& children_(Control& control) noexcept { return control.children_; }
    static const Control::ChildList& children_(const Control& control) noexcept { return control.children_; }
    static std::uint64_t& children_revision_(Control& control) noexcept { return control.children_revision_; }
    static const std::uint64_t& children_revision_(const Control& control) noexcept {
        return control.children_revision_;
    }
    static std::uint64_t& added_at_revision_(Control& control) noexcept { return control.added_at_revision_; }
    static const std::uint64_t& added_at_revision_(const Control& control) noexcept {
        return control.added_at_revision_;
    }
    [[nodiscard]] static std::uint64_t subtree_size(const Control& control) noexcept { return control.subtree_size(); }
    static tracker::Slot& link_slot(Control& control) noexcept { return tracker::link_of(record(control)).slot; }
    static const tracker::Slot& link_slot(const Control& control) noexcept {
        return tracker::link_of(record(control)).slot;
    }
    static RuntimeId& runtime_id_(Control& control) noexcept { return control.runtime_id_; }
    static const RuntimeId& runtime_id_(const Control& control) noexcept { return control.runtime_id_; }
    static StableId& stable_id_(Control& control) noexcept { return control.stable_id_; }
    static const StableId& stable_id_(const Control& control) noexcept { return control.stable_id_; }

    // --- Dirty state: the control's own and its subtree's invalidation marks.
    // The control's own marks are the root's records (stage C, 2.1).
    static Dirty& root_dirty(Control& control) noexcept { return tracker::root_records(record(control)).dirty; }
    static const Dirty& root_dirty(const Control& control) noexcept {
        return tracker::root_records(record(control)).dirty;
    }
    static Dirty& root_subtree_dirty(Control& control) noexcept {
        return tracker::root_records(record(control)).subtree_dirty;
    }
    static const Dirty& root_subtree_dirty(const Control& control) noexcept {
        return tracker::root_records(record(control)).subtree_dirty;
    }
    static void add_dirty(Control& control, Dirty dirty) noexcept { control.add_dirty(dirty); }
    static void clear_dirty(Control& control, Dirty dirty) noexcept { control.clear_dirty(dirty); }
    static void clear_subtree_dirty(Control& control, Dirty dirty) noexcept {
        Dirty& summary = tracker::root_records(record(control)).subtree_dirty;
        summary = without_dirty(summary, dirty);
    }

    // --- Layout: the requested and arranged bounds, the content frame, the layout suspension and deferral and
    // the revisions. (The viewport check's mark and the deferred-layout listing are the segment's slot marks.)
    static Rect& arranged_bounds_(Control& control) noexcept { return control.arranged_bounds_; }
    static const Rect& arranged_bounds_(const Control& control) noexcept { return control.arranged_bounds_; }
    static Rect& requested_bounds_(Control& control) noexcept { return control.requested_bounds_; }
    static const Rect& requested_bounds_(const Control& control) noexcept { return control.requested_bounds_; }
    static ScaleFrame& root_content_frame(Control& control) noexcept {
        return tracker::root_records(record(control)).content_frame;
    }
    static const ScaleFrame& root_content_frame(const Control& control) noexcept {
        return tracker::root_records(record(control)).content_frame;
    }
    static bool& granted_layout_collapsed(Control& control) noexcept {
        return tracker::granted_by_tree(record(control)).layout_collapsed;
    }
    static const bool& granted_layout_collapsed(const Control& control) noexcept {
        return tracker::granted_by_tree(record(control)).layout_collapsed;
    }
    // The layout transaction is the root's records (stage C, 2.1).
    static std::uint32_t& root_layout_suspend_depth(Control& control) noexcept {
        return tracker::root_records(record(control)).layout_suspend_depth;
    }
    static const std::uint32_t& root_layout_suspend_depth(const Control& control) noexcept {
        return tracker::root_records(record(control)).layout_suspend_depth;
    }
    static bool& root_layout_deferred(Control& control) noexcept {
        return tracker::root_records(record(control)).layout_deferred;
    }
    static const bool& root_layout_deferred(const Control& control) noexcept {
        return tracker::root_records(record(control)).layout_deferred;
    }
    static std::uint64_t& root_layout_requested_revision(Control& control) noexcept {
        return tracker::root_records(record(control)).layout_requested_revision;
    }
    static const std::uint64_t& root_layout_requested_revision(const Control& control) noexcept {
        return tracker::root_records(record(control)).layout_requested_revision;
    }
    static std::uint64_t& root_layout_committed_revision(Control& control) noexcept {
        return tracker::root_records(record(control)).layout_committed_revision;
    }
    static const std::uint64_t& root_layout_committed_revision(const Control& control) noexcept {
        return tracker::root_records(record(control)).layout_committed_revision;
    }
    // Whether the arrange the root's pass last called reached Control::arrange: the control's mark equals
    // the root's count. The root counts each arrange it is about to call (note_arrange_called).
    [[nodiscard]] static bool arranged_by_dock_layout(const Control& control) noexcept {
        const std::uint64_t mark = tracker::own_facts(record(control)).dock_arrange_mark;
        const bool reached = mark == tracker::root_records(record(control)).arrange_calls;
        return reached;
    }
    [[nodiscard]] static std::uint64_t arrange_calls(const Control& control) noexcept {
        return tracker::root_records(record(control)).arrange_calls;
    }
    static void note_arrange_called(Control& control) noexcept {
        ++tracker::root_records(record(control)).arrange_calls;
    }
    static stxlib::Optional<Rect>& granted_layout_slot(Control& control) noexcept {
        return tracker::granted_by_tree(record(control)).layout_slot;
    }
    static const stxlib::Optional<Rect>& granted_layout_slot(const Control& control) noexcept {
        return tracker::granted_by_tree(record(control)).layout_slot;
    }
    static Event<Rect>& arranged_bounds_changed_(Control& control) noexcept { return control.arranged_bounds_changed_; }
    static const Event<Rect>& arranged_bounds_changed_(const Control& control) noexcept {
        return control.arranged_bounds_changed_;
    }
    // The child viewport as published (stage C, 2.2): in the paint pass the sample, elsewhere the virtual
    // (Control::published_child_viewport).
    [[nodiscard]] static Rect child_viewport_rectangle(const Control& control) noexcept {
        return control.published_child_viewport();
    }
    static void on_layout(Control& control) {
        guard_presenting(control, " on_layout while presenting");
        control.on_layout();
    }

    // --- Paint: the plane, the recorded display chunk, the visual outsets and the decorations the root paints.
    // The plane the root placed the control on (RootRecords::placed_plane); the control's authored plane is
    // its public paint_plane().
    static PaintPlane& placed_plane(Control& control) noexcept {
        return tracker::root_records(record(control)).placed_plane;
    }
    static const PaintPlane& placed_plane(const Control& control) noexcept {
        return tracker::root_records(record(control)).placed_plane;
    }
    // The plane the control's overlay is drawn in (Control::paints_overlay):
    // its own, or the control plane for a control in the backplane, so that
    // the overlay lies above every descendant the control plane draws.
    [[nodiscard]] static PaintPlane overlay_plane(const Control& control) noexcept {
        const PaintPlane own = placed_plane(control);
        const PaintPlane plane = own == PaintPlane::backplane ? PaintPlane::control : own;
        return plane;
    }
    static std::shared_ptr<const detail::DisplayChunk>& root_display_chunk(Control& control) noexcept {
        return tracker::root_records(record(control)).display_chunk;
    }
    static const std::shared_ptr<const detail::DisplayChunk>& root_display_chunk(const Control& control) noexcept {
        return tracker::root_records(record(control)).display_chunk;
    }
    // The visual outsets as published (stage C, 2.2): in the paint pass the sample, elsewhere the virtuals
    // (Control::published_visual_outsets). The root samples both geometry reports (sample_geometry_reports)
    // at the settle of each touch of the control, at each subtree mark over it, after its arrange step,
    // after each run of its routines, where the framework's changes sample its states, and after a layout
    // flush for a type whose outsets follow the window.
    [[nodiscard]] static Insets effective_visual_outsets(const Control& control) noexcept {
        return control.published_visual_outsets();
    }
    static void sample_geometry_reports(Control& control) noexcept {
        guard_presenting(control, " geometry reports sampled while presenting");
        control.sample_geometry_reports();
    }
    static Insets& root_last_painted_visual_outsets(Control& control) noexcept {
        return tracker::root_records(record(control)).last_painted_visual_outsets;
    }
    static const Insets& root_last_painted_visual_outsets(const Control& control) noexcept {
        return tracker::root_records(record(control)).last_painted_visual_outsets;
    }
    static double& root_last_painted_effect_reach(Control& control) noexcept {
        return tracker::root_records(record(control)).last_painted_effect_reach;
    }
    static const double& root_last_painted_effect_reach(const Control& control) noexcept {
        return tracker::root_records(record(control)).last_painted_effect_reach;
    }
    static double& root_frame_scale(Control& control) noexcept {
        return tracker::root_records(record(control)).placed.frame_scale;
    }
    static const double& root_frame_scale(const Control& control) noexcept {
        return tracker::root_records(record(control)).placed.frame_scale;
    }
    static double& root_recorded_frame_scale(Control& control) noexcept {
        return tracker::root_records(record(control)).recorded_frame_scale;
    }
    static const double& root_recorded_frame_scale(const Control& control) noexcept {
        return tracker::root_records(record(control)).recorded_frame_scale;
    }
    static void on_paint_background(Control& control, PaintEventArgs& arguments) {
        guard_presenting(control, " on_paint_background while presenting");
        control.on_paint_background(arguments);
    }
    static void on_paint_overlay(Control& control, Painter& painter, Rect local_damage) {
        guard_presenting(control, " on_paint_overlay while presenting");
        control.on_paint_overlay(painter, local_damage);
    }
    [[nodiscard]] static bool paints_overlay(const Control& control) noexcept { return control.paints_overlay(); }
    [[nodiscard]] static std::size_t overlay_hit_rectangles(
        const Control& control, std::span<Rect, maximum_overlay_hit_rectangles> into) noexcept {
        const std::size_t count = control.overlay_hit_rectangles(into);
        return count;
    }
    static void paint_owned_decorations(const Control& control,
                                        Painter& painter,
                                        Rect bounds,
                                        OwnerDecorationLayer layer) {
        guard_presenting(control, " owned decorations painted while presenting");
        control.paint_owned_decorations(painter, bounds, layer);
    }
    static void paint_borders(Control& control, Painter& painter) {
        guard_presenting(control, " borders painted while presenting");
        control.paint_layout_outline(painter);
        control.paint_active_border(painter);
    }
    static std::vector<OwnerDecorationRecipe>& owned_decorations_(Control& control) noexcept {
        return control.owned_decorations_;
    }
    static const std::vector<OwnerDecorationRecipe>& owned_decorations_(const Control& control) noexcept {
        return control.owned_decorations_;
    }
    static std::unique_ptr<Control::ActiveBorderState>& active_border_(Control& control) noexcept {
        return control.active_border_;
    }
    static const std::unique_ptr<Control::ActiveBorderState>& active_border_(const Control& control) noexcept {
        return control.active_border_;
    }
    static std::shared_ptr<const PaintGroupEffect>& root_contrast_content_effect(Control& control) noexcept {
        return tracker::root_records(record(control)).contrast_content_effect;
    }
    static const std::shared_ptr<const PaintGroupEffect>& root_contrast_content_effect(const Control& control) noexcept {
        return tracker::root_records(record(control)).contrast_content_effect;
    }
    static std::shared_ptr<const PaintGroupEffect>& root_contrast_effect_source(Control& control) noexcept {
        return tracker::root_records(record(control)).contrast_effect_source;
    }
    static const std::shared_ptr<const PaintGroupEffect>& root_contrast_effect_source(const Control& control) noexcept {
        return tracker::root_records(record(control)).contrast_effect_source;
    }
    static ControlVisualStatus& visual_status_(Control& control) noexcept { return control.visual_status_; }
    static const ControlVisualStatus& visual_status_(const Control& control) noexcept { return control.visual_status_; }
    static void refresh_theme_content_effect(Control& control) {
        guard_presenting(control, " content effect refreshed while presenting");
        control.refresh_theme_content_effect();
    }
    static void check_published_facts(const Control& control) { control.check_published_facts(); }
    // The class's part declaration as the routine reads it (stage C, 2.10: published checking compares each
    // keyed part entry with it).
    [[nodiscard]] static PartGeometryBuffer published_part_geometry(const Control& control) {
        return control.published_part_geometry();
    }
    // The clear-face warning's text, written once per control by the presenter (stage C, 2.7).
    static void write_clear_face_warning(const Control& control) noexcept { control.write_clear_face_warning(); }

    // --- Input and focus: the routed input hooks the root raises and the observation records it reads.
    static Event<bool>& focus_observed_(Control& control) noexcept { return control.focus_observed_; }
    static const Event<bool>& focus_observed_(const Control& control) noexcept { return control.focus_observed_; }
    static bool& gesture_input_(Control& control) noexcept { return control.gesture_input_; }
    static const bool& gesture_input_(const Control& control) noexcept { return control.gesture_input_; }
    static std::unique_ptr<Control::KeyEvents>& key_events_(Control& control) noexcept { return control.key_events_; }
    static const std::unique_ptr<Control::KeyEvents>& key_events_(const Control& control) noexcept {
        return control.key_events_;
    }
    static std::unique_ptr<Control::MouseEvents>& mouse_events_(Control& control) noexcept {
        return control.mouse_events_;
    }
    static const std::unique_ptr<Control::MouseEvents>& mouse_events_(const Control& control) noexcept {
        return control.mouse_events_;
    }
    static void on_change_ui_cues(Control& control, bool visible) { control.on_change_ui_cues(visible); }
    static void on_click(Control& control) { control.on_click(); }
    static void on_double_click(Control& control) { control.on_double_click(); }
    static void on_drag_drop(Control& control, DragEvent& event) { control.on_drag_drop(event); }
    static void on_drag_enter(Control& control, DragEvent& event) { control.on_drag_enter(event); }
    static void on_drag_leave(Control& control, DragEvent& event) { control.on_drag_leave(event); }
    static void on_drag_over(Control& control, DragEvent& event) { control.on_drag_over(event); }
    static void on_enter(Control& control) { control.on_enter(); }
    static void on_scale_settled(Control& control, double scale) { control.on_scale_settled(scale); }
    static void on_gesture(Control& control, GestureEventArgs& arguments) { control.on_gesture(arguments); }
    static void on_got_focus(Control& control) { control.on_got_focus(); }
    static void on_key_down(Control& control, KeyEventArgs& arguments) { control.on_key_down(arguments); }
    static void on_key_press(Control& control, KeyPressEventArgs& arguments) { control.on_key_press(arguments); }
    static void on_key_up(Control& control, KeyEventArgs& arguments) { control.on_key_up(arguments); }
    static void on_leave(Control& control) { control.on_leave(); }
    static void on_lost_focus(Control& control) { control.on_lost_focus(); }
    static void on_mouse_capture_changed(Control& control) { control.on_mouse_capture_changed(); }
    static void on_mouse_click(Control& control, MouseEventArgs& arguments) { control.on_mouse_click(arguments); }
    static void on_mouse_double_click(Control& control, MouseEventArgs& arguments) {
        control.on_mouse_double_click(arguments);
    }
    static void on_mouse_down(Control& control, MouseEventArgs& arguments) { control.on_mouse_down(arguments); }
    static void on_mouse_enter(Control& control) { control.on_mouse_enter(); }
    static void on_mouse_hover(Control& control) { control.on_mouse_hover(); }
    static void on_mouse_leave(Control& control) { control.on_mouse_leave(); }
    static void on_mouse_move(Control& control, MouseEventArgs& arguments) { control.on_mouse_move(arguments); }
    static void on_mouse_up(Control& control, MouseEventArgs& arguments) { control.on_mouse_up(arguments); }
    static void on_mouse_wheel(Control& control, MouseEventArgs& arguments) { control.on_mouse_wheel(arguments); }
    static void on_preview_key_down(Control& control, PreviewKeyDownEventArgs& arguments) {
        control.on_preview_key_down(arguments);
    }
    static Event<const PointerEvent&>& pointer_observed_(Control& control) noexcept {
        return control.pointer_observed_;
    }
    static const Event<const PointerEvent&>& pointer_observed_(const Control& control) noexcept {
        return control.pointer_observed_;
    }
    static bool& root_pointer_over(Control& control) noexcept {
        return tracker::root_records(record(control)).pointer_over;
    }
    static const bool& root_pointer_over(const Control& control) noexcept {
        return tracker::root_records(record(control)).pointer_over;
    }
    static Event<const PointerEvent&>& pointer_preview_observed_(Control& control) noexcept {
        return control.pointer_preview_observed_;
    }
    static const Event<const PointerEvent&>& pointer_preview_observed_(const Control& control) noexcept {
        return control.pointer_preview_observed_;
    }
    static std::unique_ptr<Control::RelativePointerEvents>& relative_pointer_events_(Control& control) noexcept {
        return control.relative_pointer_events_;
    }
    static const std::unique_ptr<Control::RelativePointerEvents>& relative_pointer_events_(
        const Control& control) noexcept {
        return control.relative_pointer_events_;
    }

    // --- Lifecycle and style: the attach and detach notices, change publication, validation and the restyle
    // steps the root drives.
    static void on_attached_to_window(Control& control) { control.on_attached_to_window(); }
    static void on_attachment_committed(Control& control) noexcept { control.on_attachment_committed(); }
    static void on_detaching_from_window(Control& control, SurfaceRoot& former_window) noexcept {
        control.on_detaching_from_window(former_window);
    }
    static void on_detached_from_window(Control& control) noexcept { control.on_detached_from_window(); }
    static bool& root_lifecycle_notification(Control& control) noexcept {
        return tracker::root_records(record(control)).lifecycle_notification;
    }
    static const bool& root_lifecycle_notification(const Control& control) noexcept {
        return tracker::root_records(record(control)).lifecycle_notification;
    }
    template <typename... EventArguments, typename... Values>
    static void publish_change(Control& control, Event<EventArguments...>& event, Values&&... values) {
        control.publish_change(event, std::forward<Values>(values)...);
    }
    static void publish_change(Control& control, const void* event_key, std::function<void()> publication) {
        control.publish_change(event_key, std::move(publication));
    }
    template <typename Publication>
    static void publish_change(Control& control, const void* event_key, Publication&& publication) {
        control.publish_change(event_key, std::forward<Publication>(publication));
    }
    [[nodiscard]] static bool perform_validation(Control& control, Control* destination, bool bulk) {
        return control.perform_validation(destination, bulk);
    }
    [[nodiscard]] static AutoValidate authored_auto_validate(const Control& control) noexcept {
        return control.authored_auto_validate();
    }
    static std::shared_ptr<const Theme>& theme_override_(Control& control) noexcept { return control.theme_override_; }
    static const std::shared_ptr<const Theme>& theme_override_(const Control& control) noexcept {
        return control.theme_override_;
    }
    static void prepare_composite_look(Control& control) { control.prepare_composite_look(); }
    static void prepare_composite_looks(Control& control) { control.prepare_composite_looks(); }
    static void release_composite_look(Control& control) noexcept { control.release_composite_look(); }
    [[nodiscard]] static bool collect_inline_restyles(Control& control,
                                                      const Theme& theme,
                                                      std::vector<detail::InlineRestyle>& restyles,
                                                      std::vector<ThemeCompileDiagnostic>& diagnostics) {
        return control.collect_inline_restyles(theme, restyles, diagnostics);
    }
    static void commit_inline_restyles(std::vector<detail::InlineRestyle>& restyles) {
        Control::commit_inline_restyles(restyles);
    }
    static void refresh_text_font(Control& control) noexcept { control.refresh_text_font(); }
    [[nodiscard]] static bool record_media_change(Control& control) noexcept { return control.record_media_change(); }
    [[nodiscard]] static Dirty settle_style_layout(Control& control) noexcept { return control.settle_style_layout(); }
    [[nodiscard]] static bool style_layout_owed(const Control& control) noexcept { return control.style_layout_owed(); }
    [[nodiscard]] static bool reads_ancestors(const Control& control) noexcept { return control.reads_ancestors(); }
    static void refresh_inline_style(Control& control) { control.refresh_inline_style(); }
    [[nodiscard]] static bool theme_sheet_due(const Control& control) noexcept { return control.theme_sheet_due(); }
    static bool compile_theme_sheet(Control& control) { return control.compile_theme_sheet(); }
    static void validate_authored_surface_material_images(const Control& control, const SurfaceMaterial& material) {
        control.validate_authored_surface_material_images(material);
    }
    static std::optional<SurfaceMaterial>& authored_surface_material_(Control& control) noexcept {
        return control.authored_surface_material_;
    }
    static const std::optional<SurfaceMaterial>& authored_surface_material_(const Control& control) noexcept {
        return control.authored_surface_material_;
    }
    static void advance_inherited_generation() noexcept { Control::advance_inherited_generation(); }

    // --- Dialog and mnemonic: the default and cancel buttons, dialog commands and mnemonics.
    [[nodiscard]] static bool supports_dialog_command(const Control& control) noexcept {
        return type_constants(control).supports_dialog_command;
    }
    [[nodiscard]] static bool perform_dialog_command(Control& control) { return control.perform_dialog_command(); }
    static void notify_default(Control& control, bool value) { control.notify_default(value); }
    static void assign_cancel_dialog_result(Control& control) { control.assign_cancel_dialog_result(); }
    [[nodiscard]] static bool mnemonic_matches(const Control& control, char32_t character) noexcept {
        return control.mnemonic_matches(character);
    }
    static bool process_mnemonic_self(Control& control, char32_t character) {
        return control.process_mnemonic_self(character);
    }

    // --- Style resolution: the process's inherited-value generation, one of the counts that say whether what
    // the resolver kept for a control stands. (The resolver's memo and the control's own style counts are
    // sections of the control's tracker record: tracker::resolver_slot and tracker::style_marks.)
    [[nodiscard]] static std::uint64_t inherited_generation() noexcept {
        return Control::inherited_generation_.load(std::memory_order_relaxed);
    }

    // --- Dispatcher: the control's dispatcher binding, guarded by its mutex.
    static Mutex& dispatcher_mutex_(Control& control) noexcept { return control.dispatcher_mutex_; }
    static Mutex& dispatcher_mutex_(const Control& control) noexcept { return control.dispatcher_mutex_; }
    static std::shared_ptr<detail::DispatcherState>& dispatcher_state_(Control& control) noexcept {
        return control.dispatcher_state_;
    }
    static const std::shared_ptr<detail::DispatcherState>& dispatcher_state_(const Control& control) noexcept {
        return control.dispatcher_state_;
    }
};

} // namespace gui_forms::detail
