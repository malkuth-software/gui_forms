#include "perceptual_sheets.hpp"

#include <cstddef>
#include <string>
#include <string_view>

namespace gui_forms::detail {

namespace {

constexpr std::size_t back = static_cast<std::size_t>(DepthLayer::back);
constexpr std::size_t surface = static_cast<std::size_t>(DepthLayer::surface);
constexpr std::size_t raised = static_cast<std::size_t>(DepthLayer::raised);
constexpr std::size_t overlay = static_cast<std::size_t>(DepthLayer::overlay);
constexpr std::size_t rest = static_cast<std::size_t>(DepthState::rest);
constexpr std::size_t hover = static_cast<std::size_t>(DepthState::hover);
constexpr std::size_t pressed = static_cast<std::size_t>(DepthState::pressed);
constexpr std::size_t selected = static_cast<std::size_t>(DepthState::selected);
constexpr std::size_t disabled = static_cast<std::size_t>(DepthState::disabled);

// Pending and invalid cues keep their meaning in either scheme: amber and
// red, dark on light grounds and light on dark ones (3:1 against the
// surface either way).
constexpr std::string_view pending_light_edge = "#8a6100";
constexpr std::string_view invalid_light_edge = "#b00000";
constexpr Color pending_light_fill = Color::rgba(0xff, 0xfb, 0xe5);
constexpr Color invalid_light_fill = Color::rgba(0xff, 0xf0, 0xf0);
constexpr std::string_view pending_dark_edge = "#e0b040";
constexpr std::string_view invalid_dark_edge = "#ff7a70";
constexpr Color pending_dark_fill = Color::rgba(0x3a, 0x33, 0x22);
constexpr Color invalid_dark_fill = Color::rgba(0x3d, 0x26, 0x26);

// Appends `selector {` and its declarations one at a time, then `}`.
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

// A plate's ground and text as one rule's colours.
void declare_plate(std::string& sheet, const DepthPlate& plate) {
    declare_colour(sheet, "background", plate.ground);
    declare_colour(sheet, "color", plate.ink);
    declare_colour(sheet, "muted-color", plate.muted_ink);
    declare_colour(sheet, "glyph-color", plate.ink);
}

void append_floor(std::string& sheet, const PerceptualPalette& palette) {
    const DepthPlate& surface_rest = palette.plates[surface][rest];
    std::string outline("1px ");
    outline.append(colour_hex(palette.focus));
    open_rule(sheet, "*");
    declare_colour(sheet, "color", surface_rest.ink);
    declare_colour(sheet, "muted-color", surface_rest.muted_ink);
    declare_colour(sheet, "glyph-color", surface_rest.ink);
    declare_colour(sheet, "outline-color", palette.focus);
    declare(sheet, "default-outline", outline);
    close_rule(sheet);

    // The back and surface layers: windows and panels.
    open_rule(sheet, ":family(window)");
    declare_plate(sheet, palette.plates[back][rest]);
    declare_border(sheet, palette.divider);
    declare(sheet, "border-radius", "0");
    close_rule(sheet);
    open_rule(sheet, ":family(panel)");
    declare_plate(sheet, surface_rest);
    declare_border(sheet, palette.divider);
    declare(sheet, "border-radius", "0");
    close_rule(sheet);

    // The raised layer: cards and notices; the overlay: tooltips (black
    // text in light, the owner's mandate of 2026-11-11).
    open_rule(sheet, ":family(card), :family(popup), :family(notice)");
    declare_plate(sheet, palette.plates[raised][rest]);
    declare_border(sheet, palette.boundary);
    declare(sheet, "border-radius", "6px");
    close_rule(sheet);
    open_rule(sheet, ":family(tool-tip)");
    declare_plate(sheet, palette.plates[overlay][rest]);
    if (!palette.dark) {
        declare(sheet, "color", "#000000");
    }
    declare_border(sheet, palette.boundary);
    declare(sheet, "border-radius", "4px");
    close_rule(sheet);
    open_rule(sheet,
              ":family(window):state(selected), :family(panel):state(selected), :family(card):state(selected), :family(popup):state(selected), "
              ":family(notice):state(selected), :family(tool-tip):state(selected)");
    declare_plate(sheet, palette.plates[surface][selected]);
    declare(sheet, "border-color", colour_hex(palette.focus));
    close_rule(sheet);

    // Push buttons: the raised layer, hot and pressed plates.
    open_rule(sheet, ":family(button)");
    declare_plate(sheet, palette.plates[raised][rest]);
    declare_border(sheet, palette.boundary);
    declare(sheet, "border-radius", "5px");
    declare(sheet, "keylines", "none");
    close_rule(sheet);
    open_rule(sheet, ":family(button):hover");
    declare_plate(sheet, palette.plates[raised][hover]);
    close_rule(sheet);
    open_rule(sheet, ":family(button):active, :family(button):state(selected)");
    declare_plate(sheet, palette.plates[raised][pressed]);
    close_rule(sheet);

    // Filled controls: the accent.
    DepthPlate accent{};
    accent.ground = palette.accent;
    accent.ink = palette.on_accent;
    accent.muted_ink = palette.on_accent;
    // The accent's edge is the palette's (held at the boundary gate on
    // every layer), and its focus ring is its text: the focus colour is the
    // accent, which would vanish on its face.
    open_rule(sheet, ":family(accent-button)");
    declare_plate(sheet, accent);
    declare_border(sheet, palette.accent_edge);
    declare_colour(sheet, "outline-color", palette.on_accent);
    declare(sheet, "border-radius", "5px");
    declare(sheet, "keylines", "none");
    close_rule(sheet);
    accent.ground = palette.accent_hover;
    open_rule(sheet, ":family(accent-button):hover");
    declare_plate(sheet, accent);
    declare(sheet, "border-color", colour_hex(palette.accent_hover_edge));
    close_rule(sheet);
    accent.ground = palette.accent_pressed;
    open_rule(sheet, ":family(accent-button):active");
    declare_plate(sheet, accent);
    declare(sheet, "border-color", colour_hex(palette.accent_pressed_edge));
    close_rule(sheet);

    const std::string_view pending_edge = palette.dark ? pending_dark_edge : pending_light_edge;
    const std::string_view invalid_edge = palette.dark ? invalid_dark_edge : invalid_light_edge;
    const Color pending_fill = palette.dark ? pending_dark_fill : pending_light_fill;
    const Color invalid_fill = palette.dark ? invalid_dark_fill : invalid_light_fill;
    // The raised layer's muted ink, held 4.5:1 on both cue fills (a field's
    // placeholder text stays readable while it is pending or invalid). Both
    // fills lie on the same side of the ink (light in light, dark in dark),
    // and each step only moves the ink away from both, so the second step
    // never undoes the first: together they solve for both.
    Color cue_muted = with_contrast(palette.plates[raised][rest].muted_ink, invalid_fill, 4.5, !palette.dark);
    cue_muted = with_contrast(cue_muted, pending_fill, 4.5, !palette.dark);
    open_rule(sheet, ":family(button):state(pending), :family(accent-button):state(pending)");
    declare(sheet, "border-color", pending_edge);
    close_rule(sheet);
    open_rule(sheet, ":family(button):invalid, :family(accent-button):invalid");
    declare(sheet, "border-color", invalid_edge);
    close_rule(sheet);
    open_rule(sheet, ":family(button):disabled, :family(accent-button):disabled");
    declare_colour(sheet, "background", palette.plates[surface][disabled].ground);
    declare(sheet, "border-color", colour_hex(palette.divider));
    close_rule(sheet);

    // Toolbar buttons: clear until hot; the active tool is the reserved
    // gold, from which the accent is kept apart.
    open_rule(sheet, ":family(command-button)");
    declare(sheet, "background", "#ffffff00");
    declare(sheet, "border", "1px solid #ffffff00");
    declare(sheet, "border-radius", "5px");
    close_rule(sheet);
    open_rule(sheet, ":family(command-button):hover");
    declare_plate(sheet, palette.plates[surface][hover]);
    declare(sheet, "border-color", colour_hex(palette.boundary));
    close_rule(sheet);
    open_rule(sheet, ":family(command-button):active");
    declare_plate(sheet, palette.plates[surface][pressed]);
    declare(sheet, "border-color", colour_hex(palette.boundary));
    close_rule(sheet);
    DepthPlate gold{};
    gold.ground = palette.gold;
    gold.ink = palette.on_gold;
    gold.muted_ink = palette.on_gold;
    open_rule(sheet, ":family(command-button):state(selected)");
    declare_plate(sheet, gold);
    declare(sheet, "border-color", colour_hex(palette.gold_edge));
    declare_colour(sheet, "outline-color", palette.on_gold);
    close_rule(sheet);

    // Fields and choices: the raised layer in the boundary; hot and open,
    // the focus colour.
    open_rule(sheet, ":family(editor)");
    declare_plate(sheet, palette.plates[raised][rest]);
    declare_border(sheet, palette.boundary);
    declare(sheet, "border-radius", "4px");
    close_rule(sheet);
    open_rule(sheet, ":family(choice)");
    declare_plate(sheet, palette.plates[raised][rest]);
    declare_colour(sheet, "glyph-color", palette.focus);
    declare_border(sheet, palette.boundary);
    declare(sheet, "border-radius", "3px");
    close_rule(sheet);
    // Open, a choice is the raised layer's pressed plate: its ground and the
    // inks the derivation holds on it.
    open_rule(sheet, ":family(choice):active");
    declare_plate(sheet, palette.plates[raised][pressed]);
    close_rule(sheet);
    open_rule(sheet, ":family(progress)");
    declare_plate(sheet, surface_rest);
    declare_border(sheet, palette.boundary);
    declare(sheet, "border-radius", "4px");
    close_rule(sheet);
    open_rule(sheet,
              ":family(editor):hover, :family(progress):hover, :family(editor):active, :family(progress):active, "
              ":family(choice):hover");
    declare(sheet, "border-color", colour_hex(palette.focus));
    close_rule(sheet);
    open_rule(sheet, ":family(choice):state(pending), :family(editor):state(pending), :family(progress):state(pending)");
    declare_colour(sheet, "background", pending_fill);
    declare(sheet, "border-color", pending_edge);
    declare_colour(sheet, "muted-color", cue_muted);
    close_rule(sheet);
    open_rule(sheet, ":family(choice):invalid, :family(editor):invalid, :family(progress):invalid");
    declare_colour(sheet, "background", invalid_fill);
    declare(sheet, "border-color", invalid_edge);
    declare_colour(sheet, "muted-color", cue_muted);
    close_rule(sheet);
    open_rule(sheet, ":family(choice):disabled, :family(editor):disabled, :family(progress):disabled");
    declare_colour(sheet, "background", palette.plates[surface][disabled].ground);
    declare(sheet, "border-color", colour_hex(palette.divider));
    close_rule(sheet);
    accent.ground = palette.accent;
    open_rule(sheet, ":family(progress):state(selected)");
    declare_plate(sheet, accent);
    declare(sheet, "border-color", colour_hex(palette.boundary));
    close_rule(sheet);
    open_rule(sheet, ":family(progress):state(selected):disabled");
    declare_colour(sheet, "background", palette.plates[surface][disabled].ground);
    declare(sheet, "border-color", colour_hex(palette.divider));
    close_rule(sheet);

    // Rows and menu items: the selected plate while hot, open or selected.
    open_rule(sheet, ":family(menu-item), :family(selection)");
    declare(sheet, "background", "#ffffff00");
    declare(sheet, "border", "1px solid #ffffff00");
    declare(sheet, "border-radius", "4px");
    close_rule(sheet);
    open_rule(sheet,
              ":family(menu-item):hover, :family(menu-item):active, :family(menu-item):state(selected), "
              ":family(selection):hover, :family(selection):active, :family(selection):state(selected)");
    declare_plate(sheet, palette.plates[surface][selected]);
    declare(sheet, "border-color", colour_hex(palette.focus));
    declare_colour(sheet, "outline-color", palette.focus);
    close_rule(sheet);
    open_rule(sheet, ":family(menu-item):state(selected):disabled, :family(selection):state(selected):disabled");
    declare_colour(sheet, "background", palette.plates[surface][disabled].ground);
    declare(sheet, "border-color", colour_hex(palette.divider));
    close_rule(sheet);

    open_rule(sheet, ":family(link), :family(visited-link)");
    declare(sheet, "background", "#ffffff00");
    declare(sheet, "border", "1px solid #ffffff00");
    declare(sheet, "border-radius", "0");
    declare_colour(sheet, "color", palette.link);
    declare_colour(sheet, "glyph-color", palette.link);
    close_rule(sheet);

    open_rule(sheet, ":family(badge)");
    declare_plate(sheet, accent);
    declare_border(sheet, palette.accent);
    declare(sheet, "border-radius", "7px");
    close_rule(sheet);
    open_rule(sheet, ":family(badge):disabled");
    declare_colour(sheet, "background", palette.plates[surface][disabled].ground);
    declare(sheet, "border-color", colour_hex(palette.divider));
    close_rule(sheet);

    const DepthPlate& faded = palette.plates[surface][disabled];
    open_rule(sheet, ":disabled, :state(selected):disabled");
    declare_colour(sheet, "color", faded.ink);
    declare_colour(sheet, "muted-color", faded.ink);
    declare_colour(sheet, "glyph-color", faded.ink);
    close_rule(sheet);
}

void append_parts(std::string& sheet, const PerceptualPalette& palette) {
    const DepthPlate& surface_rest = palette.plates[surface][rest];
    std::string top_line("inset 0 1px 0 ");
    top_line.append(colour_hex(palette.divider));
    std::string foot_line("inset 0 -1px 0 ");
    foot_line.append(colour_hex(palette.divider));
    open_rule(sheet, "menu-strip::part(face), tool-strip::part(face), tool-strip-panel::part(face)");
    declare_colour(sheet, "background", surface_rest.ground);
    declare(sheet, "border", "none");
    declare(sheet, "box-shadow", foot_line);
    close_rule(sheet);
    open_rule(sheet, "status-strip::part(face)");
    declare_colour(sheet, "background", surface_rest.ground);
    declare(sheet, "border", "none");
    declare(sheet, "box-shadow", top_line);
    close_rule(sheet);
    // Tabs: the surface at rest, the raised layer selected with the
    // accent along its top.
    std::string accent_top("inset 0 2px 0 ");
    accent_top.append(colour_hex(palette.accent));
    open_rule(sheet, "tab-control::part(tab), page-strip::part(tab)");
    declare_colour(sheet, "background", surface_rest.ground);
    declare_border(sheet, palette.divider);
    declare(sheet, "border-radius", "5px");
    close_rule(sheet);
    open_rule(sheet, "tab-control::part(tab):hover, page-strip::part(tab):hover");
    declare_colour(sheet, "background", palette.plates[surface][hover].ground);
    close_rule(sheet);
    open_rule(sheet, "tab-control::part(tab):state(selected), page-strip::part(tab):state(selected)");
    declare_colour(sheet, "background", palette.plates[raised][rest].ground);
    declare(sheet, "border-color", colour_hex(palette.boundary));
    declare(sheet, "box-shadow", accent_top);
    close_rule(sheet);
    // Scroll bars: the back layer's track, a pressed-surface thumb.
    open_rule(sheet, "h-scroll-bar::part(track), v-scroll-bar::part(track)");
    declare_colour(sheet, "background", palette.plates[back][rest].ground);
    declare(sheet, "border", "none");
    close_rule(sheet);
    open_rule(sheet, "h-scroll-bar::part(thumb), v-scroll-bar::part(thumb)");
    declare_colour(sheet, "background", palette.plates[surface][pressed].ground);
    declare_border(sheet, palette.divider);
    declare(sheet, "border-radius", "4px");
    declare(sheet, "keylines", "none");
    close_rule(sheet);
    open_rule(sheet, "h-scroll-bar::part(thumb):hover, v-scroll-bar::part(thumb):hover");
    declare_colour(sheet, "background", palette.plates[surface][selected].ground);
    declare(sheet, "border-color", colour_hex(palette.focus));
    close_rule(sheet);
    open_rule(sheet, "list-view::part(group-band), property-list::part(group-header)");
    declare_colour(sheet, "background", surface_rest.ground);
    declare(sheet, "border", "none");
    declare(sheet, "box-shadow", foot_line);
    close_rule(sheet);
    open_rule(sheet, "splitter::part(face), split-container::part(seam)");
    declare_colour(sheet, "background", palette.plates[back][rest].ground);
    close_rule(sheet);
    open_rule(sheet, "window");
    declare_colour(sheet, "band-lit-color", palette.accent);
    close_rule(sheet);
}


// One role `<name>: <foreground> on <background>;` or `<name>: <colour>;`.
void declare_pair(std::string& sheet, std::string_view role, Color foreground, Color background) {
    sheet.append("  ");
    sheet.append(role);
    sheet.append(": ");
    sheet.append(colour_hex(foreground));
    sheet.append(" on ");
    sheet.append(colour_hex(background));
    sheet.append(";\n");
}

// The built-in roles from one scheme's plates (theme_rules.hpp ColourRole):
// paper the raised layer, soft paper the surface, chrome the back, the
// near-white stock the overlay; the status inks held at 4.5:1 on paper.
void append_roles(std::string& sheet, const PerceptualPalette& palette) {
    const DepthPlate& paper = palette.plates[raised][rest];
    const DepthPlate& soft = palette.plates[surface][rest];
    const DepthPlate& chrome = palette.plates[back][rest];
    const DepthPlate& chrome_low = palette.plates[back][pressed];
    const DepthPlate& stock = palette.plates[overlay][rest];
    const DepthPlate& chosen = palette.plates[raised][selected];
    const DepthPlate& chrome_off = palette.plates[back][disabled];
    const DepthPlate& paper_off = palette.plates[raised][disabled];
    const bool dark = palette.dark;
    const Color signal = with_contrast(Color::rgba(0xb4, 0x41, 0x3c), paper.ground, 4.5, !dark);
    const Color success = with_contrast(Color::rgba(0x2e, 0x7d, 0x4f), paper.ground, 4.5, !dark);
    const Color pending_tint = mix_in_oklab(paper.ground, palette.gold, dark ? 0.18 : 0.22);
    const Color invalid_tint = mix_in_oklab(paper.ground, Color::rgba(0xd0, 0x30, 0x30), dark ? 0.18 : 0.12);
    const Color pending = with_contrast(Color::rgba(0x6d, 0x52, 0x00), pending_tint, 4.5, !dark);
    const Color invalid = with_contrast(Color::rgba(0x9b, 0x1c, 0x1c), invalid_tint, 4.5, !dark);
    declare_pair(sheet, "ink-on-paper", paper.ink, paper.ground);
    declare_pair(sheet, "muted-ink-on-paper", paper.muted_ink, paper.ground);
    declare_pair(sheet, "ink-on-soft-paper", soft.ink, soft.ground);
    declare_pair(sheet, "ink-on-chrome", chrome.ink, chrome.ground);
    declare_pair(sheet, "ink-on-chrome-low", chrome_low.ink, chrome_low.ground);
    declare_pair(sheet, "ink-on-near-white-stock", stock.ink, stock.ground);
    declare_pair(sheet, "selection-ink-on-selection", chosen.ink, chosen.ground);
    declare_pair(sheet, "ink-on-gold", palette.on_gold, palette.gold);
    declare_pair(sheet, "on-accent-on-accent", palette.on_accent, palette.accent);
    declare_pair(sheet, "signal-on-paper", signal, paper.ground);
    declare_pair(sheet, "success-on-paper", success, paper.ground);
    declare_pair(sheet, "pending-ink-on-tint", pending, pending_tint);
    declare_pair(sheet, "invalid-ink-on-tint", invalid, invalid_tint);
    declare_pair(sheet, "disabled-ink-on-chrome", chrome_off.ink, chrome_off.ground);
    declare_pair(sheet, "disabled-ink-on-paper", paper_off.ink, paper.ground);
    declare_pair(sheet, "command-link-ink-on-paper", palette.link, paper.ground);
    const Color highlight = mix_in_oklab(chrome.ground, Color::rgba(255, 255, 255), dark ? 0.12 : 0.7);
    const Color middle = mix_in_oklab(chrome.ground, palette.boundary, 0.33);
    const Color low = mix_in_oklab(chrome.ground, palette.boundary, 0.66);
    const Color dark_line = mix_in_oklab(palette.boundary, paper.ink, 0.3);
    const Color shadow = mix_in_oklab(palette.boundary, Color::rgba(0, 0, 0), 0.4);
    declare_colour(sheet, "chrome-highlight", highlight);
    declare_colour(sheet, "chrome", chrome.ground);
    declare_colour(sheet, "chrome-middle", middle);
    declare_colour(sheet, "chrome-low", low);
    declare_colour(sheet, "ordinary-line", palette.boundary);
    declare_colour(sheet, "dark-line", dark_line);
    declare_colour(sheet, "shadow", shadow);
    declare_colour(sheet, "selection-line", palette.accent);
    declare_colour(sheet, "focus", palette.focus);
}

} // namespace

std::string perceptual_floor_sheet(const PerceptualPalette& palette) {
    std::string sheet;
    sheet.reserve(12288U);
    sheet.append(palette.dark ? "/* lodestone, dark: derived from its seed (gui_forms/theme/perception). */\n\n"
                              : "/* lodestone, light: derived from its seed (gui_forms/theme/perception). */\n\n");
    append_floor(sheet, palette);
    return sheet;
}

std::string perceptual_parts_sheet(const PerceptualPalette& light, const PerceptualPalette& dark) {
    std::string sheet;
    sheet.reserve(8192U);
    sheet.append("/* lodestone: parts, both schemes, derived from its seed. */\n:root {\n  color-scheme: light dark;\n}\n");
    sheet.append("* {\n  font-family: content;\n  font-size: 12px;\n}\n");
    append_parts(sheet, light);
    sheet.append("@media (prefers-color-scheme: dark) {\n");
    append_parts(sheet, dark);
    sheet.append("}\n");
    // Perceptual depth: the reserved gold as each scheme resolves it, and
    // the relations the seeded theme's families hold for any seed. Its
    // overlay families (menu items, tooltips) take the surface's plate, and
    // in dark a pressed menu item lightens, so neither the overlay's place
    // in the order nor a pressed state's depth is stated.
    open_rule(sheet, ":root");
    declare(sheet, "reserved", "active-gold " + colour_hex(light.gold));
    close_rule(sheet);
    sheet.append("@media (prefers-color-scheme: dark) {\n");
    open_rule(sheet, ":root");
    declare(sheet, "reserved", "active-gold " + colour_hex(dark.gold));
    close_rule(sheet);
    sheet.append("}\n");
    sheet.append("@relations {\n"
                 "  depth-order: order(back, surface, raised);\n"
                 "  text-on-layers: contrast(ink, every-layer, 4.5);\n"
                 "  quiet-hover: near(rest, hover, 0, 0.1);\n"
                 "  accent-apart: distinct(accent, reserved(active-gold), 0.03);\n");
    // Atmospheric order: the back greyest, the tint growing toward the
    // front. A neutral seed tints no layer, and states none.
    if (oklch_of(light.plates[2][0].ground).chroma > 0.002) {
        sheet.append("  depth-recede: recede(back, surface, raised, 0.002);\n");
    }
    sheet.append("}\n");
    return sheet;
}

std::string perceptual_seed_base_sheet(const PerceptualPalette& light, const PerceptualPalette& dark) {
    std::string sheet{};
    sheet.append("/* The seed's base: its roles. */\n");
    open_rule(sheet, ":root");
    append_roles(sheet, light);
    close_rule(sheet);
    sheet.append("@media (prefers-color-scheme: dark) {\n");
    open_rule(sheet, ":root");
    append_roles(sheet, dark);
    close_rule(sheet);
    sheet.append("}\n");
    // Its reserved gold and relations follow in the parts sheet.
    return sheet;
}

} // namespace gui_forms::detail
