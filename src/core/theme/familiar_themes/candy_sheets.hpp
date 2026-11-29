#pragma once

#include "gui_forms/theme/familiar_themes/familiar_themes.hpp"
#include "gui_forms/theme/perception/perception.hpp"

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace gui_forms::detail {

// The candy template (owner, 2026-11-29): the glass look of a 2004 desktop
// messenger's two stock skins, fitted so that both are one function of an
// accent colour and a tint strength. Tint 0 gives neutral warm-grey
// controls with the accent only in the glass (the first skin); tint 1
// tints every control toward the accent (the second skin); between, OKLab
// mixes. The skins were measured, never copied: no bitmap is used.
//
// Measured profiles (OKLab lightness and chroma; the tinted chroma is
// scaled by the accent's chroma over the second skin's 0.186):
// - push button face, top to foot: L 0.998, 0.955, 0.941, 0.913, 0.890 at
//   chroma about 0.012 (neutral) to L 0.990, 0.931, 0.912,
//   0.875, 0.843 at chroma 0.004 to 0.046 (tinted); its frame L 0.597 C
//   0.008 to L 0.542 C 0.139;
// - hot: a lighter wash of the accent's own hue (owner, 2026-11-29; the
//   skins' own hovers turned the hue, which collapses or clashes across
//   flavours); face L 1.000 to 0.865, chroma to 0.057 or 0.063; frame L
//   0.417 C 0.130 to L 0.494 C 0.079;
// - pressed: flat, L 0.794 C 0.010 to L 0.727 C 0.085;
// - the back: L 0.967 to L 0.948, chroma about 0.012. The skins' neutral
//   profiles are a warm yellow grey (hue 105, #f4f5eb) that paired with no
//   accent (owner, 2026-11-29), so every neutral stop here takes the
//   accent's hue at half its measured chroma;
// - the glass (the caption, drawn here on the menu strip, the accent
//   button and the progress fill): a highlight at L 0.82 C <= 0.085 over
//   the accent as given, split at its middle, both halves held at 4.5:1
//   against the glass's text.
struct CandyPalette final {
    // The perceptual palette of the accent (light): focus, link, selected
    // rows, the reserved gold and the accent's separation from it.
    PerceptualPalette text{};
    Color back{};
    Color group{};
    Color group_frame{};
    std::array<Color, 5> face{};
    Color frame{};
    std::array<Color, 5> hot{};
    Color hot_frame{};
    Color pressed{};
    Color disabled_face{};
    Color disabled_frame{};
    // Text on push buttons and controls, in every state but disabled.
    Color ink{};
    Color disabled_ink{};
    Color glass_top{};
    Color glass_top_end{};
    Color glass_deep{};
    Color glass_rim{};
    Color glass_ink{};
};

[[nodiscard]] CandyPalette derive_candy_palette(const CandySeed& seed);
// The candy relations: frames and focus at 3:1 on the back, text at 4.5:1
// on every face and on both halves of the glass, the accent apart from the
// resolved gold.
void check_candy_relations(const CandyPalette& palette, std::vector<RelationRow>& rows);
[[nodiscard]] std::string candy_floor_sheet(const CandyPalette& palette);
[[nodiscard]] std::string candy_parts_sheet(const CandyPalette& palette);
[[nodiscard]] std::string candy_report(const CandySeed& seed, const CandyPalette& palette,
                                       const std::vector<RelationRow>& rows);

} // namespace gui_forms::detail
