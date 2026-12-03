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
// its declared parts (Control::paint_declared_parts) or whose declaration
// sets drawn facts must lie where, and in the states, its declaration says
// the routine draws it. A text part placed by its baseline
// (paint_text_part_at) is compared by its line box, which the declaration
// computes with the control's own text layout. Fails fast naming the class,
// the part and both rectangles; for a class that declares it paints its
// declared parts, an unkeyed entry fails naming the class and the entry's
// rectangle. An item's part (an item key) is not compared here.
void SurfaceRoot::check_part_against_declaration(const Control& control, const PartPaint& part) noexcept {
    const bool declares = detail::ControlTreeAccess::type_constants(control).paints_declared_parts;
    const PartKey* const key = part.key.value();
    const ControlAnatomy& anatomy = control.anatomy();
    if (key == nullptr) {
        if (!declares) return;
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
        checked_declaration_converted_ = declares;
        for (const PartGeometry& geometry : checked_declaration_.parts()) {
            if (geometry.declares_drawn()) checked_declaration_converted_ = true;
        }
        checked_declaration_control_ = &control;
    }
    const std::span<const PartGeometry> parts = checked_declaration_.parts();
    if (!checked_declaration_converted_ || (*index).value >= parts.size()) return;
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
    if (!detail::ControlTreeAccess::indexed_by(control, control_table_)) return false;
    // The routine draws from its class's declaration (stage C, 2.10).
    if (detail::published_checking()) check_part_against_declaration(control, part);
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
    const std::uint64_t marks = detail::ControlTreeAccess::paint_mark_count(*control);
    const std::size_t compared = specification.compared_variant();
    // The localized paint marks since the last specification are read and
    // cleared now, so that one made while this run goes on counts for the
    // next: any of them changed what some part shows, so neither a variant
    // nor a kept row survives it.
    const bool localized = specification.localized_marked();
    specification.clear_marks_since();
    // A specification at other logical bounds or another frame scale than
    // the chunk it replaces keeps no row and remembers no variant: both were
    // written at the old size (a resize carries no paint mark).
    const std::shared_ptr<const detail::DisplayChunk>& previous = detail::ControlTreeAccess::display_chunk_(*control);
    const bool resized = previous != nullptr &&
                         (!((*previous).logical_bounds() == logical_bounds) ||
                          !(detail::ControlTreeAccess::recorded_frame_scale_(*control) == local_frame.scale));
    if (localized || resized) specification.clear_keeping();
    // A block holding item pieces is never remembered (stage C, 2.9): its
    // piece table stays with the control.
    const bool followed = specification.remembering_requested() && marks == specification.marks_seen() &&
                          !localized && !resized && specification.piece_entries() == 0U;
    if (followed) {
        specification.remember_current(compared);
    } else {
        specification.drop_variants();
        specification.clear_remembering();
    }
    specification.begin();
    // The item pieces this specification writes or keeps (stage C, 2.9).
    specification.begin_pieces();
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
    class SpecificationRun final {
    public:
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
            if (!commands_taken) recorder.release_commands(specification.commands());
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
    // Pieces neither written nor kept are released; keeping ends with the
    // specification it was allowed for. Marks noted during the run stay for
    // the next specification.
    specification.finish_pieces();
    specification.clear_keeping();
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
    // A paint mark a followed change asked for is pending: its specification
    // is written under the states in force when the pass runs, so this
    // change needs no mark of its own, which would only drop the variants
    // (a click's release, then its check, in one event).
    if (followed_paint_pending(control)) {
        detail::ControlTreeAccess::sample_published_states(control);
        detail::ControlTreeAccess::sample_geometry_reports(control);
        return;
    }
    const bool followable = follows && detail::retained_presenting() &&
                            detail::ControlTreeAccess::indexed_by(control, control_table_) &&
                            specification != nullptr && (*specification).specified() &&
                            (*specification).part_count() > 0U && !(*specification).painted_at_once() &&
                            (*specification).piece_entries() == 0U &&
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
        refresh_presented_effect(control);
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

void SurfaceRoot::refresh_presented_effect(Control& control) {
    // The theme's content effect may test the states a variant now shows
    // (a dim on :disabled, the window's activity): refreshed as the paint
    // mark's settle would, and where its reach moved, what the old one
    // spread over is damaged too.
    const Rect before = paint_damage_bounds_of(control);
    detail::ControlTreeAccess::refresh_theme_content_effect(control);
    const Rect after = paint_damage_bounds_of(control);
    if (before == after || before.empty()) return;
    const DamageCauseScope cause(*this, InvalidationCause::control, &control);
    add_damage(before, detail::ControlTreeAccess::paint_plane_(control));
    metrics_.record_requested_damage(before.area());
}

bool SurfaceRoot::followed_paint_pending(const Control& control) const noexcept {
    const detail::tracker::SpecifiedParts* const specification =
        detail::tracker::specified_parts_of(detail::ControlTreeAccess::record(control));
    const bool pending = specification != nullptr && (*specification).remembering_requested() &&
                         has_dirty(detail::ControlTreeAccess::dirty_(control), Dirty::paint) &&
                         detail::ControlTreeAccess::paint_mark_count(control) == (*specification).marks_seen();
    return pending;
}

bool SurfaceRoot::follow_subtree_states(Control& control) {
    detail::ControlTreeAccess::sample_published_states(control);
    detail::ControlTreeAccess::sample_geometry_reports(control);
    detail::tracker::SpecifiedParts* const specification =
        detail::tracker::specified_parts_of(detail::ControlTreeAccess::record(control));
    const bool followable = detail::ControlTreeAccess::indexed_by(control, control_table_) &&
                            specification != nullptr && (*specification).specified() &&
                            (*specification).part_count() > 0U && !(*specification).painted_at_once() &&
                            (*specification).piece_entries() == 0U &&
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
        refresh_presented_effect(control);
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
    // A recording begins (the light-plane composites' ordinals).
    ++recording_serial_;
    detail::RecordingPainter presenter(text_metrics_provider_, DeviceScale{recording_scale});
    presenter.inherit_caches(detail::ControlTreeAccess::display_chunk_(control));
    presenter.set_automatic_cover(automatic_covers_ && !control.declares_clarity());
    presenter.refuse_stale_images(image_resources());
    // The recording identity is the control's, as for its recording, so that
    // covers and "painted by" work unchanged; no specification is being run.
    class PresentingMark final {
    public:
        explicit PresentingMark(SurfaceRoot& root_in) noexcept
            : root(root_in), previous_control(root_in.recording_control_),
              previous_painter(root_in.recording_painter_), previous_parts(root_in.specifying_parts_) {}
        PresentingMark(const PresentingMark&) = delete;
        PresentingMark& operator=(const PresentingMark&) = delete;
        PresentingMark(PresentingMark&&) = delete;
        PresentingMark& operator=(PresentingMark&&) = delete;
        ~PresentingMark() {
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
                present_entries(presenter, content, table, false);
                continue;
            }
            presenter.save();
            presenter.translate(delta);
            present_entries(presenter, content, table, true);
            presenter.restore();
            continue;
        }
        // A subject released since (it left the surface) is not painted.
        const Control* const subject = control_in(control_table_.record_at(entry.subject));
        if (subject == nullptr) continue;
        const PartPaint part = block.part_at(index);
        paint_part(presenter, *subject, part);
    }
    for (; next < commands.size(); ++next) detail::replay_specified_command(commands[next], presenter);
}

bool SurfaceRoot::presenting_open_item_piece(const Painter& painter, const PartItemIdentity& identity, const Rect row,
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
    recorder.release_commands(table.commands());
    content.begin();
    recorder.adopt_commands(content.commands());
    piece_table_ = &table;
    open_piece_ = piece;
    open_piece_origin_ = placed;
    specifying_parts_ = &content;
    return true;
}

bool SurfaceRoot::presenting_keep_item_piece(const Painter& painter) noexcept {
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
    (*table).use_piece(keep_piece_);
    return true;
}

void SurfaceRoot::presenting_close_item_piece(const Painter& painter) noexcept {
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
    recorder.release_commands(content.commands());
    content.finish();
    recorder.resume_commands(table.commands());
    specifying_parts_ = &table;
    if (content.painted_at_once()) table.note_painted_at_once();
    try {
        static_cast<void>(table.append_piece(open_piece_, open_piece_origin_, recorder.command_count()));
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
    if (!control.is_alive() || !detail::ControlTreeAccess::indexed_by(control, control_table_)) return;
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
