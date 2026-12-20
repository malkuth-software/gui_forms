#include "../collections/array.hpp"
#include "kept_resolutions.hpp"

#include "style_place.hpp"
#include "../failure/fail_fast.hpp"
#include "../control/control/control_tree_access.hpp"
#include "../surface_root/access/surface_tree_access.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/theme/theme/theme.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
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

const KeptResolutions* existing_kept_storage(const Control& control) noexcept {
    tracker::OwnedSlot& slot = tracker::resolver_slot(ControlTreeAccess::record(control));
    const KeptResolutions* const kept = static_cast<const KeptResolutions*>(slot.get());
    return kept;
}

KeptResolutions* writable_existing_kept_storage(const Control& control) noexcept {
    tracker::OwnedSlot& slot = tracker::resolver_slot(ControlTreeAccess::record(control));
    KeptResolutions* const kept = static_cast<KeptResolutions*>(slot.get());
    return kept;
}

KeptResolutions& kept_resolutions_of(const Control& control) {
    KeptResolutions& kept = kept_storage_of(control);
    const std::uint64_t marks = tracker::style_marks(ControlTreeAccess::record(control)).content_marks;
    const SurfaceRoot* const root = control.attached_surface_root();
    const std::uint64_t root_serial = root == nullptr ? 0U : (*root).serial();
    const std::uint64_t inherited = ControlTreeAccess::inherited_generation();
    // Outside a root nothing counts the style changes around the control:
    // its table stands on the process's epoch.
    const std::uint64_t epoch = root == nullptr ? style_epoch() : 0U;
    const bool same = kept.root_serial == root_serial && kept.marks == marks && kept.inherited == inherited && kept.epoch == epoch;
    if (!same || !resolution_keeping()) {
        kept.recipes.clear();
        kept.plans.clear();
        kept.style_values.clear();
        kept.cleared_reads_activity = false;
        // Nothing kept: nothing found of the window's activity.
        tracker::writable_activity_reading(ControlTreeAccess::record(control)).free_at_content_marks = 0U;
        kept.root_serial = root_serial;
        kept.marks = marks;
        kept.inherited = inherited;
        kept.epoch = epoch;
    }
    return kept;
}

namespace {

// Whether `kept` was filled under the facts that stand now for `control`
// (kept_resolutions_of's test).
[[nodiscard]] bool kept_facts_stand(const Control& control, const KeptResolutions& kept) {
    const std::uint64_t marks = tracker::style_marks(ControlTreeAccess::record(control)).content_marks;
    const SurfaceRoot* const root = control.attached_surface_root();
    const std::uint64_t root_serial = root == nullptr ? 0U : (*root).serial();
    const std::uint64_t inherited = ControlTreeAccess::inherited_generation();
    const std::uint64_t epoch = root == nullptr ? style_epoch() : 0U;
    const bool same = kept.root_serial == root_serial && kept.marks == marks && kept.inherited == inherited && kept.epoch == epoch;
    return same && resolution_keeping();
}

} // namespace

const KeptResolutions* current_kept_resolutions(const Control& control) {
    const tracker::OwnedSlot& slot = tracker::resolver_slot(ControlTreeAccess::record(control));
    if (slot.get() == nullptr) {
        return nullptr;
    }
    const KeptResolutions& kept = *static_cast<const KeptResolutions*>(slot.get());
    if (!kept_facts_stand(control, kept)) {
        return nullptr;
    }
    return &kept;
}

bool resolution_writing(const Control& control) noexcept {
    const SurfaceRoot* const root = control.attached_surface_root();
    if (root == nullptr) {
        return true;
    }
    const bool writing = SurfaceTreeAccess::resolution_writing(*root);
    return writing;
}

void note_fresh_resolution(const Control& control, const std::string_view kind, const std::string_view part,
                           const std::string_view control_type, const AnatomyStateSet states) noexcept {
    const SurfaceRoot* const root = control.attached_surface_root();
    if (root == nullptr) {
        return;
    }
    // Counted wherever it is read. Named only when the window's own paint
    // read it (SurfaceTreeAccess::painting): there the settle should have
    // written it. A routine an application or a test calls itself between
    // frames (on_paint on a painter of its own) is no frame of the window,
    // and no settle was asked for what it reads.
    const bool report = SurfaceTreeAccess::note_fresh_resolution(*root);
    if (!report || !SurfaceTreeAccess::painting(*root)) {
        return;
    }
    // The key as the diagnostic line gives it; a fixed buffer, since the
    // report must not allocate or throw. Each name is cut at 96 bytes.
    const std::int32_t part_shown = static_cast<std::int32_t>(std::min<std::size_t>(part.size(), 96U));
    const std::int32_t type_shown = static_cast<std::int32_t>(std::min<std::size_t>(control_type.size(), 96U));
    const std::uint64_t standard = states.standard_bits();
    const std::uint32_t custom = states.custom_bits();
    stx::Array<char, 320U> key{};
    const std::int32_t written =
        std::snprintf(key.data(), key.size(), "part=%.*s;type=%.*s;states=%016" PRIx64 ".%04" PRIx32, part_shown,
                      part.data(), type_shown, control_type.data(), standard, custom);
    const std::size_t length = written <= 0 ? 0U : std::min(static_cast<std::size_t>(written), key.size() - 1U);
    SurfaceTreeAccess::report_fresh_resolution(*root, kind, control.stable_id().value(),
                                               std::string_view(key.data(), length));
}

void write_settled_resolutions(const Control& control) {
    KeptResolutions& stored = kept_storage_of(control);
    // Every key written again: the control owes its resolution because
    // what its parts are made of, or where it stands, has moved, and an
    // entry made under the old facts would not be found.
    std::vector<KeptRecipe> recipes = std::move(stored.recipes);
    std::vector<KeptPlan> plans = std::move(stored.plans);
    stored.recipes.clear();
    stored.plans.clear();
    // The table's facts brought to now.
    static_cast<void>(kept_resolutions_of(control));
    static_cast<void>(StylePlaceAccess::place_of(control));
    const Theme& theme = control.effective_theme();
    // Each key again, under the facts now. An entry of another theme or
    // engine (the control's effective theme has changed since) names one
    // no read asks for now.
    for (const KeptRecipe& entry : recipes) {
        if (entry.resolver != &theme) {
            continue;
        }
        static_cast<void>(
            theme.resolve(control, entry.role, entry.context, entry.states, entry.part, entry.control_type));
    }
    const ThemeEngine& engine = theme.engine();
    for (const KeptPlan& entry : plans) {
        if (entry.resolver != &engine) {
            continue;
        }
        PartPaint part{};
        part.role = entry.role;
        part.bounds = Rect{0.0, 0.0, entry.width, entry.height};
        part.states = entry.states;
        part.family = entry.family;
        part.control_type = entry.control_type;
        if (!entry.part.empty()) {
            part.key = stxlib::Optional<PartKey>::of(PartKey{entry.part});
        }
        static_cast<void>(engine.plan(control, part));
    }
    static_cast<void>(theme.declares_clarity(control));
    // Each own font asked for: resolving one keeps its answer in its own
    // entry and moves no entry's own font, so the walk reads each once.
    const StylePlace& place = stored.place;
    for (std::size_t index = 0U; index < place.fonts_asked; ++index) {
        static_cast<void>(theme.resolve_font(control, place.fonts[index].own));
    }
    // Whether what was written reads the window's activity (an empty table
    // is taken to).
    publish_activity_reading(control, stored);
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
        if (index >= states.size() || !(detail::ControlTreeAccess::published_states(*above) == states[index])) {
            return false;
        }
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
        left.parameters_read_em != right.parameters_read_em || left.parameter_dpx != right.parameter_dpx ||
        left.parameters_read_dpx != right.parameters_read_dpx || left.state_layer != right.state_layer ||
        left.state_disabled != right.state_disabled || left.materials_state_named != right.materials_state_named) {
        return false;
    }
    for (std::size_t index = 0U; index < left.parameters.count; ++index) {
        if (!(left.parameters.values[index] == right.parameters.values[index])) {
            return false;
        }
    }
    for (std::size_t index = 0U; index < left.transition_count; ++index) {
        if (left.transitions[index] != right.transitions[index]) {
            return false;
        }
    }
    return true;
}

// `other_label` names what `other` is: the entry's control type, or a style
// value's property name.
[[noreturn]] void kept_differs(const Control& control, const std::string_view kind, const std::string_view part,
                               const std::string_view other_label, const std::string_view other) {
    std::string message = "published checking: control '";
    message += control.stable_id().value();
    message += "' used a kept ";
    message += kind;
    message += " (part '";
    message += part;
    message += "', ";
    message += other_label;
    message += " '";
    message += other;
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
    bool reads = (kept.recipes.empty() && kept.plans.empty() && kept.style_values.empty()) ||
                 kept.cleared_reads_activity;
    for (const KeptRecipe& entry : kept.recipes) {
        if (entry.reads_activity || entry.reads_ancestor_states) {
            reads = true;
        }
    }
    for (const KeptPlan& entry : kept.plans) {
        if (entry.reads_activity || entry.reads_ancestor_states) {
            reads = true;
        }
    }
    for (const KeptStyleValue& entry : kept.style_values) {
        if (entry.reads_activity) {
            reads = true;
        }
    }
    tracker::writable_activity_reading(ControlTreeAccess::record(control)).free_at_content_marks =
        reads ? 0U : kept.marks;
}

void check_kept_recipe(const Control& control, const KeptRecipe& entry, const ResolvedControlRecipe& fresh) {
    if (!same_recipe(entry.recipe, fresh)) {
        kept_differs(control, "recipe", entry.part, "control type", entry.control_type);
    }
}

void check_kept_style_value(const Control& control, const KeptStyleValue& entry, const StyleValue& fresh) {
    if (!(entry.value == fresh)) {
        kept_differs(control, "style value", entry.part, "property", entry.name);
    }
}

void check_kept_plan(const Control& control, const KeptPlan& entry, const ThemeEngine::PartPlan& fresh) {
    if (!same_plan(entry.plan, fresh)) {
        kept_differs(control, "plan", entry.part, "control type", entry.control_type);
    }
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
