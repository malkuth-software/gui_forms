// The theme engine's inputs in a window (T2 plan, phase E6; GIVEN B1-1 and
// B2-1): the pointer the engine follows, the values the application
// publishes, where each keyed part was drawn, and damage by dependency: a
// change to an input damages only the parts that read it, within their
// extents.

#include "gui_forms/window.hpp"

#include "gui_forms/engine/theme_rules/theme_rules.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "../../control/control/control_tree_access.hpp"
#include "../../display/recording_painter/recording_painter.hpp"
#include "../overlay/overlay_attachment.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <stxlib/optional.hpp>
#include <vector>

namespace gui_forms {
namespace {

// The bits of the two pointer inputs.
constexpr std::uint64_t pointer_input_bits = expression_input_bit(engine_input_position(EngineInput::pointer_x)) |
                                             expression_input_bit(engine_input_position(EngineInput::pointer_y));

// The bits of every published value's position.
constexpr std::uint64_t every_published_bit() noexcept {
    std::uint64_t bits = 0U;
    for (std::size_t value = 0; value < maximum_published_values; ++value) {
        bits = bits | expression_input_bit(published_value_position(value));
    }
    return bits;
}
constexpr std::uint64_t published_input_bits = every_published_bit();

} // namespace

bool SurfaceRoot::publish_value(std::string_view name, double value) {
    require_root_thread("published value");
    if (!valid_style_class_name(name) || !std::isfinite(value)) return false;
    PublishedValue* found = nullptr;
    for (PublishedValue& published : published_values_) {
        if (published.name == name) found = &published;
    }
    if (found != nullptr && (*found).value == value) return true;
    if (found == nullptr) {
        PublishedValue made{};
        made.name = std::string(name);
        made.value = value;
        published_values_.push_back(std::move(made));
    } else {
        (*found).value = value;
    }
    metrics_.record_engine_input_change();
    damage_published_readers(name);
    return true;
}

void SurfaceRoot::withdraw_value(std::string_view name) {
    require_root_thread("published value");
    for (std::size_t index = 0; index < published_values_.size(); ++index) {
        if (published_values_[index].name != name) continue;
        published_values_.erase(published_values_.begin() + static_cast<std::ptrdiff_t>(index));
        metrics_.record_engine_input_change();
        damage_published_readers(name);
        return;
    }
}

stxlib::Optional<double> SurfaceRoot::published_value(std::string_view name) const {
    for (const PublishedValue& published : published_values_) {
        if (published.name == name) return stxlib::Optional<double>::of(published.value);
    }
    return stxlib::Optional<double>::none();
}

SurfaceRoot::EnginePaintPlace SurfaceRoot::engine_paint_place(const Control& control, const Painter& painter) const {
    // Asked during a specification run, the engine is painting at once (an
    // effect instance, a part past the bound): noted (stage B, 2.4).
    if (specifying_parts_ != nullptr) note_specification_painted_at_once();
    EnginePaintPlace place{};
    const Painter* const recorder = recording_painter_;
    if (recording_control_ != nullptr && recorder == &painter) {
        place.painted_by = recording_control_;
        place.origin = (*recording_painter_).origin();
    } else {
        place.painted_by = &control;
    }
    place.window_origin = frame_to_outer(local_frame_of(*place.painted_by), place.origin);
    return place;
}

void SurfaceRoot::note_engine_paint(PartRecordHandle handle, std::uint64_t inputs_read, const Control& painted_by,
                               Rect extent) {
    if (detail::ControlTreeAccess::indexed_by(painted_by, segment())) {
        const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(painted_by);
        const PartOwnerKey owner{slot.index, slot.generation};
        engine_parts_.note_paint(handle, inputs_read, painted_by.stable_id().value(), owner, extent);
        return;
    }
    engine_parts_.note_paint(handle, inputs_read, painted_by.stable_id().value(), extent);
}

void SurfaceRoot::note_engine_pointer(const PointerEvent& event) {
    if (event.action == PointerAction::leave) {
        engine_pointer_.reset();
        return;
    }
    if (event.action == PointerAction::wheel) return;
    if (engine_pointer_ == stxlib::Optional<Point>::of(event.position)) return;
    engine_pointer_.set(event.position);
    metrics_.record_engine_input_change();
    damage_engine_readers(pointer_input_bits, true);
}

bool SurfaceRoot::damage_engine_part(const EnginePartRecord& record, EngineDamage& damage) {
    // By the painting control's slot when the paint gave it (stage B, 2.4),
    // else by its stable ID.
    Control::Ptr recorded_by{};
    if (record.painted_by_owner_known) {
        const detail::tracker::Slot slot{record.painted_by_owner.index, record.painted_by_owner.generation};
        detail::tracker::Record* const held = segment_.record_at(slot);
        if (held != nullptr) recorded_by = detail::ControlTreeAccess::control_of(*held).shared_from_this();
    } else {
        recorded_by = find(record.painted_by);
    }
    if (!recorded_by || !detail::ControlTreeAccess::indexed_by(*recorded_by, segment()) || !(*recorded_by).is_alive()) return false;
    const Rect extent = Rect::intersection(record.extent, (*recorded_by).client_rectangle());
    if (extent.empty()) return false;
    // A presenting mark (stage B, 2.4): the recording control is recorded
    // again from its specification, its routines not run; with retained
    // presenting off, or nothing to present from, today's invalidate(extent).
    mark_present_again(*recorded_by, extent);
    damage.parts = damage.parts + 1U;
    damage.area = damage.area + extent.area();
    return true;
}

void SurfaceRoot::damage_engine_readers(std::uint64_t inputs, bool hot_only) {
    if (!engine_parts_.reads_any(inputs)) return;
    EngineDamage damage{};
    // By slot. An invalidation never makes or releases records.
    for (std::size_t slot = 0; slot < engine_parts_.slot_count(); ++slot) {
        const EnginePartRecord* const record = engine_parts_.record_in_slot(slot);
        if (record == nullptr || ((*record).inputs_read & inputs) == 0U) continue;
        if (hot_only && !(*record).states.contains(AnatomyState::hot)) continue;
        static_cast<void>(damage_engine_part(*record, damage));
    }
    if (damage.parts > 0U) metrics_.record_engine_input_damage(damage.parts, damage.area);
}

void SurfaceRoot::damage_backplane_readers(const Rect* damage) {
    backplane_generation_ = backplane_generation_ + 1U;
    EngineDamage damaged{};
    // The readers alone (EnginePartTable::backplane_reader_slots), not
    // every slot: a page's first layout damages once per resized control.
    // Damage never makes or releases records.
    for (const std::uint32_t slot : engine_parts_.backplane_reader_slots()) {
        const EnginePartRecord* const record = engine_parts_.record_in_slot(slot);
        if (record == nullptr || !(*record).reads_backplane) continue;
        if (damage != nullptr) {
            const Control::Ptr recorded_by = find((*record).painted_by);
            if (!recorded_by || !detail::ControlTreeAccess::indexed_by(*recorded_by, segment())) continue;
            const Rect extent = frame_to_outer(local_frame_of(*recorded_by), (*record).extent);
            if (Rect::intersection(extent, *damage).empty()) continue;
        }
        // Damaged by a description (the backplane's chunk collected): the
        // reader's own presentation follows the frame's descriptions, in
        // this frame, rather than the next (describe_next).
        if (describing_now()) {
            if (std::find(backplane_readers_owed_.begin(), backplane_readers_owed_.end(), slot) ==
                backplane_readers_owed_.end()) {
                backplane_readers_owed_.push_back(slot);
            }
            continue;
        }
        static_cast<void>(damage_engine_part(*record, damaged));
    }
    if (damaged.parts > 0U) metrics_.record_engine_input_damage(damaged.parts, damaged.area);
}

void SurfaceRoot::owe_backplane_reader(const PartRecordHandle handle) {
    const EnginePartRecord* const record = engine_parts_.record(handle);
    if (record == nullptr) return;
    if (describing_now()) {
        const std::size_t slot = handle.slot;
        if (std::find(backplane_readers_owed_.begin(), backplane_readers_owed_.end(), slot) ==
            backplane_readers_owed_.end()) {
            backplane_readers_owed_.push_back(slot);
        }
        return;
    }
    EngineDamage damaged{};
    static_cast<void>(damage_engine_part(*record, damaged));
    if (damaged.parts > 0U) metrics_.record_engine_input_damage(damaged.parts, damaged.area);
}

void SurfaceRoot::present_backplane_readers(const bool again) {
    if (backplane_readers_owed_.empty()) return;
    // The images the descriptions asked for, and those the backplane's new
    // generation left stale, made before the readers are described again:
    // their paints only borrow (owner, 2026-12-05). A reader owed only to
    // the next frame (the second round) is made at that frame's settle.
    if (again) make_panel_backplanes();
    std::vector<std::size_t> owed{};
    owed.swap(backplane_readers_owed_);
    EngineDamage damaged{};
    for (const std::size_t slot : owed) {
        const EnginePartRecord* const record = engine_parts_.record_in_slot(slot);
        if (record == nullptr || !(*record).reads_backplane) continue;
        static_cast<void>(damage_engine_part(*record, damaged));
    }
    if (damaged.parts > 0U) metrics_.record_engine_input_damage(damaged.parts, damaged.area);
    if (!again) return;
    run_describe_engine();
    run_present_engine();
    // Readers this second round damaged (glass over glass on the backplane)
    // are owed to the next frame, never a third round.
    present_backplane_readers(false);
}

void SurfaceRoot::damage_pattern_waiters(PatternGeneration generation) {
    switch (generation) {
    case PatternGeneration::none:
        // Nothing was made, so every raster that drew a ground is current.
        return;
    case PatternGeneration::made: {
        EngineDamage damaged{};
        for (std::size_t slot = 0; slot < engine_parts_.slot_count(); ++slot) {
            const EnginePartRecord* const record = engine_parts_.record_in_slot(slot);
            if (record == nullptr || !(*record).cached) continue;
            if (!engine_parts_.awaits_pattern(*(*record).cached)) continue;
            static_cast<void>(damage_engine_part(*record, damaged));
        }
        if (damaged.parts > 0U) metrics_.record_engine_input_damage(damaged.parts, damaged.area);
        return;
    }
    case PatternGeneration::made_unrecorded: {
        // A raster without a record drew a ground (invalidation study C7):
        // the controls recorded drawing one repaint, the backplane is drawn
        // again if it drew one, and glass sees the backplane again. Only a
        // drawer that could not be recorded repaints every control.
        if (pattern_drawers_unknown_) {
            mark_subtree_dirty(*root_, invalidation::paint_only);
            for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
                if (const Control::Ptr overlay_root = (*overlay).overlay()) {
                    mark_subtree_dirty(*overlay_root, invalidation::paint_only);
                }
            }
        } else {
            for (const std::string& stable_id : pattern_drawers_) {
                const Control::Ptr drawer = find(stable_id);
                if (drawer && detail::ControlTreeAccess::indexed_by(*drawer, segment())) {
                    mark_dirty(*drawer, invalidation::paint_only);
                }
            }
        }
        if (backplane_awaits_pattern_) {
            add_damage_all_planes(Rect{0.0, 0.0, client_extent_.width(), client_extent_.height()});
            touch_paint();
        }
        pattern_drawers_.clear();
        pattern_drawers_unknown_ = false;
        backplane_awaits_pattern_ = false;
        damage_backplane_readers(nullptr);
        return;
    }
    }
    // A generation outside the enumeration repaints nothing.
    return;
}

void SurfaceRoot::note_pattern_drawer(const Control* drawer) {
    if (drawer == nullptr || pattern_drawers_.size() >= maximum_pattern_drawers) {
        pattern_drawers_unknown_ = true;
        return;
    }
    const std::string_view stable_id = detail::ControlTreeAccess::stable_id_(*drawer).value();
    for (const std::string& noted : pattern_drawers_) {
        if (noted == stable_id) return;
    }
    try {
        pattern_drawers_.emplace_back(stable_id);
    } catch (const std::bad_alloc&) {
        pattern_drawers_unknown_ = true;
    }
}

void SurfaceRoot::damage_finish_tile_waiters() {
    std::vector<PartRecordHandle> waiters{};
    engine_parts_.take_finish_tile_waiters(waiters);
    EngineDamage damaged{};
    for (const PartRecordHandle waiter : waiters) {
        // A part released since it asked has a stale handle: nothing to
        // repaint.
        const EnginePartRecord* const record = engine_parts_.record(waiter);
        if (record == nullptr) continue;
        static_cast<void>(damage_engine_part(*record, damaged));
    }
    if (damaged.parts > 0U) metrics_.record_engine_input_damage(damaged.parts, damaged.area);
}

void SurfaceRoot::note_engine_backplane_reader(PartRecordHandle handle, bool reads) noexcept {
    engine_parts_.note_backplane_reader(handle, reads);
}

void SurfaceRoot::damage_published_readers(std::string_view name) {
    if (!engine_parts_.reads_any(published_input_bits)) return;
    EngineDamage damage{};
    for (std::size_t slot = 0; slot < engine_parts_.slot_count(); ++slot) {
        const EnginePartRecord* const record = engine_parts_.record_in_slot(slot);
        if (record == nullptr || ((*record).inputs_read & published_input_bits) == 0U) continue;
        // Where the value sits is the reading part's theme's business: a
        // control may show another theme than its window.
        const Control::Ptr owner = find((*record).control);
        if (!owner) continue;
        const CompiledThemeRules& rules = (*owner).effective_theme().engine().rules();
        const stxlib::Optional<ExpressionInputIndex> input = rules.published_value_input(name);
        const ExpressionInputIndex* const index = input.value();
        if (index == nullptr || ((*record).inputs_read & expression_input_bit(*index)) == 0U) continue;
        static_cast<void>(damage_engine_part(*record, damage));
    }
    if (damage.parts > 0U) metrics_.record_engine_input_damage(damage.parts, damage.area);
}

} // namespace gui_forms
