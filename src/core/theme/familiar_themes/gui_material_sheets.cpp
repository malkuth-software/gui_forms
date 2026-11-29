#include "gui_material_sheets.hpp"

#include "../contrast/theme_contrast.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::detail {

namespace {

// Gate targets with a margin over 8-bit rounding, and the disabled text's
// legibility (exempt from the gate, as WCAG exempts inactive components).
constexpr double text_target = 4.6;
constexpr double edge_target = 3.15;
constexpr double disabled_contrast = 2.4;
// Grounds for dark text stay above about 80 % perceived lightness (owner,
// 2026-11-29).
constexpr double dark_text_ground_floor = 0.8;
// The neutrals' hue bias: chroma in OKLab at GOST 397's hue. The grounds
// take a few thousandths, the rim's shade a little more.
constexpr double ground_bias = 0.005;
constexpr double paper_bias = 0.002;
constexpr double rim_bias = 0.02;
constexpr double dark_ground_bias = 0.006;
constexpr double dark_rim_bias = 0.01;
// Candidate 1's catch light (white at 0.9 in light, 0.05 in dark) and its
// shadow alphas, as two hexadecimal digits.
constexpr std::string_view light_catch_alpha = "e6";
constexpr std::string_view dark_catch_alpha = "0d";
// The rim relief: sunk, an 8-point band, 0.7 of the law's full strength
// (candidate 1's shelves).
constexpr std::string_view rim_relief = "sunk 8px 0.7";
// The lamp's power on a plain key at rest, on the default key, hot, and the
// accent key at rest and hot: the accent key reads brighter at every step.
constexpr std::string_view key_power = "0.45";
constexpr std::string_view default_key_power = "0.8";
constexpr std::string_view hot_key_power = "1";
constexpr std::string_view accent_key_power = "1.1";
constexpr std::string_view hot_accent_key_power = "1.6";

// Pending and invalid cues keep their meaning in either scheme, as
// lodestone's do.
constexpr std::string_view pending_light_edge = "#8a6100";
constexpr std::string_view invalid_light_edge = "#b00000";
constexpr std::string_view pending_light_fill = "#fffbe5";
constexpr std::string_view invalid_light_fill = "#fff0f0";
constexpr std::string_view pending_dark_edge = "#e0b040";
constexpr std::string_view invalid_dark_edge = "#ff7a70";
constexpr std::string_view pending_dark_fill = "#3a3322";
constexpr std::string_view invalid_dark_fill = "#3d2626";

// The industrial paints' GOST 397 blue-green, whose hue biases the
// neutrals.
constexpr Color gost_blue_green = Color::rgba(0x4d, 0x67, 0x6d);

// `base` at GOST 397's hue with `chroma`, its lightness kept.
Color toward_gost(Color base, double chroma) noexcept {
    OklchColour colour = oklch_of(base);
    colour.hue_degrees = oklch_of(gost_blue_green).hue_degrees;
    colour.chroma = chroma;
    const Color result = colour_from_oklch(colour);
    return result;
}

// Text held at 4.5:1 on every surface of `grounds`, starting from `start`
// and moved away from the grounds (darker in light, lighter in dark) until
// each holds. A second pass settles a ground the first pass's later moves
// passed.
Color text_on(Color start, const std::vector<Color>& grounds, bool dark) noexcept {
    Color result = start;
    for (int pass = 0; pass < 2; ++pass) {
        for (const Color ground : grounds) result = with_contrast(result, ground, text_target, !dark);
    }
    return result;
}

// An edge held at 3:1 against every colour of `grounds`.
Color edge_on(Color start, const std::vector<Color>& grounds, bool dark) noexcept {
    Color result = start;
    for (int pass = 0; pass < 2; ++pass) {
        for (const Color ground : grounds) result = with_contrast(result, ground, edge_target, !dark);
    }
    return result;
}

// `#rrggbbaa`.
std::string hex_alpha(Color colour, std::string_view alpha) {
    std::string value = colour_hex(colour);
    value.append(alpha);
    return value;
}

void add_row(std::vector<RelationRow>& rows, const char* rule, RelationKind kind, bool dark, std::string subject,
             double measured, double minimum, double maximum) {
    RelationRow row{};
    row.rule = rule;
    row.kind = kind;
    row.dark = dark;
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

// The catch light along a real object's upper edge, as candidate 1 lays it.
std::string catch_line(const GuiMaterialPalette& palette, std::string_view geometry) {
    std::string value(geometry);
    value.push_back(' ');
    value.append(hex_alpha(palette.catch_light, palette.dark ? dark_catch_alpha : light_catch_alpha));
    return value;
}

// A shadow of the palette's shade colour at `alpha`.
std::string shadow(const GuiMaterialPalette& palette, std::string_view geometry, std::string_view alpha) {
    std::string value(geometry);
    value.push_back(' ');
    value.append(hex_alpha(palette.shade, alpha));
    return value;
}

std::string joined(const std::string& first, const std::string& second) {
    std::string value(first);
    value.append(", ");
    value.append(second);
    return value;
}

// A key's raised shadows (candidate 1's `.key`): the catch light on top, a
// contact shadow and a soft one below.
std::string key_shadows(const GuiMaterialPalette& palette) {
    std::string value = catch_line(palette, "inset 0 1px 0");
    value = joined(value, shadow(palette, "0 1px 1px", "1f"));
    value = joined(value, shadow(palette, "0 5px 12px -6px", "47"));
    return value;
}

// A pressed key: the light falls into it from the upper left.
std::string pressed_shadows(const GuiMaterialPalette& palette) {
    const std::string value = shadow(palette, "inset 0 1px 3px", "33");
    return value;
}

// A field cut into the plane (candidate 1's `.input`): its lip shaded
// inside, the catch light along the plane below it.
std::string field_shadows(const GuiMaterialPalette& palette) {
    std::string value = shadow(palette, "inset 0 1px 2px", "21");
    value = joined(value, catch_line(palette, "0 1px 0"));
    return value;
}

// A rising object (a popup sheet or tooltip; candidate 1's `.sheet`).
std::string sheet_shadows(const GuiMaterialPalette& palette) {
    std::string value = catch_line(palette, "inset 0 1px 0");
    value = joined(value, shadow(palette, "0 1px 1px", "1a"));
    value = joined(value, shadow(palette, "0 12px 26px -12px", "52"));
    return value;
}

void append_floor(std::string& sheet, const GuiMaterialPalette& palette) {
    std::string outline("1px ");
    outline.append(colour_hex(palette.focus));
    open_rule(sheet, "*");
    declare_text(sheet, palette.ink, palette.muted_ink);
    declare_colour(sheet, "outline-color", palette.focus);
    declare(sheet, "default-outline", outline);
    close_rule(sheet);
    // The window is the background: the plane alone, no frame and no line.
    open_rule(sheet, ":family(window)");
    declare_colour(sheet, "background", palette.plane);
    declare(sheet, "border", "1px solid #ffffff00");
    declare(sheet, "border-radius", "0");
    close_rule(sheet);
    // Panels are shelves sunk into the plane: a touch deeper under the upper
    // edge, easing to the plane; no line (the parts sheet's rim relief
    // draws the rim).
    const std::string shelf = graded("to bottom", palette.shelf_top, palette.plane, "40%", palette.plane);
    open_rule(sheet, ":family(panel)");
    declare(sheet, "background", shelf);
    declare(sheet, "border", "1px solid #ffffff00");
    declare(sheet, "border-radius", "12px");
    close_rule(sheet);
    // Cards and notices are shelves too, but the contrast gate holds their
    // edge at 3:1 against the surface around them, so they keep a boundary
    // line inside their rim relief.
    open_rule(sheet, ":family(card), :family(notice)");
    declare(sheet, "background", shelf);
    declare_border(sheet, palette.boundary);
    declare(sheet, "border-radius", "12px");
    close_rule(sheet);
    // A tooltip is an object that rises from the plane: no hollow under it.
    // Its text is black in light (the owner's mandate of 2026-11-11).
    open_rule(sheet, ":family(tool-tip)");
    declare_colour(sheet, "background", palette.sheet);
    if (!palette.dark) declare(sheet, "color", "#000000");
    declare_border(sheet, palette.boundary);
    declare(sheet, "border-radius", "6px");
    declare(sheet, "box-shadow", sheet_shadows(palette));
    close_rule(sheet);
    open_rule(sheet,
              ":family(window):state(selected), :family(panel):state(selected), :family(card):state(selected), "
              ":family(notice):state(selected), :family(tool-tip):state(selected)");
    declare_colour(sheet, "background", palette.row);
    declare_text(sheet, palette.row_ink, palette.row_ink);
    declare(sheet, "border-color", colour_hex(palette.focus));
    close_rule(sheet);

    // Keys: a light satin face in its lamp ring. The parts sheet draws the
    // face with the light-map key bake; these records are what the key's
    // text, cues and high contrast read, and what a control drawn from the
    // recipes shows.
    open_rule(sheet, ":family(button)");
    declare(sheet, "background", two_stop("to bottom", palette.key_top, palette.key_foot));
    declare_border(sheet, palette.ring);
    declare(sheet, "border-radius", "14px");
    declare(sheet, "keylines", "none");
    declare(sheet, "box-shadow", key_shadows(palette));
    declare_text(sheet, palette.key_ink, palette.key_ink);
    close_rule(sheet);
    std::string waking(hex_alpha(palette.lamp, "3d"));
    waking.append(" 4px");
    open_rule(sheet, ":family(button):hover");
    declare(sheet, "background", two_stop("to bottom", palette.key_hot_top, palette.key_hot_foot));
    declare(sheet, "glow", waking);
    close_rule(sheet);
    open_rule(sheet, ":family(button):active, :family(button):state(selected)");
    declare_colour(sheet, "background", palette.key_pressed);
    declare(sheet, "box-shadow", pressed_shadows(palette));
    declare(sheet, "glow", "none");
    close_rule(sheet);
    open_rule(sheet, ":family(accent-button)");
    declare(sheet, "background", two_stop("to bottom", palette.accent_top, palette.accent_foot));
    declare_border(sheet, palette.ring);
    declare(sheet, "border-radius", "14px");
    declare(sheet, "keylines", "none");
    declare(sheet, "box-shadow", key_shadows(palette));
    declare_text(sheet, palette.accent_ink, palette.accent_ink);
    close_rule(sheet);
    std::string accent_waking(hex_alpha(palette.accent_lamp, "4d"));
    accent_waking.append(" 4px");
    open_rule(sheet, ":family(accent-button):hover");
    declare(sheet, "background", two_stop("to bottom", palette.accent_top, palette.accent_hot_foot));
    declare(sheet, "glow", accent_waking);
    close_rule(sheet);
    open_rule(sheet, ":family(accent-button):active");
    declare_colour(sheet, "background", palette.accent_pressed);
    declare(sheet, "box-shadow", pressed_shadows(palette));
    declare(sheet, "glow", "none");
    close_rule(sheet);

    const std::string_view pending_edge = palette.dark ? pending_dark_edge : pending_light_edge;
    const std::string_view invalid_edge = palette.dark ? invalid_dark_edge : invalid_light_edge;
    const std::string_view pending_fill = palette.dark ? pending_dark_fill : pending_light_fill;
    const std::string_view invalid_fill = palette.dark ? invalid_dark_fill : invalid_light_fill;
    open_rule(sheet, ":family(button):state(pending), :family(accent-button):state(pending)");
    declare(sheet, "border-color", pending_edge);
    close_rule(sheet);
    open_rule(sheet, ":family(button):invalid, :family(accent-button):invalid");
    declare(sheet, "border-color", invalid_edge);
    close_rule(sheet);
    open_rule(sheet, ":family(button):disabled, :family(accent-button):disabled");
    declare_colour(sheet, "background", palette.disabled_face);
    declare(sheet, "border-color", colour_hex(palette.disabled_edge));
    declare(sheet, "box-shadow", "none");
    declare(sheet, "glow", "none");
    close_rule(sheet);

    // Toolbar buttons: clear until hot; the active tool is the reserved
    // gold. Hot or pressed, a toolbar button is a real object with an edge.
    open_rule(sheet, ":family(command-button)");
    declare(sheet, "background", "#ffffff00");
    declare(sheet, "border", "1px solid #ffffff00");
    declare(sheet, "border-radius", "6px");
    close_rule(sheet);
    open_rule(sheet, ":family(command-button):hover");
    declare_colour(sheet, "background", palette.hover_row);
    declare(sheet, "border-color", colour_hex(palette.boundary));
    declare_text(sheet, palette.ink, palette.ink);
    close_rule(sheet);
    open_rule(sheet, ":family(command-button):active");
    declare_colour(sheet, "background", palette.row);
    declare(sheet, "border-color", colour_hex(palette.boundary));
    declare_text(sheet, palette.row_ink, palette.row_ink);
    close_rule(sheet);
    open_rule(sheet, ":family(command-button):state(selected)");
    declare_colour(sheet, "background", palette.active_tool);
    declare_text(sheet, palette.active_tool_ink, palette.active_tool_ink);
    declare(sheet, "border-color", colour_hex(palette.text.gold));
    close_rule(sheet);
    open_rule(sheet, ":family(command-button):state(selected):hover, :family(command-button):state(selected):active");
    declare(sheet, "border-color", colour_hex(palette.boundary));
    close_rule(sheet);

    // Fields: paper cut into the plane. Candidate 1 draws the cut with a
    // faint inner ring; the contrast gate holds a field's edge at 3:1, so
    // the ring is the boundary colour. The focus edge is in the parts sheet.
    open_rule(sheet, ":family(editor)");
    declare_colour(sheet, "background", palette.paper);
    declare_border(sheet, palette.boundary);
    declare(sheet, "border-radius", "8px");
    declare(sheet, "box-shadow", field_shadows(palette));
    close_rule(sheet);
    // Choices: paper, their mark in the focus (lamp) colour.
    open_rule(sheet, ":family(choice)");
    declare_colour(sheet, "background", palette.paper);
    declare_border(sheet, palette.boundary);
    declare(sheet, "border-radius", "4px");
    declare(sheet, "box-shadow", field_shadows(palette));
    declare_colour(sheet, "glyph-color", palette.focus);
    close_rule(sheet);
    open_rule(sheet, ":family(choice):active");
    declare_colour(sheet, "background", palette.hover_row);
    close_rule(sheet);
    // Progress: the groove, filled with the lamp.
    open_rule(sheet, ":family(progress)");
    declare_colour(sheet, "background", palette.recess);
    declare_border(sheet, palette.boundary);
    declare(sheet, "border-radius", "6px");
    close_rule(sheet);
    open_rule(sheet,
              ":family(editor):hover, :family(progress):hover, :family(editor):active, :family(progress):active, "
              ":family(choice):hover");
    declare(sheet, "border-color", colour_hex(palette.focus));
    close_rule(sheet);
    open_rule(sheet, ":family(choice):state(pending), :family(editor):state(pending), :family(progress):state(pending)");
    declare(sheet, "background", pending_fill);
    declare(sheet, "border-color", pending_edge);
    close_rule(sheet);
    open_rule(sheet, ":family(choice):invalid, :family(editor):invalid, :family(progress):invalid");
    declare(sheet, "background", invalid_fill);
    declare(sheet, "border-color", invalid_edge);
    close_rule(sheet);
    open_rule(sheet, ":family(choice):disabled, :family(editor):disabled, :family(progress):disabled");
    declare_colour(sheet, "background", palette.disabled_face);
    declare(sheet, "border-color", colour_hex(palette.disabled_edge));
    declare(sheet, "box-shadow", "none");
    close_rule(sheet);
    const std::string fill = two_stop("to bottom", palette.fill_top, palette.fill_foot);
    open_rule(sheet, ":family(progress):state(selected)");
    declare(sheet, "background", fill);
    declare(sheet, "border-color", colour_hex(palette.ring));
    declare_text(sheet, palette.fill_ink, palette.fill_ink);
    close_rule(sheet);
    open_rule(sheet, ":family(progress):state(selected):disabled");
    declare_colour(sheet, "background", palette.disabled_face);
    declare(sheet, "border-color", colour_hex(palette.disabled_edge));
    close_rule(sheet);

    // Rows and menu items: lamp-tinted while hot, deeper while selected or
    // open; a real edge only then.
    open_rule(sheet, ":family(menu-item), :family(selection)");
    declare(sheet, "background", "#ffffff00");
    declare(sheet, "border", "1px solid #ffffff00");
    declare(sheet, "border-radius", "6px");
    close_rule(sheet);
    open_rule(sheet, ":family(menu-item):hover, :family(selection):hover");
    declare_colour(sheet, "background", palette.hover_row);
    declare(sheet, "border-color", colour_hex(palette.boundary));
    declare_text(sheet, palette.ink, palette.ink);
    close_rule(sheet);
    open_rule(sheet,
              ":family(menu-item):active, :family(menu-item):state(selected), :family(selection):active, "
              ":family(selection):state(selected)");
    declare_colour(sheet, "background", palette.row);
    declare(sheet, "border-color", colour_hex(palette.focus));
    declare_text(sheet, palette.row_ink, palette.row_ink);
    close_rule(sheet);
    open_rule(sheet, ":family(menu-item):state(selected):disabled, :family(selection):state(selected):disabled");
    declare_colour(sheet, "background", palette.disabled_face);
    declare(sheet, "border-color", colour_hex(palette.disabled_edge));
    close_rule(sheet);

    open_rule(sheet, ":family(link), :family(visited-link)");
    declare(sheet, "background", "#ffffff00");
    declare(sheet, "border", "1px solid #ffffff00");
    declare(sheet, "border-radius", "0");
    declare_colour(sheet, "color", palette.link);
    declare_colour(sheet, "glyph-color", palette.link);
    close_rule(sheet);
    open_rule(sheet, ":family(badge)");
    declare(sheet, "background", fill);
    declare_border(sheet, palette.ring);
    declare(sheet, "border-radius", "7px");
    declare_text(sheet, palette.fill_ink, palette.fill_ink);
    close_rule(sheet);
    open_rule(sheet, ":family(badge):disabled");
    declare_colour(sheet, "background", palette.disabled_face);
    declare(sheet, "border-color", colour_hex(palette.disabled_edge));
    close_rule(sheet);
    open_rule(sheet, ":disabled, :state(selected):disabled");
    declare_text(sheet, palette.disabled_ink, palette.disabled_ink);
    close_rule(sheet);
}

// One scheme's parts: the colours the engine features take. The rules
// that select a primitive name it, since a primitive's parameters cascade
// only among the rules that select it.
void append_parts(std::string& sheet, const GuiMaterialPalette& palette) {
    // Wells, shelves and panels: sunk, their rims drawn by the dithered
    // bulge law in the GOST-biased shade, never by a line. The material
    // primitive draws the relief over the floor's ground.
    open_rule(sheet, ":family(panel)::role(face), :family(card)::role(face), :family(notice)::role(face)");
    declare(sheet, "primitive", "material");
    declare(sheet, "rim-relief", rim_relief);
    declare_colour(sheet, "rim-shade", palette.rim_shade);
    declare_colour(sheet, "rim-light", palette.rim_light);
    close_rule(sheet);
    // The keys' lamps in this scheme's colours (their powers are shared,
    // after both schemes).
    open_rule(sheet, "button:family(button)::part(face)");
    declare(sheet, "primitive", "light-map");
    declare_colour(sheet, "lamp-colour", palette.lamp);
    close_rule(sheet);
    open_rule(sheet, "button:family(accent-button)::part(face)");
    declare(sheet, "primitive", "light-map");
    declare_colour(sheet, "lamp-colour", palette.accent_lamp);
    close_rule(sheet);
    // A focused field: a lamp-coloured edge and a faint lamp glow round it
    // (candidate 1's `.input:focus`).
    std::string focus_glow(hex_alpha(palette.lamp, "38"));
    focus_glow.append(" 4px");
    open_rule(sheet, ":family(editor)::role(well):focus");
    declare(sheet, "border-color", colour_hex(palette.focus));
    declare(sheet, "glow", focus_glow);
    close_rule(sheet);
    // The scroll groove: the recess, its lip shaded, its lower edge caught
    // by the light.
    std::string groove = shadow(palette, "inset 0 1px 2px", "1c");
    groove = joined(groove, catch_line(palette, "0 1px 0"));
    open_rule(sheet, "h-scroll-bar::part(track), v-scroll-bar::part(track)");
    declare_colour(sheet, "background", palette.recess);
    declare(sheet, "border", "none");
    declare(sheet, "border-radius", "8px");
    declare(sheet, "box-shadow", groove);
    close_rule(sheet);
    // The thumb: satin, with a lit strip in the lamp colour down its middle
    // (a hard-stopped gradient layer over the satin). Hot or dragged, the
    // strip brightens and its soft edges widen, as candidate 1's strip wakes.
    const std::string lamp_clear = hex_alpha(palette.lamp, "00");
    const std::string lamp_soft = hex_alpha(palette.lamp, "40");
    const std::string lamp_rest = hex_alpha(palette.lamp, "b3");
    const std::string lamp_full = hex_alpha(palette.lamp, "ff");
    const std::array<std::string_view, 2> axes{"to right", "to bottom"};
    const std::array<std::string_view, 2> thumbs{"v-scroll-bar::part(thumb)", "h-scroll-bar::part(thumb)"};
    const std::array<std::string_view, 2> hot_thumbs{"v-scroll-bar::part(thumb):hover, v-scroll-bar::part(thumb):active",
                                                     "h-scroll-bar::part(thumb):hover, h-scroll-bar::part(thumb):active"};
    std::string thumb_shadows = catch_line(palette, "inset 0 1px 0");
    thumb_shadows = joined(thumb_shadows, shadow(palette, "0 1px 2px", "29"));
    for (std::size_t index = 0U; index < axes.size(); ++index) {
        std::string strip("linear-gradient(");
        strip.append(axes[index]);
        strip.append(", " + lamp_clear + " 44%, " + lamp_rest + " 44%, " + lamp_rest + " 56%, " + lamp_clear + " 56%)");
        std::string lit("linear-gradient(");
        lit.append(axes[index]);
        lit.append(", " + lamp_clear + " 34%, " + lamp_soft + " 41%, " + lamp_full + " 44%, " + lamp_full + " 56%, " +
                   lamp_soft + " 59%, " + lamp_clear + " 66%)");
        const std::string satin = two_stop(axes[index], palette.key_top, palette.key_foot);
        open_rule(sheet, thumbs[index]);
        declare(sheet, "background", joined(strip, satin));
        declare_border(sheet, palette.boundary);
        declare(sheet, "border-radius", "6px");
        declare(sheet, "keylines", "none");
        declare(sheet, "box-shadow", thumb_shadows);
        close_rule(sheet);
        open_rule(sheet, hot_thumbs[index]);
        declare(sheet, "background", joined(lit, satin));
        close_rule(sheet);
    }
    // Small keys inside composite controls: satin in the key ring.
    open_rule(sheet, "combo-box::part(drop-down), numeric-up-down::part(increment-arrow), "
                     "numeric-up-down::part(decrement-arrow), domain-up-down::part(up-arrow), "
                     "domain-up-down::part(down-arrow)");
    declare(sheet, "background", two_stop("to bottom", palette.key_top, palette.key_foot));
    declare_border(sheet, palette.ring);
    declare(sheet, "border-radius", "4px");
    declare(sheet, "keylines", "none");
    close_rule(sheet);
    // Strips are the plane: no bands and no dividers.
    open_rule(sheet, "menu-strip::part(face), tool-strip::part(face), tool-strip-panel::part(face), "
                     "status-strip::part(face)");
    declare_colour(sheet, "background", palette.plane);
    declare(sheet, "border", "none");
    close_rule(sheet);
    open_rule(sheet, "menu-strip::part(gutter)");
    declare_colour(sheet, "background", palette.plane);
    close_rule(sheet);
    // Tabs: the plane at rest, paper when selected, each a real object.
    open_rule(sheet, "tab-control::part(tab), page-strip::part(tab)");
    declare_colour(sheet, "background", palette.plane);
    declare_border(sheet, palette.rim_shade);
    declare(sheet, "border-radius", "6px 6px 0 0");
    close_rule(sheet);
    open_rule(sheet, "tab-control::part(tab):hover, page-strip::part(tab):hover");
    declare_colour(sheet, "background", palette.hover_row);
    close_rule(sheet);
    open_rule(sheet, "tab-control::part(tab):state(selected), page-strip::part(tab):state(selected)");
    declare_colour(sheet, "background", palette.paper);
    declare(sheet, "border-color", colour_hex(palette.boundary));
    close_rule(sheet);
    open_rule(sheet, "list-view::part(group-band), property-list::part(group-header)");
    declare_colour(sheet, "background", palette.plane);
    declare(sheet, "border", "none");
    close_rule(sheet);
    open_rule(sheet, "splitter::part(face), split-container::part(seam)");
    declare_colour(sheet, "background", palette.plane);
    close_rule(sheet);
    open_rule(sheet, "window");
    declare_colour(sheet, "band-lit-color", palette.lamp);
    close_rule(sheet);
}

// The keys' lamp powers and press, the same in both schemes.
void append_key_lamps(std::string& sheet) {
    open_rule(sheet, "button:family(button)::part(face)");
    declare(sheet, "primitive", "light-map");
    declare(sheet, "bake", "key");
    declare(sheet, "lamp-power", key_power);
    close_rule(sheet);
    open_rule(sheet, "button:family(button):default::part(face)");
    declare(sheet, "primitive", "light-map");
    declare(sheet, "lamp-power", default_key_power);
    close_rule(sheet);
    open_rule(sheet, "button:family(button):hover::part(face)");
    declare(sheet, "primitive", "light-map");
    declare(sheet, "lamp-power", hot_key_power);
    close_rule(sheet);
    open_rule(sheet, "button:family(accent-button)::part(face)");
    declare(sheet, "primitive", "light-map");
    declare(sheet, "bake", "key");
    declare(sheet, "lamp-power", accent_key_power);
    close_rule(sheet);
    open_rule(sheet, "button:family(accent-button):hover::part(face)");
    declare(sheet, "primitive", "light-map");
    declare(sheet, "lamp-power", hot_accent_key_power);
    close_rule(sheet);
    // Held down, a key shows its pressed bake; disabled, its lamp is out.
    open_rule(sheet, "button:family(button):active::part(face), button:family(accent-button):active::part(face)");
    declare(sheet, "primitive", "light-map");
    declare(sheet, "press", "1");
    close_rule(sheet);
    open_rule(sheet, "button:family(button):disabled::part(face), button:family(accent-button):disabled::part(face)");
    declare(sheet, "primitive", "light-map");
    declare(sheet, "lamp-power", "0");
    close_rule(sheet);
}

} // namespace

GuiMaterialPalette derive_gui_material_palette(bool dark) {
    GuiMaterialPalette palette{};
    palette.dark = dark;
    // Candidate 1's lamps: the soft green ring at rest, and the bright lamp
    // the accent key takes. In dark the plain lamp is lifted toward the
    // bright one so it reads on the dark satin.
    palette.lamp = dark ? Color::rgba(0x74, 0xd6, 0x4f) : Color::rgba(0x48, 0xaa, 0x32);
    palette.accent_lamp = Color::rgba(0x8d, 0xf2, 0x5f);
    PerceptualSeed seed{};
    seed.accent = palette.lamp;
    seed.follows_host = false;
    palette.text = derive_perceptual_palette(seed, dark);
    if (dark) {
        palette.plane = toward_gost(Color::rgba(0x1c, 0x1f, 0x23), dark_ground_bias);
        palette.shade = Color::rgba(0, 0, 0);
        palette.shelf_top = mix_in_oklab(palette.plane, palette.shade, 0.08);
        palette.recess = toward_gost(Color::rgba(0x17, 0x19, 0x1c), dark_ground_bias);
        palette.paper = toward_gost(Color::rgba(0x22, 0x26, 0x2b), dark_ground_bias);
        palette.sheet = toward_gost(Color::rgba(0x28, 0x2c, 0x32), dark_ground_bias);
        palette.rim_shade = toward_gost(Color::rgba(0x0a, 0x0b, 0x0d), dark_ground_bias);
        palette.rim_light = toward_gost(Color::rgba(0x38, 0x3d, 0x43), dark_rim_bias);
        palette.catch_light = Color::rgba(255, 255, 255);
        palette.key_top = Color::rgba(0x35, 0x3b, 0x40);
        palette.key_foot = Color::rgba(0x2a, 0x2f, 0x34);
        palette.key_hot_top = mix_in_oklab(palette.key_top, palette.accent_lamp, 0.06);
        palette.key_hot_foot = mix_in_oklab(palette.key_foot, palette.accent_lamp, 0.08);
        palette.key_pressed = mix_in_oklab(palette.key_foot, palette.shade, 0.2);
        palette.accent_top = mix_in_oklab(palette.key_top, palette.accent_lamp, 0.12);
        palette.accent_foot = mix_in_oklab(palette.key_foot, palette.accent_lamp, 0.14);
        palette.accent_hot_foot = mix_in_oklab(palette.key_foot, palette.accent_lamp, 0.2);
        palette.accent_pressed = mix_in_oklab(palette.accent_foot, palette.shade, 0.2);
        palette.hover_row = mix_in_oklab(palette.plane, palette.accent_lamp, 0.1);
        palette.row = mix_in_oklab(palette.plane, palette.accent_lamp, 0.2);
        palette.fill_top = mix_in_oklab(palette.plane, palette.accent_lamp, 0.22);
        palette.fill_foot = mix_in_oklab(palette.plane, palette.accent_lamp, 0.3);
        palette.disabled_face = mix_in_oklab(palette.plane, Color::rgba(255, 255, 255), 0.03);
        palette.disabled_edge = mix_in_oklab(palette.plane, Color::rgba(255, 255, 255), 0.15);
    } else {
        palette.plane = toward_gost(Color::rgba(0xf4, 0xf5, 0xf6), ground_bias);
        palette.shade = Color::rgba(0x16, 0x1c, 0x24);
        palette.shelf_top = mix_in_oklab(palette.plane, palette.shade, 0.03);
        palette.recess = toward_gost(Color::rgba(0xec, 0xee, 0xf0), ground_bias);
        palette.paper = toward_gost(Color::rgba(0xfc, 0xfc, 0xfd), paper_bias);
        palette.sheet = toward_gost(Color::rgba(0xfa, 0xfb, 0xfb), paper_bias);
        palette.rim_shade = toward_gost(Color::rgba(0xc0, 0xc5, 0xcd), rim_bias);
        palette.rim_light = Color::rgba(255, 255, 255);
        palette.catch_light = Color::rgba(255, 255, 255);
        palette.key_top = Color::rgba(0xf6, 0xf8, 0xf3);
        palette.key_foot = Color::rgba(0xe4, 0xea, 0xdd);
        palette.key_hot_top = mix_in_oklab(palette.key_top, palette.accent_lamp, 0.06);
        palette.key_hot_foot = mix_in_oklab(palette.key_foot, palette.accent_lamp, 0.12);
        palette.key_pressed = mix_in_oklab(palette.key_foot, palette.shade, 0.05);
        palette.accent_top = mix_in_oklab(palette.key_top, palette.accent_lamp, 0.14);
        palette.accent_foot = mix_in_oklab(palette.key_foot, palette.accent_lamp, 0.26);
        palette.accent_hot_foot = mix_in_oklab(palette.key_foot, palette.accent_lamp, 0.36);
        palette.accent_pressed = mix_in_oklab(palette.accent_foot, palette.shade, 0.05);
        palette.hover_row = mix_in_oklab(palette.plane, palette.accent_lamp, 0.12);
        palette.row = mix_in_oklab(palette.paper, palette.accent_lamp, 0.28);
        palette.fill_top = mix_in_oklab(palette.paper, palette.accent_lamp, 0.4);
        palette.fill_foot = palette.accent_lamp;
        palette.disabled_face = mix_in_oklab(palette.plane, palette.shade, 0.02);
        palette.disabled_edge = mix_in_oklab(palette.plane, palette.shade, 0.12);
    }
    palette.active_tool = dark ? mix_in_oklab(palette.plane, palette.text.gold, 0.3) : palette.text.gold;
    // Edges at their gate against every ground a control may sit on: the
    // plane, a shelf's deeper top, the groove, paper and a popup sheet.
    const std::vector<Color> grounds{palette.plane, palette.shelf_top, palette.recess, palette.paper, palette.sheet};
    const Color ring_start = dark ? palette.lamp : Color::rgba(0x3f, 0x9a, 0x2c);
    palette.ring = edge_on(ring_start, grounds, dark);
    palette.boundary = edge_on(dark ? toward_gost(Color::rgba(0x5a, 0x61, 0x68), dark_rim_bias) : palette.rim_shade,
                               grounds, dark);
    // Focus: a lamp-coloured edge at 3:1 on every ground and every face a
    // focused control draws (keys, rows, the reserved gold of the active
    // tool).
    std::vector<Color> focus_grounds = grounds;
    focus_grounds.push_back(palette.key_top);
    focus_grounds.push_back(palette.key_foot);
    focus_grounds.push_back(palette.key_hot_top);
    focus_grounds.push_back(palette.key_hot_foot);
    focus_grounds.push_back(palette.key_pressed);
    focus_grounds.push_back(palette.accent_top);
    focus_grounds.push_back(palette.accent_foot);
    focus_grounds.push_back(palette.accent_hot_foot);
    focus_grounds.push_back(palette.accent_pressed);
    focus_grounds.push_back(palette.hover_row);
    focus_grounds.push_back(palette.row);
    focus_grounds.push_back(palette.active_tool);
    palette.focus = edge_on(ring_start, focus_grounds, dark);
    // Text held on every surface it sits on.
    std::vector<Color> text_grounds = grounds;
    text_grounds.push_back(palette.hover_row);
    const Color ink_start = dark ? Color::rgba(0xe7, 0xe9, 0xec) : Color::rgba(0x20, 0x25, 0x2c);
    const Color muted_start = dark ? Color::rgba(0xa8, 0xae, 0xb6) : Color::rgba(0x59, 0x60, 0x6a);
    palette.ink = text_on(ink_start, text_grounds, dark);
    palette.muted_ink = text_on(muted_start, text_grounds, dark);
    const Color key_ink_start = dark ? Color::rgba(0xc9, 0xf7, 0xb2) : Color::rgba(0x1e, 0x33, 0x17);
    const std::vector<Color> key_grounds{palette.key_top, palette.key_foot, palette.key_hot_top, palette.key_hot_foot,
                                         palette.key_pressed};
    palette.key_ink = text_on(key_ink_start, key_grounds, dark);
    const std::vector<Color> accent_grounds{palette.accent_top, palette.accent_foot, palette.accent_hot_foot,
                                            palette.accent_pressed};
    palette.accent_ink = text_on(key_ink_start, accent_grounds, dark);
    const std::vector<Color> row_grounds{palette.row, palette.hover_row};
    palette.row_ink = text_on(palette.ink, row_grounds, dark);
    const std::vector<Color> fill_grounds{palette.fill_top, palette.fill_foot};
    palette.fill_ink = text_on(key_ink_start, fill_grounds, dark);
    palette.link = text_on(palette.text.link, grounds, dark);
    const std::vector<Color> tool_grounds{palette.active_tool};
    palette.active_tool_ink = dark ? text_on(palette.ink, tool_grounds, dark) : palette.text.on_gold;
    palette.disabled_ink = with_contrast(palette.disabled_edge, palette.disabled_face, disabled_contrast, !dark);
    return palette;
}

void check_gui_material_relations(const GuiMaterialPalette& palette, std::vector<RelationRow>& rows) {
    const bool dark = palette.dark;
    const std::array<Color, 5> grounds{palette.plane, palette.shelf_top, palette.recess, palette.paper, palette.sheet};
    const std::array<const char*, 5> ground_names{"plane", "shelf top", "recess", "paper", "sheet"};
    for (std::size_t index = 0U; index < grounds.size(); ++index) {
        const std::string name(ground_names[index]);
        add_row(rows, "text-on-grounds", RelationKind::contrast, dark, "ink on " + name,
                contrast_ratio(palette.ink, grounds[index]), text_contrast_floor, 21.0);
        add_row(rows, "text-on-grounds", RelationKind::contrast, dark, "muted ink on " + name,
                contrast_ratio(palette.muted_ink, grounds[index]), text_contrast_floor, 21.0);
        add_row(rows, "edges", RelationKind::contrast, dark, "key ring on " + name,
                contrast_ratio(palette.ring, grounds[index]), boundary_contrast_floor, 21.0);
        add_row(rows, "edges", RelationKind::contrast, dark, "boundary on " + name,
                contrast_ratio(palette.boundary, grounds[index]), boundary_contrast_floor, 21.0);
        add_row(rows, "focus", RelationKind::contrast, dark, "focus on " + name,
                contrast_ratio(palette.focus, grounds[index]), boundary_contrast_floor, 21.0);
        // Every ground for dark text above about 80 % lightness (light only;
        // dark grounds carry light text).
        if (!dark) {
            add_row(rows, "light-grounds", RelationKind::limit, dark, name + " lightness",
                    perceived_lightness(grounds[index]), dark_text_ground_floor, 1.0);
        }
    }
    const std::array<Color, 5> keys{palette.key_top, palette.key_foot, palette.key_hot_top, palette.key_hot_foot,
                                    palette.key_pressed};
    const std::array<const char*, 5> key_names{"key top", "key foot", "hot key top", "hot key foot", "pressed key"};
    for (std::size_t index = 0U; index < keys.size(); ++index) {
        std::string subject("key ink on ");
        subject.append(key_names[index]);
        add_row(rows, "text-on-keys", RelationKind::contrast, dark, subject, contrast_ratio(palette.key_ink, keys[index]),
                text_contrast_floor, 21.0);
        std::string focus("focus on ");
        focus.append(key_names[index]);
        add_row(rows, "focus", RelationKind::contrast, dark, focus, contrast_ratio(palette.focus, keys[index]),
                boundary_contrast_floor, 21.0);
    }
    const std::array<Color, 4> accents{palette.accent_top, palette.accent_foot, palette.accent_hot_foot,
                                       palette.accent_pressed};
    const std::array<const char*, 4> accent_names{"accent top", "accent foot", "hot accent foot", "pressed accent"};
    for (std::size_t index = 0U; index < accents.size(); ++index) {
        std::string subject("accent ink on ");
        subject.append(accent_names[index]);
        add_row(rows, "text-on-keys", RelationKind::contrast, dark, subject,
                contrast_ratio(palette.accent_ink, accents[index]), text_contrast_floor, 21.0);
    }
    add_row(rows, "text-on-rows", RelationKind::contrast, dark, "ink on hot row",
            contrast_ratio(palette.ink, palette.hover_row), text_contrast_floor, 21.0);
    add_row(rows, "text-on-rows", RelationKind::contrast, dark, "row ink on selected row",
            contrast_ratio(palette.row_ink, palette.row), text_contrast_floor, 21.0);
    add_row(rows, "text-on-fill", RelationKind::contrast, dark, "fill ink on fill top",
            contrast_ratio(palette.fill_ink, palette.fill_top), text_contrast_floor, 21.0);
    add_row(rows, "text-on-fill", RelationKind::contrast, dark, "fill ink on fill foot",
            contrast_ratio(palette.fill_ink, palette.fill_foot), text_contrast_floor, 21.0);
    add_row(rows, "text-on-tool", RelationKind::contrast, dark, "ink on the active tool",
            contrast_ratio(palette.active_tool_ink, palette.active_tool), text_contrast_floor, 21.0);
    add_row(rows, "focus", RelationKind::contrast, dark, "focus on the active tool",
            contrast_ratio(palette.focus, palette.active_tool), boundary_contrast_floor, 21.0);
    add_row(rows, "link", RelationKind::contrast, dark, "link on plane", contrast_ratio(palette.link, palette.plane),
            text_contrast_floor, 21.0);
    if (!dark) {
        add_row(rows, "light-grounds", RelationKind::limit, dark, "key foot lightness",
                perceived_lightness(palette.key_foot), dark_text_ground_floor, 1.0);
        add_row(rows, "light-grounds", RelationKind::limit, dark, "accent foot lightness",
                perceived_lightness(palette.accent_hot_foot), dark_text_ground_floor, 1.0);
        add_row(rows, "light-grounds", RelationKind::limit, dark, "fill foot lightness",
                perceived_lightness(palette.fill_foot), dark_text_ground_floor, 1.0);
    }
    // The accent key's face is not the reserved gold of the active tool.
    const double apart = palette.accent_foot == palette.text.gold || palette.accent_lamp == palette.text.gold ? 0.0 : 1.0;
    add_row(rows, "accent-apart", RelationKind::distinct, dark, "the lamp is not the reserved gold", apart, 1.0, 1.0);
}

std::string gui_material_floor_sheet(const GuiMaterialPalette& palette) {
    std::string sheet;
    sheet.reserve(14336U);
    sheet.append(palette.dark
                     ? "/* gui.material, dark: the plane, sunk shelves, illuminated keys (gui_material_sheets.hpp). */\n\n"
                     : "/* gui.material, light: the plane, sunk shelves, illuminated keys (gui_material_sheets.hpp). */\n\n");
    append_floor(sheet, palette);
    return sheet;
}

std::string gui_material_parts_sheet(const GuiMaterialPalette& light, const GuiMaterialPalette& dark) {
    std::string sheet;
    sheet.reserve(12288U);
    sheet.append("/* gui.material: parts, both schemes. */\n:root {\n  color-scheme: light dark;\n}\n");
    sheet.append("* {\n  font-family: content;\n  font-size: 12px;\n}\n");
    append_key_lamps(sheet);
    append_parts(sheet, light);
    sheet.append("@media (prefers-color-scheme: dark) {\n");
    append_parts(sheet, dark);
    sheet.append("}\n");
    // The reserved gold as each scheme resolves it, and the relations every
    // family holds by construction (derive_gui_material_palette): text at
    // 4.5:1 on every ground layer, and the accent apart from the gold. The
    // grounds are near-neutral and a shelf is a touch deeper than the
    // plane, so no depth order or recession is stated.
    open_rule(sheet, ":root");
    declare(sheet, "reserved", "active-gold " + colour_hex(light.text.gold));
    close_rule(sheet);
    sheet.append("@media (prefers-color-scheme: dark) {\n");
    open_rule(sheet, ":root");
    declare(sheet, "reserved", "active-gold " + colour_hex(dark.text.gold));
    close_rule(sheet);
    sheet.append("}\n");
    sheet.append("@relations {\n"
                 "  text-on-layers: contrast(ink, every-layer, 4.5);\n"
                 "  accent-apart: distinct(accent, reserved(active-gold), 0.03);\n"
                 "}\n");
    return sheet;
}

std::string gui_material_report(const GuiMaterialPalette& light, const GuiMaterialPalette& dark,
                                const std::vector<RelationRow>& rows) {
    std::string report;
    report.reserve(6144U);
    char line[400]{};
    const std::array<const GuiMaterialPalette*, 2> palettes{&light, &dark};
    for (const GuiMaterialPalette* const palette : palettes) {
        std::snprintf(line, sizeof(line),
                      "gui.material %s: plane %s, shelf top %s, recess %s, paper %s, sheet %s; rim %s / %s\n",
                      (*palette).dark ? "dark" : "light", colour_hex((*palette).plane).c_str(),
                      colour_hex((*palette).shelf_top).c_str(), colour_hex((*palette).recess).c_str(),
                      colour_hex((*palette).paper).c_str(), colour_hex((*palette).sheet).c_str(),
                      colour_hex((*palette).rim_shade).c_str(), colour_hex((*palette).rim_light).c_str());
        report.append(line);
        std::snprintf(line, sizeof(line),
                      "  key %s..%s (ink %s), accent %s..%s (ink %s); lamp %s, accent lamp %s; ring %s, boundary %s, "
                      "focus %s; ink %s, muted %s\n",
                      colour_hex((*palette).key_top).c_str(), colour_hex((*palette).key_foot).c_str(),
                      colour_hex((*palette).key_ink).c_str(), colour_hex((*palette).accent_top).c_str(),
                      colour_hex((*palette).accent_foot).c_str(), colour_hex((*palette).accent_ink).c_str(),
                      colour_hex((*palette).lamp).c_str(), colour_hex((*palette).accent_lamp).c_str(),
                      colour_hex((*palette).ring).c_str(), colour_hex((*palette).boundary).c_str(),
                      colour_hex((*palette).focus).c_str(), colour_hex((*palette).ink).c_str(),
                      colour_hex((*palette).muted_ink).c_str());
        report.append(line);
    }
    for (const RelationRow& row : rows) {
        std::snprintf(line, sizeof(line), "%-16s %-40s %7.2f  [%.2f, %.2f]  %s%s\n", row.rule.c_str(),
                      row.subject.c_str(), row.measured, row.minimum, row.maximum,
                      row.verdict == RelationVerdict::pass ? "ok" : "BROKEN", row.dark ? " (dark)" : "");
        report.append(line);
    }
    return report;
}

} // namespace gui_forms::detail
