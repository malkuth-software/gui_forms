// The registry of the toolkit's own effects (effect_registry.hpp): every
// stock control package that hosts effect programs adds its own here.

#include "gui_forms/engine/effect_registry/effect_registry.hpp"

#include "gui_forms/controls/dock_site_effects.hpp"
#include "gui_forms/controls/link_flow_effects.hpp"
#include "gui_forms/controls/numeric_up_down_effects.hpp"
#include "gui_forms/controls/sweep_scope_effects.hpp"
#include "gui_forms/controls/progress_bar_effects.hpp"
#include "gui_forms/detail/process_static.hpp"

namespace gui_forms {
namespace {

EffectRegistry make_built_in_effect_registry() {
    EffectRegistry registry;
    register_progress_bar_effects(registry);
    register_sweep_scope_effects(registry);
    register_link_flow_effects(registry);
    register_dock_site_effects(registry);
    register_numeric_up_down_effects(registry);
    return registry;
}

} // namespace

const EffectRegistry& built_in_effect_registry() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static const detail::ProcessStatic<const EffectRegistry> registry{&make_built_in_effect_registry};
    return registry.get();
}

void install_built_in_effect_registry() {
    const EffectRegistry& registry = built_in_effect_registry();
    install_effect_registry(&registry);
}

} // namespace gui_forms
