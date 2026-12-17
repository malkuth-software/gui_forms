#include "gui_forms/theme/perception/perception.hpp"
#include "stxlib/rounding.hpp"

#include "../contrast/theme_contrast.hpp"

#include "stxlib/math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

namespace {

constexpr double pi = 3.14159265358979323846;
// Bisections run a fixed count: 40 halvings resolve any of these unit
// intervals far below one 8-bit step.
constexpr std::int32_t bisection_steps = 40;
// Where dark and light text reach the same contrast: sqrt(1.05 x 0.05) -
// 0.05. A brighter ground takes dark text.
constexpr double polarity_luminance = 0.179;
// Text saturation in HSL terms (the owner's): 35 %, 25 % for reds, none
// for a neutral seed.
constexpr double text_saturation = 0.35;
constexpr double red_text_saturation = 0.25;
constexpr double neutral_seed_saturation = 0.05;
constexpr double red_hue_low_degrees = 20.0;
constexpr double red_hue_high_degrees = 340.0;
// Muted text sits just over the floor; disabled text is exempt (WCAG's
// inactive components) and kept legible at 2.4:1.
constexpr double muted_contrast = 4.6;
constexpr double disabled_contrast = 2.4;
// Safety margins over the gates, so rounding to 8 bits never lands under.
constexpr double boundary_target = 3.15;
constexpr double link_target = 4.8;
// Layer lightness (Y^0.55) of the back layer, and each layer's tint chroma
// (OKLab) toward the accent's hue. Atmospheric order (owner, 2026-11-29):
// the further back a layer, the greyer it is, so the tint grows toward the
// front by recession_chroma_step a layer; the overlay is tinted as raised.
constexpr double light_back_lightness = 0.905;
constexpr double dark_back_lightness = 0.12;
constexpr double recession_chroma_step = 0.004;
constexpr std::array<double, depth_layer_count> light_layer_chroma{0.003, 0.007, 0.011, 0.011};
constexpr std::array<double, depth_layer_count> dark_layer_chroma{0.005, 0.009, 0.013, 0.013};
// States: how far each moves from rest, in lightness steps and chroma.
constexpr double hover_light_lightness = -0.03;
constexpr double hover_dark_lightness = 0.025;
constexpr double hover_chroma = 0.03;
constexpr double pressed_steps = 1.4;
constexpr double pressed_chroma = 0.03;
constexpr double selected_light_lightness = -0.07;
constexpr double selected_dark_lightness = 0.08;
constexpr double selected_chroma = 0.055;
constexpr double divider_lightness = 0.085;
// Below this OKLab chroma the seed has no hue worth tinting with.
constexpr double neutral_seed_chroma = 0.02;
// The accent's hot and pressed lightness moves (OKLab L).
constexpr double accent_hover_lightness = 0.04;
constexpr double accent_pressed_lightness = -0.06;
// A filled accent control's edge against the back layer.
constexpr double accent_edge_contrast = 3.0;
// The accent and the resolved gold count as apart beyond this distance,
// whatever their hues.
constexpr double reserved_distance_apart = 0.15;
// Relation bounds.
constexpr double step_minimum = 0.02;
constexpr double step_maximum = 0.08;
constexpr double hover_distance_minimum = 0.015;
constexpr double hover_distance_maximum = 0.08;
constexpr double comfort_minimum = 5.8;
constexpr double luminance_limit_slack = 0.02;

struct Lab final {
    double lightness{};
    double a{};
    double b{};
};

double linear_channel(std::uint8_t channel) noexcept {
    const double value = static_cast<double>(channel) / 255.0;
    const double result = value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    return result;
}

double encoded_channel(double linear) noexcept {
    const double result = linear <= 0.0031308 ? linear * 12.92 : 1.055 * std::pow(linear, 1.0 / 2.4) - 0.055;
    return result;
}

std::uint8_t channel_byte(double encoded) noexcept {
    const double clamped = std::clamp(encoded, 0.0, 1.0);
    const std::uint8_t result = static_cast<std::uint8_t>(stxlib::round_to_i64_saturated(clamped * 255.0));
    return result;
}

Lab lab_of(Color colour) noexcept {
    const double red = linear_channel(colour.red);
    const double green = linear_channel(colour.green);
    const double blue = linear_channel(colour.blue);
    const double l = std::cbrt(0.4122214708 * red + 0.5363325363 * green + 0.0514459929 * blue);
    const double m = std::cbrt(0.2119034982 * red + 0.6806995451 * green + 0.1073969566 * blue);
    const double s = std::cbrt(0.0883024619 * red + 0.2817188376 * green + 0.6299787005 * blue);
    Lab result{};
    result.lightness = 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s;
    result.a = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s;
    result.b = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s;
    return result;
}

// The linear sRGB channels of `lab`, which may lie outside [0, 1].
struct LinearRgb final {
    double red{};
    double green{};
    double blue{};
};

LinearRgb linear_of(const Lab& lab) noexcept {
    const double l_root = lab.lightness + 0.3963377774 * lab.a + 0.2158037573 * lab.b;
    const double m_root = lab.lightness - 0.1055613458 * lab.a - 0.0638541728 * lab.b;
    const double s_root = lab.lightness - 0.0894841775 * lab.a - 1.2914855480 * lab.b;
    const double l = l_root * l_root * l_root;
    const double m = m_root * m_root * m_root;
    const double s = s_root * s_root * s_root;
    LinearRgb result{};
    result.red = 4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s;
    result.green = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s;
    result.blue = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s;
    return result;
}

bool in_gamut(const LinearRgb& rgb) noexcept {
    constexpr double tolerance = 1e-7;
    const bool result = rgb.red >= -tolerance && rgb.red <= 1.0 + tolerance && rgb.green >= -tolerance &&
                        rgb.green <= 1.0 + tolerance && rgb.blue >= -tolerance && rgb.blue <= 1.0 + tolerance;
    return result;
}

Lab lab_at(double lightness, double chroma, double hue_degrees) noexcept {
    double sine = 0.0;
    double cosine = 0.0;
    stxlib::math::sincosd(hue_degrees, sine, cosine);
    Lab result{};
    result.lightness = lightness;
    result.a = chroma * cosine;
    result.b = chroma * sine;
    return result;
}

double chroma_of(const Lab& lab) noexcept {
    const double result = stxlib::math::hypot(lab.a, lab.b);
    return result;
}

double hue_of(const Lab& lab) noexcept {
    const double degrees = stxlib::math::atan2(lab.b, lab.a) * 180.0 / pi;
    const double result = degrees < 0.0 ? degrees + 360.0 : degrees;
    return result;
}

// The most chroma sRGB holds at `lightness` and `hue_degrees`.
double maximum_chroma(double lightness, double hue_degrees) noexcept {
    double low = 0.0;
    double high = 0.4;
    for (std::int32_t step = 0; step < bisection_steps; ++step) {
        const double middle = (low + high) * 0.5;
        if (in_gamut(linear_of(lab_at(lightness, middle, hue_degrees)))) {
            low = middle;
        } else {
            high = middle;
        }
    }
    return low;
}

// The colour at `lightness` and `hue_degrees` with `chroma`, or with as
// much as sRGB holds there.
Color colour_at(double lightness, double chroma, double hue_degrees) noexcept {
    const double held = std::min(chroma, maximum_chroma(lightness, hue_degrees));
    const LinearRgb rgb = linear_of(lab_at(lightness, held, hue_degrees));
    const Color result = Color::rgba(channel_byte(encoded_channel(std::clamp(rgb.red, 0.0, 1.0))),
                                     channel_byte(encoded_channel(std::clamp(rgb.green, 0.0, 1.0))),
                                     channel_byte(encoded_channel(std::clamp(rgb.blue, 0.0, 1.0))));
    return result;
}

double luminance_of_lightness(double perceived) noexcept {
    const double clamped = std::clamp(perceived, 0.0, 1.0);
    const double result = std::pow(clamped, 1.0 / perceived_lightness_exponent);
    return result;
}

// The colour of luminance `luminance` at `hue_degrees` with `chroma` (as
// much as sRGB holds): OKLab lightness found by bisection, since luminance
// rises with it at a fixed hue and chroma.
Color colour_with_luminance(double luminance, double chroma, double hue_degrees) noexcept {
    double low = 0.0;
    double high = 1.0;
    for (std::int32_t step = 0; step < bisection_steps; ++step) {
        const double middle = (low + high) * 0.5;
        if (detail::relative_luminance(colour_at(middle, chroma, hue_degrees)) < luminance) {
            low = middle;
        } else {
            high = middle;
        }
    }
    const Color result = colour_at(high, chroma, hue_degrees);
    return result;
}

double distance_of(Color first, Color second) noexcept {
    const Lab one = lab_of(first);
    const Lab two = lab_of(second);
    const double lightness = one.lightness - two.lightness;
    const double a = one.a - two.a;
    const double b = one.b - two.b;
    const double result = std::sqrt(lightness * lightness + a * a + b * b);
    return result;
}

double hue_distance(double first_degrees, double second_degrees) noexcept {
    const double difference = std::fabs(first_degrees - second_degrees);
    const double result = difference > 180.0 ? 360.0 - difference : difference;
    return result;
}

// HSL, the owner's terms for text saturation.
struct Hsl final {
    double hue_degrees{};
    double saturation{};
    double lightness{};
};

Hsl hsl_of(Color colour) noexcept {
    const double red = static_cast<double>(colour.red) / 255.0;
    const double green = static_cast<double>(colour.green) / 255.0;
    const double blue = static_cast<double>(colour.blue) / 255.0;
    const double high = std::max(red, std::max(green, blue));
    const double low = std::min(red, std::min(green, blue));
    Hsl result{};
    result.lightness = (high + low) * 0.5;
    const double span = high - low;
    if (span <= 0.0) {
        return result;
    }
    result.saturation = result.lightness > 0.5 ? span / (2.0 - high - low) : span / (high + low);
    double hue = 0.0;
    if (high == red) {
        hue = (green - blue) / span + (green < blue ? 6.0 : 0.0);
    } else if (high == green) {
        hue = (blue - red) / span + 2.0;
    } else {
        hue = (red - green) / span + 4.0;
    }
    result.hue_degrees = hue * 60.0;
    return result;
}

double hsl_channel(double low, double high, double hue_sixths) noexcept {
    double position = hue_sixths;
    if (position < 0.0) {
        position += 6.0;
    }
    if (position >= 6.0) {
        position -= 6.0;
    }
    if (position < 1.0) {
        return low + (high - low) * position;
    }
    if (position < 3.0) {
        return high;
    }
    if (position < 4.0) {
        return low + (high - low) * (4.0 - position);
    }
    return low;
}

Color colour_of_hsl(const Hsl& hsl) noexcept {
    const double high = hsl.lightness <= 0.5 ? hsl.lightness * (1.0 + hsl.saturation)
                                             : hsl.lightness + hsl.saturation - hsl.lightness * hsl.saturation;
    const double low = 2.0 * hsl.lightness - high;
    const double sixths = hsl.hue_degrees / 60.0;
    const Color result = Color::rgba(channel_byte(hsl_channel(low, high, sixths + 2.0)),
                                     channel_byte(hsl_channel(low, high, sixths)),
                                     channel_byte(hsl_channel(low, high, sixths - 2.0)));
    return result;
}

// The colour of luminance `luminance` at an HSL hue and saturation: HSL
// lightness found by bisection.
Color hsl_with_luminance(double luminance, double hue_degrees, double saturation) noexcept {
    double low = 0.0;
    double high = 1.0;
    Hsl probe{};
    probe.hue_degrees = hue_degrees;
    probe.saturation = saturation;
    for (std::int32_t step = 0; step < bisection_steps; ++step) {
        probe.lightness = (low + high) * 0.5;
        if (detail::relative_luminance(colour_of_hsl(probe)) < luminance) {
            low = probe.lightness;
        } else {
            high = probe.lightness;
        }
    }
    probe.lightness = high;
    const Color result = colour_of_hsl(probe);
    return result;
}

double text_saturation_for(Color hue_source) noexcept {
    const Hsl source = hsl_of(hue_source);
    if (source.saturation < neutral_seed_saturation) {
        return 0.0;
    }
    const bool red = source.hue_degrees < red_hue_low_degrees || source.hue_degrees > red_hue_high_degrees;
    const double result = red ? red_text_saturation : text_saturation;
    return result;
}

// Text at contrast `ratio` with `ground` (dark text on a light ground,
// light text on a dark one), in the hue of `hue_source`; the extreme
// colour when the ratio cannot be reached.
Color text_at_contrast(Color ground, Color hue_source, double ratio) noexcept {
    const double ground_luminance = detail::relative_luminance(ground);
    const bool dark_text = ground_luminance > polarity_luminance;
    const double target = dark_text ? (ground_luminance + 0.05) / ratio - 0.05 : ratio * (ground_luminance + 0.05) - 0.05;
    const double clamped = std::clamp(target, 0.0, 1.0);
    const Color result = hsl_with_luminance(clamped, hsl_of(hue_source).hue_degrees, text_saturation_for(hue_source));
    return result;
}

// Moves `colour`'s OKLab lightness, at its hue and chroma, until its
// contrast with every colour of `against` reaches `ratio`: darker when
// `darken`, else lighter. Gives the extreme when no lightness reaches it.
Color with_contrast_against(Color colour, std::span<const Color> against, double ratio, bool darken) noexcept {
    const Lab lab = lab_of(colour);
    const double chroma = chroma_of(lab);
    const double hue = hue_of(lab);
    double lightness = lab.lightness;
    Color result = colour;
    constexpr double lightness_step = 0.005;
    for (std::int32_t step = 0; step < 220; ++step) {
        bool reached = true;
        for (const Color other : against) {
            if (detail::contrast_ratio(result, other) < ratio) {
                reached = false;
            }
        }
        if (reached) {
            return result;
        }
        lightness = darken ? lightness - lightness_step : lightness + lightness_step;
        if (lightness < 0.0 || lightness > 1.0) {
            break;
        }
        result = colour_at(lightness, chroma, hue);
    }
    return result;
}

Color ground_at(double perceived, double chroma, double hue_degrees) noexcept {
    const Color result = colour_with_luminance(luminance_of_lightness(perceived), chroma, hue_degrees);
    return result;
}

DepthPlate plate_on(Color ground, Color hue_source) noexcept {
    DepthPlate result{};
    result.ground = ground;
    result.ink = comfortable_text_on(ground, hue_source);
    result.muted_ink = text_at_contrast(ground, hue_source, muted_contrast);
    if (detail::contrast_ratio(result.muted_ink, ground) < text_contrast_floor) {
        result.muted_ink = result.ink;
    }
    return result;
}

// The accent as `scheme` draws filled controls: the seed's colour where
// its edge reaches 3:1 against the back layer, else moved in lightness;
// then moved in hue off the resolved gold.
Color settle_accent(Color seed, const PerceptualPalette& palette, double hue_margin, bool& moved) {
    const Color back = palette.plates[0][0].ground;
    const std::vector<Color> against{back};
    Color accent = with_contrast_against(seed, against, accent_edge_contrast, !palette.dark);
    const Lab accent_lab = lab_of(accent);
    const Lab gold_lab = lab_of(palette.gold);
    const double apart = hue_distance(hue_of(accent_lab), hue_of(gold_lab));
    moved = false;
    if (apart < hue_margin && distance_of(accent, palette.gold) < reserved_distance_apart) {
        // Away from the gold on the side the accent already lies.
        double signed_difference = hue_of(accent_lab) - hue_of(gold_lab);
        if (signed_difference > 180.0) {
            signed_difference -= 360.0;
        }
        if (signed_difference < -180.0) {
            signed_difference += 360.0;
        }
        const double direction = signed_difference < 0.0 ? -1.0 : 1.0;
        const double hue = hue_of(gold_lab) + direction * hue_margin;
        accent = colour_at(accent_lab.lightness, chroma_of(accent_lab), hue);
        accent = with_contrast_against(accent, against, accent_edge_contrast, !palette.dark);
        moved = true;
    }
    return accent;
}

const char* scheme_name(bool dark) noexcept {
    return dark ? "dark" : "light";
}

const char* layer_name(std::size_t layer) noexcept {
    switch (layer) {
    case 0: return "back";
    case 1: return "surface";
    case 2: return "raised";
    case 3: return "overlay";
    default: break;
    }
    return "layer";
}

const char* state_name(std::size_t state) noexcept {
    switch (state) {
    case 0: return "rest";
    case 1: return "hover";
    case 2: return "pressed";
    case 3: return "selected";
    case 4: return "disabled";
    default: break;
    }
    return "state";
}

void add_row(std::vector<RelationRow>& rows, const std::string_view rule, RelationKind kind, bool dark, std::string subject,
             double measured, double minimum, double maximum) {
    RelationRow row{};
    row.rule = rule;
    row.kind = kind;
    row.dark = dark;
    row.subject = std::move(subject);
    row.measured = measured;
    row.minimum = minimum;
    row.maximum = maximum;
    const bool held = measured >= minimum && measured <= maximum;
    row.verdict = held ? RelationVerdict::pass : RelationVerdict::fail;
    rows.push_back(std::move(row));
}

std::string plate_subject(const std::string_view what, std::size_t layer, std::size_t state) {
    std::string result(what);
    result.append(" on ");
    result.append(layer_name(layer));
    result.push_back(':');
    result.append(state_name(state));
    return result;
}

} // namespace

double perceived_lightness(Color colour) noexcept {
    const double result = std::pow(detail::relative_luminance(colour), perceived_lightness_exponent);
    return result;
}

Color comfortable_text_on(Color ground, Color hue_source) noexcept {
    const double ground_luminance = detail::relative_luminance(ground);
    const double ground_lightness = std::pow(ground_luminance, perceived_lightness_exponent);
    const bool dark_text = ground_luminance > polarity_luminance;
    double target = 0.0;
    if (dark_text) {
        // The darker of the lightness law and the comfort target.
        const double by_law = luminance_of_lightness(ground_lightness - perceived_text_distance);
        const double by_comfort = (ground_luminance + 0.05) / light_ground_comfort_contrast - 0.05;
        target = std::max(0.0, std::min(by_law, by_comfort));
    } else {
        // The lightness law, no brighter than green on black unless the
        // floor needs it.
        const double by_law = luminance_of_lightness(ground_lightness + perceived_text_distance);
        const double floor = text_contrast_floor * (ground_luminance + 0.05) - 0.05;
        target = std::min(by_law, std::max(dark_ground_text_luminance_limit, floor));
        target = std::clamp(std::max(target, floor), 0.0, 1.0);
    }
    const double hue = hsl_of(hue_source).hue_degrees;
    const double saturation = text_saturation_for(hue_source);
    Color result = hsl_with_luminance(target, hue, saturation);
    // Rounding to 8 bits can land a hair under the floor: step outward.
    Hsl nudged = hsl_of(result);
    nudged.hue_degrees = hue;
    nudged.saturation = saturation;
    for (std::int32_t step = 0; step < 32 && detail::contrast_ratio(result, ground) < text_contrast_floor; ++step) {
        nudged.lightness = dark_text ? std::max(0.0, nudged.lightness - 0.004) : std::min(1.0, nudged.lightness + 0.004);
        result = colour_of_hsl(nudged);
    }
    return result;
}

PerceptualPalette derive_perceptual_palette(const PerceptualSeed& seed, bool dark) {
    PerceptualPalette palette{};
    palette.dark = dark;
    palette.seed_accent = seed.accent;
    const Lab seed_lab = lab_of(seed.accent);
    const double hue = hue_of(seed_lab);
    // A neutral seed tints nothing: its hue is noise.
    const double tint_scale = chroma_of(seed_lab) < neutral_seed_chroma ? 0.0 : 1.0;
    const double base = dark ? dark_back_lightness : light_back_lightness;
    const std::array<double, depth_layer_count>& tints = dark ? dark_layer_chroma : light_layer_chroma;
    const double step = seed.elevation_step;
    // Atmospheric order holds for the chroma each ground can reach: a light
    // layer near white cannot hold its whole tint in sRGB (a strong blue or
    // red seed's raised layer falls below the surface's). So each layer's
    // reachable chroma is measured first, and from the front back each is
    // held a recession step below the reachable chroma of the layer in front.
    std::array<double, depth_layer_count> chromas{};
    for (std::size_t layer = 0U; layer < depth_layer_count; ++layer) {
        const double lightness = std::min(1.0, base + step * static_cast<double>(layer));
        chromas[layer] = oklch_of(ground_at(lightness, tints[layer] * tint_scale, hue)).chroma;
    }
    if (tint_scale > 0.0) {
        for (std::size_t layer = depth_layer_count - 2U; layer < depth_layer_count; --layer) {
            // The front ground as it will be built from its (possibly capped)
            // chroma: gamut mapping is not exactly idempotent, so the chroma
            // it reaches is measured again, not assumed.
            const double front_lightness = std::min(1.0, base + step * static_cast<double>(layer + 1U));
            const double front = oklch_of(ground_at(front_lightness, chromas[layer + 1U], hue)).chroma;
            if (front > 0.002 && layer + 1U < 3U) {
                chromas[layer] = std::max(0.0, std::min(chromas[layer], front - recession_chroma_step));
            }
            if (layer == 0U) {
                break;
            }
        }
    }
    for (std::size_t layer = 0U; layer < depth_layer_count; ++layer) {
        const double lightness = std::min(1.0, base + step * static_cast<double>(layer));
        const double chroma = chromas[layer];
        const Color rest = ground_at(lightness, chroma, hue);
        const double hover_lightness = lightness + (dark ? hover_dark_lightness : hover_light_lightness);
        const Color hover = ground_at(hover_lightness, chroma + hover_chroma * tint_scale, hue);
        const Color pressed = ground_at(lightness - pressed_steps * step, chroma + pressed_chroma * tint_scale, hue);
        const double selected_lightness = lightness + (dark ? selected_dark_lightness : selected_light_lightness);
        const Color selected = ground_at(selected_lightness, selected_chroma * tint_scale, hue);
        std::array<DepthPlate, depth_state_count>& plates = palette.plates[layer];
        plates[0] = plate_on(rest, seed.accent);
        plates[1] = plate_on(hover, seed.accent);
        plates[2] = plate_on(pressed, seed.accent);
        plates[3] = plate_on(selected, seed.accent);
        plates[4].ground = rest;
        plates[4].ink = text_at_contrast(rest, seed.accent, disabled_contrast);
        plates[4].muted_ink = plates[4].ink;
    }
    // Boundaries and focus reach their gate against every layer's rest.
    std::vector<Color> grounds{};
    grounds.reserve(depth_layer_count);
    for (std::size_t layer = 0U; layer < depth_layer_count; ++layer) {
        grounds.push_back(palette.plates[layer][0].ground);
    }
    const Color boundary_start = text_at_contrast(grounds[0], seed.accent, boundary_target);
    palette.boundary = with_contrast_against(boundary_start, grounds, boundary_target, !dark);
    const double divider_perceived = base + (dark ? divider_lightness : -divider_lightness);
    palette.divider = ground_at(divider_perceived, tints[0] * tint_scale, hue);
    // The reserved gold first (its own contrast decides its text), then
    // the accent, kept apart from it.
    palette.gold = seed.reserved_gold;
    palette.on_gold = comfortable_text_on(palette.gold, palette.gold);
    bool moved = false;
    palette.accent = settle_accent(seed.accent, palette, seed.reserved_hue_margin_degrees, moved);
    palette.accent_moved_off_gold = moved;
    const Lab accent_lab = lab_of(palette.accent);
    const double accent_chroma = chroma_of(accent_lab);
    const double accent_hue = hue_of(accent_lab);
    palette.accent_hover = colour_at(accent_lab.lightness + accent_hover_lightness, accent_chroma, accent_hue);
    palette.accent_pressed = colour_at(accent_lab.lightness + accent_pressed_lightness, accent_chroma, accent_hue);
    palette.on_accent = comfortable_text_on(palette.accent, palette.accent);
    // The accent's text holds on its hot and pressed faces too: the faces
    // move toward the accent's own lightness until it does.
    const std::vector<Color> on_accent{palette.on_accent};
    const bool on_accent_light = detail::relative_luminance(palette.on_accent) > detail::relative_luminance(palette.accent);
    palette.accent_hover = with_contrast_against(palette.accent_hover, on_accent, text_contrast_floor, on_accent_light);
    palette.accent_pressed = with_contrast_against(palette.accent_pressed, on_accent, text_contrast_floor, on_accent_light);
    palette.focus = with_contrast_against(palette.accent, grounds, boundary_target, !dark);
    palette.accent_edge = with_contrast_against(palette.accent, grounds, boundary_target, !dark);
    palette.accent_hover_edge = with_contrast_against(palette.accent_hover, grounds, boundary_target, !dark);
    palette.accent_pressed_edge = with_contrast_against(palette.accent_pressed, grounds, boundary_target, !dark);
    palette.gold_edge = with_contrast_against(palette.gold, grounds, boundary_target, !dark);
    const std::vector<Color> raised{palette.plates[2][0].ground};
    palette.link = with_contrast_against(palette.accent, raised, link_target, !dark);
    return palette;
}

void check_perceptual_relations(const PerceptualPalette& palette, std::vector<RelationRow>& rows) {
    const bool dark = palette.dark;
    // Depth order and steps between resting layers. In light the top layer
    // may reach white and stop: a shadow then carries the step.
    for (std::size_t layer = 1U; layer < depth_layer_count; ++layer) {
        const double lower = perceived_lightness(palette.plates[layer - 1U][0].ground);
        const double upper = perceived_lightness(palette.plates[layer][0].ground);
        const double rise = upper - lower;
        std::string subject(layer_name(layer - 1U));
        subject.append(" < ");
        subject.append(layer_name(layer));
        const bool at_white = !dark && upper >= 0.999;
        add_row(rows, "depth-order", RelationKind::order, dark, subject, rise, at_white ? 0.0 : 1e-6, 1.0);
        if (!at_white) {
            add_row(rows, "depth-step", RelationKind::step, dark, subject, rise, step_minimum, step_maximum);
        }
        // Atmospheric order: the layer behind is the greyer, unless the
        // seed is neutral and tints nothing.
        const double behind = oklch_of(palette.plates[layer - 1U][0].ground).chroma;
        const double front = oklch_of(palette.plates[layer][0].ground).chroma;
        std::string greyer(layer_name(layer - 1U));
        greyer.append(" grayer than ");
        greyer.append(layer_name(layer));
        const bool tinted = front > 0.002;
        if (tinted && layer < 3U) {
            add_row(rows, "depth-recede", RelationKind::order, dark, greyer, front - behind,
                    recession_chroma_step * 0.5, 1.0);
        }
    }
    for (std::size_t layer = 0U; layer < depth_layer_count; ++layer) {
        for (std::size_t state = 0U; state + 1U < depth_state_count; ++state) {
            const DepthPlate& plate = palette.plates[layer][state];
            add_row(rows, "text-on-layers", RelationKind::contrast, dark, plate_subject("ink", layer, state),
                    detail::contrast_ratio(plate.ink, plate.ground), text_contrast_floor, 21.0);
            add_row(rows, "muted-on-layers", RelationKind::contrast, dark, plate_subject("muted ink", layer, state),
                    detail::contrast_ratio(plate.muted_ink, plate.ground), text_contrast_floor, 21.0);
        }
        const DepthPlate& rest = palette.plates[layer][0];
        if (!dark) {
            add_row(rows, "comfort", RelationKind::contrast, dark, plate_subject("ink", layer, 0U),
                    detail::contrast_ratio(rest.ink, rest.ground), comfort_minimum, 21.0);
        } else {
            // No brighter than green on black, unless the floor needs it.
            const double floor = text_contrast_floor * (detail::relative_luminance(rest.ground) + 0.05) - 0.05;
            const double limit = std::max(dark_ground_text_luminance_limit, floor) + luminance_limit_slack;
            add_row(rows, "green-on-black", RelationKind::limit, dark, plate_subject("ink luminance", layer, 0U),
                    detail::relative_luminance(rest.ink), 0.0, limit);
        }
        add_row(rows, "quiet-hover", RelationKind::near, dark, plate_subject("hover vs rest", layer, 1U),
                distance_of(palette.plates[layer][1].ground, rest.ground), hover_distance_minimum,
                hover_distance_maximum);
        add_row(rows, "pressed-deeper", RelationKind::order, dark, plate_subject("rest - pressed", layer, 2U),
                perceived_lightness(rest.ground) - perceived_lightness(palette.plates[layer][2].ground), 1e-6, 1.0);
        add_row(rows, "boundary", RelationKind::contrast, dark, plate_subject("boundary", layer, 0U),
                detail::contrast_ratio(palette.boundary, rest.ground), boundary_contrast_floor, 21.0);
        add_row(rows, "focus", RelationKind::contrast, dark, plate_subject("focus", layer, 0U),
                detail::contrast_ratio(palette.focus, rest.ground), boundary_contrast_floor, 21.0);
        add_row(rows, "accent-edge", RelationKind::contrast, dark, plate_subject("accent edge", layer, 0U),
                detail::contrast_ratio(palette.accent_edge, rest.ground), boundary_contrast_floor, 21.0);
        add_row(rows, "accent-edge", RelationKind::contrast, dark, plate_subject("accent:hover edge", layer, 0U),
                detail::contrast_ratio(palette.accent_hover_edge, rest.ground), boundary_contrast_floor, 21.0);
        add_row(rows, "accent-edge", RelationKind::contrast, dark, plate_subject("accent:pressed edge", layer, 0U),
                detail::contrast_ratio(palette.accent_pressed_edge, rest.ground), boundary_contrast_floor, 21.0);
        add_row(rows, "gold-edge", RelationKind::contrast, dark, plate_subject("gold edge", layer, 0U),
                detail::contrast_ratio(palette.gold_edge, rest.ground), boundary_contrast_floor, 21.0);
    }
    // A focused filled control's ring is its text, 3:1 on each of its faces.
    add_row(rows, "focus-on-accent", RelationKind::contrast, dark, "on-accent ring on accent",
            detail::contrast_ratio(palette.on_accent, palette.accent), boundary_contrast_floor, 21.0);
    add_row(rows, "focus-on-accent", RelationKind::contrast, dark, "on-accent ring on accent:hover",
            detail::contrast_ratio(palette.on_accent, palette.accent_hover), boundary_contrast_floor, 21.0);
    add_row(rows, "focus-on-accent", RelationKind::contrast, dark, "on-accent ring on accent:pressed",
            detail::contrast_ratio(palette.on_accent, palette.accent_pressed), boundary_contrast_floor, 21.0);
    add_row(rows, "focus-on-gold", RelationKind::contrast, dark, "on-gold ring on gold",
            detail::contrast_ratio(palette.on_gold, palette.gold), boundary_contrast_floor, 21.0);
    add_row(rows, "accent-text", RelationKind::contrast, dark, "on-accent on accent",
            detail::contrast_ratio(palette.on_accent, palette.accent), text_contrast_floor, 21.0);
    add_row(rows, "accent-text", RelationKind::contrast, dark, "on-accent on accent:hover",
            detail::contrast_ratio(palette.on_accent, palette.accent_hover), text_contrast_floor, 21.0);
    add_row(rows, "accent-text", RelationKind::contrast, dark, "on-accent on accent:pressed",
            detail::contrast_ratio(palette.on_accent, palette.accent_pressed), text_contrast_floor, 21.0);
    add_row(rows, "gold-text", RelationKind::contrast, dark, "on-gold on gold",
            detail::contrast_ratio(palette.on_gold, palette.gold), text_contrast_floor, 21.0);
    add_row(rows, "link-text", RelationKind::contrast, dark, "link on raised:rest",
            detail::contrast_ratio(palette.link, palette.plates[2][0].ground), text_contrast_floor, 21.0);
    // Apart from the gold: by hue, or by distance when the hues meet.
    const double hues = hue_distance(hue_of(lab_of(palette.accent)), hue_of(lab_of(palette.gold)));
    const double apart = distance_of(palette.accent, palette.gold) >= reserved_distance_apart ? 180.0 : hues;
    add_row(rows, "accent-apart", RelationKind::distinct, dark, "accent vs resolved gold (hue degrees)", apart,
            1.0, 180.0);
}

OklchColour oklch_of(Color colour) noexcept {
    const Lab lab = lab_of(colour);
    OklchColour result{};
    result.lightness = lab.lightness;
    result.chroma = chroma_of(lab);
    result.hue_degrees = hue_of(lab);
    return result;
}

Color colour_from_oklch(const OklchColour& colour) noexcept {
    const Color result = colour_at(std::clamp(colour.lightness, 0.0, 1.0), std::max(0.0, colour.chroma),
                                   colour.hue_degrees);
    return result;
}

Color mix_in_oklab(Color first, Color second, double amount) noexcept {
    const Lab one = lab_of(first);
    const Lab two = lab_of(second);
    const double share = std::clamp(amount, 0.0, 1.0);
    Lab mixed{};
    mixed.lightness = one.lightness + (two.lightness - one.lightness) * share;
    mixed.a = one.a + (two.a - one.a) * share;
    mixed.b = one.b + (two.b - one.b) * share;
    const Color result = colour_at(std::clamp(mixed.lightness, 0.0, 1.0), chroma_of(mixed), hue_of(mixed));
    return result;
}

Color with_contrast(Color colour, Color against, double ratio, bool darken) noexcept {
    // One ground, borrowed: no storage to allocate in a noexcept function.
    const Color result = with_contrast_against(colour, std::span<const Color>(&against, 1U), ratio, darken);
    return result;
}

std::string colour_hex(Color colour) {
    std::array<char, 8> text{};
    // Seven characters and the terminator always fit: nothing is cut.
    static_cast<void>(
        std::snprintf(text.data(), text.size(), "#%02x%02x%02x", colour.red, colour.green, colour.blue));
    const std::string result(text.data());
    return result;
}

std::string perceptual_depth_report(const PerceptualPalette& light, const PerceptualPalette& dark,
                                    const std::vector<RelationRow>& rows) {
    std::string report;
    report.reserve(8192U);
    const PerceptualPalette* const palettes[2] = {&light, &dark};
    for (const PerceptualPalette* const palette : palettes) {
        report.append("== ");
        report.append(scheme_name((*palette).dark));
        report.append(" ==\nlayer     ground   Y^.55   step    ink      contrast  muted    contrast\n");
        double previous = 0.0;
        for (std::size_t layer = 0U; layer < depth_layer_count; ++layer) {
            const DepthPlate& plate = (*palette).plates[layer][0];
            const double lightness = perceived_lightness(plate.ground);
            std::array<char, 160> line{};
            // A report line: snprintf terminates what it cuts, and a cut line
            // is harmless in a report, so the count is not read.
            static_cast<void>(std::snprintf(
                line.data(), line.size(), "%-9s %s  %.3f  %+.3f  %s  %5.2f     %s  %5.2f\n", layer_name(layer),
                colour_hex(plate.ground).c_str(), lightness, layer == 0U ? 0.0 : lightness - previous,
                colour_hex(plate.ink).c_str(), detail::contrast_ratio(plate.ink, plate.ground),
                colour_hex(plate.muted_ink).c_str(), detail::contrast_ratio(plate.muted_ink, plate.ground)));
            report.append(line.data());
            previous = lightness;
        }
        std::array<char, 256> line{};
        // As above: a cut report line is harmless, so the count is not read.
        static_cast<void>(std::snprintf(
            line.data(), line.size(), "accent %s (seed %s%s), on-accent %s; gold %s, on-gold %s; boundary %s; focus %s; link %s\n",
            colour_hex((*palette).accent).c_str(), colour_hex((*palette).seed_accent).c_str(),
            (*palette).accent_moved_off_gold ? ", moved off the gold" : "", colour_hex((*palette).on_accent).c_str(),
            colour_hex((*palette).gold).c_str(), colour_hex((*palette).on_gold).c_str(),
            colour_hex((*palette).boundary).c_str(), colour_hex((*palette).focus).c_str(),
            colour_hex((*palette).link).c_str()));
        report.append(line.data());
        report.append("rule             subject                                measured   bounds          verdict\n");
        for (const RelationRow& row : rows) {
            if (row.dark != (*palette).dark) {
                continue;
            }
            std::array<char, 256> entry{};
            // As above: a cut report line is harmless, so the count is not read.
            static_cast<void>(std::snprintf(entry.data(), entry.size(), "%-16s %-38s %8.3f   [%.3f, %.3f]  %s\n",
                                            row.rule.c_str(), row.subject.c_str(), row.measured, row.minimum,
                                            row.maximum, row.verdict == RelationVerdict::pass ? "ok" : "BROKEN"));
            report.append(entry.data());
        }
        report.push_back('\n');
    }
    return report;
}

} // namespace gui_forms
