#include "kept_resolutions.hpp"

#include "style_place.hpp"
#include "../failure/fail_fast.hpp"
#include "../control/control/control_tree_access.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/theme/theme/theme.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// A control's kept cascade results (kept_resolutions.hpp): its table, made
// on first use in the resolver slot of the control's tracker record and
// cleared when what it stood on has changed, and the facts an entry holds
// to know it is current.

namespace gui_forms::detail {
namespace {

// The resolver slot's destroy function for a table: the slot holds nothing
// else (kept_storage_of is its only maker).
void destroy_kept_resolutions(void* const object) noexcept {
    delete static_cast<KeptResolutions*>(object);
}

} // namespace

KeptResolutions& kept_storage_of(const Control& control) {
    tracker::OwnedSlot& slot = tracker::resolver_slot(ControlTreeAccess::record(control));
    if (slot.get() == nullptr) {
        std::unique_ptr<KeptResolutions> made = std::make_unique<KeptResolutions>();
        slot.adopt(made.release(), &destroy_kept_resolutions);
    }
    KeptResolutions& kept = *static_cast<KeptResolutions*>(slot.get());
    return kept;
}

KeptResolutions& kept_resolutions_of(const Control& control) {
    KeptResolutions& kept = kept_storage_of(control);
    const std::uint64_t marks = tracker::style_marks(ControlTreeAccess::record(control)).content_marks;
    const SurfaceRoot* const root = control.attached_surface_root();
    const std::uint64_t inherited = ControlTreeAccess::inherited_generation();
    // Outside a root nothing counts the style changes around the control:
    // its table stands on the process's epoch.
    const std::uint64_t epoch = root == nullptr ? style_epoch() : 0U;
    const bool same = kept.root == root && kept.marks == marks && kept.inherited == inherited && kept.epoch == epoch;
    if (!same || !resolution_keeping()) {
        kept.recipes.clear();
        kept.plans.clear();
        kept.cleared_reads_activity = false;
        // Nothing kept: nothing found of the window's activity.
        tracker::writable_activity_reading(ControlTreeAccess::record(control)).free_at_content_marks = 0U;
        kept.root = root;
        kept.marks = marks;
        kept.inherited = inherited;
        kept.epoch = epoch;
    }
    return kept;
}

void fill_ancestor_states(const Control& control, std::vector<AnatomyStateSet>& states) {
    states.clear();
    for (Control::Ptr above = control.parent(); above != nullptr; above = (*above).parent()) {
        states.push_back(detail::ControlTreeAccess::published_states(*above));
    }
}

bool ancestor_states_match(const Control& control, const std::vector<AnatomyStateSet>& states) {
    std::size_t index = 0U;
    for (Control::Ptr above = control.parent(); above != nullptr; above = (*above).parent()) {
        if (index >= states.size() || !(detail::ControlTreeAccess::published_states(*above) == states[index])) return false;
        ++index;
    }
    const bool whole = index == states.size();
    return whole;
}

namespace {

bool same_resolution(const CompiledThemeRules::Resolution& left, const CompiledThemeRules::Resolution& right) noexcept {
    if (left.outcome != right.outcome || left.primitive != right.primitive || left.level != right.level ||
        left.parameters.count != right.parameters.count || left.inputs_read != right.inputs_read ||
        left.transition_count != right.transition_count || left.ambient != right.ambient ||
        left.blend != right.blend || !(left.font == right.font) || left.effect != right.effect ||
        left.effect_declared != right.effect_declared || !(left.effect_primary == right.effect_primary) ||
        !(left.effect_secondary == right.effect_secondary) || left.materials != right.materials ||
        left.materials_authored != right.materials_authored || left.inline_serial != right.inline_serial ||
        left.user_serial != right.user_serial || left.look_serial != right.look_serial ||
        left.expressions != right.expressions || left.parameter_em != right.parameter_em ||
        left.parameters_read_em != right.parameters_read_em) {
        return false;
    }
    for (std::size_t index = 0U; index < left.parameters.count; ++index) {
        if (!(left.parameters.values[index] == right.parameters.values[index])) return false;
    }
    for (std::size_t index = 0U; index < left.transition_count; ++index) {
        if (left.transitions[index] != right.transitions[index]) return false;
    }
    return true;
}

[[noreturn]] void kept_differs(const Control& control, const std::string_view kind, const std::string_view part,
                               const std::string_view control_type) {
    std::string message = "published checking: control '";
    message += control.stable_id().value();
    message += "' used a kept ";
    message += kind;
    message += " (part '";
    message += part;
    message += "', control type '";
    message += control_type;
    message += "') that differs from a fresh resolution: a write changed what its parts are made of "
               "without marking Dirty::style";
    fail_fast("resolver.kept_resolutions", message);
}

} // namespace

bool same_recipe(const ResolvedControlRecipe& left, const ResolvedControlRecipe& right) noexcept {
    const bool same = left.recipe() == right.recipe() && left.authored() == right.authored() &&
                      left.important_text() == right.important_text() &&
                      left.important_glyph() == right.important_glyph();
    return same;
}

bool same_plan(const ThemeEngine::PartPlan& left, const ThemeEngine::PartPlan& right) noexcept {
    const bool same = left.drawing == right.drawing && left.extent == right.extent && left.scale == right.scale &&
                      same_resolution(left.resolution, right.resolution) &&
                      left.content_materials == right.content_materials &&
                      left.content_materials_authored == right.content_materials_authored;
    return same;
}

bool activity_shows(const AnatomyStateSet states) noexcept {
    const bool covered = states.contains(AnatomyState::hot) || states.contains(AnatomyState::pressed) ||
                         states.contains(AnatomyState::pending) || states.contains(AnatomyState::invalid);
    return !covered;
}

AnatomyStateSet with_activity_flipped(AnatomyStateSet states) noexcept {
    if (states.contains(AnatomyState::deactivated)) {
        states.erase(AnatomyState::deactivated);
    } else {
        states.insert(AnatomyState::deactivated);
    }
    return states;
}

void publish_activity_reading(const Control& control, const KeptResolutions& kept) noexcept {
    bool reads = (kept.recipes.empty() && kept.plans.empty()) || kept.cleared_reads_activity;
    for (const KeptRecipe& entry : kept.recipes) {
        if (entry.reads_activity || entry.reads_ancestor_states) reads = true;
    }
    for (const KeptPlan& entry : kept.plans) {
        if (entry.reads_activity || entry.reads_ancestor_states) reads = true;
    }
    tracker::writable_activity_reading(ControlTreeAccess::record(control)).free_at_content_marks =
        reads ? 0U : kept.marks;
}

void check_kept_recipe(const Control& control, const KeptRecipe& entry, const ResolvedControlRecipe& fresh) {
    if (!same_recipe(entry.recipe, fresh)) kept_differs(control, "recipe", entry.part, entry.control_type);
}

void check_kept_plan(const Control& control, const KeptPlan& entry, const ThemeEngine::PartPlan& fresh) {
    if (!same_plan(entry.plan, fresh)) kept_differs(control, "plan", entry.part, entry.control_type);
}

KeptPlacement kept_placement_of(const Control& control, const CompiledThemeRules& rules) {
    KeptPlacement placement{};
    placement.theme = &control.effective_theme();
    const SurfaceRoot* const window = control.attached_surface_root();
    placement.window = window;
    if (window != nullptr) {
        placement.media = window_media_facts(*window);
        placement.text_scale = (*window).presentation_settings().text_scale;
    }
    placement.place = StylePlaceAccess::key_of(control, *placement.theme, rules);
    return placement;
}

} // namespace gui_forms::detail
