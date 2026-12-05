#pragma once

// The resolved product's read calls (structure refactor stage B, 2.9; PLAN
// 5.2): what a control reads of its look, in place of asking its theme
// (Control::effective_theme) itself. Each answers from the theme the control
// is drawn in, resolved for the control: a part's recipe in a state, a
// part's font, a part's plan, and the theme-wide values controls use
// (typography, structure, the scroll arrows, the accent ramp, the basic
// style). Stock controls and an application's own controls use the same
// calls.
//
// Declared with the control, which every reader names; defined in the
// resolver's area (src/core/resolver/resolved_product.cpp).
// Threads: the control's. A returned reference is the theme's, valid while
// the theme the control is drawn in lives (as effective_theme's is).

#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/engine/canvas_look/canvas_look.hpp"
#include "gui_forms/theme/theme/resolved_font.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/theme/types/theme_types.hpp"

#include <cstddef>
#include <memory>
#include <string_view>

#include <stxlib/optional.hpp>

namespace gui_forms {

class Control;

namespace product {

// --- A part's look in a state.
// The family's recipe in `context` before any rule (Theme::resolve(role,
// context)): the floor a control's own drawing reads.
[[nodiscard]] GUI_FORMS_API const ControlVisualRecipe& floor_recipe(const Control& control, ControlVisualRole role,
                                                                    ControlVisualContext context) noexcept;
// The control's recipe for `role` with its rules in place
// (Theme::resolve(control, ...)), in `context`'s states, or in `states`,
// for a named part, with another control type's rules, for an item.
[[nodiscard]] GUI_FORMS_API ResolvedControlRecipe part_recipe(const Control& control, ControlVisualRole role,
                                                              ControlVisualContext context);
[[nodiscard]] GUI_FORMS_API ResolvedControlRecipe part_recipe(const Control& control, ControlVisualRole role,
                                                              ControlVisualContext context, AnatomyStateSet states);
[[nodiscard]] GUI_FORMS_API ResolvedControlRecipe part_recipe(const Control& control, ControlVisualRole role,
                                                              ControlVisualContext context, AnatomyStateSet states,
                                                              std::string_view part);
[[nodiscard]] GUI_FORMS_API ResolvedControlRecipe part_recipe(const Control& control, ControlVisualRole role,
                                                              ControlVisualContext context, AnatomyStateSet states,
                                                              std::string_view part, std::string_view control_type);
// The engine's plan for a part before it is painted (ThemeEngine::plan): a
// decision a control makes from what its theme would draw.
[[nodiscard]] GUI_FORMS_API ThemeEngine::PartPlan part_plan(const Control& control, const PartPaint& part);
// The control's primary font with its rules' font fields (Theme::
// resolve_font), or a named part's in `states`.
[[nodiscard]] GUI_FORMS_API ResolvedFont part_font(const Control& control, FontSpec own) noexcept;
[[nodiscard]] GUI_FORMS_API ResolvedFont part_font(const Control& control, FontSpec own, std::string_view part,
                                                   AnatomyStateSet states) noexcept;
// A drawing canvas's look (resolve_canvas_look) in `context`, or an item's.
[[nodiscard]] GUI_FORMS_API CanvasLook canvas_look(const Control& control, ControlVisualContext context);
[[nodiscard]] GUI_FORMS_API CanvasLook canvas_look(const Control& control, ControlVisualContext context,
                                                   const CanvasItem& item);

// --- Control-wide answers.
// The resolve engine's step for one control (structure refactor E-3): its
// kept resolutions made current for what its parts are made of now (a
// table filled under older content marks is cleared), its style place made
// again where it is stale, and its clarity kept, before any routine runs.
// The recipes and plans themselves are filled at first use and kept.
GUI_FORMS_API void make_current(const Control& control);
// Whether the control's rules declare it clear (Theme::declares_clarity).
[[nodiscard]] GUI_FORMS_API bool declares_clarity(const Control& control) noexcept;
// The content effect its rules give it (Theme::control_content_effect).
[[nodiscard]] GUI_FORMS_API std::shared_ptr<const PaintGroupEffect> content_effect(const Control& control);
// Whether any of its theme's rules match through ancestors.
[[nodiscard]] GUI_FORMS_API bool rules_use_ancestors(const Control& control) noexcept;
// An application colour role's colours as its theme declares them for
// `media` (Theme::application_role).
[[nodiscard]] GUI_FORMS_API stxlib::Optional<ThemeRoleColours> application_role(const Control& control,
                                                                                std::string_view name,
                                                                                const MediaFacts& media) noexcept;

// --- Theme-wide values.
[[nodiscard]] GUI_FORMS_API const ThemeTypographyTokens& typography(const Control& control) noexcept;
[[nodiscard]] GUI_FORMS_API const ThemeStructureTokens& structure(const Control& control) noexcept;
// Whether the theme's scroll bars have arrow buttons taking room.
[[nodiscard]] GUI_FORMS_API bool scroll_arrows(const Control& control) noexcept;
// The accent ramp's colour at `index` (wrapping), and the ramp's size.
[[nodiscard]] GUI_FORMS_API Color accent_colour(const Control& control, AccentIndex index) noexcept;
[[nodiscard]] GUI_FORMS_API std::size_t accent_ramp_size(const Control& control) noexcept;
[[nodiscard]] GUI_FORMS_API const BasicControlStyle& basic_style(const Control& control) noexcept;

// --- The theme itself, for what is the theme area's own work and not a
// look: compiling a control's own sheets against it, measuring contrast,
// and as the identity a kept result is keyed by. Never read a look from it.
[[nodiscard]] GUI_FORMS_API const Theme& theme_of(const Control& control) noexcept;

} // namespace product
} // namespace gui_forms
