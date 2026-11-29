#include "candy_sheets.hpp"

#include "../contrast/theme_contrast.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::detail {

namespace {

// The second skin's deep caption chroma: the tinted profiles' reference.
constexpr double reference_chroma = 0.186;
constexpr double chroma_scale_limit = 1.6;
// The neutral profiles' hue: the warm grey of #f4f5eb.
constexpr double neutral_hue = 105.0;
// The hot glow's target hue and how far the accent's hue turns toward it.
constexpr double glow_hue = 150.0;
constexpr double glow_turn_base = 65.0;
constexpr double glow_turn_tint = 65.0;
// The glass: its highlight, and where each half of the split starts and
// ends between the highlight and the accent.
constexpr double glass_highlight_lightness = 0.82;
constexpr double glass_highlight_chroma = 0.085;
constexpr double glass_top_share = 0.45;
constexpr double glass_top_end_share = 0.6;
constexpr double glass_rim_lightness = -0.18;
// Gate targets with a margin over 8-bit rounding.
constexpr double text_target = 4.6;
constexpr double edge_target = 3.15;
constexpr double disabled_contrast = 2.4;

struct Stop final {
    double lightness{};
    double chroma{};
};

constexpr std::array<Stop, 5> face_neutral{{{0.998, 0.010}, {0.955, 0.013}, {0.941, 0.012}, {0.913, 0.012}, {0.890, 0.011}}};
constexpr std::array<Stop, 5> face_tinted{{{0.990, 0.004}, {0.931, 0.018}, {0.912, 0.022}, {0.875, 0.035}, {0.843, 0.046}}};
constexpr std::array<Stop, 5> hot_neutral{{{1.000, 0.000}, {0.976, 0.035}, {0.958, 0.035}, {0.905, 0.050}, {0.865, 0.057}}};
constexpr std::array<Stop, 5> hot_tinted{{{0.990, 0.010}, {0.953, 0.060}, {0.934, 0.060}, {0.891, 0.062}, {0.857, 0.063}}};
constexpr Stop frame_neutral{0.597, 0.008};
constexpr double frame_neutral_hue = 180.0;
constexpr Stop frame_tinted{0.542, 0.139};
constexpr Stop hot_frame_neutral{0.417, 0.130};
constexpr Stop hot_frame_tinted{0.494, 0.079};
constexpr Stop pressed_neutral{0.794, 0.010};
constexpr Stop pressed_tinted{0.727, 0.085};
constexpr Stop back_neutral{0.967, 0.013};
constexpr Stop back_tinted{0.948, 0.012};
constexpr Stop group_neutral{0.953, 0.014};
constexpr Stop group_tinted{0.935, 0.015};
constexpr Stop group_frame_neutral{0.772, 0.009};
constexpr Stop group_frame_tinted{0.704, 0.092};
constexpr Stop disabled_neutral{0.941, 0.012};
constexpr Stop disabled_tinted{0.911, 0.023};

Color oklch(double lightness, double chroma, double hue) noexcept {
    OklchColour value{};
    value.lightness = lightness;
    value.chroma = chroma;
    value.hue_degrees = hue;
    const Color result = colour_from_oklch(value);
    return result;
}

// A neutral stop (at `neutral_hue_degrees`) mixed in OKLab toward the
// tinted stop at the accent's hue, by the tint strength.
Color tinted_stop(const Stop& neutral, double neutral_hue_degrees, const Stop& tinted, double accent_hue,
                  double chroma_scale, double tint) noexcept {
    const Color from = oklch(neutral.lightness, neutral.chroma, neutral_hue_degrees);
    const Color to = oklch(tinted.lightness, tinted.chroma * chroma_scale, accent_hue);
    const Color result = mix_in_oklab(from, to, tint);
    return result;
}

// Both profile ends at one hue (the hot glow's), lightness and chroma
// mixed by the tint strength.
Color glow_stop(const Stop& neutral, const Stop& tinted, double hue, double tint) noexcept {
    const double lightness = neutral.lightness + (tinted.lightness - neutral.lightness) * tint;
    const double chroma = neutral.chroma + (tinted.chroma - neutral.chroma) * tint;
    const Color result = oklch(lightness, chroma, hue);
    return result;
}

double glow_hue_for(double accent_hue, double tint) noexcept {
    double difference = glow_hue - accent_hue;
    while (difference > 180.0) difference -= 360.0;
    while (difference < -180.0) difference += 360.0;
    const double reach = glow_turn_base + glow_turn_tint * tint;
    const double turn = std::clamp(difference, -reach, reach);
    const double result = accent_hue + turn;
    return result;
}

bool lighter(Color first, Color second) noexcept {
    const bool result = relative_luminance(first) > relative_luminance(second);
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

void close_rule(std::string& sheet) {
    sheet.append("}\n");
}

// The push button's five measured stops as a gradient (rows 3, 7, 11, 15
// and 18 of 22), in `direction` (`to bottom`, or `to right` for a vertical
// scroll thumb).
std::string glass_profile(const std::array<Color, 5>& stops, std::string_view direction) {
    constexpr std::array<std::string_view, 5> positions{"14%", "32%", "50%", "68%", "82%"};
    std::string value("linear-gradient(");
    value.append(direction);
    for (std::size_t index = 0U; index < stops.size(); ++index) {
        value.append(", ");
        value.append(colour_hex(stops[index]));
        value.push_back(' ');
        value.append(positions[index]);
    }
    value.push_back(')');
    return value;
}

std::string glass_split(const CandyPalette& palette) {
    std::string value("linear-gradient(to bottom, ");
    value.append(colour_hex(palette.glass_top));
    value.append(", ");
    value.append(colour_hex(palette.glass_top_end));
    value.append(" 48%, ");
    value.append(colour_hex(palette.glass_deep));
    value.append(" 52%, ");
    value.append(colour_hex(palette.glass_deep));
    value.push_back(')');
    return value;
}

std::string flat(Color colour) {
    const std::string result = colour_hex(colour);
    return result;
}

} // namespace

CandyPalette derive_candy_palette(const CandySeed& seed) {
    CandyPalette palette{};
    const double tint = std::clamp(seed.tint_strength, 0.0, 1.0);
    PerceptualSeed perceptual{};
    perceptual.accent = seed.accent;
    palette.text = derive_perceptual_palette(perceptual, false);
    // The accent as the derivation settled it (kept apart from the gold).
    const OklchColour accent = oklch_of(palette.text.accent);
    const double hue = accent.hue_degrees;
    const double scale = std::min(chroma_scale_limit, accent.chroma / reference_chroma);
    palette.back = tinted_stop(back_neutral, neutral_hue, back_tinted, hue, 1.0, tint);
    palette.group = tinted_stop(group_neutral, neutral_hue, group_tinted, hue, 1.0, tint);
    palette.group_frame = tinted_stop(group_frame_neutral, neutral_hue, group_frame_tinted, hue, scale, tint);
    for (std::size_t index = 0U; index < palette.face.size(); ++index) {
        palette.face[index] = tinted_stop(face_neutral[index], neutral_hue, face_tinted[index], hue, scale, tint);
    }
    palette.frame = with_contrast(tinted_stop(frame_neutral, frame_neutral_hue, frame_tinted, hue, scale, tint),
                                  palette.back, edge_target, true);
    const double glow = glow_hue_for(hue, tint);
    for (std::size_t index = 0U; index < palette.hot.size(); ++index) {
        palette.hot[index] = glow_stop(hot_neutral[index], hot_tinted[index], glow, tint);
    }
    palette.hot_frame = with_contrast(glow_stop(hot_frame_neutral, hot_frame_tinted, glow, tint), palette.back,
                                      edge_target, true);
    palette.pressed = tinted_stop(pressed_neutral, neutral_hue, pressed_tinted, hue, scale, tint);
    palette.disabled_face = tinted_stop(disabled_neutral, neutral_hue, disabled_tinted, hue, scale, tint);
    palette.disabled_frame = palette.group_frame;
    // One text colour for the faces: chosen on the darkest of them, the
    // pressed face, and held on every one.
    palette.ink = comfortable_text_on(palette.pressed, seed.accent);
    const std::array<Color, 4> faces{palette.face[0], palette.face[4], palette.hot[4], palette.pressed};
    for (const Color face : faces) palette.ink = with_contrast(palette.ink, face, text_target, true);
    palette.disabled_ink = with_contrast(palette.disabled_frame, palette.disabled_face, disabled_contrast, true);
    // The glass: the accent with its text, the split's halves held to it.
    const Color highlight = oklch(glass_highlight_lightness, std::min(glass_highlight_chroma, accent.chroma), hue);
    Color deep = palette.text.accent;
    palette.glass_ink = comfortable_text_on(deep, seed.accent);
    const bool light_text = lighter(palette.glass_ink, deep);
    deep = with_contrast(deep, palette.glass_ink, text_target, light_text);
    palette.glass_deep = deep;
    palette.glass_top = with_contrast(mix_in_oklab(highlight, deep, glass_top_share), palette.glass_ink,
                                      text_target, light_text);
    palette.glass_top_end = with_contrast(mix_in_oklab(highlight, deep, glass_top_end_share), palette.glass_ink,
                                          text_target, light_text);
    palette.glass_rim = with_contrast(oklch(accent.lightness + glass_rim_lightness, accent.chroma, hue), palette.back,
                                      edge_target, true);
    return palette;
}

void check_candy_relations(const CandyPalette& palette, std::vector<RelationRow>& rows) {
    add_row(rows, "frame", RelationKind::contrast, "push button frame on back",
            contrast_ratio(palette.frame, palette.back), boundary_contrast_floor, 21.0);
    add_row(rows, "frame", RelationKind::contrast, "hot frame on back", contrast_ratio(palette.hot_frame, palette.back),
            boundary_contrast_floor, 21.0);
    add_row(rows, "frame", RelationKind::contrast, "glass rim on back", contrast_ratio(palette.glass_rim, palette.back),
            boundary_contrast_floor, 21.0);
    add_row(rows, "focus", RelationKind::contrast, "focus on back", contrast_ratio(palette.text.focus, palette.back),
            boundary_contrast_floor, 21.0);
    const std::array<Color, 5> faces{palette.face[0], palette.face[4], palette.hot[0], palette.hot[4], palette.pressed};
    const std::array<const char*, 5> names{"ink on face top", "ink on face foot", "ink on hot top", "ink on hot foot",
                                           "ink on pressed"};
    for (std::size_t index = 0U; index < faces.size(); ++index) {
        add_row(rows, "text-on-faces", RelationKind::contrast, names[index], contrast_ratio(palette.ink, faces[index]),
                text_contrast_floor, 21.0);
    }
    add_row(rows, "text-on-glass", RelationKind::contrast, "glass ink on glass top",
            contrast_ratio(palette.glass_ink, palette.glass_top), text_contrast_floor, 21.0);
    add_row(rows, "text-on-glass", RelationKind::contrast, "glass ink on glass top end",
            contrast_ratio(palette.glass_ink, palette.glass_top_end), text_contrast_floor, 21.0);
    add_row(rows, "text-on-glass", RelationKind::contrast, "glass ink on glass deep",
            contrast_ratio(palette.glass_ink, palette.glass_deep), text_contrast_floor, 21.0);
    add_row(rows, "text-on-back", RelationKind::contrast, "ink on back", contrast_ratio(palette.ink, palette.back),
            text_contrast_floor, 21.0);
    const double gold_distance = palette.glass_deep == palette.text.gold ? 0.0 : 1.0;
    add_row(rows, "accent-apart", RelationKind::distinct, "glass is not the reserved gold", gold_distance, 1.0, 1.0);
}

std::string candy_floor_sheet(const CandyPalette& palette) {
    std::string sheet;
    sheet.reserve(12288U);
    sheet.append("/* candy: derived from its accent and tint strength (candy_sheets.hpp). */\n\n");
    std::string outline("1px ");
    outline.append(colour_hex(palette.text.focus));
    open_rule(sheet, "*");
    declare_colour(sheet, "color", palette.ink);
    declare_colour(sheet, "muted-color", palette.ink);
    declare_colour(sheet, "glyph-color", palette.ink);
    declare_colour(sheet, "outline-color", palette.text.focus);
    declare(sheet, "default-outline", outline);
    close_rule(sheet);
    open_rule(sheet, ":family(window), :family(panel)");
    declare_colour(sheet, "background", palette.back);
    declare_border(sheet, palette.group_frame);
    declare(sheet, "border-radius", "0");
    close_rule(sheet);
    open_rule(sheet, ":family(card), :family(notice)");
    declare(sheet, "background", "#ffffff");
    declare_border(sheet, palette.frame);
    declare(sheet, "border-radius", "3px");
    close_rule(sheet);
    open_rule(sheet, ":family(tool-tip)");
    declare(sheet, "background", "#ffffff");
    declare(sheet, "color", "#000000");
    declare_border(sheet, palette.frame);
    declare(sheet, "border-radius", "3px");
    close_rule(sheet);
    const DepthPlate& selected = palette.text.plates[1][3];
    open_rule(sheet,
              ":family(window):state(selected), :family(panel):state(selected), :family(card):state(selected), "
              ":family(notice):state(selected), :family(tool-tip):state(selected)");
    declare_colour(sheet, "background", selected.ground);
    declare_colour(sheet, "color", selected.ink);
    declare(sheet, "border-color", colour_hex(palette.text.focus));
    close_rule(sheet);

    // Push buttons: the measured glass face; hot, the cool glow; pressed,
    // flat and deeper.
    open_rule(sheet, ":family(button)");
    declare(sheet, "background", glass_profile(palette.face, "to bottom"));
    declare_border(sheet, palette.frame);
    declare(sheet, "border-radius", "3px");
    declare(sheet, "keylines", "none");
    close_rule(sheet);
    open_rule(sheet, ":family(button):hover, :family(command-button):hover");
    declare(sheet, "background", glass_profile(palette.hot, "to bottom"));
    declare_border(sheet, palette.hot_frame);
    declare(sheet, "border-radius", "3px");
    close_rule(sheet);
    open_rule(sheet, ":family(button):active, :family(button):state(selected), :family(command-button):active");
    declare(sheet, "background", flat(palette.pressed));
    declare_border(sheet, palette.frame);
    declare(sheet, "border-radius", "3px");
    close_rule(sheet);
    // The accent: the glass, split at its middle.
    open_rule(sheet, ":family(accent-button)");
    declare(sheet, "background", glass_split(palette));
    declare_border(sheet, palette.glass_rim);
    declare(sheet, "border-radius", "3px");
    declare(sheet, "keylines", "none");
    declare_colour(sheet, "color", palette.glass_ink);
    declare_colour(sheet, "muted-color", palette.glass_ink);
    declare_colour(sheet, "glyph-color", palette.glass_ink);
    close_rule(sheet);
    open_rule(sheet, ":family(accent-button):hover");
    declare(sheet, "background", glass_split(palette));
    declare(sheet, "border-color", colour_hex(palette.hot_frame));
    close_rule(sheet);
    open_rule(sheet, ":family(accent-button):active");
    declare_colour(sheet, "background", palette.glass_deep);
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
    close_rule(sheet);
    // Toolbar buttons: clear until hot; the active tool is the reserved
    // gold.
    open_rule(sheet, ":family(command-button)");
    declare(sheet, "background", "#ffffff00");
    declare(sheet, "border", "1px solid #ffffff00");
    declare(sheet, "border-radius", "3px");
    close_rule(sheet);
    open_rule(sheet, ":family(command-button):state(selected)");
    declare_colour(sheet, "background", palette.text.gold);
    declare_colour(sheet, "color", palette.text.on_gold);
    declare_colour(sheet, "muted-color", palette.text.on_gold);
    declare_colour(sheet, "glyph-color", palette.text.on_gold);
    declare(sheet, "border-color", colour_hex(palette.text.gold));
    close_rule(sheet);

    // Fields and choices: white wells in the frame; the choice's mark and
    // the hot field's frame in the focus colour.
    open_rule(sheet, ":family(editor), :family(choice)");
    declare(sheet, "background", "#ffffff");
    declare_border(sheet, palette.frame);
    declare(sheet, "border-radius", "2px");
    declare_colour(sheet, "glyph-color", palette.text.focus);
    close_rule(sheet);
    open_rule(sheet, ":family(choice):active");
    declare(sheet, "background", glass_profile(palette.hot, "to bottom"));
    close_rule(sheet);
    open_rule(sheet, ":family(progress)");
    declare(sheet, "background", "#ffffff");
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
    declare(sheet, "background", glass_split(palette));
    declare(sheet, "border-color", colour_hex(palette.frame));
    declare_colour(sheet, "muted-color", palette.glass_ink);
    close_rule(sheet);
    open_rule(sheet, ":family(progress):state(selected):disabled");
    declare_colour(sheet, "background", palette.disabled_face);
    declare(sheet, "border-color", colour_hex(palette.disabled_frame));
    close_rule(sheet);

    // Rows and menu items: the glow while hot, the accent's selected
    // plate while selected or open.
    open_rule(sheet, ":family(menu-item), :family(selection)");
    declare(sheet, "background", "#ffffff00");
    declare(sheet, "border", "1px solid #ffffff00");
    declare(sheet, "border-radius", "2px");
    close_rule(sheet);
    open_rule(sheet, ":family(menu-item):hover, :family(selection):hover");
    declare(sheet, "background", glass_profile(palette.hot, "to bottom"));
    declare(sheet, "border-color", colour_hex(palette.hot_frame));
    declare_colour(sheet, "color", palette.ink);
    close_rule(sheet);
    open_rule(sheet,
              ":family(menu-item):active, :family(menu-item):state(selected), :family(selection):active, "
              ":family(selection):state(selected)");
    declare_colour(sheet, "background", selected.ground);
    declare(sheet, "border-color", colour_hex(palette.text.focus));
    declare_colour(sheet, "color", selected.ink);
    declare_colour(sheet, "muted-color", selected.muted_ink);
    declare_colour(sheet, "glyph-color", selected.ink);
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
    declare_colour(sheet, "background", palette.glass_deep);
    declare_border(sheet, palette.glass_rim);
    declare(sheet, "border-radius", "7px");
    declare_colour(sheet, "color", palette.glass_ink);
    declare_colour(sheet, "muted-color", palette.glass_ink);
    declare_colour(sheet, "glyph-color", palette.glass_ink);
    close_rule(sheet);
    open_rule(sheet, ":family(badge):disabled");
    declare_colour(sheet, "background", palette.disabled_face);
    declare(sheet, "border-color", colour_hex(palette.disabled_frame));
    close_rule(sheet);
    open_rule(sheet, ":disabled, :state(selected):disabled");
    declare_colour(sheet, "color", palette.disabled_ink);
    declare_colour(sheet, "muted-color", palette.disabled_ink);
    declare_colour(sheet, "glyph-color", palette.disabled_ink);
    close_rule(sheet);
    return sheet;
}

std::string candy_parts_sheet(const CandyPalette& palette) {
    std::string sheet;
    sheet.reserve(8192U);
    sheet.append("/* candy: parts, derived from its accent and tint strength. Tahoma 8 pt stands as the bundled\n"
                 "   body face at 11 px. */\n");
    sheet.append("* {\n  font-family: content;\n  font-size: 11px;\n}\n");
    // The menu strip carries the caption's glass; its labels are the
    // glass's text.
    open_rule(sheet, "menu-strip::part(face)");
    declare(sheet, "background", glass_split(palette));
    declare(sheet, "border", "none");
    std::string rim("inset 0 1px 0 ");
    rim.append(colour_hex(palette.glass_rim));
    declare(sheet, "box-shadow", rim);
    close_rule(sheet);
    open_rule(sheet, "menu-strip");
    declare_colour(sheet, "color", palette.glass_ink);
    declare_colour(sheet, "glyph-color", palette.glass_ink);
    close_rule(sheet);
    open_rule(sheet, "menu-strip::role(divider)");
    declare_border(sheet, palette.glass_deep);
    close_rule(sheet);
    open_rule(sheet, "menu-strip::part(menu-item):hover, menu-strip::part(menu-item):open");
    declare(sheet, "background", "linear-gradient(to bottom, #ffffff50, #ffffff20)");
    declare(sheet, "border", "1px solid #ffffff70");
    declare(sheet, "border-radius", "2px");
    close_rule(sheet);
    open_rule(sheet, "menu-strip::part(gutter)");
    declare_colour(sheet, "background", palette.group);
    close_rule(sheet);
    std::string foot("inset 0 -1px 0 ");
    foot.append(colour_hex(palette.group_frame));
    open_rule(sheet, "tool-strip::part(face), tool-strip-panel::part(face), status-strip::part(face)");
    declare_colour(sheet, "background", palette.back);
    declare(sheet, "border", "none");
    declare(sheet, "box-shadow", foot);
    close_rule(sheet);
    // Tabs: the push button's glass with rounded upper corners; hot, the
    // glow; selected, white over the face's top.
    open_rule(sheet, "tab-control::part(tab), page-strip::part(tab)");
    declare(sheet, "background", glass_profile(palette.face, "to bottom"));
    declare_border(sheet, palette.group_frame);
    declare(sheet, "border-radius", "5px 5px 0 0");
    close_rule(sheet);
    open_rule(sheet, "tab-control::part(tab):hover, page-strip::part(tab):hover");
    declare(sheet, "background", glass_profile(palette.hot, "to bottom"));
    declare(sheet, "border-color", colour_hex(palette.hot_frame));
    close_rule(sheet);
    std::string selected_tab("linear-gradient(to bottom, #ffffff, ");
    selected_tab.append(colour_hex(palette.face[1]));
    selected_tab.push_back(')');
    open_rule(sheet, "tab-control::part(tab):state(selected), page-strip::part(tab):state(selected)");
    declare(sheet, "background", selected_tab);
    declare(sheet, "border-color", colour_hex(palette.frame));
    close_rule(sheet);
    // Scroll bars: the back as the track; thumbs and arrows the push
    // button's glass across their width.
    open_rule(sheet, "h-scroll-bar::part(track), v-scroll-bar::part(track)");
    declare_colour(sheet, "background", palette.group);
    declare(sheet, "border", "none");
    close_rule(sheet);
    open_rule(sheet, "h-scroll-bar::part(thumb), h-scroll-bar::part(increment-arrow), h-scroll-bar::part(decrement-arrow)");
    declare(sheet, "background", glass_profile(palette.face, "to bottom"));
    declare_border(sheet, palette.frame);
    declare(sheet, "border-radius", "3px");
    declare(sheet, "keylines", "none");
    close_rule(sheet);
    open_rule(sheet, "v-scroll-bar::part(thumb), v-scroll-bar::part(increment-arrow), v-scroll-bar::part(decrement-arrow)");
    declare(sheet, "background", glass_profile(palette.face, "to right"));
    declare_border(sheet, palette.frame);
    declare(sheet, "border-radius", "3px");
    declare(sheet, "keylines", "none");
    close_rule(sheet);
    open_rule(sheet, "h-scroll-bar::part(thumb):hover, h-scroll-bar::part(increment-arrow):hover, "
                     "h-scroll-bar::part(decrement-arrow):hover");
    declare(sheet, "background", glass_profile(palette.hot, "to bottom"));
    declare(sheet, "border-color", colour_hex(palette.hot_frame));
    close_rule(sheet);
    open_rule(sheet, "v-scroll-bar::part(thumb):hover, v-scroll-bar::part(increment-arrow):hover, "
                     "v-scroll-bar::part(decrement-arrow):hover");
    declare(sheet, "background", glass_profile(palette.hot, "to right"));
    declare(sheet, "border-color", colour_hex(palette.hot_frame));
    close_rule(sheet);
    open_rule(sheet, "h-scroll-bar::part(thumb):active, v-scroll-bar::part(thumb):active");
    declare_colour(sheet, "background", palette.pressed);
    close_rule(sheet);
    open_rule(sheet, "combo-box::part(drop-down), numeric-up-down::part(increment-arrow), "
                     "numeric-up-down::part(decrement-arrow), domain-up-down::part(up-arrow), "
                     "domain-up-down::part(down-arrow)");
    declare(sheet, "background", glass_profile(palette.face, "to bottom"));
    declare_border(sheet, palette.frame);
    declare(sheet, "border-radius", "2px");
    declare(sheet, "keylines", "none");
    close_rule(sheet);
    open_rule(sheet, "combo-box::part(drop-down):hover, numeric-up-down::part(increment-arrow):hover, "
                     "numeric-up-down::part(decrement-arrow):hover, domain-up-down::part(up-arrow):hover, "
                     "domain-up-down::part(down-arrow):hover");
    declare(sheet, "background", glass_profile(palette.hot, "to bottom"));
    declare(sheet, "border-color", colour_hex(palette.hot_frame));
    close_rule(sheet);
    open_rule(sheet, "list-view::part(column-header), tree-list-view::part(column-header), "
                     "data-grid-view::part(column-header), object-view::part(column-header)");
    declare(sheet, "background", glass_profile(palette.face, "to bottom"));
    declare(sheet, "box-shadow", foot);
    close_rule(sheet);
    open_rule(sheet, "list-view::part(group-band), property-list::part(group-header)");
    declare_colour(sheet, "background", palette.group);
    declare(sheet, "border", "none");
    declare(sheet, "box-shadow", foot);
    close_rule(sheet);
    open_rule(sheet, "splitter::part(face), split-container::part(seam)");
    declare_colour(sheet, "background", palette.back);
    close_rule(sheet);
    open_rule(sheet, "window");
    declare_colour(sheet, "band-lit-color", palette.glass_deep);
    close_rule(sheet);
    return sheet;
}

std::string candy_report(const CandySeed& seed, const CandyPalette& palette, const std::vector<RelationRow>& rows) {
    std::string report;
    report.reserve(4096U);
    char line[320]{};
    std::snprintf(line, sizeof(line), "candy: accent %s, tint %.2f (glass accent %s%s)\n", colour_hex(seed.accent).c_str(),
                  seed.tint_strength, colour_hex(palette.text.accent).c_str(),
                  palette.text.accent_moved_off_gold ? ", moved off the gold" : "");
    report.append(line);
    std::snprintf(line, sizeof(line),
                  "back %s  group %s  face %s..%s  frame %s  hot %s..%s  hot frame %s  pressed %s  ink %s\n",
                  colour_hex(palette.back).c_str(), colour_hex(palette.group).c_str(),
                  colour_hex(palette.face[0]).c_str(), colour_hex(palette.face[4]).c_str(),
                  colour_hex(palette.frame).c_str(), colour_hex(palette.hot[0]).c_str(),
                  colour_hex(palette.hot[4]).c_str(), colour_hex(palette.hot_frame).c_str(),
                  colour_hex(palette.pressed).c_str(), colour_hex(palette.ink).c_str());
    report.append(line);
    std::snprintf(line, sizeof(line), "glass %s / %s | %s, rim %s, text %s\n", colour_hex(palette.glass_top).c_str(),
                  colour_hex(palette.glass_top_end).c_str(), colour_hex(palette.glass_deep).c_str(),
                  colour_hex(palette.glass_rim).c_str(), colour_hex(palette.glass_ink).c_str());
    report.append(line);
    for (const RelationRow& row : rows) {
        std::snprintf(line, sizeof(line), "%-14s %-32s %7.2f  [%.2f, %.2f]  %s\n", row.rule.c_str(), row.subject.c_str(),
                      row.measured, row.minimum, row.maximum, row.verdict == RelationVerdict::pass ? "ok" : "BROKEN");
        report.append(line);
    }
    return report;
}

} // namespace gui_forms::detail
