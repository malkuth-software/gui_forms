#include "kept_resolutions.hpp"

#include "style_place.hpp"
#include "../control/control/control_tree_access.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/theme/theme/theme.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

// A control's kept cascade results (kept_resolutions.hpp): its table, made
// on first use and cleared when what it stood on has changed, and the
// facts an entry holds to know it is current. Moved from
// src/core/control/control/control.cpp; the control owns the table and
// reaches it through ControlTreeAccess.

namespace gui_forms::detail {

KeptResolutions& kept_resolutions_of(const Control& control) {
    std::unique_ptr<KeptResolutions>& table = ControlTreeAccess::kept_resolutions_(control);
    if (table == nullptr) table = std::make_unique<KeptResolutions>();
    KeptResolutions& kept = *table;
    const SurfaceRoot* const root = control.attached_surface_root();
    const std::uint64_t inherited = ControlTreeAccess::inherited_generation();
    // Outside a root nothing counts the style changes around the control:
    // its table stands on the process's epoch.
    const std::uint64_t epoch = root == nullptr ? style_epoch() : 0U;
    const bool same = kept.root == root && kept.marks == ControlTreeAccess::style_marks_(control) && kept.inherited == inherited &&
                      kept.epoch == epoch;
    if (!same || !resolution_keeping()) {
        kept.recipes.clear();
        kept.plans.clear();
        kept.root = root;
        kept.marks = ControlTreeAccess::style_marks_(control);
        kept.inherited = inherited;
        kept.epoch = epoch;
    }
    return kept;
}

void fill_ancestor_states(const Control& control, std::vector<AnatomyStateSet>& states) {
    states.clear();
    for (Control::Ptr above = control.parent(); above != nullptr; above = (*above).parent()) {
        states.push_back((*above).anatomy_states());
    }
}

bool ancestor_states_match(const Control& control, const std::vector<AnatomyStateSet>& states) {
    std::size_t index = 0U;
    for (Control::Ptr above = control.parent(); above != nullptr; above = (*above).parent()) {
        if (index >= states.size() || !((*above).anatomy_states() == states[index])) return false;
        ++index;
    }
    const bool whole = index == states.size();
    return whole;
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
