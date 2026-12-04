// The specification pass's side of painting (structure refactor stage B,
// 2.2 to 2.4): a part painted in a control's specification run is stored as
// an entry of that control's retained specification (tracker::
// SpecifiedParts) instead of being painted, and the covers the routine
// reports are kept at their place.

#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/theme/part_painting/part_painting.hpp"

#include "../../control/control/control_tree_access.hpp"
#include "../../display/paint_list/direct_emission.hpp"
#include "../../display/paint_list/paint_keeper.hpp"
#include "../../display/recording_painter/recording_painter.hpp"
#include "../../display/replay/replay_display_chunk.hpp"
#include "../../tracker/parts/specified_parts.hpp"
#include "../access/surface_engine_access.hpp"
#include "../engines/engine_recorders.hpp"
#include "../../failure/fail_fast.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <functional>
#include <memory>
#include <new>
#include <span>
#include <string_view>
#include <system_error>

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

// Whether GUI_FORMS_NO_ITEM_PIECES was unset when the statics were made.
bool item_pieces_from_environment() noexcept {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    return true;
#else
    const bool off = std::getenv("GUI_FORMS_NO_ITEM_PIECES") != nullptr;
    return !off;
#endif
}

std::atomic<bool> item_pieces_flag{item_pieces_from_environment()};

// The control a record the segment holds belongs to; null for a slot
// released since.
[[nodiscard]] const Control* control_in(const detail::tracker::Record* record) noexcept {
    if (record == nullptr) return nullptr;
    const Control& control = detail::ControlTreeAccess::control_of(*record);
    return &control;
}

// Appends `text` to `message` at `length`, as far as it fits.
void append_text(std::array<char, 320>& message, std::size_t& length, const std::string_view text) noexcept {
    for (const char character : text) {
        if (length >= message.size()) return;
        message[length] = character;
        ++length;
    }
}

// Appends a rectangle as "(x, y, width, height)", each to a hundredth.
void append_rect(std::array<char, 320>& message, std::size_t& length, const Rect rect) noexcept {
    const std::array<double, 4> values{rect.x, rect.y, rect.width, rect.height};
    append_text(message, length, "(");
    for (std::size_t index = 0U; index < values.size(); ++index) {
        if (index > 0U) append_text(message, length, ", ");
        std::array<char, 32> number{};
        const std::to_chars_result written = std::to_chars(number.data(), number.data() + number.size(), values[index],
                                                           std::chars_format::fixed, 2);
        const std::size_t size = written.ec == std::errc{} ? static_cast<std::size_t>(written.ptr - number.data()) : 0U;
        append_text(message, length, std::string_view{number.data(), size});
    }
    append_text(message, length, ")");
}

} // namespace

void detail::set_retained_presenting(bool retained) noexcept {
    retained_presenting_flag.store(retained, std::memory_order_relaxed);
}

void detail::set_item_pieces(const bool pieces) noexcept {
    item_pieces_flag.store(pieces, std::memory_order_relaxed);
}

bool detail::item_pieces() noexcept {
    const bool pieces = item_pieces_flag.load(std::memory_order_relaxed);
    return pieces;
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

// Published checking (stage C, 2.10): a part entry of a class that paints
// its declared parts (Control::paint_declared_parts, the gate alone) must
// lie where, and in the states, its declaration says the routine draws it.
// A text part placed by its baseline (paint_text_part_at) is compared by its
// line box, which the declaration computes with the control's own text
// layout. Fails fast naming the class, the part and both rectangles; an
// unkeyed entry fails naming the class and the entry's rectangle. An item's
// part (an item key) is not compared here.
void SurfaceRoot::check_part_against_declaration(const Control& control, const PartPaint& part) noexcept {
    // The gate is the type constant alone: a declaration's drawn facts say
    // nothing of whether its class converted (ScrollableControl's drawn
    // states reach every class built on it).
    if (!detail::ControlTreeAccess::type_constants(control).paints_declared_parts) return;
    const PartKey* const key = part.key.value();
    const ControlAnatomy& anatomy = control.anatomy();
    if (key == nullptr) {
        std::array<char, 320> unkeyed{};
        std::size_t used = 0U;
        append_text(unkeyed, used, "published checking: ");
        append_text(unkeyed, used, anatomy.control_id);
        append_text(unkeyed, used, " drew an unkeyed part at ");
        append_rect(unkeyed, used, part.bounds);
        detail::fail_fast("surface_root.published_checking", std::string_view{unkeyed.data(), used});
    }
    if (!(*key).item.empty() || (*key).item_index.present()) return;
    const stxlib::Optional<PartIndex> found = find_part(anatomy, (*key).part);
    const PartIndex* const index = found.value();
    if (index == nullptr) return;
    // The declaration once per specification run and subject (the publish
    // routine may lay out): asked at the subject's first keyed part.
    if (checked_declaration_control_ != &control) {
        checked_declaration_control_ = nullptr;
        try {
            checked_declaration_ = detail::ControlTreeAccess::published_part_geometry(control);
        } catch (const std::exception&) {
            // A declaration that cannot be asked now is not compared.
            return;
        }
        checked_declaration_control_ = &control;
    }
    const std::span<const PartGeometry> parts = checked_declaration_.parts();
    if ((*index).value >= parts.size()) return;
    const PartGeometry& geometry = parts[(*index).value];
    const bool same_place = part.bounds == geometry.drawn_bounds();
    const bool same_states = part.states == geometry.drawn_state_set();
    if (same_place && same_states) return;
    std::array<char, 320> message{};
    std::size_t length = 0U;
    append_text(message, length, "published checking: ");
    append_text(message, length, anatomy.control_id);
    append_text(message, length, " part ");
    append_text(message, length, (*key).part);
    append_text(message, length, same_place ? " drawn in other states than declared at " : " drawn at ");
    append_rect(message, length, part.bounds);
    append_text(message, length, ", declared ");
    append_rect(message, length, geometry.drawn_bounds());
    detail::fail_fast("surface_root.published_checking", std::string_view{message.data(), length});
}

bool SurfaceRoot::store_specified_part(const Painter& painter, const Control& control, const PartPaint& part) {
    // The identity test: this root runs a specification and `painter` is
    // its recorder. Any other painter paints the part at once.
    const Painter* const recorder = recording_painter_;
    if (specifying_parts_ == nullptr || recorder != &painter) return false;
    if (!detail::ControlTreeAccess::indexed_by(control, segment_)) return false;
    // The routine draws from its class's declaration (stage C, 2.10).
    if (detail::published_checking()) check_part_against_declaration(control, part);
    const detail::tracker::Slot subject = detail::ControlTreeAccess::link_slot(control);
    const std::size_t place = (*recording_painter_).command_count();
    const bool stored = (*specifying_parts_).append_part(part, subject, place);
    if (stored) {
        (*specifying_parts_).note_last_entry_state((*recording_painter_).state_chain());
    }
    return stored;
}

void SurfaceRoot::note_specified_cover(const Rect local) const noexcept {
    if (specifying_parts_ == nullptr || recording_painter_ == nullptr) return;
    const std::size_t place = (*recording_painter_).command_count();
    try {
        if ((*specifying_parts_).append_cover(local, place)) {
            (*specifying_parts_).note_last_entry_state((*recording_painter_).state_chain());
        }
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
bool SurfaceRoot::specify_display_chunk(Control& control, const double frame_scale, const PaintPlane plane,
                                        const Rect logical_bounds, const bool invalidated,
                                        std::uint64_t& consumed_invalidations, std::uint64_t& chunks_rebuilt,
                                        ExplicitRegions& explicit_regions) {
    explicit_regions = ExplicitRegions{};
    // The specifying recorder is the root's one (EngineRecorders): a run
    // inside a run would reset it under the outer one. None can happen. The
    // callers are the describe engine and describe_for_capture, both with
    // describing_ set; the only code a run lets in is the control's
    // routines, and from there prepare_frame returns at once
    // (routines_running), every capture and paint is refused
    // (routines_running), and present_from_specification runs no control
    // code. A nested run is a fault.
    if (specifying_parts_ != nullptr) {
        detail::fail_fast("surface_root.specification", "a specification run was opened inside another");
    }
    if (paint_checkpointing_) {
        paint_checkpoints_.push_back({control.shared_from_this(), detail::ControlTreeAccess::root_display_chunk(control)});
    }
    detail::ControlTreeAccess::clear_dirty(control, Dirty::paint);
    // The description it owed is this one (E-1): cleared with the paint
    // bit, before the routines, so that a mark they make stays owed.
    segment_.reset_frame_bit(detail::ControlTreeAccess::link_slot(control), detail::tracker::FrameBit::describe_owed);
    // The states the routines read and the specification is written under
    // are the control's now: a control specified with no mark (its size,
    // its frame scale, no chunk yet) was sampled by nothing since.
    detail::ControlTreeAccess::sample_published_states(control);
    detail::tracker::SpecifiedParts& specification =
        detail::tracker::ensure_specified_parts(detail::ControlTreeAccess::record(control));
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
    // A list whose rows are item pieces (stage C, 2.9) is never expected
    // plain: its pieces hold its parts.
    const bool expects_plain = specification.specified() && specification.part_count() == 0U &&
                               specification.piece_entries() == 0U;
    // Following (2.6): a specification asked for by any mark but a followed
    // framework change drops the remembered variants; one asked for by such
    // a change first keeps the current specification as a variant, under
    // the states it was written in.
    // Every other specification drops them, the ones no mark asked for
    // among them: a control specified again because its size or the frame
    // scale changed carries no paint mark, and a variant written at the old
    // size must never be made current at the new one.
    const std::uint64_t marks = detail::ControlTreeAccess::paint_mark_count(control);
    // The localized paint marks since the last specification are read and
    // cleared now, so that one made while this run goes on counts for the
    // next: any of them changed what some part shows, so neither a variant
    // nor a kept row survives it.
    const bool localized = specification.localized_marked();
    const Rect localized_area = specification.localized_area();
    // What the marks since the last description were, read before they are
    // cleared: no whole-control paint mark (the paint-mark count stands
    // where that description left it) and no state mark made a paint mark
    // (remembering requested); a scroll copy with no whole-control mark
    // since but its own bands, or, for a list that keeps rows, its
    // items-moved mark (keeping allowed for the count now). A control that
    // copies without item scopes (a panned canvas) makes no items-moved
    // mark: its bands alone stand.
    const bool no_whole_mark = marks == specification.marks_seen() && !specification.remembering_requested();
    const bool copied_only = specification.scroll_copied() && !specification.remembering_requested() &&
                             (marks == specification.marks_seen() || specification.keeping_allowed(marks));
    specification.clear_marks_since();
    // A specification at other logical bounds or another frame scale than
    // the chunk it replaces keeps no row and remembers no variant: both were
    // written at the old size (a resize carries no paint mark).
    const std::shared_ptr<const detail::DisplayChunk>& previous = detail::ControlTreeAccess::root_display_chunk(control);
    const bool resized = previous != nullptr &&
                         (!((*previous).logical_bounds() == logical_bounds) ||
                          !(detail::ControlTreeAccess::root_recorded_frame_scale(control) == frame_scale));
    if (localized || resized) specification.clear_keeping();
    // The regions are the explicit ones already placed (the localized
    // rectangles, a scroll copy's bands): the size and scale stand, the
    // control had a description, and nothing else changed (E-3 fix).
    if (previous != nullptr && !resized) {
        if (localized && no_whole_mark) {
            explicit_regions.localized = true;
            explicit_regions.area = localized_area;
        } else if (copied_only && !localized) {
            explicit_regions.scroll_copied = true;
        }
    } else if (previous != nullptr && no_whole_mark && !localized &&
               (*previous).logical_bounds() != logical_bounds) {
        // Owed by its new size alone: the arrange that committed it damaged
        // the resize (damage_resized), as before the engines.
        explicit_regions.resized = true;
    }
    // A block holding item pieces is never remembered (stage C, 2.9): its
    // piece table stays with the control.
    const bool followed = specification.remembering_requested() && marks == specification.marks_seen() &&
                          !localized && !resized && specification.piece_entries() == 0U;
    // Under published checking a followed specification is compared, after
    // the routines, with the variant held under what it is written under
    // (below). That is decided here, from the states just sampled and the
    // framework facts now, which the routines read, never from the states a
    // settle saw: a frame may settle several state marks of one control (a
    // hit test's settle between a press and a focus change), and only the
    // last states are drawn. The variant held under them is spared when the
    // current specification is remembered, unless the current one was
    // written under the same: it then replaces that variant and is the one
    // compared (a state mark that found the states unchanged).
    const bool checking = detail::published_checking();
    if (followed) {
        std::size_t spared = detail::tracker::SpecifiedParts::maximum_variants;
        if (checking) {
            const std::uint8_t run_key = framework_key_of(control);
            const AnatomyStateSet run_states =
                detail::tracker::own_facts(detail::ControlTreeAccess::record(control)).states;
            const bool unchanged =
                run_key == specification.framework_key() && run_states == specification.written_states();
            if (!unchanged) spared = specification.find_variant(run_key, run_states);
        }
        specification.remember_current(spared);
    } else {
        specification.drop_variants();
        specification.clear_remembering();
    }
    specification.begin();
    // The item pieces this specification writes or keeps (stage C, 2.9).
    specification.begin_pieces();
    const double recording_scale = scale() * frame_scale;
    detail::RecordingPainter& recorder = engine_recorders().specifying;
    recorder.reset(text_metrics_provider_, DeviceScale{recording_scale});
    // A specification that hands its commands to the chunk hands its list
    // too: written through the window's keeper (drawing sub-plan 11).
    recorder.set_paint_keeper(&paint_keeper());
    // The root's form (chunks_folded), noted on the specification.
    recorder.set_folding(chunks_folded());
    if (expects_plain) recorder.inherit_caches(detail::ControlTreeAccess::root_display_chunk(control));
    recorder.set_deferring_materials(!expects_plain);
    recorder.set_automatic_cover(automatic_covers_ && !control.declares_clarity());
    recorder.refuse_stale_images(image_resources());
    recorder.adopt_commands(specification.commands(), specification.links());
    specification.note_folded(recorder.folding());
    // Restores the recording identity and ends the run on every exit; the
    // run's commands go back to the specification unless the chunk took them.
    // Declared after the recorder it names, so it is destroyed first.
    struct SpecificationRun final {
        SpecificationRun(SurfaceRoot& root_in, detail::RecordingPainter& recorder_in,
                         detail::tracker::SpecifiedParts& specification_in) noexcept
            : root(root_in), recorder(recorder_in), specification(specification_in),
              previous_control(root_in.recording_control_), previous_painter(root_in.recording_painter_),
              previous_parts(root_in.specifying_parts_) {
            // The checked comparison asks each subject's declaration once
            // per run (check_part_against_declaration).
            root.checked_declaration_control_ = nullptr;
        }
        SpecificationRun(const SpecificationRun&) = delete;
        SpecificationRun& operator=(const SpecificationRun&) = delete;
        SpecificationRun(SpecificationRun&&) = delete;
        SpecificationRun& operator=(SpecificationRun&&) = delete;
        ~SpecificationRun() {
            root.recording_control_ = previous_control;
            root.recording_painter_ = previous_painter;
            root.specifying_parts_ = previous_parts;
            // A scope left open by a routine that threw is closed with it.
            root.piece_table_ = nullptr;
            root.keep_table_ = nullptr;
            root.checked_declaration_control_ = nullptr;
            if (!commands_taken) recorder.release_commands(specification.commands(), specification.links());
        }

        SurfaceRoot& root;
        detail::RecordingPainter& recorder;
        detail::tracker::SpecifiedParts& specification;
        const Control* previous_control{};
        detail::RecordingPainter* previous_painter{};
        detail::tracker::SpecifiedParts* previous_parts{};
        bool commands_taken{};
    };
    SpecificationRun run(*this, recorder, specification);
    recording_control_ = &control;
    recording_painter_ = &recorder;
    specifying_parts_ = &specification;
    // The text the routines lend (lend_paint_text) is valid until the run
    // ends; the parts copied it into the specification's arena.
    // A routine is application code: after each one the control may be
    // dead, off this surface or under another parent. The run then ends
    // with no specification and the chunk it had.
    // One check per call (E-3): the slot it held before the first routine.
    // A detach releases the slot (its generation advances), and a reparent
    // is a detach and an attach, so any routine that took the control from
    // its place changes it.
    struct LeftItsPlace final {
        const SurfaceRoot& root;
        const Control& control;
        detail::tracker::Slot slot;

        [[nodiscard]] bool operator()() const noexcept {
            const bool left = !detail::ControlTreeAccess::indexed_by(control, root.segment()) ||
                              !(detail::ControlTreeAccess::link_slot(control) == slot);
            return left;
        }
    };
    const LeftItsPlace left_its_place{*this, control, detail::ControlTreeAccess::link_slot(control)};
    {
        const detail::PaintScope paint_scope;
        PaintEventArgs background{recorder, logical_bounds};
        detail::ControlTreeAccess::on_paint_background(control, background);
        if (left_its_place()) return false;
        detail::ControlTreeAccess::paint_owned_decorations(control, recorder, logical_bounds,
            OwnerDecorationLayer::before_content);
        control.on_paint(recorder, logical_bounds);
        if (left_its_place()) return false;
        detail::ControlTreeAccess::on_paint_overlay(control, recorder, logical_bounds);
        if (left_its_place()) return false;
        detail::ControlTreeAccess::paint_owned_decorations(control, recorder, logical_bounds,
            OwnerDecorationLayer::after_content);
        detail::ControlTreeAccess::paint_active_border(control, recorder);
    }
    // The routines may have changed the geometry reports (stage C, 2.2).
    resample_reports_after_routine(control);
    // Refusals are counted once, here, never again when presenting.
    if (recorder.group_refusals() > 0U) metrics_.record_paint_group_refusals(recorder.group_refusals());
    if (recorder.stale_image_draws() > 0U) {
        metrics_.record_stale_image_refusals("draw", recorder.first_stale_image().value,
                                             recorder.stale_image_draws());
    }
    const bool had_chunk = detail::ControlTreeAccess::root_display_chunk(control) != nullptr;
    std::shared_ptr<const detail::DisplayChunk> chunk{};
    const bool plain = specification.part_count() == 0U && recorder.deferred_materials() == 0U &&
                       specification.piece_entries() == 0U;
    if (plain) {
        // The run's recording is the chunk (it takes the commands).
        run.commands_taken = true;
        chunk = recorder.finish(++display_generation_, plane, logical_bounds);
        specification.finish();
    } else {
        recorder.require_prepared_text();
        run.commands_taken = true;
        recorder.release_commands(specification.commands(), specification.links());
        if (recorder.deferred_materials() > 0U) specification.note_deferred_materials();
        specification.finish();
        // The run's identity is restored before presenting.
        recording_control_ = run.previous_control;
        recording_painter_ = run.previous_painter;
        specifying_parts_ = run.previous_parts;
        chunk = present_from_specification(control, specification, frame_scale, plane, logical_bounds,
                                           ++display_generation_);
    }
    detail::ControlTreeAccess::root_display_chunk(control) = std::move(chunk);
    detail::ControlTreeAccess::root_recorded_frame_scale(control) = frame_scale;
    note_display_chunk_change(control, had_chunk);
    ++chunks_rebuilt;
    consumed_invalidations += invalidated ? 1U : 0U;
    // Under published checking, the variant held under what the routines
    // read (the framework key now and the states sampled for the run: what
    // set_written_under records below), which a followed change would have
    // made current, must equal what they wrote (the one compare of
    // specifications).
    if (followed && checking) {
        const std::size_t compared = specification.find_variant(
            framework_key_of(control), detail::tracker::own_facts(detail::ControlTreeAccess::record(control)).states);
        const detail::tracker::SpecifiedParts* const variant = specification.variant(compared);
        // Only a variant settle_states would present is compared.
        const bool presentable =
            variant != nullptr && (*variant).part_count() > 0U && !(*variant).painted_at_once();
        if (presentable && !specification.same_specification(*variant)) {
            detail::fail_fast("surface_root.published_checking",
                              "published checking: a remembered variant differs from its control's specification");
        }
    }
    specification.clear_remembering();
    // Pieces neither written nor kept are released; keeping ends with the
    // specification it was allowed for. Marks noted during the run stay for
    // the next specification.
    specification.finish_pieces();
    specification.clear_keeping();
    specification.set_written_under(framework_key_of(control),
                                    detail::tracker::own_facts(detail::ControlTreeAccess::record(control)).states);
    specification.note_marks_seen(detail::ControlTreeAccess::paint_mark_count(control));
    return true;
}

std::uint8_t SurfaceRoot::framework_key_of(const Control& control) const noexcept {
    const bool over = detail::ControlTreeAccess::root_pointer_over(control);
    const detail::tracker::Record* const own = &detail::ControlTreeAccess::record(control);
    const bool focused = segment_.surface_facts().focused == own;
    const bool cue = focused && focus_cue_visible_;
    // Enablement and activity (stage C, 2.6) reach a following type as
    // states-only marks.
    const bool enabled = control.effectively_enabled();
    const bool active = segment_.surface_facts().active;
    std::uint8_t key = 0U;
    if (over) key = static_cast<std::uint8_t>(key | 1U);
    if (focused) key = static_cast<std::uint8_t>(key | 2U);
    if (cue) key = static_cast<std::uint8_t>(key | 4U);
    if (enabled) key = static_cast<std::uint8_t>(key | 8U);
    if (active) key = static_cast<std::uint8_t>(key | 16U);
    return key;
}

void SurfaceRoot::mark_states(Control& control) {
    // Recorded, nothing decided (stage C, 2.6): the settle decides once,
    // from the control's final state (settle_states). The frame wakes as for
    // a paint mark.
    detail::tracker::PendingTouch owed{};
    owed.states = true;
    segment_.touch(detail::ControlTreeAccess::link_slot(control), Dirty::none, owed);
    metrics_.record_mutation();
    touch_paint();
    if (in_layout_ || routines_running()) settle_dirty();
}

void SurfaceRoot::refresh_presented_effect(Control& control) {
    // The theme's content effect may test the states a variant now shows
    // (a dim on :disabled, the window's activity): refreshed as the paint
    // mark's settle would, and where its reach moved, what the old one
    // spread over is damaged too.
    const Rect before = paint_damage_bounds_of(control);
    refresh_content_effect(control);
    const Rect after = paint_damage_bounds_of(control);
    if (before == after || before.empty()) return;
    const DamageCauseScope cause(*this, InvalidationCause::control, &control);
    add_damage(before, detail::ControlTreeAccess::placed_plane(control));
    metrics_.record_requested_damage(before.area());
}

bool SurfaceRoot::settle_states(Control& control, const detail::tracker::StateOnlyMark source) {
    const detail::tracker::TypeConstants& constants = detail::ControlTreeAccess::type_constants(control);
    const bool follows = source == detail::tracker::StateOnlyMark::enablement ? constants.follows_enablement
                                                                               : constants.follows_framework_states;
    detail::tracker::SpecifiedParts* const specification =
        detail::tracker::specified_parts_of(detail::ControlTreeAccess::record(control));
    // A current, presentable specification no other mark has touched since.
    const bool followable = follows && detail::retained_presenting() &&
                            detail::ControlTreeAccess::indexed_by(control, segment_) &&
                            specification != nullptr && (*specification).specified() &&
                            (*specification).part_count() > 0U && !(*specification).painted_at_once() &&
                            (*specification).piece_entries() == 0U && !(*specification).localized_marked() &&
                            !has_dirty(detail::ControlTreeAccess::root_dirty(control), Dirty::paint) &&
                            detail::ControlTreeAccess::paint_mark_count(control) == (*specification).marks_seen();
    if (!followable) return false;
    // The final states, sampled once.
    detail::ControlTreeAccess::sample_published_states(control);
    sample_reports_and_view(control);
    const AnatomyStateSet states =
        detail::tracker::own_facts(detail::ControlTreeAccess::record(control)).states;
    const std::uint8_t key = framework_key_of(control);
    if (key == (*specification).framework_key() && states == (*specification).written_states()) {
        // Written under these very states: nothing it draws changed (a press
        // and its release, a hover on and off, inside one frame). Under
        // published checking the routine runs anyway and its specification
        // must equal the current one, which is remembered for the compare.
        if (detail::published_checking()) {
            (*specification).request_remembering();
            return false;
        }
        return true;
    }
    const std::size_t found = (*specification).find_variant(key, states);
    const detail::tracker::SpecifiedParts* const variant = (*specification).variant(found);
    const bool presentable = variant != nullptr && (*variant).part_count() > 0U && !(*variant).painted_at_once();
    if (presentable && !detail::published_checking()) {
        (*specification).make_variant_current(found);
        detail::ControlTreeAccess::adopt_published_states(control, (*specification).written_states());
        // The geometry reports follow the facts now in force (stage C, 2.2),
        // before the presenting mark's damage reads them.
        sample_reports_and_view(control);
        refresh_presented_effect(control);
        // A variant made current collects its region only where its chunk
        // draws differently from the shown one (invalidation study C2).
        presenting_variant_ = true;
        try {
            mark_present_again(control, Rect{});
        } catch (...) {
            presenting_variant_ = false;
            throw;
        }
        presenting_variant_ = false;
        return true;
    }
    // The routine runs, once: the current specification is remembered
    // first, and under checking the result is compared with the variant
    // held under the states it is written in (specify_display_chunk).
    (*specification).request_remembering();
    return false;
}

namespace {

// A recorded shadow as a shadow item's payload, when the command is one
// (draw_box_shadow or draw_inset_box_shadow, every corner at its radius).
bool shadow_payload_of(const detail::DisplayCommand& command, detail::ShadowPayload& shadow) noexcept {
    const bool outer = command.operation == detail::DisplayOperation::draw_box_shadow;
    const bool inset = command.operation == detail::DisplayOperation::draw_inset_box_shadow;
    if (!outer && !inset) return false;
    shadow.rect = command.rect;
    const double radius = command.scalar;
    shadow.radii = PaintCornerRadii{radius, radius, radius, radius};
    shadow.offset = command.first;
    shadow.blur = command.secondary_scalar;
    shadow.spread = command.tertiary_scalar;
    shadow.color = command.color;
    shadow.inset = inset;
    return true;
}

// The presenter's kept coverage (drawing sub-plan 9): a recorded shadow
// whose coverage the window's keeper holds, at the scale and phase the
// presenter now draws it, is written straight to the picture as a coverage
// item, with no painter call and no recorded command. The presenter is
// first brought to the command's state, so the placement is the one the
// command would draw under. False, writing nothing, for any other command,
// a shadow with no kept coverage, or a picture that takes no items here
// (SurfaceRoot::engine_direct_target); the command is then replayed.
bool write_kept_coverage(SurfaceRoot& root, const Control& control, detail::RecordingPainter& presenter,
                         detail::FoldedReplay<Painter>& replay, const detail::DisplayCommand& command) {
    detail::ShadowPayload shadow{};
    if (!shadow_payload_of(command, shadow)) return false;
    replay.state_for(command);
    const detail::DirectPaintTarget target = detail::SurfaceEngineAccess::direct_target(root, control, presenter);
    if (!target.open()) return false;
    detail::PaintKeeper& keeper = detail::SurfaceEngineAccess::paint_keeper(root);
    const Rect bounds = detail::shadow_item_bounds(shadow);
    if (!keeper.holds_shadow(target.placement, bounds, shadow)) return false;
    const detail::KeptPaintProduct kept = keeper.keep_shadow(target.placement, bounds, shadow);
    if (kept.form != detail::KeptPaintProduct::Form::coverage) return false;
    // The coverage is in device pixels: an identity map, the clip in force.
    detail::PaintPlacement device{};
    device.clip = target.placement.clip;
    detail::CoveragePayload coverage{};
    coverage.origin = Point{kept.device_bounds.x, kept.device_bounds.y};
    coverage.color = shadow.color;
    coverage.mask = kept.mask;
    const bool written = (*target.writer).emit_coverage(device, kept.device_bounds, std::move(coverage));
    return written;
}

} // namespace

std::shared_ptr<const detail::DisplayChunk> SurfaceRoot::present_from_specification(
    const Control& control, const detail::tracker::SpecifiedParts& specification, const double frame_scale,
    const PaintPlane plane, const Rect logical_bounds, const std::uint64_t generation) {
    const double recording_scale = scale() * frame_scale;
    // The presenting recorder is the root's one: a recording from a
    // specification inside another would reset it. None can happen: this
    // runs no control code (part painting runs the theme's engine), and its
    // callers (specify_display_chunk after its run has ended, present_again
    // from the present engine) are never inside it.
    if (presenting_recorder_open_) {
        detail::fail_fast("surface_root.specification", "a presenting recording was opened inside another");
    }
    // A recording begins (the light-plane composites' ordinals).
    ++recording_serial_;
    detail::RecordingPainter& presenter = engine_recorders().presenting;
    presenter.reset(text_metrics_provider_, DeviceScale{recording_scale});
    // What it writes goes through the window's keeper (drawing sub-plan 11).
    presenter.set_paint_keeper(&paint_keeper());
    // The specification's form is the root's (chunks_folded).
    presenter.set_folding(specification.folded());
    presenter.inherit_caches(detail::ControlTreeAccess::root_display_chunk(control));
    presenter.set_automatic_cover(automatic_covers_ && !control.declares_clarity());
    presenter.refuse_stale_images(image_resources());
    // The recording identity is the control's, as for its recording, so that
    // covers and "painted by" work unchanged; no specification is being run.
    class PresentingMark final {
    public:
        explicit PresentingMark(SurfaceRoot& root_in) noexcept
            : root(root_in), previous_control(root_in.recording_control_),
              previous_painter(root_in.recording_painter_), previous_parts(root_in.specifying_parts_) {
            root.presenting_recorder_open_ = true;
        }
        PresentingMark(const PresentingMark&) = delete;
        PresentingMark& operator=(const PresentingMark&) = delete;
        PresentingMark(PresentingMark&&) = delete;
        PresentingMark& operator=(PresentingMark&&) = delete;
        ~PresentingMark() {
            root.presenting_recorder_open_ = false;
            root.recording_control_ = previous_control;
            root.recording_painter_ = previous_painter;
            root.specifying_parts_ = previous_parts;
        }

    private:
        SurfaceRoot& root;
        const Control* previous_control{};
        detail::RecordingPainter* previous_painter{};
        detail::tracker::SpecifiedParts* previous_parts{};
    };
    const PresentingMark mark(*this);
    recording_control_ = &control;
    recording_painter_ = &presenter;
    specifying_parts_ = nullptr;
    // The arena text the parts lend is valid for this recording.
    const detail::PaintScope paint_scope;
    present_entries(presenter, specification, specification, false);
    std::shared_ptr<const detail::DisplayChunk> chunk = presenter.finish(generation, plane, logical_bounds);
    return chunk;
}

// Recurses once: a piece's block holds no piece (scopes do not nest).
// recursion-bound: 2; stack 160 bytes per level
void SurfaceRoot::present_entries(detail::RecordingPainter& presenter, const detail::tracker::SpecifiedParts& block,
                                  const detail::tracker::SpecifiedParts& table, const bool moved_piece) {
    if (!block.folded()) {
        // The unfolded form (a root with a live surface, K-1b), as before
        // K-1: the commands as calls, the state calls among them.
        present_entries_unfolded(presenter, block, table, moved_piece);
        return;
    }
    // The block's commands are folded (K-1b): one replay brings the
    // presenter to each command's chain, and to each entry's, so that a
    // part is painted, a cover marked and a piece replayed in the state it
    // was specified in; the presenter records again what it receives.
    const detail::DisplayCommandList& commands = block.commands();
    detail::FoldedReplay<Painter> replay(presenter, block.links());
    std::size_t next = 0U;
    const std::size_t entries = block.entry_count();
    // The control presented: kept coverage goes to its picture directly.
    const Control* const presented = recording_control_;
    for (std::size_t index = 0U; index < entries; ++index) {
        const detail::tracker::SpecifiedEntry& entry = block.entry(index);
        const std::size_t until = std::min(entry.command_index, commands.size());
        for (; next < until; ++next) {
            const bool kept = presented != nullptr &&
                              write_kept_coverage(*this, *presented, presenter, replay, commands[next]);
            if (!kept) detail::replay_specified_folded(commands[next], replay, presenter);
        }
        detail::DisplayCommand placed{};
        placed.state_chain = entry.state_chain;
        replay.state_for(placed);
        if (entry.kind == detail::tracker::SpecifiedKind::cover) {
            // A piece at another place than it was specified reports no
            // cover (stage C, 2.9).
            if (!moved_piece) presenter.mark_opaque_cover(entry.part.bounds);
            continue;
        }
        if (entry.kind == detail::tracker::SpecifiedKind::piece) {
            if (moved_piece) continue;
            const detail::tracker::SpecifiedParts& content = table.piece_content(entry.piece);
            const Point specified = table.piece_specified_origin(entry.piece);
            const Point delta{entry.piece_origin.x - specified.x, entry.piece_origin.y - specified.y};
            const bool moved = !(delta.x == 0.0 && delta.y == 0.0);
            if (!moved) {
                // Where it was specified: replayed as the routine drew it.
                present_entries(presenter, content, table, false);
                continue;
            }
            // At its new origin: its own state (relative to the entry's)
            // moved by the difference, the state around it not.
            presenter.save();
            presenter.translate(delta);
            present_entries(presenter, content, table, true);
            presenter.restore();
            continue;
        }
        // A subject released since (it left the surface) is not painted.
        const Control* const subject = control_in(segment_.record_at(entry.subject));
        if (subject == nullptr) continue;
        const PartPaint part = block.part_at(index);
        paint_part(presenter, *subject, part);
    }
    for (; next < commands.size(); ++next) {
        const bool kept =
            presented != nullptr && write_kept_coverage(*this, *presented, presenter, replay, commands[next]);
        if (!kept) detail::replay_specified_folded(commands[next], replay, presenter);
    }
    replay.finish();
}

// Recurses once: a piece's block holds no piece (scopes do not nest).
// recursion-bound: 2; stack 160 bytes per level
void SurfaceRoot::present_entries_unfolded(detail::RecordingPainter& presenter,
                                           const detail::tracker::SpecifiedParts& block,
                                           const detail::tracker::SpecifiedParts& table, const bool moved_piece) {
    const detail::DisplayCommandList& commands = block.commands();
    std::size_t next = 0U;
    const std::size_t entries = block.entry_count();
    for (std::size_t index = 0U; index < entries; ++index) {
        const detail::tracker::SpecifiedEntry& entry = block.entry(index);
        const std::size_t until = std::min(entry.command_index, commands.size());
        for (; next < until; ++next) detail::replay_specified_command(commands[next], presenter);
        if (entry.kind == detail::tracker::SpecifiedKind::cover) {
            // A piece at another place than it was specified reports no
            // cover (stage C, 2.9).
            if (!moved_piece) presenter.mark_opaque_cover(entry.part.bounds);
            continue;
        }
        if (entry.kind == detail::tracker::SpecifiedKind::piece) {
            if (moved_piece) continue;
            const detail::tracker::SpecifiedParts& content = table.piece_content(entry.piece);
            const Point specified = table.piece_specified_origin(entry.piece);
            const Point delta{entry.piece_origin.x - specified.x, entry.piece_origin.y - specified.y};
            const bool moved = !(delta.x == 0.0 && delta.y == 0.0);
            if (!moved) {
                // Where it was specified: replayed as the routine drew it.
                present_entries_unfolded(presenter, content, table, false);
                continue;
            }
            presenter.save();
            presenter.translate(delta);
            present_entries_unfolded(presenter, content, table, true);
            presenter.restore();
            continue;
        }
        // A subject released since (it left the surface) is not painted.
        const Control* const subject = control_in(segment_.record_at(entry.subject));
        if (subject == nullptr) continue;
        const PartPaint part = block.part_at(index);
        paint_part(presenter, *subject, part);
    }
    for (; next < commands.size(); ++next) detail::replay_specified_command(commands[next], presenter);
}

bool SurfaceRoot::specification_open_item_piece(const Painter& painter, const PartItemIdentity& identity, const Rect row,
                                             bool& keepable) {
    keepable = false;
    // Only the root's specifying recorder, outside another scope.
    if (specifying_parts_ == nullptr || recording_painter_ == nullptr || recording_control_ == nullptr ||
        &painter != static_cast<const Painter*>(recording_painter_) || piece_table_ != nullptr ||
        keep_table_ != nullptr) {
        return false;
    }
    detail::RecordingPainter& recorder = *recording_painter_;
    detail::tracker::SpecifiedParts& table = *specifying_parts_;
    const Point origin = recorder.origin();
    const Point placed{row.x + origin.x, row.y + origin.y};
    const bool inside = recorder.inside_clips(row);
    const std::uint32_t found = table.find_piece(identity);
    const bool keeping = table.keeping_allowed(detail::ControlTreeAccess::paint_mark_count(*recording_control_)) &&
                         !table.localized_marked();
    const bool same_extent = found != detail::tracker::SpecifiedParts::no_piece &&
                             table.piece_extent(found) == Size{row.width, row.height};
    if (keeping && found != detail::tracker::SpecifiedParts::no_piece && same_extent && inside &&
        !table.piece_clip_dependent(found)) {
        // Keepable: the routine decides (PartItemScope::keep). Nothing is
        // appended or opened now; what the routine draws instead goes to the
        // control's block, so a row is never both kept and drawn.
        keep_table_ = &table;
        keep_piece_ = found;
        keep_origin_ = placed;
        keep_commands_ = recorder.command_count();
        keep_entries_ = table.entry_count();
        keepable = true;
        return false;
    }
    std::uint32_t piece = detail::tracker::SpecifiedParts::no_piece;
    try {
        piece = table.claim_piece(identity);
    } catch (const std::bad_alloc&) {
        // No room for a piece: the row is specified in the control's block.
        return false;
    }
    if (piece == detail::tracker::SpecifiedParts::no_piece) return false;
    table.place_piece(piece, placed, Size{row.width, row.height}, !inside);
    detail::tracker::SpecifiedParts& content = table.piece_content(piece);
    // The recording writes the piece's own list until the scope closes.
    recorder.release_commands(table.commands(), table.links());
    content.begin();
    recorder.adopt_commands(content.commands(), content.links());
    content.note_folded(recorder.folding());
    // The piece's commands carry their state relative to where it opens
    // (K-1): its entry keeps that state, so that a kept piece moved to a
    // new origin moves only its own (present_entries).
    recorder.begin_relative_state();
    piece_table_ = &table;
    open_piece_ = piece;
    open_piece_origin_ = placed;
    specifying_parts_ = &content;
    return true;
}

bool SurfaceRoot::specification_keep_item_piece(const Painter& painter) noexcept {
    detail::tracker::SpecifiedParts* const table = keep_table_;
    keep_table_ = nullptr;
    if (table == nullptr || recording_painter_ == nullptr ||
        &painter != static_cast<const Painter*>(recording_painter_) || specifying_parts_ != table) {
        return false;
    }
    const detail::RecordingPainter& recorder = *recording_painter_;
    // Something was specified inside the scope before keep() was asked: the
    // row is drawn, not kept (a routine that asks after drawing is wrong,
    // and fails under checking).
    if (recorder.command_count() != keep_commands_ || (*table).entry_count() != keep_entries_) {
        if (detail::published_checking()) {
            detail::fail_fast("surface_root.published_checking",
                              "published checking: PartItemScope::keep asked after the row drew something");
        }
        return false;
    }
    bool appended = false;
    try {
        appended = (*table).append_piece(keep_piece_, keep_origin_, recorder.command_count());
    } catch (const std::bad_alloc&) {
        appended = false;
    }
    if (!appended) return false;
    (*table).note_last_entry_state(recorder.state_chain());
    (*table).use_piece(keep_piece_);
    return true;
}

void SurfaceRoot::specification_close_item_piece(const Painter& painter) noexcept {
    // A keepable scope whose routine did not keep: nothing to close.
    keep_table_ = nullptr;
    detail::tracker::SpecifiedParts* const held = piece_table_;
    piece_table_ = nullptr;
    if (held == nullptr || recording_painter_ == nullptr ||
        &painter != static_cast<const Painter*>(recording_painter_)) {
        return;
    }
    detail::RecordingPainter& recorder = *recording_painter_;
    detail::tracker::SpecifiedParts& table = *held;
    detail::tracker::SpecifiedParts& content = table.piece_content(open_piece_);
    recorder.end_relative_state();
    recorder.release_commands(content.commands(), content.links());
    content.finish();
    recorder.resume_commands(table.commands(), table.links());
    specifying_parts_ = &table;
    if (content.painted_at_once()) table.note_painted_at_once();
    try {
        if (table.append_piece(open_piece_, open_piece_origin_, recorder.command_count())) {
            table.note_last_entry_state(recorder.state_chain());
        }
    } catch (const std::bad_alloc&) {
        // The row is lost to this specification: presenting again from it
        // is refused, so the next paint mark specifies it whole.
        table.note_painted_at_once();
    }
}

void SurfaceRoot::mark_items_moved(Control& control) {
    detail::tracker::SpecifiedParts* const specification =
        detail::tracker::specified_parts_of(detail::ControlTreeAccess::record(control));
    const bool copied = specification != nullptr && (*specification).scroll_copied();
    if (copied) {
        // A scroll copy moved the pixels and damaged its bands: the paint
        // mark asks for the specification and damages nothing more, with
        // every other piece of a mark's bookkeeping (the layout revision,
        // the paint-mark count, the metrics, a mark while painting).
        mark_dirty(control, Dirty::paint, false);
    } else {
        control.invalidate(Dirty::paint);
    }
    if (!control.is_alive() || !detail::ControlTreeAccess::indexed_by(control, segment_)) return;
    if (specification == nullptr || !(*specification).specified()) return;
    // Keeping holds while no other paint mark comes (the count) and no row
    // changed its look by a localized mark (localized_marked, checked when
    // the specification runs).
    (*specification).allow_keeping(detail::ControlTreeAccess::paint_mark_count(control));
}

void SurfaceRoot::note_scroll_copied(Control& control) {
    detail::tracker::SpecifiedParts* const specification =
        detail::tracker::specified_parts_of(detail::ControlTreeAccess::record(control));
    if (specification != nullptr) (*specification).note_scroll_copied();
}

void SurfaceRoot::mark_present_again(Control& control, const Rect local_damage) {
    const detail::tracker::SpecifiedParts* const specification =
        detail::tracker::specified_parts_of(detail::ControlTreeAccess::record(control));
    const bool presentable = detail::retained_presenting() &&
                             detail::ControlTreeAccess::indexed_by(control, segment_) &&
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
    // Asked for from inside a routine (a state mark settled while the
    // engines describe): folded into a description owed to the next frame.
    const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(control);
    segment_.set_frame_bit(slot, describing_ ? detail::tracker::FrameBit::describe_next
                                             : detail::tracker::FrameBit::present_owed);
    // The region: an engine part's extent is an explicit region, placed at
    // the settle as a localized mark's rectangle is, and the present engine
    // then collects nothing more (what changed is that part's raster);
    // asked for whole, the union of its old and new chunk's extents,
    // collected when the present engine records it (E-3).
    const Rect area = Rect::intersection(local_damage, control.client_rectangle());
    const bool whole_asked =
        std::find(whole_presentations_.begin(), whole_presentations_.end(), slot) != whole_presentations_.end();
    const std::vector<detail::tracker::Slot>::iterator explicit_entry =
        std::find(explicit_presentations_.begin(), explicit_presentations_.end(), slot);
    // Asked for while describing it is folded into a description, which
    // collects its extents.
    if (!describing_ && area.empty() && presenting_variant_) {
        if (std::find(variant_presentations_.begin(), variant_presentations_.end(), slot) ==
            variant_presentations_.end()) {
            variant_presentations_.push_back(slot);
        }
    } else if (!describing_ && area.empty()) {
        if (explicit_entry != explicit_presentations_.end()) explicit_presentations_.erase(explicit_entry);
        if (!whole_asked) whole_presentations_.push_back(slot);
    } else if (!describing_) {
        pending_local_damage_.push_back(PendingLocalDamage{slot, area});
        if (!whole_asked && explicit_entry == explicit_presentations_.end()) explicit_presentations_.push_back(slot);
    }
    metrics_.record_mutation();
    touch_paint();
}

bool SurfaceRoot::present_again(Control& control, const double frame_scale, const PaintPlane plane,
                                const Rect logical_bounds, std::uint64_t& chunks_rebuilt) {
    const detail::tracker::SpecifiedParts* const specification =
        detail::tracker::specified_parts_of(detail::ControlTreeAccess::record(control));
    if (specification == nullptr || !(*specification).specified() || (*specification).part_count() == 0U) {
        return false;
    }
    if (paint_checkpointing_) {
        paint_checkpoints_.push_back({control.shared_from_this(), detail::ControlTreeAccess::root_display_chunk(control)});
    }
    segment_.reset_frame_bit(detail::ControlTreeAccess::link_slot(control), detail::tracker::FrameBit::present_owed);
    const bool had_chunk = detail::ControlTreeAccess::root_display_chunk(control) != nullptr;
    std::shared_ptr<const detail::DisplayChunk> chunk = present_from_specification(
        control, *specification, frame_scale, plane, logical_bounds, ++display_generation_);
    detail::ControlTreeAccess::root_display_chunk(control) = std::move(chunk);
    detail::ControlTreeAccess::root_recorded_frame_scale(control) = frame_scale;
    note_display_chunk_change(control, had_chunk);
    ++chunks_rebuilt;
    return true;
}

} // namespace gui_forms
