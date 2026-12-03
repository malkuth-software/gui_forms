// The specification pass's side of painting (structure refactor stage B,
// 2.2 to 2.4): a part painted in a control's specification run is stored as
// an entry of that control's retained specification (tracker::
// SpecifiedParts) instead of being painted, and the covers the routine
// reports are kept at their place.

#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/theme/part_painting/part_painting.hpp"

#include "../../control/control/control_tree_access.hpp"
#include "../../display/recording_painter/recording_painter.hpp"
#include "../../display/replay/replay_display_chunk.hpp"
#include "../../tracker/parts/specified_parts.hpp"
#include "../access/surface_engine_access.hpp"
#include "../../failure/fail_fast.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <new>
#include <span>

namespace gui_forms {
namespace {

// Whether GUI_FORMS_IMMEDIATE_PRESENTING was set when the library's statics
// were made: retained presenting is on otherwise. A high-integrity build
// reads no environment variable.
bool retained_presenting_from_environment() noexcept {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    return true;
#else
    const bool immediate = std::getenv("GUI_FORMS_IMMEDIATE_PRESENTING") != nullptr;
    return !immediate;
#endif
}

std::atomic<bool> retained_presenting_flag{retained_presenting_from_environment()};

// The control a record the segment holds belongs to; null for a slot
// released since.
[[nodiscard]] const Control* control_in(const detail::tracker::Record* record) noexcept {
    if (record == nullptr) return nullptr;
    const Control& control = detail::ControlTreeAccess::control_of(*record);
    return &control;
}

} // namespace

void detail::set_retained_presenting(bool retained) noexcept {
    retained_presenting_flag.store(retained, std::memory_order_relaxed);
}

bool detail::retained_presenting() noexcept {
    const bool retained = retained_presenting_flag.load(std::memory_order_relaxed);
    return retained;
}

bool detail::specified_part_stored(Painter& painter, const Control& control, const PartPaint& part) {
    SurfaceRoot* const root = control.attached_surface_root();
    if (root == nullptr) return false;
    const bool stored = detail::SurfaceEngineAccess::store_specified_part(*root, painter, control, part);
    return stored;
}

bool SurfaceRoot::store_specified_part(const Painter& painter, const Control& control, const PartPaint& part) {
    // The identity test: this root runs a specification and `painter` is
    // its recorder. Any other painter paints the part at once.
    const Painter* const recorder = recording_painter_;
    if (specifying_parts_ == nullptr || recorder != &painter) return false;
    if (!detail::ControlTreeAccess::indexed_by(control, control_table_)) return false;
    const detail::tracker::Slot subject = detail::ControlTreeAccess::surface_slot_(control);
    const std::size_t place = (*recording_painter_).command_count();
    const bool stored = (*specifying_parts_).append_part(part, subject, place);
    return stored;
}

void SurfaceRoot::note_specified_cover(const Rect local) const noexcept {
    if (specifying_parts_ == nullptr || recording_painter_ == nullptr) return;
    const std::size_t place = (*recording_painter_).command_count();
    try {
        static_cast<void>((*specifying_parts_).append_cover(local, place));
    } catch (const std::bad_alloc&) {
        // No entry: the recording from the entries simply has no cover there.
    }
}

void SurfaceRoot::note_specification_painted_at_once() const noexcept {
    if (specifying_parts_ != nullptr) (*specifying_parts_).note_painted_at_once();
}

// The specification run, then the chunk: from the run's own recording when it
// stored no part and kept no material as a call (it is then what the
// immediate path records), else from the specification.
bool SurfaceRoot::specify_display_chunk(const Control::Ptr& control, Control* const retained_parent,
                                        const ScaleFrame& local_frame, const PaintPlane plane,
                                        const Rect logical_bounds, const bool invalidated,
                                        std::uint64_t& consumed_invalidations, std::uint64_t& chunks_rebuilt) {
    if (paint_checkpointing_) paint_checkpoints_.push_back({control, detail::ControlTreeAccess::display_chunk_(*control)});
    detail::ControlTreeAccess::clear_dirty(*control, Dirty::paint);
    detail::tracker::SpecifiedParts& specification =
        detail::tracker::ensure_specified_parts(detail::ControlTreeAccess::record(*control));
    // A control whose last specification stored no part is expected to
    // store none again: its run inherits the current chunk's caches and
    // bakes its materials as the immediate path does, so that its own
    // recording is the chunk and nothing is recorded twice. That holds
    // whether or not the last run kept materials as calls: a first run
    // always does, and a control that draws materials and no part would
    // otherwise be recorded twice at every specification. Any other run
    // inherits nothing and keeps materials as calls, which the presenting
    // recording bakes or reuses by its own ordinals. The prediction decides
    // cost only: a run that stores a part after all is recorded from its
    // entries, its baked materials replayed as they are.
    const bool expects_plain = specification.specified() && specification.part_count() == 0U;
    // Following (2.6): a specification asked for by any mark but a followed
    // framework change drops the remembered variants; one asked for by such
    // a change first keeps the current specification as a variant, under
    // the states it was written in.
    // Every other specification drops them, the ones no mark asked for
    // among them: a control specified again because its size or the frame
    // scale changed carries no paint mark, and a variant written at the old
    // size must never be made current at the new one.
    const std::uint64_t marks = detail::ControlTreeAccess::paint_mark_count(*control);
    const std::size_t compared = specification.compared_variant();
    const bool followed = specification.remembering_requested() && marks == specification.marks_seen();
    if (followed) {
        specification.remember_current(compared);
    } else {
        specification.drop_variants();
        specification.clear_remembering();
    }
    specification.begin();
    const double recording_scale = scale() * local_frame.scale;
    detail::RecordingPainter recorder(text_metrics_provider_, DeviceScale{recording_scale});
    if (expects_plain) recorder.inherit_caches(detail::ControlTreeAccess::display_chunk_(*control));
    recorder.set_deferring_materials(!expects_plain);
    recorder.set_automatic_cover(automatic_covers_ && !(*control).declares_clarity());
    recorder.refuse_stale_images(image_resources());
    recorder.adopt_commands(specification.commands());
    // Restores the recording identity and ends the run on every exit; the
    // run's commands go back to the specification unless the chunk took them.
    // Declared after the recorder it names, so it is destroyed first.
    struct SpecificationRun final {
        SurfaceRoot& root;
        detail::RecordingPainter& recorder;
        detail::tracker::SpecifiedParts& specification;
        const Control* previous_control{};
        detail::RecordingPainter* previous_painter{};
        detail::tracker::SpecifiedParts* previous_parts{};
        bool commands_taken{};

        ~SpecificationRun() {
            root.recording_control_ = previous_control;
            root.recording_painter_ = previous_painter;
            root.specifying_parts_ = previous_parts;
            if (!commands_taken) recorder.release_commands(specification.commands());
        }
    };
    SpecificationRun run{*this, recorder, specification, recording_control_, recording_painter_,
                         specifying_parts_};
    recording_control_ = control.get();
    recording_painter_ = &recorder;
    specifying_parts_ = &specification;
    // The text the routines lend (lend_paint_text) is valid until the run
    // ends; the parts copied it into the specification's arena.
    // A routine is application code: after each one the control may be
    // dead, off this surface or under another parent. The run then ends
    // with no specification and the chunk it had.
    struct LeftItsPlace final {
        const SurfaceRoot& root;
        const Control::Ptr& control;
        const Control* retained_parent;

        [[nodiscard]] bool operator()() const noexcept {
            const bool left = !(*control).is_alive() ||
                              !detail::ControlTreeAccess::indexed_by(*control, root.control_table()) ||
                              detail::ControlTreeAccess::parent_(*control).lock().get() != retained_parent;
            return left;
        }
    };
    const LeftItsPlace left_its_place{*this, control, retained_parent};
    {
        const detail::PaintScope paint_scope;
        PaintEventArgs background{recorder, logical_bounds};
        detail::ControlTreeAccess::on_paint_background(*control, background);
        if (left_its_place()) return false;
        detail::ControlTreeAccess::paint_owned_decorations(*control, recorder, logical_bounds,
            OwnerDecorationLayer::before_content);
        (*control).on_paint(recorder, logical_bounds);
        if (left_its_place()) return false;
        detail::ControlTreeAccess::on_paint_overlay(*control, recorder, logical_bounds);
        if (left_its_place()) return false;
        detail::ControlTreeAccess::paint_owned_decorations(*control, recorder, logical_bounds,
            OwnerDecorationLayer::after_content);
        detail::ControlTreeAccess::paint_active_border(*control, recorder);
    }
    // The routines may have changed the geometry reports (stage C, 2.2).
    resample_reports_after_routine(*control);
    // Refusals are counted once, here, never again when presenting.
    if (recorder.group_refusals() > 0U) metrics_.record_paint_group_refusals(recorder.group_refusals());
    if (recorder.stale_image_draws() > 0U) {
        metrics_.record_stale_image_refusals("draw", recorder.first_stale_image().value,
                                             recorder.stale_image_draws());
    }
    const bool had_chunk = detail::ControlTreeAccess::display_chunk_(*control) != nullptr;
    std::shared_ptr<const detail::DisplayChunk> chunk{};
    const bool plain = specification.part_count() == 0U && recorder.deferred_materials() == 0U;
    if (plain) {
        // The run's recording is the chunk (it takes the commands).
        run.commands_taken = true;
        chunk = recorder.finish(++display_generation_, plane, logical_bounds);
        specification.finish();
    } else {
        recorder.require_prepared_text();
        run.commands_taken = true;
        recorder.release_commands(specification.commands());
        if (recorder.deferred_materials() > 0U) specification.note_deferred_materials();
        specification.finish();
        // The run's identity is restored before presenting.
        recording_control_ = run.previous_control;
        recording_painter_ = run.previous_painter;
        specifying_parts_ = run.previous_parts;
        chunk = present_from_specification(*control, specification, local_frame, plane, logical_bounds,
                                           ++display_generation_);
    }
    detail::ControlTreeAccess::display_chunk_(*control) = std::move(chunk);
    detail::ControlTreeAccess::recorded_frame_scale_(*control) = local_frame.scale;
    note_display_chunk_change(*control, had_chunk);
    ++chunks_rebuilt;
    consumed_invalidations += invalidated ? 1U : 0U;
    // Under published checking, the variant a followed change would have
    // made current must equal what the routine wrote (the one compare of
    // specifications).
    if (specification.remembering_requested() && compared < detail::tracker::SpecifiedParts::maximum_variants) {
        const detail::tracker::SpecifiedParts* const variant = specification.variant(compared);
        if (variant != nullptr && !specification.same_specification(*variant)) {
            detail::fail_fast("surface_root.published_checking",
                              "published checking: a remembered variant differs from its control's specification");
        }
    }
    specification.clear_remembering();
    specification.set_written_under(framework_key_of(*control),
                                    detail::tracker::own_facts(detail::ControlTreeAccess::record(*control)).states);
    specification.note_marks_seen(detail::ControlTreeAccess::paint_mark_count(*control));
    return true;
}

std::uint8_t SurfaceRoot::framework_key_of(const Control& control) const noexcept {
    const bool over = detail::ControlTreeAccess::pointer_over_(control);
    const detail::tracker::Record* const own = &detail::ControlTreeAccess::record(control);
    const bool focused = control_table_.surface_facts().focused == own;
    const bool cue = focused && focus_cue_visible_;
    // Enablement and activity (stage C, 2.6) reach a following type as
    // states-only marks.
    const bool enabled = control.effectively_enabled();
    const bool active = control_table_.surface_facts().active;
    std::uint8_t key = 0U;
    if (over) key = static_cast<std::uint8_t>(key | 1U);
    if (focused) key = static_cast<std::uint8_t>(key | 2U);
    if (cue) key = static_cast<std::uint8_t>(key | 4U);
    if (enabled) key = static_cast<std::uint8_t>(key | 8U);
    if (active) key = static_cast<std::uint8_t>(key | 16U);
    return key;
}

void SurfaceRoot::follow_framework_change(Control& control) {
    const bool follows = detail::ControlTreeAccess::type_constants(control).follows_framework_states;
    detail::tracker::SpecifiedParts* const specification =
        detail::tracker::specified_parts_of(detail::ControlTreeAccess::record(control));
    const bool followable = follows && detail::retained_presenting() &&
                            detail::ControlTreeAccess::indexed_by(control, control_table_) &&
                            specification != nullptr && (*specification).specified() &&
                            (*specification).part_count() > 0U && !(*specification).painted_at_once() &&
                            !has_dirty(detail::ControlTreeAccess::dirty_(control), Dirty::paint) &&
                            detail::ControlTreeAccess::paint_mark_count(control) == (*specification).marks_seen();
    if (!followable) {
        control.invalidate(Dirty::paint);
        return;
    }
    // The states now (stage C, 2.6: a variant is found by its framework key
    // and its whole published state set).
    detail::ControlTreeAccess::sample_published_states(control);
    const AnatomyStateSet states =
        detail::tracker::own_facts(detail::ControlTreeAccess::record(control)).states;
    const std::uint8_t key = framework_key_of(control);
    // The states it was written in still hold: nothing it draws changed.
    if (key == (*specification).framework_key() && states == (*specification).written_states()) return;
    const std::size_t found = (*specification).find_variant(key, states);
    const detail::tracker::SpecifiedParts* const variant = (*specification).variant(found);
    const bool presentable = variant != nullptr && (*variant).part_count() > 0U && !(*variant).painted_at_once();
    if (presentable && !detail::published_checking()) {
        (*specification).make_variant_current(found);
        detail::ControlTreeAccess::adopt_published_states(control, (*specification).written_states());
        // The geometry reports follow the framework's facts now in force
        // (stage C, 2.2), before the presenting mark's damage reads them.
        detail::ControlTreeAccess::sample_geometry_reports(control);
        mark_present_again(control, Rect{});
        return;
    }
    // Run the routine: remember the current specification first, and under
    // checking compare the result with the variant found.
    const std::size_t compared = presentable ? found : detail::tracker::SpecifiedParts::maximum_variants;
    (*specification).request_remembering(compared);
    control.invalidate(Dirty::paint);
    (*specification).note_marks_seen(detail::ControlTreeAccess::paint_mark_count(control));
}

bool SurfaceRoot::follow_subtree_states(Control& control) {
    detail::ControlTreeAccess::sample_published_states(control);
    detail::ControlTreeAccess::sample_geometry_reports(control);
    detail::tracker::SpecifiedParts* const specification =
        detail::tracker::specified_parts_of(detail::ControlTreeAccess::record(control));
    const bool followable = detail::ControlTreeAccess::indexed_by(control, control_table_) &&
                            specification != nullptr && (*specification).specified() &&
                            (*specification).part_count() > 0U && !(*specification).painted_at_once() &&
                            detail::ControlTreeAccess::paint_mark_count(control) == (*specification).marks_seen();
    if (!followable) return false;
    const AnatomyStateSet states =
        detail::tracker::own_facts(detail::ControlTreeAccess::record(control)).states;
    const std::uint8_t key = framework_key_of(control);
    if (key == (*specification).framework_key() && states == (*specification).written_states()) {
        // Written under these very states: nothing it draws changed.
        return true;
    }
    const std::size_t found = (*specification).find_variant(key, states);
    const detail::tracker::SpecifiedParts* const variant = (*specification).variant(found);
    const bool presentable = variant != nullptr && (*variant).part_count() > 0U && !(*variant).painted_at_once();
    if (presentable && !detail::published_checking()) {
        (*specification).make_variant_current(found);
        detail::ControlTreeAccess::adopt_published_states(control, (*specification).written_states());
        mark_present_again(control, Rect{});
        return true;
    }
    // The paint mark the caller makes runs the routine: the current
    // specification is remembered first, and under checking compared.
    const std::size_t compared = presentable ? found : detail::tracker::SpecifiedParts::maximum_variants;
    (*specification).request_remembering(compared);
    return false;
}

std::shared_ptr<const detail::DisplayChunk> SurfaceRoot::present_from_specification(
    const Control& control, const detail::tracker::SpecifiedParts& specification, const ScaleFrame& local_frame,
    const PaintPlane plane, const Rect logical_bounds, const std::uint64_t generation) {
    const double recording_scale = scale() * local_frame.scale;
    detail::RecordingPainter presenter(text_metrics_provider_, DeviceScale{recording_scale});
    presenter.inherit_caches(detail::ControlTreeAccess::display_chunk_(control));
    presenter.set_automatic_cover(automatic_covers_ && !control.declares_clarity());
    presenter.refuse_stale_images(image_resources());
    // The recording identity is the control's, as for its recording, so that
    // covers and "painted by" work unchanged; no specification is being run.
    struct PresentingMark final {
        SurfaceRoot& root;
        const Control* previous_control{};
        detail::RecordingPainter* previous_painter{};
        detail::tracker::SpecifiedParts* previous_parts{};

        ~PresentingMark() {
            root.recording_control_ = previous_control;
            root.recording_painter_ = previous_painter;
            root.specifying_parts_ = previous_parts;
        }
    };
    const PresentingMark mark{*this, recording_control_, recording_painter_, specifying_parts_};
    recording_control_ = &control;
    recording_painter_ = &presenter;
    specifying_parts_ = nullptr;
    // The arena text the parts lend is valid for this recording.
    const detail::PaintScope paint_scope;
    const detail::DisplayCommandList& commands = specification.commands();
    std::size_t next = 0U;
    const std::size_t entries = specification.entry_count();
    for (std::size_t index = 0U; index < entries; ++index) {
        const detail::tracker::SpecifiedEntry& entry = specification.entry(index);
        const std::size_t until = std::min(entry.command_index, commands.size());
        for (; next < until; ++next) detail::replay_specified_command(commands[next], presenter);
        if (entry.kind == detail::tracker::SpecifiedKind::cover) {
            presenter.mark_opaque_cover(entry.part.bounds);
            continue;
        }
        // A subject released since (it left the surface) is not painted.
        const Control* const subject = control_in(control_table_.record_at(entry.subject));
        if (subject == nullptr) continue;
        const PartPaint part = specification.part_at(index);
        paint_part(presenter, *subject, part);
    }
    for (; next < commands.size(); ++next) detail::replay_specified_command(commands[next], presenter);
    std::shared_ptr<const detail::DisplayChunk> chunk = presenter.finish(generation, plane, logical_bounds);
    return chunk;
}

void SurfaceRoot::record_ahead_for_capture(const std::span<const Control::Ptr> roots, const Rect area,
                                           std::uint64_t& consumed_invalidations, std::uint64_t& chunks_rebuilt) {
    recorded_ahead_.clear();
    recorded_ahead_replayed_.clear();
    for (std::size_t index = 0; index < paint_plane_count; ++index) {
        for (const Control::Ptr& subtree : roots) {
            if (!subtree || !(*subtree).is_alive() || !detail::ControlTreeAccess::indexed_by(*subtree, control_table())) {
                continue;
            }
            record_ahead_recursive(subtree, parent_frame_of(*subtree), area, static_cast<PaintPlane>(index),
                                   consumed_invalidations, chunks_rebuilt);
        }
    }
    std::sort(recorded_ahead_.begin(), recorded_ahead_.end(), std::less<const Control*>{});
    recorded_ahead_.erase(std::unique(recorded_ahead_.begin(), recorded_ahead_.end()), recorded_ahead_.end());
    recorded_ahead_replayed_.assign(recorded_ahead_.size(), 0U);
}

void SurfaceRoot::mark_present_again(Control& control, const Rect local_damage) {
    const detail::tracker::SpecifiedParts* const specification =
        detail::tracker::specified_parts_of(detail::ControlTreeAccess::record(control));
    const bool presentable = detail::retained_presenting() &&
                             detail::ControlTreeAccess::indexed_by(control, control_table_) &&
                             specification != nullptr && (*specification).specified() &&
                             (*specification).part_count() > 0U && !(*specification).painted_at_once();
    if (!presentable) {
        // The paint mark it stands for, as before stage B.
        if (local_damage.empty()) {
            control.invalidate(Dirty::paint);
        } else {
            control.invalidate(local_damage);
        }
        return;
    }
    control_table_.set_mark(detail::ControlTreeAccess::surface_slot_(control), detail::tracker::SlotMark::present_again);
    // The damage now: the frame's rectangles are fixed before presenting.
    Rect window_damage{};
    if (local_damage.empty()) {
        window_damage = paint_damage_bounds_of(control);
    } else {
        const ScaleFrame frame = local_frame_of(control);
        const Rect placed = frame_to_outer(frame, Rect::intersection(local_damage, control.client_rectangle()));
        const double reach = effect_reach_above(control) * std::max(frame.scale, 1.0);
        window_damage = Rect{placed.x - reach, placed.y - reach, placed.width + 2.0 * reach,
                             placed.height + 2.0 * reach};
    }
    if (!window_damage.empty()) {
        const DamageCauseScope cause(*this, InvalidationCause::control, &control);
        add_damage(window_damage, detail::ControlTreeAccess::paint_plane_(control));
        metrics_.record_requested_damage(window_damage.area());
    }
    metrics_.record_mutation();
    touch_paint();
}

bool SurfaceRoot::present_again(const Control::Ptr& control, const ScaleFrame& local_frame, const PaintPlane plane,
                                const Rect logical_bounds, std::uint64_t& chunks_rebuilt) {
    const detail::tracker::SpecifiedParts* const specification =
        detail::tracker::specified_parts_of(detail::ControlTreeAccess::record(*control));
    if (specification == nullptr || !(*specification).specified() || (*specification).part_count() == 0U) {
        return false;
    }
    if (paint_checkpointing_) paint_checkpoints_.push_back({control, detail::ControlTreeAccess::display_chunk_(*control)});
    const bool had_chunk = detail::ControlTreeAccess::display_chunk_(*control) != nullptr;
    std::shared_ptr<const detail::DisplayChunk> chunk = present_from_specification(
        *control, *specification, local_frame, plane, logical_bounds, ++display_generation_);
    detail::ControlTreeAccess::display_chunk_(*control) = std::move(chunk);
    detail::ControlTreeAccess::recorded_frame_scale_(*control) = local_frame.scale;
    note_display_chunk_change(*control, had_chunk);
    ++chunks_rebuilt;
    return true;
}

} // namespace gui_forms
