// The three engines (structure refactor E-3; ENGINES_DESIGN.md): the frame
// as one fixed sequence, run before the region is asked for.
//
//   settle    the marks recorded since the last frame, each decided once;
//   resolve   each control owing its resolution (resolve_owed);
//   layout    measure and arrange what is marked for it;
//   describe  each shown control owing its description (describe_owed)
//             runs its paint routines once, into its specification and
//             chunk; one not shown is deferred (describe_deferred);
//   present   each control owing a presentation (present_owed) is recorded
//             again from its specification, no routine run;
//   collect   each control described or presented puts the union of its
//             old and new chunk's extents on the repaint list.
//
// Each engine walks its segment bitset by index, in slot order: nothing is
// visited for a control with no bit, and no tree is walked but the ancestor
// links of the controls with a bit (shown, the window frame).

#include "gui_forms/surface_root/surface_root.hpp"

#include "engine_recorders.hpp"
#include "../../display/replay/replay_display_chunk.hpp"
#include "../../tracker/parts/specified_parts.hpp"
#include "../../control/control/control_tree_access.hpp"
#include "../../control/control/control_tree_walk.hpp"
#include "../../failure/fail_fast.hpp"
#include "../overlay/overlay_attachment.hpp"
#include "gui_forms/control/product/resolved_product.hpp"
#include "gui_forms/resources/application_resources/application_resources.hpp"
#include "gui_forms/tracker/record/record.hpp"
#include "gui_forms/tracker/segment/segment.hpp"

#include <stxlib/numeric_text.hpp>
#include <algorithm>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace gui_forms {

namespace detail {

void destroy_engine_recorders(EngineRecorders* const recorders) noexcept {
    delete recorders;
}

} // namespace detail

// Restores on unwinding what describe_control's run cleared before the
// routines (decision 7): the control's old description, its paint bit and
// its describe_owed bit, when the control is still the slot's. Dismissed
// once the run returned. Owner: describe_control's frame.
class SurfaceRoot::DescribeUnwind final {
public:
    DescribeUnwind(SurfaceRoot& root, Control& control, const detail::tracker::Slot slot,
                   const std::shared_ptr<const detail::DisplayChunk>& previous) noexcept
        : root_(root), control_(control), slot_(slot), previous_(previous) {}
    DescribeUnwind(const DescribeUnwind&) = delete;
    DescribeUnwind& operator=(const DescribeUnwind&) = delete;
    DescribeUnwind(DescribeUnwind&&) = delete;
    DescribeUnwind& operator=(DescribeUnwind&&) = delete;
    ~DescribeUnwind() {
        if (dismissed_) return;
        if (!detail::ControlTreeAccess::indexed_by(control_, root_.segment_) ||
            !(detail::ControlTreeAccess::link_slot(control_) == slot_)) {
            return;
        }
        detail::ControlTreeAccess::root_display_chunk(control_) = previous_;
        root_.note_frame_plan_picture(control_);
        detail::ControlTreeAccess::root_dirty(control_) |= Dirty::paint;
        root_.segment_.set_frame_bit(slot_, detail::tracker::FrameBit::describe_owed);
    }
    void dismiss() noexcept { dismissed_ = true; }

private:
    SurfaceRoot& root_;
    Control& control_;
    detail::tracker::Slot slot_;
    const std::shared_ptr<const detail::DisplayChunk>& previous_;
    bool dismissed_{};
};

// Gives the controls after `position` in the frame's snapshot
// (engine_indices_) their describe_owed bits back on unwinding (the thrower's
// own came back through DescribeUnwind), and clears the snapshot. Dismissed
// once the loop finished. Owner: run_describe_engine's frame.
class SurfaceRoot::SnapshotUnwind final {
public:
    SnapshotUnwind(SurfaceRoot& root, const std::size_t& position) noexcept : root_(root), position_(position) {}
    SnapshotUnwind(const SnapshotUnwind&) = delete;
    SnapshotUnwind& operator=(const SnapshotUnwind&) = delete;
    SnapshotUnwind(SnapshotUnwind&&) = delete;
    SnapshotUnwind& operator=(SnapshotUnwind&&) = delete;
    ~SnapshotUnwind() {
        if (dismissed_) return;
        for (std::size_t later = position_ + 1U; later < root_.engine_indices_.size(); ++later) {
            detail::tracker::Record* const owing = root_.segment_.record_at_index(root_.engine_indices_[later]);
            if (owing == nullptr) continue;
            root_.segment_.set_frame_bit(
                detail::ControlTreeAccess::link_slot(detail::ControlTreeAccess::control_of(*owing)),
                detail::tracker::FrameBit::describe_owed);
        }
        root_.engine_indices_.clear();
    }
    void dismiss() noexcept { dismissed_ = true; }

private:
    SurfaceRoot& root_;
    const std::size_t& position_;
    bool dismissed_{};
};

detail::EngineRecorders& SurfaceRoot::engine_recorders() {
    if (!engine_recorders_) {
        std::unique_ptr<detail::EngineRecorders> made = std::make_unique<detail::EngineRecorders>();
        engine_recorders_.reset(made.release());
    }
    return *engine_recorders_;
}

namespace {

// Whether an engine run takes `control`: the backplane run (`backplane_run`)
// takes the controls placed in the backplane plane, the other run the rest.
bool engine_run_takes(const Control& control, const bool backplane_run) noexcept {
    const bool backplane = detail::ControlTreeAccess::placed_plane(control) == PaintPlane::backplane;
    return backplane == backplane_run;
}

} // namespace

void SurfaceRoot::prepare_frame() {
    if (frame_phases_.within(detail::FramePhase::preparing) || routines_running() || presenting_now()) return;
    const detail::FramePhaseScope preparing(frame_phases_, detail::FramePhase::preparing);
    frame_described_ = 0U;
    frame_presented_ = 0U;
    frame_visited_ = 0U;
    settle_dirty();
    run_resolve_engine();
    ensure_layout(true);
    if (!root_ || !(*root_).is_alive()) return;
    // With retained presenting off the walks record as they paint (the
    // reference path): the settle placed the damage, and the window's
    // backplane image is made between the backplane plane's recording and
    // the rest (record_ahead).
    if (!detail::retained_presenting()) return;
    // The kept draw order after layout and before describe (D-2).
    refresh_draw_order();
    // Paint first, then display, never a partial frame (owner, 2026-12-05).
    // The window's backplane image is made of its material and the
    // backplane plane's chunks alone (make_window_backplane): those are
    // described and presented first, the image made from them, and only
    // then is anything that reads it described, once.
    run_describe_engine(EnginePlanes::backplane);
    run_present_engine(EnginePlanes::backplane);
    make_window_backplane(DeviceScale{scale()});
    // Glass over a backplane those descriptions changed shows the change in
    // this frame (E9-B): presented from its specification below, or
    // described there when it owes that anyway.
    present_backplane_readers();
    run_describe_engine(EnginePlanes::rest);
    run_present_engine(EnginePlanes::rest);
    // Readers a routine's mark of the backplane plane damaged while the
    // rest was described: presented at the next frame, after its image.
    present_backplane_readers();
    // The settle of the window's plan: every chunk the engines replaced
    // noted its entry as it was written (note_display_chunk_change), a
    // rebuilt draw order marked the plan whole; placed once, here, from
    // the chunks the controls now hold, so that Gather only selects.
    refresh_frame_plan();
    // The input that arrived while the routines ran. An image atlas's fills
    // they deferred wait for the frame's end (the paint pass's, or
    // take_damage's when it leaves nothing to paint): written now, their
    // pixels would reach this frame's draw through the chunks already
    // described, which show the slot's old content.
    schedule_deferred_input_drain();
}

void SurfaceRoot::run_resolve_engine() {
    if (!segment_.frame_bits_pending(detail::tracker::FrameBit::resolve_owed)) return;
    engine_indices_.clear();
    static_cast<void>(segment_.take_frame_bits(detail::tracker::FrameBit::resolve_owed, engine_indices_));
    for (const std::uint32_t index : engine_indices_) {
        detail::tracker::Record* const record = segment_.record_at_index(index);
        if (record == nullptr) continue;
        product::make_current(detail::ControlTreeAccess::control_of(*record));
    }
    engine_indices_.clear();
}

void SurfaceRoot::run_describe_engine(const EnginePlanes planes) {
    if (!segment_.frame_bits_pending(detail::tracker::FrameBit::describe_owed)) return;
    // One snapshot per frame: a mark a routine makes sets the bit again for
    // the next frame.
    engine_indices_.clear();
    static_cast<void>(segment_.take_frame_bits(detail::tracker::FrameBit::describe_owed, engine_indices_));
    const detail::FramePhaseScope describing(frame_phases_, detail::FramePhase::describing);
    std::size_t position = 0U;
    // A routine that throws: the controls after it still owe theirs.
    SnapshotUnwind unwind(*this, position);
    for (; position < engine_indices_.size(); ++position) {
        // A set bit is a live slot: a release clears its bits. A slot an
        // earlier routine released is empty now; one reused since belongs
        // to a control attached in this loop, which owes its description
        // too.
        detail::tracker::Record* const record = segment_.record_at_index(engine_indices_[position]);
        if (record == nullptr) continue;
        Control& control = detail::ControlTreeAccess::control_of(*record);
        const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(control);
        // Another run's control keeps its bit for that run.
        if (!engine_run_takes(control, planes == EnginePlanes::backplane)) {
            segment_.set_frame_bit(slot, detail::tracker::FrameBit::describe_owed);
            continue;
        }
        ++frame_visited_;
        // Before the routines, the shown test alone (decision 4); a control
        // being initialized keeps its last description until end_init.
        if (!shown_for_describe(control) || detail::ControlTreeAccess::initializing(control)) {
            segment_.set_frame_bit(slot, detail::tracker::FrameBit::describe_deferred);
            continue;
        }
        // Held for the routines (audit M2): a routine that releases its own
        // control (detaches it, drops the program's last reference) leaves
        // the control alive until its description is placed.
        const Control::Ptr held = control.weak_from_this().lock();
        if (held == nullptr) continue;
        static_cast<void>(describe_control(*held, slot, true));
        ++frame_described_;
    }
    unwind.dismiss();
    engine_indices_.clear();
    // The recorders keep no chunk of the frame past it (inherit_caches).
    engine_recorders().specifying.reset(nullptr, DeviceScale{});
}

bool SurfaceRoot::describe_control(Control& control, const detail::tracker::Slot slot, const bool invalidated) {
    const std::shared_ptr<const detail::DisplayChunk> previous = detail::ControlTreeAccess::root_display_chunk(control);
    const Rect arranged = control.committed_arranged_bounds();
    const Rect logical{0.0, 0.0, arranged.width, arranged.height};
    const double frame_scale = detail::ControlTreeAccess::root_frame_scale(control);
    const PaintPlane plane = detail::ControlTreeAccess::placed_plane(control);
    std::uint64_t consumed = 0U;
    std::uint64_t rebuilt = 0U;
    bool specified = false;
    ExplicitRegions explicit_regions{};
    {
        // A routine that throws leaves the control's old description, its
        // paint bit and its describe_owed bit (decision 7): the run cleared
        // both before the routines.
        DescribeUnwind unwind(*this, control, slot, previous);
        specified = specify_display_chunk(control, frame_scale, plane, logical, invalidated, consumed, rebuilt,
                                          explicit_regions);
        unwind.dismiss();
    }
    engine_chunks_rebuilt_ += rebuilt;
    engine_invalidations_consumed_ += consumed;
    if (!specified) return false;
    // Its paint bit is clear (or set again by its routine): its subtree
    // flags and its ancestors' follow (Control::subtree_dirty), as the
    // paint walk kept them before the engines.
    refresh_ancestor_summaries(control);
    const detail::DisplayChunk* const current = detail::ControlTreeAccess::root_display_chunk(control).get();
    // A prepared text already stale when described is owed a new
    // description (the next frame's) instead of failing while drawing; a
    // second stale description in a row fails fast under checking, and is
    // otherwise counted and not owed again until the control is next
    // marked, so that the frame loop ends.
    detail::tracker::SpecifiedParts* const specification =
        detail::tracker::specified_parts_of(detail::ControlTreeAccess::record(control));
    const bool stale = current != nullptr && detail::display_chunk_prepared_text_stale(*current);
    if (specification != nullptr) {
        const bool stale_before = (*specification).prepared_text_stale();
        (*specification).note_prepared_text_stale(stale);
        if (stale && stale_before) {
            if (detail::published_checking()) {
                std::string message = "published checking: control '";
                message += control.stable_id().value();
                message += "' described a stale prepared text twice in a row";
                detail::fail_fast("surface_root.prepared_text", message);
            }
            ++frame_stale_texts_;
        } else if (stale) {
            note_describe_owed(control);
        }
    } else if (stale) {
        note_describe_owed(control);
    }
    if (explicit_regions.localized || explicit_regions.scroll_copied || explicit_regions.resized) {
        // The rectangles the caller stated (or the copy's bands) are on the
        // repaint list already. Under published checking the claim is
        // verified: outside the localized rectangles the two chunks draw
        // the same.
        // A frame that also scroll-copied the control changed it outside
        // the rectangles by the copy (its bands are damaged): not checked.
        if (explicit_regions.localized && !explicit_regions.scroll_copied && detail::published_checking() &&
            previous != nullptr && current != nullptr) {
            check_localized_claim(control, *previous, *current, explicit_regions.area);
        }
        return true;
    }
    collect_region(control, previous.get(), current, false);
    return true;
}

namespace {

// A number in its shortest round-trip text, for a fail-fast message.
void append_number_text(std::string& out, const stxlib::text::NumberText& number) {
    const stxlib::TextView text = number.view();
    out.append(text.data(), text.count());
}

// A rectangle as "x,y wxh" for a fail-fast message.
void append_rect_text(std::string& out, const Rect rect) {
    append_number_text(out, stxlib::text::to_text(rect.x));
    out += ',';
    append_number_text(out, stxlib::text::to_text(rect.y));
    out += ' ';
    append_number_text(out, stxlib::text::to_text(rect.width));
    out += 'x';
    append_number_text(out, stxlib::text::to_text(rect.height));
}

} // namespace

void SurfaceRoot::check_localized_claim(const Control& control, const detail::DisplayChunk& previous,
                                        const detail::DisplayChunk& current, const Rect area) {
    detail::RecordingPainter& measurer = engine_recorders().presenting;
    measurer.reset(text_metrics_provider_, DeviceScale{scale()});
    std::vector<detail::DisplayExtentLevel> levels{};
    std::vector<detail::PlacedCommand> before{};
    std::vector<detail::PlacedCommand> after{};
    // The area the chunk can show: its bounds grown by the control's visual
    // outsets (what is drawn past them is clipped away).
    const Rect bounds = current.logical_bounds();
    const Insets outsets = detail::ControlTreeAccess::effective_visual_outsets(control);
    const Rect visible{bounds.x - outsets.left, bounds.y - outsets.top, bounds.width + outsets.left + outsets.right,
                       bounds.height + outsets.top + outsets.bottom};
    const bool same =
        detail::same_outside(previous.commands(), current.commands(), area, visible, measurer, levels, before, after);
    measurer.reset(nullptr, DeviceScale{});
    if (same) return;
    // The message names what the next build needs to find the writer: the
    // control, the mark's area, the phase the check ran in against the one
    // the claim expects (describing), and the first command that differs
    // outside the area.
    std::string message = "published checking: control '";
    message += control.stable_id().value();
    message += "' changed outside the rectangles its invalidate(Rect) named; mark ";
    append_rect_text(message, area);
    detail::FramePhase phase{};
    message += "; phase ";
    message += frame_phases_.innermost(phase) ? detail::frame_phase_name(phase) : "none";
    message += " (depth ";
    append_number_text(message, stxlib::text::to_text(frame_phases_.depth()));
    message += "), expected describing; outside: ";
    append_number_text(message, stxlib::text::to_text(before.size()));
    message += " commands before, ";
    append_number_text(message, stxlib::text::to_text(after.size()));
    message += " after";
    const std::size_t shared = std::min(before.size(), after.size());
    std::size_t at = 0U;
    while (at < shared && before[at].bounded == after[at].bounded && before[at].placed == after[at].placed &&
           previous.commands()[before[at].index].operation == current.commands()[after[at].index].operation) {
        ++at;
    }
    if (at < before.size()) {
        message += "; first differing before: #";
        message += std::to_string(before[at].index);
        message += " op ";
        message += std::to_string(static_cast<unsigned>(previous.commands()[before[at].index].operation));
        message += " at ";
        append_rect_text(message, before[at].placed);
    }
    if (at < after.size()) {
        message += "; after: #";
        message += std::to_string(after[at].index);
        message += " op ";
        message += std::to_string(static_cast<unsigned>(current.commands()[after[at].index].operation));
        message += " at ";
        append_rect_text(message, after[at].placed);
    }
    if (at == shared && before.size() == after.size()) {
        message += "; same places and operations: an argument or payload differs";
        // The first command changed in place, and in what.
        for (std::size_t position = 0U; position < shared; ++position) {
            const std::string_view field = detail::display_command_difference(
                previous.commands()[before[position].index], current.commands()[after[position].index]);
            if (field.empty()) continue;
            message += "; first: #";
            message += std::to_string(after[position].index);
            message += " op ";
            message += std::to_string(static_cast<unsigned>(current.commands()[after[position].index].operation));
            message += " at ";
            append_rect_text(message, after[position].placed);
            message += ", its ";
            message += field;
            break;
        }
    }
    detail::fail_fast("surface_root.localized_mark", message);
}

void SurfaceRoot::clear_presentation_requests() noexcept {
    segment_.clear_frame_bits(detail::tracker::FrameBit::present_explicit);
    segment_.clear_frame_bits(detail::tracker::FrameBit::present_whole);
    segment_.clear_frame_bits(detail::tracker::FrameBit::present_variant);
}

void SurfaceRoot::run_present_engine(const EnginePlanes planes) {
    if (!segment_.frame_bits_pending(detail::tracker::FrameBit::present_owed)) {
        if (planes == EnginePlanes::rest) clear_presentation_requests();
        return;
    }
    engine_indices_.clear();
    static_cast<void>(segment_.take_frame_bits(detail::tracker::FrameBit::present_owed, engine_indices_));
    const detail::FramePhaseScope describing(frame_phases_, detail::FramePhase::describing);
    for (const std::uint32_t index : engine_indices_) {
        detail::tracker::Record* const record = segment_.record_at_index(index);
        if (record == nullptr) continue;
        Control& control = detail::ControlTreeAccess::control_of(*record);
        const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(control);
        // Another run's control keeps its bit, and how it was asked for,
        // for that run.
        if (!engine_run_takes(control, planes == EnginePlanes::backplane)) {
            segment_.set_frame_bit(slot, detail::tracker::FrameBit::present_owed);
            continue;
        }
        // Not shown: its presentation is deferred as a description
        // (describe_deferred), given back when a shown bit clears; its old
        // chunk is never shown again unchanged. Described again this frame,
        // or owing that: its description wins over a variant made current
        // before layout.
        if (!shown_for_describe(control)) {
            segment_.set_frame_bit(slot, detail::tracker::FrameBit::describe_deferred);
            continue;
        }
        if (segment_.frame_bit(slot, detail::tracker::FrameBit::describe_owed) ||
            segment_.frame_bit(slot, detail::tracker::FrameBit::describe_deferred) ||
            has_dirty(detail::ControlTreeAccess::root_dirty(control), Dirty::paint)) {
            continue;
        }
        const std::shared_ptr<const detail::DisplayChunk> previous = detail::ControlTreeAccess::root_display_chunk(control);
        const Rect arranged = control.committed_arranged_bounds();
        const Rect logical{0.0, 0.0, arranged.width, arranged.height};
        std::uint64_t rebuilt = 0U;
        const bool presented = present_again(control, detail::ControlTreeAccess::root_frame_scale(control),
                                             detail::ControlTreeAccess::placed_plane(control), logical, rebuilt);
        if (!presented) {
            // Nothing to present from any more: described at the next frame.
            detail::ControlTreeAccess::root_dirty(control) |= Dirty::paint;
            segment_.set_frame_bit(slot, detail::tracker::FrameBit::describe_owed);
            touch_paint();
            continue;
        }
        ++frame_presented_;
        engine_chunks_rebuilt_ += rebuilt;
        // Asked for with explicit regions only (engine parts' extents,
        // placed at the settle): nothing more. A remembered variant made
        // current collects only where its chunk draws differently from the
        // shown one (draws_same_as compares raster digests and image
        // revisions). Else the region is collected whether or not the
        // commands compare equal: an engine part may draw new pixels under
        // the same raster.
        const bool variant = segment_.frame_bit(slot, detail::tracker::FrameBit::present_variant);
        const bool whole = segment_.frame_bit(slot, detail::tracker::FrameBit::present_whole);
        const bool explicit_only = !variant && segment_.frame_bit(slot, detail::tracker::FrameBit::present_explicit);
        if (!explicit_only) {
            const bool always = !(variant && !whole);
            collect_region(control, previous.get(), detail::ControlTreeAccess::root_display_chunk(control).get(),
                           always);
        }
    }
    if (planes == EnginePlanes::rest) clear_presentation_requests();
    engine_indices_.clear();
    engine_recorders().presenting.reset(nullptr, DeviceScale{});
}

void SurfaceRoot::describe_for_capture(const std::span<const Control::Ptr> roots) {
    if (!detail::retained_presenting() || transient_recording_scale_ > 0.0) return;
    // First the controls the capture shows that owe a description, by slot
    // (no routine runs while the tree is walked); then each is described.
    engine_indices_.clear();
    for (const Control::Ptr& subtree : roots) {
        if (!subtree || !(*subtree).is_alive() || !detail::ControlTreeAccess::indexed_by(*subtree, segment_)) continue;
        detail::SubtreeWalk walk(*subtree);
        for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
            if (!detail::ControlTreeAccess::indexed_by(*current, segment_) || hidden_now(*current)) {
                walk.skip_children();
                continue;
            }
            const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(*current);
            const std::shared_ptr<const detail::DisplayChunk>& chunk = detail::ControlTreeAccess::root_display_chunk(*current);
            const Rect arranged = (*current).committed_arranged_bounds();
            const Rect logical{0.0, 0.0, arranged.width, arranged.height};
            // Shown is forced for what the capture shows: a deferred
            // description is owed here too.
            const bool owed = segment_.frame_bit(slot, detail::tracker::FrameBit::describe_owed) ||
                              segment_.frame_bit(slot, detail::tracker::FrameBit::describe_deferred) || !chunk ||
                              !((*chunk).logical_bounds() == logical) ||
                              !(detail::ControlTreeAccess::root_recorded_frame_scale(*current) ==
                                detail::ControlTreeAccess::root_frame_scale(*current));
            if (!owed || detail::ControlTreeAccess::initializing(*current)) continue;
            engine_indices_.push_back(slot.index);
        }
    }
    const detail::FramePhaseScope describing(frame_phases_, detail::FramePhase::describing);
    // A capture's descriptions are not the window's paint pass's: its
    // counters stand as they were (engine_chunks_rebuilt_).
    const std::uint64_t rebuilt_before = engine_chunks_rebuilt_;
    const std::uint64_t consumed_before = engine_invalidations_consumed_;
    for (const std::uint32_t index : engine_indices_) {
        detail::tracker::Record* const record = segment_.record_at_index(index);
        if (record == nullptr) continue;
        Control& control = detail::ControlTreeAccess::control_of(*record);
        const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(control);
        segment_.reset_frame_bit(slot, detail::tracker::FrameBit::describe_deferred);
        // Held for the routines, as in the describe engine (audit M2).
        const Control::Ptr held = control.weak_from_this().lock();
        if (held == nullptr) continue;
        static_cast<void>(describe_control(*held, slot, false));
    }
    engine_chunks_rebuilt_ = rebuilt_before;
    engine_invalidations_consumed_ = consumed_before;
    engine_indices_.clear();
    engine_recorders().specifying.reset(nullptr, DeviceScale{});
}

} // namespace gui_forms
