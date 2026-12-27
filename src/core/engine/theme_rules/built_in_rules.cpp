// Neutral defaults shared by themes. Ribbon, menu and command feedback
// belongs to the selected theme. A bare engine supplies only the unused
// overlay layers, tile motion and overlay shadows.

#include "../../collections/array.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/engine/theme_rules/theme_rules.hpp"

#include <array>
#include <chrono>
#include <string>
#include <string_view>

namespace gui_forms {
namespace {

// The docking tiles' fade (GIVEN C1-1, C2-1): DK D3 publishes `expanding`
// on the hovered pane's tiles while their 100 ms fade runs; entering it
// stands the tile at opacity 0 and fades it to 1, linearly over the theme's
// quick token, as D3's own motion value runs. A tile out of it is opaque.
constexpr std::chrono::milliseconds tile_fade_duration{100};

PropertyTransition tile_fade() {
    PropertyTransition fade{};
    fade.property = std::string(opacity_property);
    PresentationState appearing{};
    appearing.when.push_back(AnatomyState::expanding);
    appearing.target = 1.0;
    appearing.enter_from.set(0.0);
    PresentationState shown{};
    shown.target = 1.0;
    fade.states.push_back(appearing);
    fade.states.push_back(shown);
    fade.curve = MotionCurve::timed(tile_fade_duration, MotionEasing::linear);
    return fade;
}

ThemeRule built_in_rule(std::string label, std::string_view control_type, std::string_view part) {
    ThemeRule rule{};
    rule.label = std::move(label);
    rule.level = CascadeLevel::built_in;
    rule.selector.control_type = std::string(control_type);
    rule.selector.part = std::string(part);
    return rule;
}

// A clear material: a transparent background and fill layer and
// transparent borders on all four edges, over whatever plate the part's
// family recipe draws in its states.
void add_clear_material(ThemeRule& rule) {
    const Color clear = Color::rgba(255, 255, 255, 0);
    MaterialDeclaration colour{};
    colour.field = MaterialField::background_colour;
    colour.colour = clear;
    rule.materials.push_back(colour);
    MaterialDeclaration layers{};
    layers.field = MaterialField::fills;
    layers.fills.push_back(MaterialFillLayer::solid(clear));
    rule.materials.push_back(layers);
    const stx::Array<MaterialField, 4> edges{MaterialField::border_top_colour, MaterialField::border_right_colour,
                                             MaterialField::border_bottom_colour, MaterialField::border_left_colour};
    for (const MaterialField edge : edges.view()) {
        MaterialDeclaration line{};
        line.field = edge;
        line.colour = clear;
        rule.materials.push_back(line);
    }
}

// The extra hover layer and the gallery's selection overlay are clear
// until a theme asks to paint them. The ordinary face already receives
// the entry's pressed, checked, selected and hovered states.
void add_clear_layer(ThemeRuleSheet& sheet, std::string_view control_type, std::string_view part) {
    ThemeRule layer = built_in_rule("clear_layer:" + std::string(part), control_type, part);
    add_clear_material(layer);
    sheet.rules.push_back(std::move(layer));
}

ThemeRuleSheet make_built_in_rules() {
    ThemeRuleSheet sheet{};
    add_clear_layer(sheet, "ribbon", "tab_hover");
    add_clear_layer(sheet, "ribbon_gallery", "item_selection");
    // The tiles' plates are engine primitives (E8): the pill plate, the gold
    // plate while lit, so that a tile's fade composites one engine raster
    // and its pixels are the same on every host. Their quiet look (dark
    // plates, reduced strength) remains the theme's (T2-4).
    ThemeRule tile = built_in_rule("dock_tile_fade:tile", "dock_site", "tile");
    tile.declarations.push_back(RuleDeclaration::primitive("pill_plate"));
    tile.transitions.push_back(tile_fade());
    sheet.rules.push_back(std::move(tile));
    ThemeRule lit = built_in_rule("dock_tile_lit:tile", "dock_site", "tile");
    lit.selector.states.push_back(AnatomyState::selected);
    lit.declarations.push_back(RuleDeclaration::primitive("gold_plate"));
    sheet.rules.push_back(std::move(lit));
    ThemeRule glyph = built_in_rule("dock_tile_fade:tile_glyph", "dock_site", "tile_glyph");
    glyph.transitions.push_back(tile_fade());
    sheet.rules.push_back(std::move(glyph));
    // The overlay shadow (E9, GIVEN E1-1): every shadow part, whatever its
    // control, is drawn by the engine's overlay shadow primitive, with the
    // first-party blur, rather than by Painter::draw_box_shadow.
    ThemeRule shadow{};
    shadow.label = "overlay_shadow";
    shadow.level = CascadeLevel::built_in;
    shadow.selector.role.set(PartRole::shadow);
    shadow.declarations.push_back(RuleDeclaration::primitive("overlay_shadow"));
    sheet.rules.push_back(std::move(shadow));
    return sheet;
}

} // namespace

const ThemeRuleSheet& built_in_theme_rules() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static const detail::ProcessStatic<const ThemeRuleSheet> rules{&make_built_in_rules};
    return rules.get();
}

} // namespace gui_forms
