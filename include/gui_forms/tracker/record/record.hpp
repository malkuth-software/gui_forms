#pragma once

// A control's tracker record (structure refactor, stage 1; the tracker
// design, option A): the state the tracker keeps for one control, in the
// control's own allocation. Control derives from Record (a private base,
// declared as RecordStorage), so a record lives exactly as long as its
// control, in a surface or not, and keeps its address for the control's
// whole life; a move between surfaces changes which segment indexes it,
// never where it is.
//
// The record is made of sections, each a plain struct with one stated
// writer, reached only through a named function of this header, so that
// tools/check_layers.py can hold each section to the areas allowed to use
// it (manifests/tracker_sections.toml):
// - link (link_of): the segment that indexes the record and the slot it
//   has there. Written by the segment's owner, the surface root, at attach
//   and detach; read by everyone.
// - root (root_records): the surface root's records about the control,
//   among them its dirty marks and its layout transaction (stage C, 2.1).
//   Written and read by the surface root (and its window), through
//   ControlTreeAccess; a detached control's own marks write them through
//   the same accessors.
// - layout (writable_layout_generations, layout_generations): the
//   control's measure generation and layout revision (stage C, 2.1).
//   Written by the control; read by the control and the surface root.
// - own (writable_own_facts, own_facts): what the control answers of itself, sampled from its
//   public virtuals: its type constants, and its published states with the
//   facts the part painter reads from it (stage B). Written by the control;
//   read by the surface root, its window and the resolver.
// - granted (granted_by_tree): what the control's container and the tree grant
//   it: the effective values a parent passes down. Written by the tree code
//   (Control's own, on the control's thread); read by everyone.
// - authored (writable_authored_facts, authored_facts; stage C, 2.8): what
//   the control's author set that the resolver and the engine read: its
//   stable identity, classes, inline style rules, composite look, authored
//   back colour (views of the control's own storage, which lives as long
//   as the record) and its committed arranged size. Written by the control;
//   read by the resolver, the engine and the surface root.
// - style (style_marks): the control's count of whole-control paint marks
//   and its style revision. Written by the control; read by the resolver.
// - resolver (resolver_slot): one owned, type-erased object, the
//   resolver's per-control memo. Made, read and written by the resolver
//   only; destroyed with the record.
// - parts (parts_slot): one owned, type-erased object, the control's
//   retained specification (stage B; src/core/tracker/parts/
//   specified_parts.hpp). Written by the surface root's specification pass,
//   read by its presenter; destroyed with the record.
// - presenter (presenter_slot): one owned, type-erased object, what the
//   presenter keeps per control (stage C, 2.7; src/core/tracker/presenter/
//   presenter_records.hpp): its parts' light-plane composites and its
//   clear-face warning. Written and read by the surface root's presenting
//   services; released when the control leaves its surface and with the
//   record.
//
// Owner: the control, as its base. Who reaches a record: the control
// itself, and holders of ControlTreeAccess::record. The segment holds a
// record's address while it indexes it, and lets go before the control
// leaves its surface.
// Threads: the record is used on the thread that uses its control; an
// indexed record only on its segment's surface root's thread.

#include "gui_forms/anatomy/types/anatomy_types.hpp"
#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include "gui_forms/dirty.hpp"
#include "gui_forms/display/types/display_types.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/theme/types/control_visual_types.hpp"
#include "gui_forms/tracker/segment/segment.hpp"
#include "gui_forms/types/geometry/geometry.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"
#include "gui_forms/types/scale_frame/scale_frame.hpp"

#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include <stxlib/optional.hpp>

namespace gui_forms {
struct ControlAnatomy;
struct PaintGroupEffect;
class Theme;
class CompiledThemeRules;
namespace detail {
class DisplayChunk;
class CompositeLook;
} // namespace detail
} // namespace gui_forms

namespace gui_forms::detail::tracker {

// Where a record is indexed: the segment and the slot it has there. Both
// are empty while no segment indexes the record. In the sanitizer tree
// (GUI_FORMS_CHECKED_BORROWS) the segment pointer lends checked borrows,
// and every attach and detach ends the copies lent before.
struct GUI_FORMS_API Link final {
    LendingPointer<Segment> segment{};
    Slot slot{};
    // The record of the control's parent while the segment indexes both
    // (stage C, 2.8): set at attach, cleared at detach, by the segment's
    // owner. Observed; null for the surface's root and while detached.
    const RecordStorage* parent{};
};

// The surface root's records about a control: what the root keeps per
// control between its passes. Written and read by the surface root,
// through ControlTreeAccess; a control outside any surface writes them
// itself through the same accessors, on the paths where no root marks for
// it. Every member keeps its value across a detach unless the root resets
// it there, so what survives a move survives it in the record.
// Where a control is placed for describing and drawing (the three engines,
// E-1). Writer: the surface root, at attach, at arrange and when a scaling
// ancestor's frame changes; readers: the describe engine and collect.
struct GUI_FORMS_API Placed final {
    // The control's frame scale (decision 3): the product of its ancestors'
    // content-frame scales, and the root frame's above the window's root;
    // its description is recorded at the surface's scale times it. Written
    // at attach and by a subtree walk when a scaling ancestor's frame
    // changes (SurfaceRoot::refresh_frame_scale).
    double frame_scale{1.0};
};

struct GUI_FORMS_API RootRecords final {
    // The control's own dirty marks (Control::dirty): the kinds of work owed
    // to the control itself. Set by the root's marks and settle (and a
    // detached control's own marks), cleared by the layout pass (measure,
    // arrange) and by recording its chunk or leaving it hidden (paint). The
    // semantics and accessibility bits are never cleared here (the root's
    // semantic generation is their validity). A new control is dirty in
    // every kind.
    Dirty dirty{Dirty::layout | Dirty::paint | Dirty::hit_test | Dirty::semantics};
    // The control's layout transaction (Control::suspend_layout,
    // resume_layout, layout_transaction_state): the suspension depth;
    // whether a layout mark arrived while suspended (deferred); and the
    // requests made and committed (the root commits a deferred request at
    // the end of a flush, SurfaceRoot::commit_layout_requests).
    std::uint32_t layout_suspend_depth{};
    bool layout_deferred{};
    std::uint64_t layout_requested_revision{};
    std::uint64_t layout_committed_revision{};

    // The kinds of dirty work pending in the control or below it: the
    // subtree summary the mark and settle walks keep and the layout and
    // paint walks read. A new control is dirty in every kind.
    Dirty subtree_dirty{Dirty::layout | Dirty::paint | Dirty::hit_test | Dirty::semantics};

    // The kept drawing record. The display chunk the root's paint last
    // recorded for the control (null until one is), which survives a move;
    // the root counts the attached controls that hold one
    // (SurfaceRoot::display_cache_entries) at attach, detach and forget.
    std::shared_ptr<const DisplayChunk> display_chunk{};
    // The window-frame scale the chunk was recorded at (SurfaceRoot::
    // paint_recursive records at the window's scale times it); a chunk
    // recorded at another is recorded again.
    double recorded_frame_scale{1.0};
    // Whether the root counts the control among those whose current chunk
    // draws a live surface (SurfaceRoot::note_live_surface).
    bool counted_live_surface{};
    // Where the control is placed for describing and drawing (Placed).
    Placed placed{};
    // The visual outsets the control was last painted with, so that damage
    // covers what it painted even after they shrink.
    Insets last_painted_visual_outsets{};
    // The reach of the content effect last painted, so that a smaller or
    // removed effect still damages what the larger one spread over.
    double last_painted_effect_reach{};
    // Under forced high contrast, the shown content effect without its
    // colour stages (SurfaceRoot::painted_content_effect), and the shown
    // effect it was made from; replaced when that changes.
    std::shared_ptr<const PaintGroupEffect> contrast_content_effect{};
    std::shared_ptr<const PaintGroupEffect> contrast_effect_source{};

    // The arranges the root's layout pass has called on the control,
    // counted just before each call. With the control's own mark
    // (Own::dock_arrange_mark) it says whether the arrange the pass last
    // called reached Control::arrange.
    std::uint64_t arrange_calls{};
    // The paint plane the root has placed the control on: the control's
    // authored plane (Own::paint_plane) from its attach and each
    // SurfaceRoot::change_paint_plane.
    PaintPlane placed_plane{PaintPlane::control};
    // Whether the control is its window's hovered control, the one the
    // pointer was last over (stage T4, hot states). Only the root sets it,
    // before the control sees the enter or leave; Control::
    // base_anatomy_states reports it as hot.
    bool pointer_over{};
    // Whether the root is telling the control of an attach or a detach, when
    // its tree may not change: the guard the control's tree edits check
    // even after the root's own flag has gone (on_detached_from_window).
    bool lifecycle_notification{};
    // The window's map of the control's children into its own coordinates
    // while it carries out a contain or cover (SurfaceRoot::
    // check_viewport_owner); the identity otherwise, and from every detach.
    ScaleFrame content_frame{};
};

// The control's own style counts, which the resolver reads to know whether
// what it kept for the control still stands. Written by the control only.
struct GUI_FORMS_API StyleMarks final {
    // The whole-control paint marks taken (every change of the control's
    // own facts marks Dirty::paint on it). Starts at 1, so a memo made
    // under 0 is stale.
    std::uint64_t paint_marks{1U};
    // The content marks taken (Dirty::style: what the control's parts are
    // made of changed). The control's kept resolutions stand on this count,
    // not on paint_marks, so a state's paint mark keeps them. Starts at 1.
    std::uint64_t content_marks{1U};
    // The changes of the control's own style facts (classes, inline style,
    // look, theme) and of its parent. Starts at 1, as above.
    std::uint64_t revision{1U};
};

// What the control's author set that the theme side reads (stage C, 2.8).
// Written by the control (at construction, and where each fact changes);
// read by the resolver, the engine and the surface root. The pointers view
// the control's own storage and are valid for the record's life; a null
// pointer is a fact the control does not have (no inline style, no
// composite look).
struct GUI_FORMS_API Authored final {
    // The control's stable identity's text (Control::stable_id().value()),
    // a view of the control's own identity, which never changes.
    std::string_view stable_id{};
    // Its style classes, in order (Control::classes).
    const std::vector<std::string>* classes{};
    // Its compiled inline style rules (Control::inline_style_rules).
    const CompiledThemeRules* inline_style_rules{};
    // Its composite look, whose rules are compiled per theme
    // (Control::look_rules).
    const detail::CompositeLook* composite_look{};
    // Its own back colour (Control::back_color), none for none.
    const stxlib::Optional<Color>* back_color{};
    // The size its last finished arrange committed (Control::
    // committed_arranged_bounds).
    Size arranged_size{};
};

// The control's layout generations (stage C, 2.1). Written by the control
// (its marks, and the root's marks through them); read by the control and
// the surface root.
struct GUI_FORMS_API LayoutGenerations final {
    // The measure cache's validity (Control::measure_generation): advanced
    // by every measure mark on the control, compared by the cache. Zero
    // marks an empty cache entry, so it starts at 1; a 64-bit count never
    // wraps back to it.
    std::uint64_t measure_generation{1U};
    // Advanced by every mark (Control::invalidate, add_dirty,
    // advance_layout_revision): part of the key of the control's own kept
    // layout (Control::layout_key).
    std::uint64_t layout_revision{};
};

// One owned object of a type the tracker does not know: an object pointer
// and the function that destroys it. The slot destroys what it holds when
// it is given another object, when it is reset and when it ends (with its
// record). Only the object's maker reads it, and converts the pointer back
// to the type it made (static_cast from void*). Not copied: it owns.
class GUI_FORMS_API OwnedSlot final {
public:
    // Destroys an object of the maker's type; never throws.
    using Destroy = void (*)(void* object) noexcept;

    OwnedSlot() noexcept = default;
    OwnedSlot(const OwnedSlot&) = delete;
    OwnedSlot& operator=(const OwnedSlot&) = delete;
    OwnedSlot(OwnedSlot&&) = delete;
    OwnedSlot& operator=(OwnedSlot&&) = delete;
    ~OwnedSlot() { reset(); }

    // The object held, or null.
    [[nodiscard]] void* get() const noexcept { return object_; }
    // Takes ownership of `object`, which `destroy` (not null when `object`
    // is not) destroys; the object held before is destroyed first. A null
    // `object` only resets.
    void adopt(void* object, Destroy destroy) noexcept {
        reset();
        if (object == nullptr) return;
        object_ = object;
        destroy_ = destroy;
    }
    // Destroys the object held, if any; the slot is empty after.
    void reset() noexcept {
        void* const held = object_;
        const Destroy destroy = destroy_;
        object_ = nullptr;
        destroy_ = nullptr;
        if (held != nullptr && destroy != nullptr) destroy(held);
    }

private:
    void* object_{};
    Destroy destroy_{};
};

// The record's class is RecordStorage, so that the name a class derived
// from Control sees injected from this base is RecordStorage, not a name
// as common as Record; everyone else says Record.
// The answers a control type gives that never change for an object of that
// type (Control's virtual type questions), sampled once, when a segment
// first indexes the control.
struct GUI_FORMS_API TypeConstants final {
    bool paints_content{};
    bool shows_media_content{};
    bool size_depends_on_content{};
    bool sizes_children_from_content{};
    bool measures_children_in_arrange{};
    bool scales_design_space{};
    bool clicks_primary_button_only{};
    bool supports_dialog_command{};
    Dirty focus_invalidation{Dirty::none};
    Dirty child_touch_escalation{Dirty::none};
    // Whether the type follows the framework's states (structure refactor
    // stage B, 2.6; Control::follow_framework_states): its routine's output
    // depends only on its own state and on pointer over, focused and the
    // focus cue, so that a change of those three may present a remembered
    // specification instead of running the routine. Off unless declared.
    bool follows_framework_states{};
    // Whether a following type also follows a change of its effective
    // enablement by a remembered variant (stage C, 2.6): as
    // follows_framework_states unless the type declined it (Control::
    // decline_enablement_following: Button, whose enablement restarts a
    // glow).
    bool follows_enablement{};
    // Whether the type's visual outsets depend on the window (its client
    // size and the control's place in it; stage C, 2.2: BusinessCard's hand
    // presentation), declared by Control::outsets_follow_window. The root
    // marks such a control's paint when the client size changes and samples
    // its outsets again after each layout flush. Off unless declared.
    bool outsets_follow_window{};
    // Whether the type's paint routine draws its parts from its part
    // declaration, each keyed (stage C, 2.10), declared by Control::
    // paint_declared_parts: under published checking every part entry its
    // specification stores is compared with the declaration, and an unkeyed
    // one is a finding. Off unless declared.
    bool paints_declared_parts{};
    // The type's anatomy, which lives for the program (a static descriptor).
    const ControlAnatomy* anatomy{};
};

// The values a parent passes down, combined with the control's own
// properties (Control::inherited_values): the effective values. Made again
// from the parent's when `generation` is older than the generation the
// reader holds, so a read costs one step, not a walk to the root.
// `theme_override` is the nearest theme override at or above the control
// (null for none); its owner keeps it.
struct GUI_FORMS_API GrantedValues final {
    std::uint64_t generation{};
    const Theme* theme_override{};
    stxlib::Optional<Color> back_color{};
    stxlib::Optional<Color> fore_color{};
    CursorKind cursor{CursorKind::arrow};
    bool visible{};
    bool enabled{};
    bool ceremonial{};
};

// What the control's container and the tree grant it.
struct GUI_FORMS_API Granted final {
    GrantedValues values{};
    // The slot the control's layout container assigns it (Control::
    // set_child_layout), without touching its authored requested bounds;
    // empty for an unmanaged child, and from every change of its parent.
    stxlib::Optional<Rect> layout_slot{};
    // Whether its layout container collapsed it (Control::
    // set_child_layout_collapsed): out of the effective surface until the
    // parent reveals it.
    bool layout_collapsed{};
};

// What the control publishes of itself. Written by the control only.
struct GUI_FORMS_API Own final {
    // Whether `constants` holds the sampled answers; until then a reader
    // asks the virtuals.
    bool sampled{};
    TypeConstants constants{};
    // The paint plane the control asks for (Control::set_paint_plane,
    // paint_plane()).
    PaintPlane paint_plane{PaintPlane::control};
    // The root's arrange count (RootRecords::arrange_calls) when
    // Control::arrange last ran; none before it first runs.
    std::uint64_t dock_arrange_mark{std::numeric_limits<std::uint64_t>::max()};

    // The published states (structure refactor stage B, 2.5): what
    // anatomy_states() answered when last sampled (Control::
    // sample_published_states), at the settle of each paint mark and at the
    // framework's hover and focus changes that mark no paint. Read in the
    // paint pass in place of the virtual (ControlTreeAccess::
    // published_states). `states_sampled` is false before the first sample
    // and while one is being taken, so that a sample that failed is never
    // read; readers then ask the virtual.
    bool states_sampled{};
    AnatomyStateSet states{};
    // Sampled with the states: what the part painter reads from the control
    // besides them (Control::visual_status, specimen_states and
    // application_colours_suspended). In stage B the engine still reads
    // them from the control; stage C reads them here.
    ControlVisualStatus visual_status{ControlVisualStatus::normal};
    AnatomyStateSet specimen_states{};
    bool application_colours_suspended{};

    // The geometry reports (structure refactor stage C, 2.2): what
    // Control::effective_visual_outsets() and child_viewport_rectangle()
    // answered when last sampled (Control::sample_geometry_reports): at the
    // settle of every touch of the control and at every subtree mark over
    // it, where its states are sampled at the framework's changes, when its
    // arrange commits its bounds and after the root's arrange step, after
    // each run of its routines, and after a layout flush for a type whose
    // outsets follow the window. Read in the paint pass in place of the
    // virtuals (ControlTreeAccess::effective_visual_outsets,
    // child_viewport_rectangle). `reports_sampled` is false before the
    // first sample.
    bool reports_sampled{};
    Insets visual_outsets{};
    Rect child_viewport{};
};

class RecordStorage;
using Record = RecordStorage;

// The record's link: where it is indexed.
[[nodiscard]] inline Link& link_of(Record& record) noexcept;
[[nodiscard]] inline const Link& link_of(const Record& record) noexcept;
// The surface root's records about the control.
[[nodiscard]] inline RootRecords& root_records(Record& record) noexcept;
[[nodiscard]] inline const RootRecords& root_records(const Record& record) noexcept;
// What the tree grants the control. Mutable through a const record: the
// effective values are made again from const reads.
[[nodiscard]] inline Granted& granted_by_tree(const Record& record) noexcept;
// What the control publishes of itself: the control's writable view, and
// everyone's read-only one (two names, so that the section check can hold
// the writes to the control).
[[nodiscard]] inline Own& writable_own_facts(Record& record) noexcept;
[[nodiscard]] inline const Own& own_facts(const Record& record) noexcept;
// The control's sampling of its type constants from a const read, while
// not yet sampled (the own section is mutable for this one use).
[[nodiscard]] inline Own& sampling_own_facts(const Record& record) noexcept;
// What the control's author set: the control's writable view, and the
// read-only one.
[[nodiscard]] inline Authored& writable_authored_facts(Record& record) noexcept;
[[nodiscard]] inline const Authored& authored_facts(const Record& record) noexcept;
// The control's layout generations: the control's writable view, and the
// read-only one (two names, as own's).
[[nodiscard]] inline LayoutGenerations& writable_layout_generations(Record& record) noexcept;
[[nodiscard]] inline const LayoutGenerations& layout_generations(const Record& record) noexcept;
// The control's style counts.
[[nodiscard]] inline StyleMarks& style_marks(Record& record) noexcept;
[[nodiscard]] inline const StyleMarks& style_marks(const Record& record) noexcept;
// The resolver's slot. Mutable through a const record: the resolver makes
// its memo on first use from const resolution calls.
[[nodiscard]] inline OwnedSlot& resolver_slot(const Record& record) noexcept;
// The parts slot: the control's retained specification (tracker::
// SpecifiedParts, made by ensure_specified_parts). Mutable through a const
// record, as the resolver's: the root reaches it from const reads too.
[[nodiscard]] inline OwnedSlot& parts_slot(const Record& record) noexcept;
// The presenter's slot (tracker::PresenterRecords). Mutable through a const
// record: the presenter reaches it while recording from const reads.
[[nodiscard]] inline OwnedSlot& presenter_slot(const Record& record) noexcept;

// A control's tracker record. Not copied: a record is its control's.
class GUI_FORMS_API RecordStorage {
public:
    RecordStorage() noexcept = default;
    RecordStorage(const RecordStorage&) = delete;
    RecordStorage& operator=(const RecordStorage&) = delete;
    RecordStorage(RecordStorage&&) = delete;
    RecordStorage& operator=(RecordStorage&&) = delete;
    ~RecordStorage() = default;

private:
    friend Link& link_of(Record& record) noexcept;
    friend const Link& link_of(const Record& record) noexcept;
    friend RootRecords& root_records(Record& record) noexcept;
    friend const RootRecords& root_records(const Record& record) noexcept;
    friend Granted& granted_by_tree(const Record& record) noexcept;
    friend Own& writable_own_facts(Record& record) noexcept;
    friend Own& sampling_own_facts(const Record& record) noexcept;
    friend const Own& own_facts(const Record& record) noexcept;
    friend Authored& writable_authored_facts(Record& record) noexcept;
    friend const Authored& authored_facts(const Record& record) noexcept;
    friend LayoutGenerations& writable_layout_generations(Record& record) noexcept;
    friend const LayoutGenerations& layout_generations(const Record& record) noexcept;
    friend StyleMarks& style_marks(Record& record) noexcept;
    friend const StyleMarks& style_marks(const Record& record) noexcept;
    friend OwnedSlot& resolver_slot(const Record& record) noexcept;
    friend OwnedSlot& parts_slot(const Record& record) noexcept;
    friend OwnedSlot& presenter_slot(const Record& record) noexcept;

    // The sections. Their storage names carry the tracker prefix so that
    // no name of a class derived from Control is hidden by them or meets
    // them in an ambiguous lookup.
    Link tracker_link_{};
    RootRecords tracker_root_{};
    // Mutable: the type constants may be sampled from a const read
    // (sampling_own_facts).
    mutable Own tracker_own_{};
    // Mutable: the effective values are made again from const reads.
    mutable Granted tracker_granted_{};
    Authored tracker_authored_{};
    LayoutGenerations tracker_layout_{};
    StyleMarks tracker_style_{};
    // Mutable: made on first use from const resolution calls (resolver_slot).
    mutable OwnedSlot tracker_resolver_{};
    // Mutable: made on first use by the specification pass (parts_slot).
    mutable OwnedSlot tracker_parts_{};
    // Mutable: made on first use by the presenter (presenter_slot).
    mutable OwnedSlot tracker_presenter_{};
};

inline Link& link_of(Record& record) noexcept { return record.tracker_link_; }
inline const Link& link_of(const Record& record) noexcept { return record.tracker_link_; }
inline RootRecords& root_records(Record& record) noexcept { return record.tracker_root_; }
inline const RootRecords& root_records(const Record& record) noexcept { return record.tracker_root_; }
inline Granted& granted_by_tree(const Record& record) noexcept { return record.tracker_granted_; }
inline Own& writable_own_facts(Record& record) noexcept { return record.tracker_own_; }
inline Own& sampling_own_facts(const Record& record) noexcept { return record.tracker_own_; }
inline const Own& own_facts(const Record& record) noexcept { return record.tracker_own_; }
inline Authored& writable_authored_facts(Record& record) noexcept { return record.tracker_authored_; }
inline const Authored& authored_facts(const Record& record) noexcept { return record.tracker_authored_; }
inline LayoutGenerations& writable_layout_generations(Record& record) noexcept { return record.tracker_layout_; }
inline const LayoutGenerations& layout_generations(const Record& record) noexcept { return record.tracker_layout_; }
inline StyleMarks& style_marks(Record& record) noexcept { return record.tracker_style_; }
inline const StyleMarks& style_marks(const Record& record) noexcept { return record.tracker_style_; }
inline OwnedSlot& resolver_slot(const Record& record) noexcept { return record.tracker_resolver_; }
inline OwnedSlot& parts_slot(const Record& record) noexcept { return record.tracker_parts_; }
inline OwnedSlot& presenter_slot(const Record& record) noexcept { return record.tracker_presenter_; }

} // namespace gui_forms::detail::tracker
