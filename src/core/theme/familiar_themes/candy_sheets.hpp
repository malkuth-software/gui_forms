#pragma once

#include "gui_forms/theme/familiar_themes/familiar_themes.hpp"
#include "gui_forms/theme/perception/perception.hpp"

#include <string>
#include <vector>

namespace gui_forms::detail {

// The candy template (owner, 2026-11-29): one dye, washed over white paper,
// as a 2009 desktop messenger's lavender chrome and a watercolour painting
// are made. Measured, never copied: no bitmap is used.
//
// The dye. Every surface is the accent laid over paper at some strength,
// as a dye in water: each linear channel is the paper's times the dye's
// transmittance raised to the concentration (Beer-Lambert). The
// messenger's lavenders fit one dye this way (99 % of their variation on
// one axis, each within about 0.02 in OKLab). A strength here is how much
// the wash darkens the paper (OKLab lightness below 1), so a strong red
// washes as lightly as a dusty lavender at the same number; the
// concentration that gives it is solved for.
//
// The washes recede under content (owner: "notice how it smoothly shifts
// to being under content"; a painting's background): a surface is deepest
// where nothing sits and grades to paper where content sits. Panels and
// cards are deepest at their top edge; a band is light under its labels
// (left) and deepens where nothing sits; wells, lists and fields are
// paper. Regions meet by value, not by lines (lost edges): frames remain
// only where a control's edge must reach 3:1. Atmospheric order: the
// further back a layer, the paler and greyer its wash; the dye at full
// strength only on what is acted on (the active tab, the accent button,
// a progress fill, the selection).
//
// Measured strengths (lightness drop below paper), from the messenger's
// contact list and card: caption deep 0.50, glass top 0.26, caption foot
// 0.16, search band 0.19, selected row 0.15, card top 0.06 easing to 0.04
// under its content, then paper. The active tab is a purer pigment of the
// same hue (its chroma about 1.6 times the dye's at that strength).
//
// Tint strength scales every wash, 0.5 to 1.5 times the measured
// strengths, so 0.5 (the default) is the reference.
//
// Fused with gui.material's candidate 3 (owner, 2026-11-29: "closer to the
// earlier deep well look, but saturating towards lavender, with the light
// pileup strong to fill voids, and with objects pulling up from the
// lighter valleys"). The window is the background and the lightest wash.
// Panels, cards and notices are wells a step deeper in the dye: pale at the
// upper left where their content sits and deeper toward their empty lower
// right, where the photonic engine's baked window light
// (`bundle:window-light`) fills the void as a second background layer,
// blending as light over the wash. Their rims are drawn by the dithered
// bulge law in the dye's steps, never by lines (cards and notices keep the
// contrast gate's edge inside the relief). Popups and tooltips are objects
// that rise: no hollow under them, a shadow below. Keys are glossy, their
// edge lit and their outline a soft lamp ring (candidate 3's key).
struct CandyPalette final {
    // The accent's perceptual palette (light): focus, link, the reserved
    // gold and the accent's separation from it.
    PerceptualPalette text{};
    Color paper{};
    // Window and panel: a wash deepest at the top, easing to a held mid
    // tone, then paper.
    Color back_top{};
    Color back_mid{};
    // Card: deeper at its top edge, paper under its content.
    Color card_top{};
    Color card_mid{};
    // Wells (panels, cards and notices): pale where content sits, deeper
    // toward the empty lower right; their rim relief's deepest shaded and
    // brightest lit steps.
    Color well_top{};
    Color well_deep{};
    Color rim_shade{};
    Color rim_light{};
    // The keys' lamp (candidate 3's soft green ring) and the neutral shade
    // the rising objects' shadows use.
    Color lamp{};
    Color shade{};
    // Push buttons: body (a faint wash shading toward the foot) and depth
    // (a rim at 3:1, an inner shade along the foot, a top highlight).
    Color body_top{};
    Color body_foot{};
    Color hover_top{};
    Color hover_foot{};
    Color pressed{};
    Color frame{};
    Color hot_frame{};
    Color inner_shade{};
    // The active piece: the purer pigment, its rim and its text.
    Color vivid_top{};
    Color vivid_mid{};
    Color vivid_foot{};
    Color vivid_rim{};
    Color vivid_ink{};
    // A band (the menu strip): light under its labels, deepening where
    // nothing sits; its text is held on the light and middle parts.
    Color band_light{};
    Color band_mid{};
    Color band_deep{};
    Color band_ink{};
    // Rows: hot and selected.
    Color hover_row{};
    Color row{};
    Color row_ink{};
    Color group_text{};
    Color disabled_face{};
    Color disabled_frame{};
    Color disabled_ink{};
    // Text on paper and every light wash.
    Color ink{};
    Color muted_ink{};
};

[[nodiscard]] CandyPalette derive_candy_palette(const CandySeed& seed);
// The candy relations: frames and focus at 3:1 on every back wash, text at
// 4.5:1 on every surface it sits on (each stop of a graded one), the
// accent apart from the resolved gold.
void check_candy_relations(const CandyPalette& palette, std::vector<RelationRow>& rows);
[[nodiscard]] std::string candy_floor_sheet(const CandyPalette& palette);
[[nodiscard]] std::string candy_parts_sheet(const CandyPalette& palette);
[[nodiscard]] std::string candy_report(const CandySeed& seed, const CandyPalette& palette,
                                       const std::vector<RelationRow>& rows);

} // namespace gui_forms::detail
