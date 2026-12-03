#pragma once

// A control's tracker record (structure refactor, stage 1; the tracker
// design, option A): the state the tracker keeps for one control, in the
// control's own allocation. Control derives from Record (a private base),
// so a record lives exactly as long as its control, in a surface or not,
// and keeps its address for the control's whole life; a move between
// surfaces changes which segment indexes it, never where it is.
//
// The record is made of sections, each a plain struct with one stated
// writer, reached only through a named function of this header, so that
// tools/check_layers.py can hold each section to the areas allowed to use
// it (manifests/tracker_sections.toml):
// - link (link_of): the segment that indexes the record and the slot it
//   has there. Written by the segment's owner, the surface root, at attach
//   and detach; read by everyone.
// - root (root_records): the surface root's records about the control.
//   Written and read by the surface root (and its window), through
//   ControlTreeAccess; a detached control's own marks write them through
//   the same accessors.
//
// Owner: the control, as its base. Who reaches a record: the control
// itself, and holders of ControlTreeAccess::record. The segment holds a
// record's address while it indexes it, and lets go before the control
// leaves its surface.
// Threads: the record is used on the thread that uses its control; an
// indexed record only on its segment's surface root's thread.

#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include "gui_forms/dirty.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/tracker/segment/segment.hpp"
#include "gui_forms/types/geometry/geometry.hpp"
#include "gui_forms/types/scale_frame/scale_frame.hpp"

#include <memory>

namespace gui_forms {
struct PaintGroupEffect;
namespace detail {
class DisplayChunk;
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
};

// The surface root's records about a control: what the root keeps per
// control between its passes. Written and read by the surface root,
// through ControlTreeAccess; a control outside any surface writes them
// itself through the same accessors, on the paths where no root marks for
// it. Every member keeps its value across a detach unless the root resets
// it there, so what survives a move survives it in the record.
struct GUI_FORMS_API RootRecords final {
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

    // The window's map of the control's children into its own coordinates
    // while it carries out a contain or cover (SurfaceRoot::
    // check_viewport_owner); the identity otherwise, and from every detach.
    ScaleFrame content_frame{};
};

class Record;

// The record's link: where it is indexed.
[[nodiscard]] inline Link& link_of(Record& record) noexcept;
[[nodiscard]] inline const Link& link_of(const Record& record) noexcept;
// The surface root's records about the control.
[[nodiscard]] inline RootRecords& root_records(Record& record) noexcept;
[[nodiscard]] inline const RootRecords& root_records(const Record& record) noexcept;

// A control's tracker record. Not copied: a record is its control's.
class GUI_FORMS_API Record {
public:
    Record() noexcept = default;
    Record(const Record&) = delete;
    Record& operator=(const Record&) = delete;
    ~Record() = default;

private:
    friend Link& link_of(Record& record) noexcept;
    friend const Link& link_of(const Record& record) noexcept;
    friend RootRecords& root_records(Record& record) noexcept;
    friend const RootRecords& root_records(const Record& record) noexcept;

    // The sections. Their storage names carry the tracker prefix so that
    // no name of a class derived from Control is hidden by them or meets
    // them in an ambiguous lookup.
    Link tracker_link_{};
    RootRecords tracker_root_{};
};

inline Link& link_of(Record& record) noexcept { return record.tracker_link_; }
inline const Link& link_of(const Record& record) noexcept { return record.tracker_link_; }
inline RootRecords& root_records(Record& record) noexcept { return record.tracker_root_; }
inline const RootRecords& root_records(const Record& record) noexcept { return record.tracker_root_; }

} // namespace gui_forms::detail::tracker
