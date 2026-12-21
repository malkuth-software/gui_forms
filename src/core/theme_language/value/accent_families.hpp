#pragma once

// The sixteen accent families of env(palette-accent, <fallback>): a host or
// user accent hint chooses a family by its OKLCH hue, and the theme reads
// the family's authored sample, never the hint. Achromatic hints keep the
// declaration's fallback. A deterministic lookup: no interpolation, no
// rounding of the hue, no memory of an earlier choice, so equal hints
// resolve alike on every host, in either scheme and after relaunch. The
// hint itself is not changed or stored (theme_value.cpp's colour_from_env).

#include "gui_forms/theme/perception/perception.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include <algorithm>
#include <cmath>
#include <array>
#include <cstddef>
#include <string_view>

namespace gui_forms::theme_language {

// A family and the hue, in degrees, where the next begins. The start of
// each is inclusive and its end exclusive. Air's end moves with chroma
// (air_cobalt_cut); its end_degrees is unused.
struct AccentFamily final {
    std::string_view name{};
    Color sample{};
    double end_degrees{};
};

// Below this OKLCH chroma a hint names no hue, and the fallback stands.
inline constexpr double accent_neutral_chroma = 0.025;

inline constexpr std::size_t air_family = 10U;

// In table order from 0 degrees. Rose also takes the wrap after Orchid
// (348.59 degrees to 360); it is stored once.
inline constexpr std::array<AccentFamily, 16> accent_families{{
    {"Rose", Color::rgba(177, 69, 105), 15.15},
    {"Coral", Color::rgba(183, 75, 65), 39.63},
    {"Warm", Color::rgba(180, 99, 45), 66.33},
    {"Ochre", Color::rgba(171, 127, 34), 89.01},
    {"Yellow", Color::rgba(235, 201, 0), 114.00},
    {"Olive", Color::rgba(115, 137, 54), 138.43},
    {"Fern", Color::rgba(49, 133, 84), 162.25},
    {"Pine", Color::rgba(28, 85, 68), 179.90},
    {"Lagoon", Color::rgba(23, 127, 122), 208.31},
    {"Sky", Color::rgba(28, 124, 157), 236.67},
    {"Air", Color::rgba(112, 168, 218), 0.0},
    {"Cobalt", Color::rgba(50, 108, 180), 266.00},
    {"Iris", Color::rgba(80, 96, 177), 277.00},
    {"Violet", Color::rgba(156, 158, 217), 296.45},
    {"Plum", Color::rgba(133, 83, 166), 322.58},
    {"Orchid", Color::rgba(172, 96, 157), 348.59},
}};

// The one moving cut, between Air and Cobalt: 252.50 degrees at chroma
// 0.10 and below, 249.00 at 0.14 and above, linear between. A hue at the
// cut is Cobalt's.
[[nodiscard]] inline double air_cobalt_cut(double chroma) noexcept {
    const double share = std::clamp((chroma - 0.100) / 0.040, 0.0, 1.0);
    const double cut = 252.50 - 3.50 * share;
    return cut;
}

// The family of an OKLCH hue and chroma, as its position in
// accent_families, or accent_families.size() where the chroma is under
// accent_neutral_chroma.
[[nodiscard]] inline std::size_t accent_family_of(double hue_degrees, double chroma) noexcept {
    if (!(chroma >= accent_neutral_chroma)) {
        return accent_families.size();
    }
    double hue = hue_degrees;
    if (hue >= 360.0 || hue < 0.0) {
        hue -= 360.0 * std::floor(hue / 360.0);
    }
    for (std::size_t index = 0U; index < accent_families.size(); ++index) {
        const double end = index == air_family ? air_cobalt_cut(chroma) : accent_families[index].end_degrees;
        if (hue < end) {
            return index;
        }
    }
    return 0U;
}

// env(palette-accent)'s colour for `hint`: its family's sample, opaque, or
// `fallback` verbatim (alpha included) for an achromatic hint. The hint's
// alpha chooses nothing.
[[nodiscard]] inline Color palette_accent(Color hint, Color fallback) noexcept {
    const OklchColour sample = oklch_of(hint);
    const std::size_t family = accent_family_of(sample.hue_degrees, sample.chroma);
    if (family == accent_families.size()) {
        return fallback;
    }
    return accent_families[family].sample;
}

} // namespace gui_forms::theme_language
