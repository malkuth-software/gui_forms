#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/anatomy/types/anatomy_types.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include <cstdint>
#include <string_view>

// Interaction states derived from each colour by one rule (gui-study item
// 27). A theme writes a part's colours at rest; its hover, focus, pressed,
// dragged and disabled colours follow from them by one table, unless a rule
// naming the state sets the slot itself, which is then used as set:
//
// - hover, focus, pressed and dragged are a layer of the part's content
//   colour (its text) over its ground (its fills) at the state's strength,
//   capped at the floor: where the table's strength would take the part's
//   text or muted text below its contrast floor over the layered ground
//   (4.5:1, 7:1 in GUI.Forms' high contrast), the layer takes the highest
//   strength at which both still reach it, measured from the part's own
//   colours. The text colours never change;
// - disabled lowers the content and the ground by fixed shares of their
//   alpha.
//
// The table is the theme's, adjusted as a whole (`@structure { state-layers:
// ...; }`), never per control or family. A slot is set for a state when the
// winning declaration's rule names one of the derived states (`:hover`,
// `:active`, `:focus`, `:focus-visible`, `:disabled` and the captured and
// unavailable states); every other slot follows the rule. GUI.Forms' lamp
// and lit-key effects keep their own language: only the derivation of state
// colours is shared. Material's state layers work the same way; WinUI
// writes each state's brush per control instead.
//
// Everything here is a pure function of its arguments, computed when a
// theme resolves a part's recipe, never per frame.

namespace gui_forms {

enum class StateLayer : std::uint8_t {
    none,
    hover,
    focus,
    pressed,
    dragged,
    count,
};

// The derivation's strengths: each interaction layer's share of the content
// colour over the ground (0 to 1; the most a layer takes, capped per part
// at the contrast floor), and the shares of alpha a disabled part
// keeps of its content and its ground (0 to 1).
struct GUI_FORMS_API StateLayerTable final {
    double hover{0.08};
    double focus{0.10};
    double pressed{0.12};
    double dragged{0.16};
    double disabled_content{0.38};
    double disabled_ground{0.50};

    friend constexpr bool operator==(const StateLayerTable& left, const StateLayerTable& right) noexcept {
        return left.hover == right.hover && left.focus == right.focus && left.pressed == right.pressed &&
               left.dragged == right.dragged && left.disabled_content == right.disabled_content &&
               left.disabled_ground == right.disabled_ground;
    }
};

// Whether every strength and share is finite, from 0 to 1.
[[nodiscard]] GUI_FORMS_API bool valid_state_layer_table(const StateLayerTable& table) noexcept;

// The layer a part in `states` takes: dragged (captured) over pressed over
// focus (focus_visible) over hover (hot); none otherwise.
[[nodiscard]] GUI_FORMS_API StateLayer state_layer_of(AnatomyStateSet states) noexcept;

// Whether `states` hold a disabled or unavailable state.
[[nodiscard]] GUI_FORMS_API bool state_layer_disabled(AnatomyStateSet states) noexcept;

// Whether `state` is one the rule derives: a rule naming it sets its slots.
[[nodiscard]] GUI_FORMS_API bool derived_state(AnatomyState state) noexcept;

// Whether the families an interaction layer applies to include `family`
// (registered snake_case name): those a pointer or key acts on, button,
// accent_button, command_button, choice, editor, menu_item and selection.
// The others (window, panel, card, popup, tool_tip, progress, link,
// visited_link, notice, badge) take only the disabled shares: a hovered
// panel does not tint.
[[nodiscard]] GUI_FORMS_API bool state_layered_family(std::string_view family) noexcept;

// Whether `family` (registered snake_case name) is a surface other parts
// draw over: window, panel, card, popup, tool_tip and notice. A disabled
// surface keeps its colours (its children show the disabled look, and a
// window's plate stays opaque); every other family takes the disabled
// shares.
[[nodiscard]] GUI_FORMS_API bool state_surface_family(std::string_view family) noexcept;

// `layer`'s strength in `table`; 0 for none.
[[nodiscard]] GUI_FORMS_API double state_layer_strength(const StateLayerTable& table, StateLayer layer) noexcept;

// `ground` with `content` laid over it at `strength` (0 to 1): source over,
// channel by channel, the ground's alpha kept.
[[nodiscard]] GUI_FORMS_API Color layered_colour(Color ground, Color content, double strength) noexcept;

// `colour` with its alpha lowered to `share` (0 to 1) of itself.
[[nodiscard]] GUI_FORMS_API Color lowered_colour(Color colour, double share) noexcept;

} // namespace gui_forms
