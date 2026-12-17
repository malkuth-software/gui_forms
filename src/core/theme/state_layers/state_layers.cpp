// Interaction states derived from each colour by one rule (gui-study item
// 27); the contract is gui_forms/theme/state_layers/state_layers.hpp.

#include "gui_forms/theme/state_layers/state_layers.hpp"

#include "../../collections/array.hpp"

#include <stxlib/rounding.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <string_view>

namespace gui_forms {

namespace {

bool unit_share(double value) noexcept {
    const bool valid = std::isfinite(value) && value >= 0.0 && value <= 1.0;
    return valid;
}

std::uint8_t channel_of(double value) noexcept {
    const double bounded = std::clamp(value, 0.0, 255.0);
    const std::uint8_t channel = static_cast<std::uint8_t>(stxlib::round_to_i64_saturated(bounded));
    return channel;
}

// The families a pointer or key acts on (state_layered_family).
constexpr stx::Array<std::string_view, 7> layered_families{
    "button", "accent_button", "command_button", "choice", "editor", "menu_item", "selection"};

// The surfaces other parts draw over (state_surface_family).
constexpr stx::Array<std::string_view, 6> surface_families{"window", "panel", "card", "popup", "tool_tip", "notice"};

bool listed(std::span<const std::string_view> names, std::string_view family) noexcept {
    for (const std::string_view& name : names) {
        if (name == family) {
            return true;
        }
    }
    return false;
}

} // namespace

bool valid_state_layer_table(const StateLayerTable& table) noexcept {
    const bool valid = unit_share(table.hover) && unit_share(table.focus) && unit_share(table.pressed) &&
                       unit_share(table.dragged) && unit_share(table.disabled_content) &&
                       unit_share(table.disabled_ground);
    return valid;
}

StateLayer state_layer_of(AnatomyStateSet states) noexcept {
    if (states.contains(AnatomyState::captured)) {
        return StateLayer::dragged;
    }
    if (states.contains(AnatomyState::pressed)) {
        return StateLayer::pressed;
    }
    if (states.contains(AnatomyState::focus_visible)) {
        return StateLayer::focus;
    }
    if (states.contains(AnatomyState::hot)) {
        return StateLayer::hover;
    }
    return StateLayer::none;
}

bool state_layer_disabled(AnatomyStateSet states) noexcept {
    const bool disabled = states.contains(AnatomyState::disabled) || states.contains(AnatomyState::unavailable);
    return disabled;
}

bool derived_state(AnatomyState state) noexcept {
    switch (state) {
    case AnatomyState::hot:
    case AnatomyState::pressed:
    case AnatomyState::captured:
    case AnatomyState::focused:
    case AnatomyState::focus_visible:
    case AnatomyState::disabled:
    case AnatomyState::unavailable: return true;
    case AnatomyState::normal:
    case AnatomyState::preselect:
    case AnatomyState::selected:
    case AnatomyState::checked:
    case AnatomyState::indeterminate:
    case AnatomyState::current:
    case AnatomyState::active_tool:
    case AnatomyState::enabled:
    case AnatomyState::read_only:
    case AnatomyState::invalid:
    case AnatomyState::pending:
    case AnatomyState::open:
    case AnatomyState::closed:
    case AnatomyState::expanding:
    case AnatomyState::collapsing:
    case AnatomyState::interrupted:
    case AnatomyState::drop_accepted:
    case AnatomyState::drop_rejected:
    case AnatomyState::key:
    case AnatomyState::secondary_participating:
    case AnatomyState::drag_proximate:
    case AnatomyState::deactivated:
    case AnatomyState::high_contrast:
    case AnatomyState::reduced_motion:
    case AnatomyState::within_well:
    case AnatomyState::depth_1:
    case AnatomyState::depth_2:
    case AnatomyState::depth_3:
    case AnatomyState::depth_4:
    case AnatomyState::edge_top_free:
    case AnatomyState::edge_top_seam:
    case AnatomyState::edge_top_well:
    case AnatomyState::edge_top_joined:
    case AnatomyState::edge_end_free:
    case AnatomyState::edge_end_seam:
    case AnatomyState::edge_end_well:
    case AnatomyState::edge_end_joined:
    case AnatomyState::edge_bottom_free:
    case AnatomyState::edge_bottom_seam:
    case AnatomyState::edge_bottom_well:
    case AnatomyState::edge_bottom_joined:
    case AnatomyState::edge_start_free:
    case AnatomyState::edge_start_seam:
    case AnatomyState::edge_start_well:
    case AnatomyState::edge_start_joined:
    case AnatomyState::on_shelf:
    case AnatomyState::near_fold:
    case AnatomyState::lead:
    case AnatomyState::subject:
    case AnatomyState::count:
        // Every other state: one the rule does not derive.
        return false;
    default: return false;
    }
}

bool state_layered_family(std::string_view family) noexcept {
    const bool layered = listed(std::span<const std::string_view>(layered_families.data(), layered_families.size()),
                                family);
    return layered;
}

bool state_surface_family(std::string_view family) noexcept {
    const bool surface = listed(std::span<const std::string_view>(surface_families.data(), surface_families.size()),
                                family);
    return surface;
}

double state_layer_strength(const StateLayerTable& table, StateLayer layer) noexcept {
    switch (layer) {
    case StateLayer::hover: return table.hover;
    case StateLayer::focus: return table.focus;
    case StateLayer::pressed: return table.pressed;
    case StateLayer::dragged: return table.dragged;
    case StateLayer::none:
    case StateLayer::count:
    default: return 0.0;
    }
}

Color layered_colour(Color ground, Color content, double strength) noexcept {
    const double share = unit_share(strength) ? strength * static_cast<double>(content.alpha) / 255.0 : 0.0;
    const double keep = 1.0 - share;
    const Color layered{channel_of(ground.red * keep + content.red * share),
                        channel_of(ground.green * keep + content.green * share),
                        channel_of(ground.blue * keep + content.blue * share), ground.alpha};
    return layered;
}

Color lowered_colour(Color colour, double share) noexcept {
    const double kept = unit_share(share) ? share : 1.0;
    Color lowered = colour;
    lowered.alpha = channel_of(static_cast<double>(colour.alpha) * kept);
    return lowered;
}

} // namespace gui_forms
