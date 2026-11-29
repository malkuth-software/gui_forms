#include "candy_sheets.hpp"

#include "../contrast/theme_contrast.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::detail {

namespace {

constexpr int bisection_steps = 48;
// The highest concentration the solver tries: far past any wash here.
constexpr double concentration_limit = 12.0;
// The least transmittance a channel is given, so a dye with a channel at
// zero still has a finite concentration for every strength.
constexpr double transmittance_floor = 0.001;
// How much dye water carries before it reads as paint: a wash's chroma is
// at most this share of its strength, and never above the wash ceiling;
// the purer pigment of the active piece goes to its own ceiling.
constexpr double chroma_per_strength = 0.4;
constexpr double wash_chroma_ceiling = 0.06;
constexpr double vivid_chroma_gain = 1.6;
constexpr double vivid_chroma_ceiling = 0.10;
// Atmospheric order: the back layers' washes are greyer.
constexpr double back_greyness = 0.6;
// Measured strengths (OKLab lightness below paper), the reference at tint
// strength 0.5.
constexpr double back_top_strength = 0.05;
constexpr double back_mid_strength = 0.025;
constexpr double card_top_strength = 0.06;
constexpr double card_mid_strength = 0.035;
// Candidate 3's wells, measured as strengths: the valley floor where text
// sits (#eee8f8, about 0.05 below paper), its deep lower right (#e2d8f4,
// about 0.10), and the rim relief's deepest shaded step (#a492ce, about
// 0.30). The rim's lit step is paper.
constexpr double well_top_strength = 0.05;
constexpr double well_deep_strength = 0.10;
constexpr double rim_shade_strength = 0.30;
constexpr double body_top_strength = 0.015;
constexpr double body_foot_strength = 0.06;
constexpr double hover_top_strength = 0.04;
constexpr double hover_foot_strength = 0.10;
constexpr double pressed_strength = 0.14;
constexpr double inner_shade_strength = 0.20;
constexpr double vivid_top_strength = 0.17;
constexpr double vivid_mid_strength = 0.22;
constexpr double vivid_foot_strength = 0.12;
constexpr double band_light_strength = 0.12;
constexpr double band_mid_strength = 0.26;
constexpr double band_deep_strength = 0.50;
constexpr double hover_row_strength = 0.07;
constexpr double row_strength = 0.15;
constexpr double disabled_strength = 0.04;
// Frames start from a wash this deep and darken to their gate.
constexpr double frame_strength = 0.38;
constexpr double hot_frame_strength = 0.45;
// Gate targets with a margin over 8-bit rounding.
constexpr double text_target = 4.6;
constexpr double edge_target = 3.15;
constexpr double disabled_contrast = 2.4;
// The inner shade's alpha over the face.
constexpr unsigned inner_shade_alpha = 0x70U;
// The rim relief on wells: sunk, an 8-point band, 0.7 of the law's full
// strength (candidate 3 keeps candidate 1's shelves).
constexpr std::string_view rim_relief = "sunk 8px 0.7";
// The keys' gloss (surface-finish, 0 to 1).
constexpr std::string_view key_gloss = "0.55";
// Candidate 3's key ring, the soft green lamp, and the neutral shade of its
// shadows.
constexpr Color candy_lamp = Color::rgba(0x48, 0xaa, 0x32);
constexpr Color candy_shade = Color::rgba(0x16, 0x1c, 0x24);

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
    const std::uint8_t result = static_cast<std::uint8_t>(std::lround(std::clamp(encoded, 0.0, 1.0) * 255.0));
    return result;
}

// The dye's transmittance per linear channel: the accent itself as the
// full-strength (concentration 1) wash over white paper.
struct Dye final {
    std::array<double, 3> transmittance{};
};

Dye dye_of(Color accent) noexcept {
    Dye result{};
    result.transmittance[0] = std::max(transmittance_floor, linear_channel(accent.red));
    result.transmittance[1] = std::max(transmittance_floor, linear_channel(accent.green));
    result.transmittance[2] = std::max(transmittance_floor, linear_channel(accent.blue));
    return result;
}

Color dye_at(const Dye& dye, double concentration) noexcept {
    const Color result = Color::rgba(channel_byte(encoded_channel(std::pow(dye.transmittance[0], concentration))),
                                     channel_byte(encoded_channel(std::pow(dye.transmittance[1], concentration))),
                                     channel_byte(encoded_channel(std::pow(dye.transmittance[2], concentration))));
    return result;
}

// The dye washed over paper so that it darkens the paper by `strength`
// (OKLab lightness), its chroma held to a wash's (or, `vivid`, the purer
// pigment's) ceiling and scaled by `greyness`.
Color wash(const Dye& dye, double strength, bool vivid, double greyness) noexcept {
    double low = 0.0;
    double high = concentration_limit;
    for (int step = 0; step < bisection_steps; ++step) {
        const double middle = (low + high) * 0.5;
        if (1.0 - oklch_of(dye_at(dye, middle)).lightness < strength) {
            low = middle;
        } else {
            high = middle;
        }
    }
    OklchColour colour = oklch_of(dye_at(dye, high));
    const double ceiling = vivid ? std::min(colour.chroma * vivid_chroma_gain, vivid_chroma_ceiling)
                                 : std::min(std::min(colour.chroma, chroma_per_strength * strength), wash_chroma_ceiling);
    colour.chroma = ceiling * greyness;
    const Color result = colour_from_oklch(colour);
    return result;
}

bool lighter(Color first, Color second) noexcept {
    const bool result = relative_luminance(first) > relative_luminance(second);
    return result;
}

// Text held at 4.5:1 on every surface of `grounds`: chosen on the darkest
// and moved until each holds.
Color text_on(const std::vector<Color>& grounds, Color hue_source) noexcept {
    Color darkest = grounds.front();
    for (const Color ground : grounds) {
        if (relative_luminance(ground) < relative_luminance(darkest)) darkest = ground;
    }
    Color result = comfortable_text_on(darkest, hue_source);
    const bool light_text = lighter(result, darkest);
    for (const Color ground : grounds) result = with_contrast(result, ground, text_target, !light_text);
    return result;
}

// An edge held at 3:1 against every colour of `grounds`.
Color edge_on(Color start, const std::vector<Color>& grounds) noexcept {
    Color result = start;
    for (const Color ground : grounds) result = with_contrast(result, ground, edge_target, true);
    return result;
}

void add_row(std::vector<RelationRow>& rows, const char* rule, RelationKind kind, std::string subject,
             double measured, double minimum, double maximum) {
    RelationRow row{};
    row.rule = rule;
    row.kind = kind;
    row.dark = false;
    row.subject = std::move(subject);
    row.measured = measured;
    row.minimum = minimum;
    row.maximum = maximum;
    row.verdict = measured >= minimum && measured <= maximum ? RelationVerdict::pass : RelationVerdict::fail;
    rows.push_back(std::move(row));
}

void open_rule(std::string& sheet, std::string_view selector) {
    sheet.append(selector);
    sheet.append(" {\n");
}

void declare(std::string& sheet, std::string_view property, std::string_view value) {
    sheet.append("  ");
    sheet.append(property);
    sheet.append(": ");
    sheet.append(value);
    sheet.append(";\n");
}

void declare_colour(std::string& sheet, std::string_view property, Color colour) {
    declare(sheet, property, colour_hex(colour));
}

void declare_border(std::string& sheet, Color colour) {
    std::string value("1px solid ");
    value.append(colour_hex(colour));
    declare(sheet, "border", value);
}

void declare_text(std::string& sheet, Color ink, Color muted) {
    declare_colour(sheet, "color", ink);
    declare_colour(sheet, "muted-color", muted);
    declare_colour(sheet, "glyph-color", ink);
}

void close_rule(std::string& sheet) {
    sheet.append("}\n");
}

// `linear-gradient(<direction>, a, b <at>, c)`.
std::string graded(std::string_view direction, Color first, Color second, std::string_view at, Color last) {
    std::string value("linear-gradient(");
    value.append(direction);
    value.append(", ");
    value.append(colour_hex(first));
    value.append(", ");
    value.append(colour_hex(second));
    value.push_back(' ');
    value.append(at);
    value.append(", ");
    value.append(colour_hex(last));
    value.push_back(')');
    return value;
}

std::string two_stop(std::string_view direction, Color first, Color last) {
    std::string value("linear-gradient(");
    value.append(direction);
    value.append(", ");
    value.append(colour_hex(first));
    value.append(", ");
    value.append(colour_hex(last));
    value.push_back(')');
    return value;
}

std::string inner_shade(const CandyPalette& palette, std::string_view geometry) {
    char alpha[4]{};
    std::snprintf(alpha, sizeof(alpha), "%02x", inner_shade_alpha);
    std::string value(geometry);
    value.push_back(' ');
    value.append(colour_hex(palette.inner_shade));
    value.append(alpha);
    return value;
}

// `#rrggbbaa`.
std::string hex_alpha(Color colour, std::string_view alpha) {
    std::string value = colour_hex(colour);
    value.append(alpha);
    return value;
}

std::string joined(const std::string& first, const std::string& second) {
    std::string value(first);
    value.append(", ");
    value.append(second);
    return value;
}

// A shadow or light of `colour` at `alpha` (two hexadecimal digits).
std::string lit(Color colour, std::string_view geometry, std::string_view alpha) {
    std::string value(geometry);
    value.push_back(' ');
    value.append(hex_alpha(colour, alpha));
    return value;
}

// A well's wash: pale at the upper left where its content sits, holding
// there a third of the way, then deepening toward the empty lower right
// (candidate 3's 150-degree diagonal).
std::string well_wash(const CandyPalette& palette) {
    const std::string value = graded("150deg", palette.well_top, palette.well_top, "35%", palette.well_deep);
    return value;
}

// A key's outline hint, candidate 3's soft lamp ring: one-unit lines in the
// lamp, brightest on the edges toward the light (top and left), then the
// catch light along the top inside it.
std::string key_rings(const CandyPalette& palette) {
    std::string value = hex_alpha(palette.lamp, "4d");
    value.push_back(' ');
    value.append(hex_alpha(palette.lamp, "29"));
    value.push_back(' ');
    value.append(hex_alpha(palette.lamp, "1a"));
    value.push_back(' ');
    value.append(hex_alpha(palette.lamp, "4d"));
    // One ring only: the gloss (surface-finish) adds its own white shine
    // keyline, and a material holds at most eight lines.
    return value;
}

// A key's light and shadow: its edge lit from inside in the lamp (the
// bezel's edge lighting, approximated: the engine cannot layer the bezel
// bake over a glossy face on one part), the inner shade along its foot,
// and the contact and soft shadows of an object rising from its well.
std::string key_shadows(const CandyPalette& palette, std::string_view edge_light, std::string_view edge_alpha) {
    std::string value = lit(palette.lamp, edge_light, edge_alpha);
    value = joined(value, inner_shade(palette, "inset 0 -2px 3px"));
    value = joined(value, lit(palette.shade, "0 1px 1px", "1f"));
    value = joined(value, lit(palette.shade, "0 5px 12px -6px", "47"));
    return value;
}

// The lamp's glow round a key, faint at rest and waking when hot.
std::string key_glow(const CandyPalette& palette, std::string_view alpha, std::string_view reach) {
    std::string value = hex_alpha(palette.lamp, alpha);
    value.push_back(' ');
    value.append(reach);
    return value;
}

} // namespace

CandyPalette derive_candy_palette(const CandySeed& seed) {
    CandyPalette palette{};
    PerceptualSeed perceptual{};
    perceptual.accent = seed.accent;
    palette.text = derive_perceptual_palette(perceptual, false);
    // The dye is the accent as the derivation settled it (apart from the
    // reserved gold); tint strength scales every wash.
    const Dye dye = dye_of(palette.text.accent);
    const double scale = 0.5 + std::clamp(seed.tint_strength, 0.0, 1.0);
    palette.paper = Color::rgba(255, 255, 255);
    palette.back_top = wash(dye, back_top_strength * scale, false, back_greyness);
    palette.back_mid = wash(dye, back_mid_strength * scale, false, back_greyness);
    palette.card_top = wash(dye, card_top_strength * scale, false, 1.0);
    palette.card_mid = wash(dye, card_mid_strength * scale, false, 1.0);
    palette.well_top = wash(dye, well_top_strength * scale, false, 1.0);
    palette.well_deep = wash(dye, well_deep_strength * scale, false, 1.0);
    palette.rim_shade = wash(dye, rim_shade_strength * scale, false, 1.0);
    palette.rim_light = palette.paper;
    palette.lamp = candy_lamp;
    palette.shade = candy_shade;
    palette.body_top = wash(dye, body_top_strength * scale, false, 1.0);
    palette.body_foot = wash(dye, body_foot_strength * scale, false, 1.0);
    palette.hover_top = wash(dye, hover_top_strength * scale, false, 1.0);
    palette.hover_foot = wash(dye, hover_foot_strength * scale, false, 1.0);
    palette.pressed = wash(dye, pressed_strength * scale, false, 1.0);
    palette.inner_shade = wash(dye, inner_shade_strength * scale, false, 1.0);
    palette.vivid_top = wash(dye, vivid_top_strength * scale, true, 1.0);
    palette.vivid_mid = wash(dye, vivid_mid_strength * scale, true, 1.0);
    palette.vivid_foot = wash(dye, vivid_foot_strength * scale, true, 1.0);
    palette.band_light = wash(dye, band_light_strength * scale, false, 1.0);
    palette.band_mid = wash(dye, band_mid_strength * scale, false, 1.0);
    palette.band_deep = wash(dye, band_deep_strength * scale, false, 1.0);
    palette.hover_row = wash(dye, hover_row_strength * scale, false, 1.0);
    palette.row = wash(dye, row_strength * scale, false, 1.0);
    palette.disabled_face = wash(dye, disabled_strength * scale, false, back_greyness);
    // Edges at their gate against every back wash a control may sit on.
    const std::vector<Color> backs{palette.paper,    palette.back_top,  palette.back_mid,
                                   palette.card_top, palette.well_top, palette.well_deep};
    palette.frame = edge_on(wash(dye, frame_strength, false, 1.0), backs);
    palette.hot_frame = edge_on(wash(dye, hot_frame_strength, false, 1.0), backs);
    palette.vivid_rim = edge_on(wash(dye, hot_frame_strength, true, 1.0), backs);
    palette.disabled_frame = wash(dye, frame_strength * 0.6, false, back_greyness);
    // Text held on every surface it sits on.
    const std::vector<Color> light_grounds{palette.paper,     palette.back_top,   palette.card_top,
                                           palette.body_foot, palette.hover_foot, palette.pressed,
                                           palette.hover_row, palette.well_top,   palette.well_deep};
    palette.ink = text_on(light_grounds, seed.accent);
    palette.muted_ink = palette.ink;
    const std::vector<Color> vivid_grounds{palette.vivid_top, palette.vivid_mid, palette.vivid_foot};
    palette.vivid_ink = text_on(vivid_grounds, seed.accent);
    const std::vector<Color> band_grounds{palette.band_light, palette.band_mid};
    palette.band_ink = text_on(band_grounds, seed.accent);
    const std::vector<Color> row_grounds{palette.row};
    palette.row_ink = text_on(row_grounds, seed.accent);
    // A group's heading in the deep wash's colour, held as text on paper.
    palette.group_text = with_contrast(palette.band_deep, palette.paper, text_target, true);
    palette.disabled_ink = with_contrast(palette.disabled_frame, palette.disabled_face, disabled_contrast, true);
    return palette;
}

void check_candy_relations(const CandyPalette& palette, std::vector<RelationRow>& rows) {
    const std::array<Color, 6> backs{palette.paper,    palette.back_top, palette.back_mid,
                                     palette.card_top, palette.well_top, palette.well_deep};
    const std::array<const char*, 6> back_names{"paper", "back top", "back middle", "card top", "well top", "well deep"};
    for (std::size_t index = 0U; index < backs.size(); ++index) {
        std::string subject("frame on ");
        subject.append(back_names[index]);
        add_row(rows, "frame", RelationKind::contrast, subject, contrast_ratio(palette.frame, backs[index]),
                boundary_contrast_floor, 21.0);
        std::string hot("hot frame on ");
        hot.append(back_names[index]);
        add_row(rows, "frame", RelationKind::contrast, hot, contrast_ratio(palette.hot_frame, backs[index]),
                boundary_contrast_floor, 21.0);
    }
    const std::array<Color, 10> grounds{palette.paper,      palette.back_top, palette.card_top,  palette.body_top,
                                        palette.body_foot,  palette.hover_foot, palette.pressed, palette.hover_row,
                                        palette.well_top,   palette.well_deep};
    const std::array<const char*, 10> names{"paper",     "back top",   "card top", "body top", "body foot",
                                            "hover foot", "pressed",   "hot row",  "well top", "well deep"};
    for (std::size_t index = 0U; index < grounds.size(); ++index) {
        std::string subject("ink on ");
        subject.append(names[index]);
        add_row(rows, "text-on-washes", RelationKind::contrast, subject, contrast_ratio(palette.ink, grounds[index]),
                text_contrast_floor, 21.0);
    }
    add_row(rows, "text-on-vivid", RelationKind::contrast, "vivid ink on vivid top",
            contrast_ratio(palette.vivid_ink, palette.vivid_top), text_contrast_floor, 21.0);
    add_row(rows, "text-on-vivid", RelationKind::contrast, "vivid ink on vivid middle",
            contrast_ratio(palette.vivid_ink, palette.vivid_mid), text_contrast_floor, 21.0);
    add_row(rows, "text-on-band", RelationKind::contrast, "band ink on band light",
            contrast_ratio(palette.band_ink, palette.band_light), text_contrast_floor, 21.0);
    add_row(rows, "text-on-band", RelationKind::contrast, "band ink on band middle",
            contrast_ratio(palette.band_ink, palette.band_mid), text_contrast_floor, 21.0);
    add_row(rows, "text-on-row", RelationKind::contrast, "row ink on selected row",
            contrast_ratio(palette.row_ink, palette.row), text_contrast_floor, 21.0);
    add_row(rows, "group-text", RelationKind::contrast, "group heading on paper",
            contrast_ratio(palette.group_text, palette.paper), text_contrast_floor, 21.0);
    add_row(rows, "focus", RelationKind::contrast, "focus on paper", contrast_ratio(palette.text.focus, palette.paper),
            boundary_contrast_floor, 21.0);
    add_row(rows, "focus", RelationKind::contrast, "focus on back top",
            contrast_ratio(palette.text.focus, palette.back_top), boundary_contrast_floor, 21.0);
    add_row(rows, "focus", RelationKind::contrast, "focus on well deep",
            contrast_ratio(palette.text.focus, palette.well_deep), boundary_contrast_floor, 21.0);
    // Wells deepen monotonically: the window's wash is the lightest, the
    // valley floor a step deeper, its empty corner deeper still (owner:
    // "the valleys should not be lighter than the shelf above").
    add_row(rows, "well-depth", RelationKind::order, "well top no lighter than the window",
            perceived_lightness(palette.back_mid) - perceived_lightness(palette.well_top), 0.0, 1.0);
    add_row(rows, "well-depth", RelationKind::order, "well deep no lighter than well top",
            perceived_lightness(palette.well_top) - perceived_lightness(palette.well_deep), 0.0, 1.0);
    const double apart = palette.vivid_mid == palette.text.gold ? 0.0 : 1.0;
    add_row(rows, "accent-apart", RelationKind::distinct, "the active piece is not the reserved gold", apart, 1.0, 1.0);
}

std::string candy_floor_sheet(const CandyPalette& palette) {
    std::string sheet;
    sheet.reserve(12288U);
    sheet.append("/* candy: one dye washed over paper, its wells deepening toward lavender (candy_sheets.hpp). */\n\n");
    std::string outline("1px ");
    outline.append(colour_hex(palette.text.focus));
    open_rule(sheet, "*");
    declare_text(sheet, palette.ink, palette.muted_ink);
    declare_colour(sheet, "outline-color", palette.text.focus);
    declare(sheet, "default-outline", outline);
    close_rule(sheet);
    // The window is the background: the lightest wash, flat, with no frame
    // and no line.
    open_rule(sheet, ":family(window)");
    declare_colour(sheet, "background", palette.back_mid);
    declare(sheet, "border", "1px solid #ffffff00");
    declare(sheet, "border-radius", "0");
    close_rule(sheet);
    // Panels are wells a step deeper in the dye, pale where their content
    // sits and deeper toward the empty lower right. No line: the parts
    // sheet's rim relief draws the rim and its window light fills the void.
    open_rule(sheet, ":family(panel)");
    declare(sheet, "background", well_wash(palette));
    declare(sheet, "border", "1px solid #ffffff00");
    declare(sheet, "border-radius", "6px");
    close_rule(sheet);
    // Cards and notices are wells too; the contrast gate holds their edge
    // at 3:1 against the surface around them, so they keep the frame inside
    // their rim relief.
    open_rule(sheet, ":family(card), :family(notice)");
    declare(sheet, "background", well_wash(palette));
    declare_border(sheet, palette.frame);
    declare(sheet, "border-radius", "6px");
    close_rule(sheet);
    // A tooltip is an object that rises from its well: paper, no hollow
    // under it, its shadow below (candidate 3's sheet).
    std::string rising = lit(palette.paper, "inset 0 1px 0", "e6");
    rising = joined(rising, lit(palette.shade, "0 1px 1px", "1a"));
    rising = joined(rising, lit(palette.shade, "0 12px 26px -12px", "52"));
    open_rule(sheet, ":family(tool-tip)");
    declare_colour(sheet, "background", palette.paper);
    declare(sheet, "color", "#000000");
    declare_border(sheet, palette.frame);
    declare(sheet, "border-radius", "3px");
    declare(sheet, "box-shadow", rising);
    close_rule(sheet);
    open_rule(sheet,
              ":family(window):state(selected), :family(panel):state(selected), :family(card):state(selected), "
              ":family(notice):state(selected), :family(tool-tip):state(selected)");
    declare_colour(sheet, "background", palette.row);
    declare_text(sheet, palette.row_ink, palette.row_ink);
    declare(sheet, "border-color", colour_hex(palette.text.focus));
    close_rule(sheet);

    // Push buttons: glossy keys rising from their wells, their edge lit in
    // the lamp and their outline a soft lamp ring (candidate 3's key). The
    // edge lighting wakes when hot, as the mockup's lamp does.
    const std::string shade_pressed = inner_shade(palette, "inset 0 1px 3px");
    const std::string resting_light = key_shadows(palette, "inset 0 0 3px", "08");
    const std::string waking_light = key_shadows(palette, "inset 0 0 9px", "17");
    open_rule(sheet, ":family(button)");
    declare(sheet, "background", two_stop("to bottom", palette.body_top, palette.body_foot));
    declare_border(sheet, palette.frame);
    declare(sheet, "border-radius", "4px");
    declare(sheet, "surface-finish", key_gloss);
    declare(sheet, "keylines", key_rings(palette));
    declare(sheet, "box-shadow", resting_light);
    declare(sheet, "glow", key_glow(palette, "0a", "1px"));
    close_rule(sheet);
    open_rule(sheet, ":family(button):hover");
    declare(sheet, "background", two_stop("to bottom", palette.hover_top, palette.hover_foot));
    declare_border(sheet, palette.hot_frame);
    declare(sheet, "border-radius", "4px");
    declare(sheet, "box-shadow", waking_light);
    declare(sheet, "glow", key_glow(palette, "3d", "4px"));
    close_rule(sheet);
    open_rule(sheet, ":family(command-button):hover");
    declare(sheet, "background", two_stop("to bottom", palette.hover_top, palette.hover_foot));
    declare_border(sheet, palette.hot_frame);
    declare(sheet, "border-radius", "4px");
    declare(sheet, "box-shadow", inner_shade(palette, "inset 0 -2px 3px"));
    close_rule(sheet);
    open_rule(sheet, ":family(button):active, :family(button):state(selected), :family(command-button):active");
    declare_colour(sheet, "background", palette.pressed);
    declare_border(sheet, palette.frame);
    declare(sheet, "keylines", "none");
    declare(sheet, "box-shadow", shade_pressed);
    declare(sheet, "glow", "none");
    close_rule(sheet);
    // The active piece: the purer pigment, glossy, in the same lamp ring.
    const std::string vivid = graded("to bottom", palette.vivid_top, palette.vivid_mid, "55%", palette.vivid_foot);
    open_rule(sheet, ":family(accent-button)");
    declare(sheet, "background", vivid);
    declare_border(sheet, palette.vivid_rim);
    declare(sheet, "border-radius", "4px");
    declare(sheet, "surface-finish", key_gloss);
    declare(sheet, "keylines", key_rings(palette));
    declare(sheet, "box-shadow", resting_light);
    declare(sheet, "glow", key_glow(palette, "0a", "1px"));
    declare_text(sheet, palette.vivid_ink, palette.vivid_ink);
    close_rule(sheet);
    open_rule(sheet, ":family(accent-button):hover");
    declare(sheet, "border-color", colour_hex(palette.hot_frame));
    declare(sheet, "box-shadow", waking_light);
    declare(sheet, "glow", key_glow(palette, "3d", "4px"));
    close_rule(sheet);
    open_rule(sheet, ":family(accent-button):active");
    declare_colour(sheet, "background", palette.vivid_mid);
    declare(sheet, "keylines", "none");
    declare(sheet, "box-shadow", shade_pressed);
    declare(sheet, "glow", "none");
    close_rule(sheet);
    open_rule(sheet, ":family(button):state(pending), :family(accent-button):state(pending)");
    declare(sheet, "border-color", "#8a6100");
    close_rule(sheet);
    open_rule(sheet, ":family(button):invalid, :family(accent-button):invalid");
    declare(sheet, "border-color", "#b00000");
    close_rule(sheet);
    open_rule(sheet, ":family(button):disabled, :family(accent-button):disabled");
    declare_colour(sheet, "background", palette.disabled_face);
    declare(sheet, "border-color", colour_hex(palette.disabled_frame));
    declare(sheet, "keylines", "none");
    declare(sheet, "box-shadow", "none");
    declare(sheet, "glow", "none");
    declare(sheet, "surface-finish", "0");
    close_rule(sheet);
    // Toolbar buttons: clear until hot; the active tool is the reserved
    // gold.
    open_rule(sheet, ":family(command-button)");
    declare(sheet, "background", "#ffffff00");
    declare(sheet, "border", "1px solid #ffffff00");
    declare(sheet, "border-radius", "4px");
    close_rule(sheet);
    open_rule(sheet, ":family(command-button):state(selected)");
    declare_colour(sheet, "background", palette.text.gold);
    declare_text(sheet, palette.text.on_gold, palette.text.on_gold);
    declare(sheet, "border-color", colour_hex(palette.text.gold));
    close_rule(sheet);

    // Wells: paper in their frame; the mark in the focus colour.
    open_rule(sheet, ":family(editor), :family(choice)");
    declare_colour(sheet, "background", palette.paper);
    declare_border(sheet, palette.frame);
    declare(sheet, "border-radius", "3px");
    declare_colour(sheet, "glyph-color", palette.text.focus);
    close_rule(sheet);
    open_rule(sheet, ":family(choice):active");
    declare(sheet, "background", two_stop("to bottom", palette.hover_top, palette.hover_foot));
    close_rule(sheet);
    open_rule(sheet, ":family(progress)");
    declare_colour(sheet, "background", palette.paper);
    declare_border(sheet, palette.frame);
    declare(sheet, "border-radius", "3px");
    close_rule(sheet);
    open_rule(sheet,
              ":family(editor):hover, :family(progress):hover, :family(editor):active, :family(progress):active, "
              ":family(choice):hover");
    declare(sheet, "border-color", colour_hex(palette.hot_frame));
    close_rule(sheet);
    open_rule(sheet, ":family(choice):state(pending), :family(editor):state(pending), :family(progress):state(pending)");
    declare(sheet, "background", "#fffbe5");
    declare(sheet, "border-color", "#8a6100");
    close_rule(sheet);
    open_rule(sheet, ":family(choice):invalid, :family(editor):invalid, :family(progress):invalid");
    declare(sheet, "background", "#fff0f0");
    declare(sheet, "border-color", "#b00000");
    close_rule(sheet);
    open_rule(sheet, ":family(choice):disabled, :family(editor):disabled, :family(progress):disabled");
    declare_colour(sheet, "background", palette.disabled_face);
    declare(sheet, "border-color", colour_hex(palette.disabled_frame));
    close_rule(sheet);
    open_rule(sheet, ":family(progress):state(selected)");
    declare(sheet, "background", vivid);
    declare(sheet, "border-color", colour_hex(palette.vivid_rim));
    declare_colour(sheet, "muted-color", palette.vivid_ink);
    close_rule(sheet);
    open_rule(sheet, ":family(progress):state(selected):disabled");
    declare_colour(sheet, "background", palette.disabled_face);
    declare(sheet, "border-color", colour_hex(palette.disabled_frame));
    close_rule(sheet);

    // Rows: a light wash while hot, the row wash while selected or open.
    open_rule(sheet, ":family(menu-item), :family(selection)");
    declare(sheet, "background", "#ffffff00");
    declare(sheet, "border", "1px solid #ffffff00");
    declare(sheet, "border-radius", "3px");
    close_rule(sheet);
    open_rule(sheet, ":family(menu-item):hover, :family(selection):hover");
    declare_colour(sheet, "background", palette.hover_row);
    declare(sheet, "border-color", colour_hex(palette.hot_frame));
    declare_text(sheet, palette.ink, palette.ink);
    close_rule(sheet);
    open_rule(sheet,
              ":family(menu-item):active, :family(menu-item):state(selected), :family(selection):active, "
              ":family(selection):state(selected)");
    declare_colour(sheet, "background", palette.row);
    declare(sheet, "border-color", colour_hex(palette.text.focus));
    declare_text(sheet, palette.row_ink, palette.row_ink);
    close_rule(sheet);
    open_rule(sheet, ":family(menu-item):state(selected):disabled, :family(selection):state(selected):disabled");
    declare_colour(sheet, "background", palette.disabled_face);
    declare(sheet, "border-color", colour_hex(palette.disabled_frame));
    close_rule(sheet);

    open_rule(sheet, ":family(link), :family(visited-link)");
    declare(sheet, "background", "#ffffff00");
    declare(sheet, "border", "1px solid #ffffff00");
    declare(sheet, "border-radius", "0");
    declare_colour(sheet, "color", palette.text.link);
    declare_colour(sheet, "glyph-color", palette.text.link);
    close_rule(sheet);
    open_rule(sheet, ":family(badge)");
    declare(sheet, "background", vivid);
    declare_border(sheet, palette.vivid_rim);
    declare(sheet, "border-radius", "7px");
    declare_text(sheet, palette.vivid_ink, palette.vivid_ink);
    close_rule(sheet);
    open_rule(sheet, ":family(badge):disabled");
    declare_colour(sheet, "background", palette.disabled_face);
    declare(sheet, "border-color", colour_hex(palette.disabled_frame));
    close_rule(sheet);
    open_rule(sheet, ":disabled, :state(selected):disabled");
    declare_text(sheet, palette.disabled_ink, palette.disabled_ink);
    close_rule(sheet);
    return sheet;
}

std::string candy_parts_sheet(const CandyPalette& palette) {
    std::string sheet;
    sheet.reserve(8192U);
    sheet.append("/* candy: parts. Tahoma 8 pt stands as the bundled body face at 11 px. */\n");
    sheet.append("* {\n  font-family: content;\n  font-size: 11px;\n}\n");
    // The menu strip: light under its labels (left), deepening where
    // nothing sits (right), the deep wash a lost edge.
    std::string band("linear-gradient(to right, ");
    band.append(colour_hex(palette.band_light));
    band.append(", ");
    band.append(colour_hex(palette.band_light));
    band.append(" 42%, ");
    band.append(colour_hex(palette.band_mid));
    band.append(" 72%, ");
    band.append(colour_hex(palette.band_deep));
    band.append(")");
    // Where the labels end the light ground breaks into the deeper wash in
    // stucco cells, as a dry-brush edge (the Watercolor title bar's).
    // The material primitive draws stucco; a built-in recipe does not.
    open_rule(sheet, "menu-strip::part(face)");
    declare(sheet, "primitive", "material");
    declare(sheet, "background", band);
    declare(sheet, "gradient-stucco", "3px");
    declare(sheet, "border", "none");
    declare(sheet, "box-shadow", "inset 0 1px 0 #ffffff80");
    close_rule(sheet);
    open_rule(sheet, "menu-strip");
    declare_colour(sheet, "color", palette.band_ink);
    declare_colour(sheet, "glyph-color", palette.band_ink);
    close_rule(sheet);
    open_rule(sheet, "menu-strip::role(divider)");
    declare(sheet, "border", "1px solid #ffffff00");
    close_rule(sheet);
    open_rule(sheet, "menu-strip::part(menu-item):hover, menu-strip::part(menu-item):open");
    declare(sheet, "background", "linear-gradient(to bottom, #ffffff70, #ffffff30)");
    declare(sheet, "border", "1px solid #ffffff90");
    declare(sheet, "border-radius", "3px");
    close_rule(sheet);
    open_rule(sheet, "menu-strip::part(gutter)");
    declare_colour(sheet, "background", palette.back_top);
    close_rule(sheet);
    // Tool and status strips: washes that ease into the content beside
    // them, no lines.
    open_rule(sheet, "tool-strip::part(face), tool-strip-panel::part(face)");
    declare(sheet, "background", two_stop("to bottom", palette.back_top, palette.paper));
    declare(sheet, "border", "none");
    close_rule(sheet);
    open_rule(sheet, "status-strip::part(face)");
    declare(sheet, "background", two_stop("to bottom", palette.paper, palette.back_top));
    declare(sheet, "border", "none");
    close_rule(sheet);
    // Tabs: bodied at rest, the purer pigment when selected.
    open_rule(sheet, "tab-control::part(tab), page-strip::part(tab)");
    declare(sheet, "background", two_stop("to bottom", palette.body_top, palette.body_foot));
    declare_border(sheet, palette.frame);
    declare(sheet, "border-radius", "5px 5px 0 0");
    close_rule(sheet);
    open_rule(sheet, "tab-control::part(tab):hover, page-strip::part(tab):hover");
    declare(sheet, "background", two_stop("to bottom", palette.hover_top, palette.hover_foot));
    declare(sheet, "border-color", colour_hex(palette.hot_frame));
    close_rule(sheet);
    open_rule(sheet, "tab-control::part(tab):state(selected), page-strip::part(tab):state(selected)");
    declare(sheet, "background", graded("to bottom", palette.vivid_top, palette.vivid_mid, "55%", palette.vivid_foot));
    declare(sheet, "border-color", colour_hex(palette.vivid_rim));
    close_rule(sheet);
    // Scroll bars: a faint wash for the track, bodied thumbs.
    open_rule(sheet, "h-scroll-bar::part(track), v-scroll-bar::part(track)");
    declare_colour(sheet, "background", palette.back_mid);
    declare(sheet, "border", "none");
    close_rule(sheet);
    open_rule(sheet, "h-scroll-bar::part(thumb), h-scroll-bar::part(increment-arrow), h-scroll-bar::part(decrement-arrow)");
    declare(sheet, "background", two_stop("to bottom", palette.body_top, palette.body_foot));
    declare_border(sheet, palette.frame);
    declare(sheet, "border-radius", "4px");
    declare(sheet, "keylines", "none");
    close_rule(sheet);
    open_rule(sheet, "v-scroll-bar::part(thumb), v-scroll-bar::part(increment-arrow), v-scroll-bar::part(decrement-arrow)");
    declare(sheet, "background", two_stop("to right", palette.body_top, palette.body_foot));
    declare_border(sheet, palette.frame);
    declare(sheet, "border-radius", "4px");
    declare(sheet, "keylines", "none");
    close_rule(sheet);
    open_rule(sheet, "h-scroll-bar::part(thumb):hover, v-scroll-bar::part(thumb):hover");
    declare(sheet, "background", two_stop("to bottom", palette.hover_top, palette.hover_foot));
    declare(sheet, "border-color", colour_hex(palette.hot_frame));
    close_rule(sheet);
    open_rule(sheet, "h-scroll-bar::part(thumb):active, v-scroll-bar::part(thumb):active");
    declare_colour(sheet, "background", palette.pressed);
    close_rule(sheet);
    open_rule(sheet, "combo-box::part(drop-down), numeric-up-down::part(increment-arrow), "
                     "numeric-up-down::part(decrement-arrow), domain-up-down::part(up-arrow), "
                     "domain-up-down::part(down-arrow)");
    declare(sheet, "background", two_stop("to bottom", palette.body_top, palette.body_foot));
    declare_border(sheet, palette.frame);
    declare(sheet, "border-radius", "3px");
    declare(sheet, "keylines", "none");
    close_rule(sheet);
    open_rule(sheet, "combo-box::part(drop-down):hover, numeric-up-down::part(increment-arrow):hover, "
                     "numeric-up-down::part(decrement-arrow):hover, domain-up-down::part(up-arrow):hover, "
                     "domain-up-down::part(down-arrow):hover");
    declare(sheet, "background", two_stop("to bottom", palette.hover_top, palette.hover_foot));
    declare(sheet, "border-color", colour_hex(palette.hot_frame));
    close_rule(sheet);
    open_rule(sheet, "list-view::part(column-header), tree-list-view::part(column-header), "
                     "data-grid-view::part(column-header), object-view::part(column-header)");
    declare(sheet, "background", two_stop("to bottom", palette.body_top, palette.body_foot));
    close_rule(sheet);
    // A group's heading band: paper under its words, the wash where
    // nothing sits; the heading in the deep wash.
    open_rule(sheet, "list-view::part(group-band), property-list::part(group-header)");
    declare(sheet, "background", graded("to right", palette.paper, palette.paper, "35%", palette.back_top));
    declare(sheet, "border", "none");
    declare_colour(sheet, "color", palette.group_text);
    close_rule(sheet);
    open_rule(sheet, "group-box::part(caption)");
    declare_colour(sheet, "color", palette.group_text);
    close_rule(sheet);
    open_rule(sheet, "splitter::part(face), split-container::part(seam)");
    declare_colour(sheet, "background", palette.back_mid);
    close_rule(sheet);
    open_rule(sheet, "window");
    declare_colour(sheet, "band-lit-color", palette.vivid_rim);
    close_rule(sheet);
    // Wells: the photonic engine's reflected window light, piled up along
    // the lower-right edges, fills each well's empty corner as a second
    // layer over its wash, blended as light (screen). The rim is the
    // dithered bulge law's, sunk, in the dye's steps from paper to the
    // rim's shade. The material primitive draws both.
    std::string lit_well("url(\"bundle:window-light\") right bottom / cover no-repeat, ");
    lit_well.append(well_wash(palette));
    open_rule(sheet, ":family(panel)::role(face), :family(card)::role(face), :family(notice)::role(face)");
    declare(sheet, "primitive", "material");
    declare(sheet, "background", lit_well);
    declare(sheet, "background-blend-mode", "screen, normal");
    declare(sheet, "rim-relief", rim_relief);
    declare_colour(sheet, "rim-shade", palette.rim_shade);
    declare_colour(sheet, "rim-light", palette.rim_light);
    close_rule(sheet);
    // Atmospheric order, checked: the window's wash is greyer than the
    // cards' wells (back_greyness).
    sheet.append("@relations {\n  depth-recede: recede(back, raised, 0.002);\n}\n");
    return sheet;
}

std::string candy_report(const CandySeed& seed, const CandyPalette& palette, const std::vector<RelationRow>& rows) {
    std::string report;
    report.reserve(4096U);
    char line[400]{};
    std::snprintf(line, sizeof(line), "candy: dye %s (accent %s%s), tint %.2f\n",
                  colour_hex(palette.text.accent).c_str(), colour_hex(seed.accent).c_str(),
                  palette.text.accent_moved_off_gold ? ", moved off the gold" : "", seed.tint_strength);
    report.append(line);
    std::snprintf(line, sizeof(line),
                  "back %s > %s > paper; card %s > %s > paper; body %s..%s; hover %s..%s; pressed %s; frame %s; ink %s\n",
                  colour_hex(palette.back_top).c_str(), colour_hex(palette.back_mid).c_str(),
                  colour_hex(palette.card_top).c_str(), colour_hex(palette.card_mid).c_str(),
                  colour_hex(palette.body_top).c_str(), colour_hex(palette.body_foot).c_str(),
                  colour_hex(palette.hover_top).c_str(), colour_hex(palette.hover_foot).c_str(),
                  colour_hex(palette.pressed).c_str(), colour_hex(palette.frame).c_str(),
                  colour_hex(palette.ink).c_str());
    report.append(line);
    std::snprintf(line, sizeof(line), "vivid %s / %s / %s (ink %s); band %s > %s > %s (ink %s); row %s (ink %s)\n",
                  colour_hex(palette.vivid_top).c_str(), colour_hex(palette.vivid_mid).c_str(),
                  colour_hex(palette.vivid_foot).c_str(), colour_hex(palette.vivid_ink).c_str(),
                  colour_hex(palette.band_light).c_str(), colour_hex(palette.band_mid).c_str(),
                  colour_hex(palette.band_deep).c_str(), colour_hex(palette.band_ink).c_str(),
                  colour_hex(palette.row).c_str(), colour_hex(palette.row_ink).c_str());
    report.append(line);
    std::snprintf(line, sizeof(line), "window %s; wells %s > %s, rim %s / %s; lamp %s\n",
                  colour_hex(palette.back_mid).c_str(), colour_hex(palette.well_top).c_str(),
                  colour_hex(palette.well_deep).c_str(), colour_hex(palette.rim_shade).c_str(),
                  colour_hex(palette.rim_light).c_str(), colour_hex(palette.lamp).c_str());
    report.append(line);
    for (const RelationRow& row : rows) {
        std::snprintf(line, sizeof(line), "%-14s %-36s %7.2f  [%.2f, %.2f]  %s\n", row.rule.c_str(), row.subject.c_str(),
                      row.measured, row.minimum, row.maximum, row.verdict == RelationVerdict::pass ? "ok" : "BROKEN");
        report.append(line);
    }
    return report;
}

} // namespace gui_forms::detail
