#pragma once

#include "gui_forms/theme/familiar_themes/familiar_themes.hpp"
#include "gui_forms/theme/perception/perception.hpp"

#include <string>
#include <vector>

namespace gui_forms::detail {

// The gui.material template (owner, 2026-11-29; candidate 1 of
// work/theme-perception/mockups, "a very elegant theme"). The window is the
// background: one near-neutral plane lit by one light from the upper left.
// Depth only where it is earned:
// - panels and other shelf-like regions are sunk into the plane, their tone
//   a touch deeper under the upper edge, and their rims are drawn by Plan
//   Paint's dithered bulge law (`rim-relief`), never by lines;
// - real edges belong only to real objects: keys, fields, the scroll groove
//   and thumb, popups and tooltips, and the regions the contrast gate holds
//   to an edge (cards and notices);
// - keys are illuminated: a light satin face (the layering-polarity rule)
//   drawn by the light-map primitive's legend-free key bake, its lamp in
//   the theme's soft green, the accent key's lamp brighter than a plain
//   key's;
// - a field is paper cut into the plane, its focus a lamp-coloured edge;
// - the scroll thumb carries a lit strip in the lamp colour.
// The neutrals take a faint hue bias from the industrial paints' GOST 397
// blue-green (#4d676d, demo/themes/gost_paints): their hue is the paint's,
// their chroma a few thousandths, so the plane reads as a cool grey and
// never as a painted body. The rim's shade takes a little more of it.
// Light and dark schemes are both authored; every ground for dark text
// stays above about 80 % lightness.
struct GuiMaterialPalette final {
    bool dark{};
    // The accent's perceptual palette for the lamp: link, reserved gold and
    // the text on gold.
    PerceptualPalette text{};
    // Grounds: the plane (the window), a shelf's deeper top, the recess (the
    // scroll groove), paper (a field) and the sheet (a popup or tooltip).
    Color plane{};
    Color shelf_top{};
    Color recess{};
    Color paper{};
    Color sheet{};
    // The rim relief's two colours, and the shadow and catch-light colours
    // the real objects' shadows use.
    Color rim_shade{};
    Color rim_light{};
    Color shade{};
    Color catch_light{};
    // Keys: a satin face, hot and pressed; the accent key a step greener.
    Color key_top{};
    Color key_foot{};
    Color key_hot_top{};
    Color key_hot_foot{};
    Color key_pressed{};
    Color accent_top{};
    Color accent_foot{};
    Color accent_hot_foot{};
    Color accent_pressed{};
    // Lamps: a plain key's soft lamp and the accent key's brighter one.
    Color lamp{};
    Color accent_lamp{};
    // Edges at the contrast gate: a key's ring (the lamp, deepened), every
    // other real object's boundary, and focus (a lamp-coloured edge).
    Color ring{};
    Color boundary{};
    Color focus{};
    // Rows: hot and selected, lamp-tinted.
    Color hover_row{};
    Color row{};
    // The active tool: the reserved gold in light; in dark a deep wash of it
    // (bordered in the gold), so light text and the light focus ring hold on
    // it.
    Color active_tool{};
    Color active_tool_ink{};
    // The progress fill and badge: the lamp itself.
    Color fill_top{};
    Color fill_foot{};
    Color disabled_face{};
    Color disabled_edge{};
    // Text: on every ground, on keys, on rows, on the lamp fill.
    Color ink{};
    Color muted_ink{};
    Color key_ink{};
    Color accent_ink{};
    Color row_ink{};
    Color fill_ink{};
    Color link{};
    Color disabled_ink{};
};

[[nodiscard]] GuiMaterialPalette derive_gui_material_palette(bool dark);
// The gui.material relations: text at 4.5:1 on every ground and key face it
// sits on (each stop of a graded one), edges and focus at 3:1 on every
// ground a control may sit on, every ground for dark text above 80 %
// lightness, the lamp apart from the reserved gold.
void check_gui_material_relations(const GuiMaterialPalette& palette, std::vector<RelationRow>& rows);
[[nodiscard]] std::string gui_material_floor_sheet(const GuiMaterialPalette& palette);
[[nodiscard]] std::string gui_material_parts_sheet(const GuiMaterialPalette& light, const GuiMaterialPalette& dark);
[[nodiscard]] std::string gui_material_report(const GuiMaterialPalette& light, const GuiMaterialPalette& dark,
                                              const std::vector<RelationRow>& rows);

} // namespace gui_forms::detail
