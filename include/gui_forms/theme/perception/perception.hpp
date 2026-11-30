#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gui_forms {

// Perceptual depth (owner, 2026-11-28 and 2026-11-29): the colour rules a
// theme derived from a seed is built by, and the relations it is checked
// against. The study behind them is kept outside the repository (the theme
// perception study's RESEARCH.md and DESIGN.md); what the owner ruled:
//
// - Contrast dominates. Text sits a constant perceived-lightness distance
//   from its ground, |Y_ground^0.55 - Y_text^0.55| = 0.577 (fitted to the
//   owner's four reference pairs), never below WCAG 2's 4.5:1.
// - On light grounds, comfort asks for more: about 6:1 (the owner on white:
//   7:1 for green at 10 % luminance, any hue tolerable at 15 % with 35 %
//   saturation).
// - On dark grounds, the reference is the owner's green on black, #82B361
//   at 37.8 % luminance (8.6:1), found by narrowing what strains the eyes
//   least: light text goes no brighter than that, so it never glares.
// - Text hue is the theme's (the seed accent's), not an opponent or
//   complementary hue, at HSL saturation 35 % (25 % for reds, which the
//   owner found never comfortable when saturated).
// - The reserved active gold is itself derived and moves for contrast, so
//   the seed accent is kept apart from the gold as it resolves, not from a
//   fixed colour.
//
// Everything here is a pure function of its arguments, computed when a
// theme is built (on a change of seed), never per frame.

// The lightness law's exponent and distance (fitted; see above).
inline constexpr double perceived_lightness_exponent = 0.55;
inline constexpr double perceived_text_distance = 0.577;
// The contrast floor (WCAG 2, 1.4.3) and the light-ground comfort target.
inline constexpr double text_contrast_floor = 4.5;
inline constexpr double light_ground_comfort_contrast = 6.0;
// The boundary gate (WCAG 2, 1.4.11).
inline constexpr double boundary_contrast_floor = 3.0;
// The brightest light text on a dark ground: the luminance of #82B361.
inline constexpr double dark_ground_text_luminance_limit = 0.378;

// The layers of depth, back to front, and the states a plate is drawn in.
enum class DepthLayer : std::uint8_t { back, surface, raised, overlay, count };
enum class DepthState : std::uint8_t { rest, hover, pressed, selected, disabled, count };

inline constexpr std::size_t depth_layer_count = static_cast<std::size_t>(DepthLayer::count);
inline constexpr std::size_t depth_state_count = static_cast<std::size_t>(DepthState::count);

// One colour a seeded theme is derived from (the user picks it, as in Plan
// Paint), and the derivation's parameters.
struct GUI_FORMS_API PerceptualSeed final {
    // The user's colour: the accent's hue and, where contrast allows, its
    // exact value.
    Color accent{Color::rgba(47, 105, 190)};
    // The reserved active gold (the active tool's plate), derived like any
    // role: on each ground it moves for contrast, and the accent is kept
    // apart from it there.
    Color reserved_gold{Color::rgba(255, 207, 102)};
    // The perceived-lightness step between layers (Y^0.55 units).
    double elevation_step{0.035};
    // The least hue distance, in OKLab degrees, between the accent and the
    // resolved gold when their lightness is close.
    double reserved_hue_margin_degrees{30.0};
    // Whether the theme built from this seed follows the host's accent
    // (ThemeAccentSeeding::follows_host): true for the default seed and the
    // host's own, false for a colour a program or its user chose.
    bool follows_host{true};
};

// One plate: its ground and the text drawn on it.
struct GUI_FORMS_API DepthPlate final {
    Color ground{};
    Color ink{};
    Color muted_ink{};
};

// A derived palette for one colour scheme.
struct GUI_FORMS_API PerceptualPalette final {
    bool dark{};
    // plates[layer][state].
    std::array<std::array<DepthPlate, depth_state_count>, depth_layer_count> plates{};
    // A control's edge: 3:1 against every layer's resting ground.
    Color boundary{};
    // A panel's dividing line, which the boundary gate does not hold.
    Color divider{};
    // The accent as filled controls draw it, hot and pressed, and its text.
    Color accent{};
    Color accent_hover{};
    Color accent_pressed{};
    Color on_accent{};
    // The accent's edge at rest, hot and pressed: each face moved until it
    // stands 3:1 against every layer's resting ground, so a filled control's
    // outline holds where its face alone would not (a mid blue on a dark
    // layer). A focused accent control's ring is its text (on_accent): the
    // focus colour is the accent, which would vanish on its face.
    Color accent_edge{};
    Color accent_hover_edge{};
    Color accent_pressed_edge{};
    // The focus ring and marks: 3:1 against every layer's resting ground.
    Color focus{};
    // Link text: the accent's hue, 4.5:1 on the raised layer.
    Color link{};
    // The reserved gold as resolved in this scheme, and its text.
    Color gold{};
    Color on_gold{};
    // The gold's edge, 3:1 against every layer's resting ground (a light
    // gold on a light layer needs a deeper line); its focus ring is on_gold.
    Color gold_edge{};
    // The user's colour as given, and whether the derivation moved its hue
    // off the resolved gold.
    Color seed_accent{};
    bool accent_moved_off_gold{};
};

// Y^0.55 of `colour`'s WCAG relative luminance: the lightness law's scale.
[[nodiscard]] GUI_FORMS_API double perceived_lightness(Color colour) noexcept;

// The text colour for `ground` with the hue of `hue_source`: dark text on
// a light ground at the comfort target, light text on a dark ground by the
// lightness law up to the green-on-black limit, both at least 4.5:1, at
// HSL saturation 35 % (25 % for reds).
[[nodiscard]] GUI_FORMS_API Color comfortable_text_on(Color ground, Color hue_source) noexcept;

// Every layer and state of one scheme from `seed`.
[[nodiscard]] GUI_FORMS_API PerceptualPalette derive_perceptual_palette(const PerceptualSeed& seed, bool dark);

// One relation checked against a palette (DESIGN.md's `@relations`
// forms): its rule's name, what it measured and the bounds it holds.
enum class RelationKind : std::uint8_t { order, step, contrast, near, distinct, limit };
enum class RelationVerdict : std::uint8_t { pass, fail };

struct GUI_FORMS_API RelationRow final {
    std::string rule{};
    RelationKind kind{RelationKind::contrast};
    bool dark{};
    // What was measured, in words ("ink on raised:hover").
    std::string subject{};
    double measured{};
    double minimum{};
    double maximum{};
    RelationVerdict verdict{RelationVerdict::pass};
};

// Appends `palette`'s relation rows to `rows`: depth order and steps, text
// contrast on every plate but disabled ones, quiet hover, deeper press,
// boundary and focus contrast, the accent's text, the accent's distance
// from the resolved gold, and (in dark) the green-on-black limit.
GUI_FORMS_API void check_perceptual_relations(const PerceptualPalette& palette, std::vector<RelationRow>& rows);

// A readable depth report: per scheme, a table of the layers (colour,
// perceived lightness, step, ink and contrast), then each relation with its
// measure and verdict.
[[nodiscard]] GUI_FORMS_API std::string perceptual_depth_report(const PerceptualPalette& light,
                                                               const PerceptualPalette& dark,
                                                               const std::vector<RelationRow>& rows);

// OKLCh (Ottosson's OKLab in polar form): lightness 0 to 1, chroma, hue
// in degrees.
struct GUI_FORMS_API OklchColour final {
    double lightness{};
    double chroma{};
    double hue_degrees{};
};

[[nodiscard]] GUI_FORMS_API OklchColour oklch_of(Color colour) noexcept;
// The sRGB colour nearest `colour` at its lightness and hue: its chroma,
// or as much as sRGB holds there.
[[nodiscard]] GUI_FORMS_API Color colour_from_oklch(const OklchColour& colour) noexcept;
// `first` mixed toward `second` by `amount` (0 to 1) in OKLab, chroma
// reduced into sRGB.
[[nodiscard]] GUI_FORMS_API Color mix_in_oklab(Color first, Color second, double amount) noexcept;
// `colour` moved in OKLab lightness (darker when `darken`) until its
// contrast with `against` reaches `ratio`; the extreme when none does.
[[nodiscard]] GUI_FORMS_API Color with_contrast(Color colour, Color against, double ratio, bool darken) noexcept;

// The colour as `#rrggbb` (alpha not written).
[[nodiscard]] GUI_FORMS_API std::string colour_hex(Color colour);

} // namespace gui_forms
