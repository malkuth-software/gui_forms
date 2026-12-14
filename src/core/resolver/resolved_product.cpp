#include "gui_forms/control/product/resolved_product.hpp"

#include "gui_forms/control/control/control.hpp"
#include "kept_resolutions.hpp"
#include "style_place.hpp"

namespace gui_forms::product {

const ControlVisualRecipe& floor_recipe(const Control& control, const ControlVisualRole role,
                                        const ControlVisualContext context) noexcept {
    const ControlVisualRecipe& recipe = control.effective_theme().resolve(role, context);
    return recipe;
}

ResolvedControlRecipe part_recipe(const Control& control, const ControlVisualRole role,
                                  const ControlVisualContext context) {
    ResolvedControlRecipe resolved = control.effective_theme().resolve(control, role, context);
    return resolved;
}

ResolvedControlRecipe part_recipe(const Control& control, const ControlVisualRole role,
                                  const ControlVisualContext context, const AnatomyStateSet states) {
    ResolvedControlRecipe resolved = control.effective_theme().resolve(control, role, context, states);
    return resolved;
}

ResolvedControlRecipe part_recipe(const Control& control, const ControlVisualRole role,
                                  const ControlVisualContext context, const AnatomyStateSet states,
                                  const std::string_view part) {
    ResolvedControlRecipe resolved = control.effective_theme().resolve(control, role, context, states, part);
    return resolved;
}

ResolvedControlRecipe part_recipe(const Control& control, const ControlVisualRole role,
                                  const ControlVisualContext context, const AnatomyStateSet states,
                                  const std::string_view part, const std::string_view control_type) {
    ResolvedControlRecipe resolved =
        control.effective_theme().resolve(control, role, context, states, part, control_type);
    return resolved;
}

ThemeEngine::PartPlan part_plan(const Control& control, const PartPaint& part) {
    ThemeEngine::PartPlan plan = control.effective_theme().engine().plan(control, part);
    return plan;
}

ResolvedFont part_font(const Control& control, const FontSpec own) noexcept {
    const ResolvedFont resolved = control.effective_theme().resolve_font(control, own);
    return resolved;
}

ResolvedFont part_font(const Control& control, const FontSpec own, const std::string_view part,
                       const AnatomyStateSet states) noexcept {
    const ResolvedFont resolved = control.effective_theme().resolve_font(control, own, part, states);
    return resolved;
}

CanvasLook canvas_look(const Control& control, const ControlVisualContext context) {
    CanvasLook look = resolve_canvas_look(control.effective_theme(), control, context);
    return look;
}

CanvasLook canvas_look(const Control& control, const ControlVisualContext context, const CanvasItem& item) {
    CanvasLook look = resolve_canvas_look(control.effective_theme(), control, context, item);
    return look;
}

void make_current(const Control& control) {
    // The settle writes what the control's reads use (kept_resolutions.hpp).
    detail::write_settled_resolutions(control);
}

bool declares_clarity(const Control& control) noexcept {
    const bool clear = control.effective_theme().declares_clarity(control);
    return clear;
}

std::shared_ptr<const PaintGroupEffect> content_effect(const Control& control) {
    std::shared_ptr<const PaintGroupEffect> effect = control.effective_theme().control_content_effect(control);
    return effect;
}

bool rules_use_ancestors(const Control& control) noexcept {
    const bool uses = control.effective_theme().engine().rules().uses_ancestors();
    return uses;
}

stxlib::Optional<ThemeRoleColours> application_role(const Control& control, const std::string_view name,
                                                    const MediaFacts& media) noexcept {
    // Under forced colors, in the host's palette where it reports one.
    const HighContrastPalette palette = high_contrast_palette_of(control.visual_context());
    const stxlib::Optional<ThemeRoleColours> colours =
        control.effective_theme().application_role(name, media, palette);
    return colours;
}

const ThemeTypographyTokens& typography(const Control& control) noexcept {
    const ThemeTypographyTokens& tokens = control.effective_theme().structure().typography;
    return tokens;
}

const ThemeStructureTokens& structure(const Control& control) noexcept {
    const ThemeStructureTokens& tokens = control.effective_theme().structure();
    return tokens;
}

bool scroll_arrows(const Control& control) noexcept {
    const bool arrows = control.effective_theme().structure().geometry.scroll_arrows;
    return arrows;
}

Color accent_colour(const Control& control, const AccentIndex index) noexcept {
    const Color colour = control.effective_theme().accent(index);
    return colour;
}

std::size_t accent_ramp_size(const Control& control) noexcept {
    const std::size_t size = control.effective_theme().definition().accent_ramp.size();
    return size;
}

const BasicControlStyle& basic_style(const Control& control) noexcept {
    const BasicControlStyle& style = control.effective_theme().basic_style();
    return style;
}

const Theme& theme_of(const Control& control) noexcept {
    const Theme& theme = control.effective_theme();
    return theme;
}

} // namespace gui_forms::product
