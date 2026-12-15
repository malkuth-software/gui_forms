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

#include "gui_forms/anatomy/types/anatomy_types.hpp"
#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/engine/canvas_look/canvas_look.hpp"
#include "gui_forms/theme/theme/resolved_font.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/theme/types/theme_types.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>

#include <stxlib/optional.hpp>

namespace gui_forms {

class Control;

// The resolved value of a style property a control type registered
// (StylePropertyDeclaration; product::part_value). `kind` is the
// declaration's; the field it names holds the value: `number` for number,
// length (logical units), angle (degrees) and integer (a whole number),
// `colour` for color, `choice` (a position among the declaration's
// keywords) for choice, `boolean` for boolean. The other fields are zero.
// A color's `origin` is the color role it was written with (`role()`,
// an application role's fallback), or none for a literal or the initial
// value, as a recipe color carries it: under forced high contrast
// part_value has already answered `high_contrast_colour(origin,
// ColourPosition::fill, state, selected, palette)` in the part's palette
// (high_contrast_palette_of), and a control drawing the color in another
// position maps the unforced value itself.
struct GUI_FORMS_API StyleValue final {
    StylePropertyKind kind{StylePropertyKind::number};
    double number{};
    Color colour{};
    ColourOrigin origin{};
    std::uint32_t choice{};
    bool boolean{};
    // false: no rule defines it, this is the declaration's initial value.
    bool authored{};

    friend bool operator==(const StyleValue& left, const StyleValue& right) noexcept {
        return left.kind == right.kind && left.number == right.number && left.colour == right.colour &&
               left.origin == right.origin && left.choice == right.choice && left.boolean == right.boolean &&
               left.authored == right.authored;
    }
};

// What an inspection shows of a registered style property, read without
// effect: for the control's published states, the value `part_value`
// would answer and where it came from (FieldProvenance, for those same
// states). `moving`: a transition is under way and `value` is the value it
// has reached. `pending`: the resolved value has changed and the control
// has not read it since, so a transition that the control's next read
// would start has not started; `value` is then the value last answered
// and `destination` the resolved one (otherwise the two are equal). Nothing
// is resolved into the control's kept answers, no arrangement answer is
// recorded, and no motion is started or advanced. A name its type did not
// register for that part answers an unauthored default.
struct GUI_FORMS_API ObservedStyleValue final {
    StyleValue value{};
    StyleValue destination{};
    bool moving{};
    bool pending{};
    CompiledThemeRules::FieldProvenance provenance{};
};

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
// The control's resolved value of a style property its type registered
// (ControlAnatomy::style_properties), for the control itself (`part`
// empty) or one of its parts, in the control's published states, or in
// `states`: the winning definition among the rules that match the control
// and part in those states (theme, user theme, inline style and look, as
// for a recipe), or the declaration's initial value where none defines it.
// The first form, for an `animatable` property a transition of which the
// rules give (StyleTransition): when the answer for the published states
// changes, the value moves from the one last answered to the new one on
// the window's motion clock, which marks the control's paint on each step
// until it lands exactly on the new value; it answers the value reached.
// Reduced motion, or an occluded window, makes it land at once. The second
// form answers the resolved value in `states`, never a moving one. Under
// forced high contrast a color is the palette's (StyleValue::origin).
// Kept with the control's other resolutions and current
// under the same marks. A name the control's type did not register for
// that part is the caller's bug and fails fast ("product.part_value").
[[nodiscard]] GUI_FORMS_API StyleValue part_value(const Control& control, std::string_view part,
                                                  std::string_view name);
[[nodiscard]] GUI_FORMS_API StyleValue part_value(const Control& control, std::string_view part,
                                                  std::string_view name, AnatomyStateSet states);
// observe_value: see ObservedStyleValue.
[[nodiscard]] GUI_FORMS_API ObservedStyleValue observe_value(const Control& control, std::string_view part,
                                                             std::string_view name);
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
// An application color role's colors as its theme declares them for
// `media` (Theme::application_role).
[[nodiscard]] GUI_FORMS_API stxlib::Optional<ThemeRoleColours> application_role(const Control& control,
                                                                                std::string_view name,
                                                                                const MediaFacts& media) noexcept;

// --- Theme-wide values.
[[nodiscard]] GUI_FORMS_API const ThemeTypographyTokens& typography(const Control& control) noexcept;
[[nodiscard]] GUI_FORMS_API const ThemeStructureTokens& structure(const Control& control) noexcept;
// Whether the theme's scroll bars have arrow buttons taking room.
[[nodiscard]] GUI_FORMS_API bool scroll_arrows(const Control& control) noexcept;
// The accent ramp's color at `index` (wrapping), and the ramp's size.
[[nodiscard]] GUI_FORMS_API Color accent_colour(const Control& control, AccentIndex index) noexcept;
[[nodiscard]] GUI_FORMS_API std::size_t accent_ramp_size(const Control& control) noexcept;
[[nodiscard]] GUI_FORMS_API const BasicControlStyle& basic_style(const Control& control) noexcept;

// --- The theme itself, for what is the theme area's own work and not a
// look: compiling a control's own sheets against it, measuring contrast,
// and as the identity a kept result is keyed by. Never read a look from it.
[[nodiscard]] GUI_FORMS_API const Theme& theme_of(const Control& control) noexcept;

} // namespace product
} // namespace gui_forms
