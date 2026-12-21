#pragma once

// The contrast report (stage T4 phase 1; design language 5.7). For every
// recipe family, surface state, selection and presentation (ordinary and
// GUI.Forms' own high contrast) of a theme, it measures the pairs the
// specification gates: text and muted text on their face (4.5:1; 7:1 for
// all text in high contrast; a disabled control's text is exempt, as
// WCAG 2 exempts inactive components), a glyph on its face, the
// control's boundary against the surface around it, and the focus ring
// against both its neighbours (3:1 each).
//
// It reads the theme's built-in recipes (Theme::resolve(role, context)),
// not a control's rules, and measures colours, not pixels:
// - a face is sampled at 17 evenly spaced positions of its gradients, every
//   fill layer evaluated at the same position and composited in paint order
//   over the surface around it, so a pair's ratio is its worst over the
//   positions. That is exact for today's vertical recipe gradients and an
//   approximation for layers of different directions; the pixel measurement
//   of T4 phase 2 (where text actually sits) replaces it;
// - the surface around a control is the panel family's resting face over the
//   window family's, over white paper, in the same presentation;
// - a stretched bundled image contributes a 4 by 4 grid and its
//   centre. Other image placements and procedural layers remain
//   unmeasured.
// The rows are data for the T4 gate and the stage record; nothing here
// changes how anything is drawn.

#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/theme/types/theme_types.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace gui_forms::detail {

// The WCAG 2 relative luminance of `colour`'s sRGB channels, from 0 (black)
// to 1 (white). Alpha is ignored: composite a translucent colour first.
[[nodiscard]] double relative_luminance(Color colour) noexcept;

// The WCAG 2 contrast ratio of two colours, the lighter's luminance plus
// 0.05 over the darker's: from 1 (equal) to 21 (black and white). Alpha is
// ignored.
[[nodiscard]] double contrast_ratio(Color first, Color second) noexcept;

// How a layer meets what is under it, as the material painter blends it.
// The modes past screen are MaterialBlendMode's other separable modes.
enum class ContrastBlend : std::uint8_t {
    normal,
    multiply,
    screen,
    overlay,
    darken,
    lighten,
    color_dodge,
    color_burn,
    hard_light,
    soft_light,
    difference,
    exclusion,
};

// `top` drawn over the opaque `ground` in `blend`, with `top`'s straight
// alpha as coverage; each channel rounded to the nearest 8-bit value. The
// result is opaque.
[[nodiscard]] Color composite_over(Color top, Color ground, ContrastBlend blend) noexcept;

// What a row measures.
enum class ContrastPair : std::uint8_t {
    // The recipe's text on its face.
    text,
    // The recipe's muted text on its face.
    muted_text,
    // The recipe's glyph colour (a mark, a state cue) on its face.
    glyph,
    // The control's edge (its border, else its face) against the surface
    // around it.
    boundary,
    // The focus ring against the face it surrounds.
    focus_inner,
    // The focus ring against the surface around the control.
    focus_outer,
    // Text drawn over a fill (`fill-text-color`, the value bar study's
    // section 3.6) against the fill. Only measure_fill_text_contrast makes
    // it; the theme report has no fill to measure it against.
    fill_text,
};

// `exempt`: a pair the gate does not hold, measured for the record: a
// disabled control's text and muted text (WCAG 2's exemption of inactive
// components; owner, 2026-11-08). Its minimum is 0.
enum class ContrastVerdict : std::uint8_t { pass, fail, not_measured, exempt };

// One measured pair. `foreground` and `background` are the pair at the
// worst position, both opaque; `ratio` is theirs. A row not measured holds
// a ratio of 0.
struct ContrastRow final {
    ControlVisualRole family{ControlVisualRole::window};
    ControlSurfaceState state{ControlSurfaceState::normal};
    bool selected{};
    bool high_contrast{};
    // The dark presentation (T4 phase 5): measured only for a theme with a
    // derived or authored dark variant. Never set with high_contrast.
    bool dark{};
    ContrastPair pair{ContrastPair::text};
    Color foreground{};
    Color background{};
    double ratio{};
    double minimum{};
    ContrastVerdict verdict{ContrastVerdict::not_measured};
};

struct ContrastCounts final {
    std::size_t passed{};
    std::size_t failed{};
    std::size_t not_measured{};
    std::size_t exempt{};
};

// Clears `rows` and fills it with `theme`'s report: for each presentation
// (ordinary, then dark when the theme has a dark variant, then high
// contrast), family, surface state and selection (not
// selected, then selected), the pairs that apply to that family and state,
// in ContrastPair order. Disabled controls measure their text only, as
// exempt rows (held to no minimum; their boundaries and focus are not
// gated either);
// boundaries are gated for the families that draw a control's own edge
// (button, accent button, choice, editor, card, tool tip) in every state,
// for command buttons and menu items while hot or pressed (flat at rest,
// design language 12.3), and for selection while selected, hot or pressed
// (a row is flat until then); focus is gated for the families a focused
// control uses, against the face and the surround for an authored outline
// and against the face alone for the house ring, which lies inside it.
void measure_theme_contrast(const Theme& theme, std::vector<ContrastRow>& rows);

// The colour `material`'s fills make over the opaque `ground`, averaged
// along the face (perceptual depth's layer grounds); false, leaving `face`
// as it was, when a layer has no samples (an external image, procedural
// pattern or finish).
[[nodiscard]] bool material_face_colour(const SurfaceMaterial& material, Color ground, Color& face) noexcept;

// The floor a text pair holds: 4.5:1 for text and muted text, 7:1 for all
// text in GUI.Forms' own high contrast (the report's text rows).
[[nodiscard]] double text_contrast_minimum(bool high_contrast) noexcept;

// The worst ratio of each of `inks`, composited over `material`'s face,
// against that face over the opaque `ground`, at the positions the report
// samples: what the report's text rows read for that face over that
// ground. Fills `ratios` (as long as `inks`) in the order of `inks`. False,
// leaving `ratios` as they were, when a fill cannot be sampled (an external image,
// a procedural pattern or a finish) or the lengths differ.
[[nodiscard]] bool worst_text_contrast(const SurfaceMaterial& material, Color ground, std::span<const Color> inks,
                                       std::span<double> ratios) noexcept;

[[nodiscard]] ContrastCounts count_contrast_verdicts(std::span<const ContrastRow> rows) noexcept;

// The two halves of one text drawn over a fill (the value bar study, section
// 3.6: a ValueBar's label crosses its value fill). `over_track` is the text
// in `text` over the track's face (pair text); `over_fill` the text in
// `over_fill` over the fill's face (pair fill_text). The track is sampled
// over the surface around a control in the presentation (as the report
// samples it) and the fill over the track, so both faces are what is drawn.
// Both are text pairs: 4.5:1, 7:1 in high contrast. A face that cannot be
// sampled (an external image or procedural layer) leaves its row not measured.
// `family` and `state` label the rows.
struct FillTextContrast final {
    ContrastRow over_track{};
    ContrastRow over_fill{};
};

[[nodiscard]] FillTextContrast measure_fill_text_contrast(const Theme& theme, ControlVisualContext presentation,
                                                          ControlVisualRole family, Color text,
                                                          const SurfaceMaterial& track, Color over_fill,
                                                          const SurfaceMaterial& fill);

[[nodiscard]] std::string_view contrast_pair_name(ContrastPair pair) noexcept;
[[nodiscard]] std::string_view contrast_verdict_name(ContrastVerdict verdict) noexcept;
[[nodiscard]] std::string_view control_surface_state_name(ControlSurfaceState state) noexcept;

} // namespace gui_forms::detail
