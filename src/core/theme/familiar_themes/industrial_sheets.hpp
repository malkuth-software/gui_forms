#pragma once

#include <string_view>

namespace gui_forms::detail {

// The stock `industrial` theme's sheets (gap E8, owner-approved
// 2026-11-22): the owner's skeudoindustrial look, from the process-control
// study (notes:experiments/industrial-surfaces/demo.html) and the GOST
// machine-tool paints (research/soviet_paints.md; the palette and its
// sources in demo/themes/gost_paints).
//
// The look, by role:
// - Panels: blasted enamel over ГОСТ 397, the blue-green "industrial teal"
//   of ГОСТ 22133-86 (#4d676d), at the study's seed 11 over the fitted
//   presets' metal (#a3a3a3). Group boxes sit a unit proud of the panel.
//   Bands (menu, tool and status strips, a task dialog's caption) are the
//   heavier coat over ГОСТ 832, the dark grey (#656f74).
// - Type: the study's ivory enamel ink (ГОСТ 224, #ccc7ac), lightened to
//   #efebda in light so that it meets 4.5:1 on ГОСТ 397 (the study's ink
//   is 3.6:1). Controls use the control face (Portsmouth Rapids); keys'
//   legends use Portsmouth Mono, spaced, as the study's key legends.
// - Keys (push buttons): pale mint ГОСТ 319 in orange peel, seated 6 % of
//   their shorter side above the panel. The owner's key rules: the
//   default button is lit as the study's CANCEL, constantly (white
//   plastic over red lamps, its glow inside its face); every other key
//   lights as OK lights, by state, while it is held (clear over a frosted
//   back, green). The danger key is the signal red lit from inside.
// - Wells (check boxes, radio wells, lamp bezels): hammertone over ГОСТ
//   397 with grey-silver flake (ГОСТ 810), sunk 10 %. Radio buttons draw
//   their marks as jewel lamps (ThemeGeometryTokens::lamp_choices), lit
//   green while chosen; check boxes keep their wells, since lamps form a
//   radio choice, never a switch. Lamps are never keys: an indicator
//   lamp's bezel is a sunk ring with no key's seat or lighting.
// - Fields and lists: dark wells of ГОСТ 356 (dark blue-green), as an
//   instrument's display, with the ivory ink; so that every text the
//   floor's families draw over a panel, a well or a row is the same ink.
// - Tooltips: black on the cream of electrical cabinet interiors (ГОСТ
//   270), the owner's mandate of black tooltip text (2026-11-11).
//
// Dark: the same panel at night. The panels are ГОСТ 356 (#294948), the
// study's own ivory ink stands (5.8:1 there), keys are the mint dimmed,
// fields are near-black wells with a light lip, bands a darker grey. A
// finish keeps its grain; only its paint changes.
//
// Contrast: every enabled family's text meets 4.5:1 on its face and every
// boundary, glyph and focus ring 3:1 (tests/familiar_themes_tests); the
// notes beside the values say where a GOST card was moved to meet them.

inline constexpr std::string_view industrial_floor_sheet =
    R"css(/* industrial: the floor, light (the process-control study's panel).
   Panels ГОСТ 397 #4d676d with the ivory ink lightened to #efebda (5.1:1;
   the study's #ccc7ac is 3.6:1). Keys pale mint ГОСТ 319 #b4c4b2 with
   a lighter lip #c8d5c6 (4.0:1 on the panel) and a near-black legend.
   Fields and lists are wells of ГОСТ 356 #294948 rimmed in near-black
   #0a0f10 (3.2:1 on the panel). Links are the cream ГОСТ 270 lightened
   to #f6e2b8 (4.7:1; the card's #e7ca96 is 3.8:1). A hot row or command
   is a step darker than the panel, framed in the study's ivory (3.6:1);
   a selected one is the deep teal-blue ГОСТ 498 darkened to #186575. */

* {
  color: #efebda;
  muted-color: #e8e4d0;
  glyph-color: #efebda;
  outline-color: #efebda;
  default-outline: 1px #e7ca96;
}

:family(window), :family(panel) {
  background: #4d676d;
  border: 1px solid #3b5156;
  border-radius: 0;
}
:family(card), :family(notice) {
  background: #42595e;
  border: 1px solid #b4c4b2;
  border-radius: 2px;
}
:family(tool-tip) {
  background: #e7ca96;
  border: 1px solid #000000;
  border-radius: 2px;
  color: #000000;
  muted-color: #3b3220;
  glyph-color: #000000;
  outline-color: #000000;
}
:family(window):state(selected), :family(panel):state(selected), :family(card):state(selected),
:family(notice):state(selected) {
  background: #186575;
  border-color: #b4c4b2;
}
:family(tool-tip):state(selected) {
  background: #f2dcae;
  border-color: #000000;
}

:family(button) {
  background: #b4c4b2;
  border: 1px solid #c8d5c6;
  border-radius: 3px;
  color: #1a1f1b;
  muted-color: #2f3a31;
  glyph-color: #1a1f1b;
  outline-color: #1a1f1b;
}
:family(button):hover {
  background: #c2d0c0;
}
:family(button):active {
  background: #a3b5a1;
}
:family(button):state(selected) {
  background: #9cb09a;
}
:family(button):state(pending) {
  border-color: #e7ca96;
}
:family(button):invalid {
  border-color: #f4a89c;
}

:family(accent-button) {
  background: #f2efe4;
  border: 1px solid #ffffff;
  border-radius: 3px;
  color: #6e1a10;
  muted-color: #6e1a10;
  glyph-color: #6e1a10;
  outline-color: #6e1a10;
}
:family(accent-button):hover {
  background: #fbf8ee;
}
:family(accent-button):active {
  background: #e2ddd0;
}
:family(accent-button):state(pending) {
  border-color: #e7ca96;
}
:family(accent-button):invalid {
  border-color: #f4a89c;
}

:family(command-button) {
  background: #4d676d00;
  border: 1px solid #4d676d00;
  border-radius: 2px;
}
:family(command-button):hover {
  background: #465f64;
  border-color: #ccc7ac;
}
:family(command-button):active {
  background: #3d5257;
  border-color: #ccc7ac;
}
:family(command-button):state(selected) {
  background: #2f454a;
  border-color: #ccc7ac;
}

:family(choice), :family(editor) {
  background: #294948;
  border: 1px solid #0a0f10;
  border-radius: 2px;
}
:family(choice):hover, :family(editor):hover {
  border-color: #000000;
}
:family(choice):active, :family(editor):active {
  border-color: #e7ca96;
}
:family(choice):state(pending), :family(editor):state(pending) {
  background: #36402a;
  border-color: #e7ca96;
}
:family(choice):invalid, :family(editor):invalid {
  background: #4a2f2b;
  border-color: #f4a89c;
}

:family(progress) {
  background: #1f3537;
  border: 1px solid #0a0f10;
  border-radius: 2px;
}
:family(progress):state(selected) {
  background: #45a063;
  border-color: #45a063;
  color: #000000;
  muted-color: #102414;
  glyph-color: #000000;
}

:family(menu-item), :family(selection) {
  background: #4d676d00;
  border: 1px solid #4d676d00;
  border-radius: 2px;
}
:family(selection) {
  border-radius: 0;
}
:family(menu-item):hover, :family(menu-item):active, :family(selection):hover, :family(selection):active {
  background: #465f64;
  border-color: #ccc7ac;
}
:family(menu-item):state(selected), :family(selection):state(selected) {
  background: #186575;
  border-color: #ccc7ac;
}

:family(link), :family(visited-link) {
  background: #4d676d00;
  border: 1px solid #4d676d00;
  border-radius: 0;
}
:family(link) {
  color: #f6e2b8;
  glyph-color: #f6e2b8;
}
:family(visited-link) {
  color: #d6e6d2;
  glyph-color: #d6e6d2;
}

:family(badge) {
  background: #e7ca96;
  border: 1px solid #e7ca96;
  border-radius: 2px;
  color: #1a1f1b;
  muted-color: #1a1f1b;
  glyph-color: #1a1f1b;
}

:disabled, :state(selected):disabled {
  color: #a2b0ad;
  muted-color: #a2b0ad;
  glyph-color: #a2b0ad;
}
:family(button):disabled, :family(button):state(selected):disabled {
  background: #7d8b7c;
  border-color: #6b7a6c;
  color: #46524a;
  muted-color: #46524a;
  glyph-color: #46524a;
}
:family(accent-button):disabled {
  background: #7d8b7c;
  border-color: #6b7a6c;
  color: #46524a;
  muted-color: #46524a;
  glyph-color: #46524a;
  outline-color: #1a1f1b;
}
:family(choice):disabled, :family(editor):disabled, :family(progress):disabled,
:family(progress):state(selected):disabled {
  background: #415559;
  border-color: #5a6e72;
}
:family(badge):disabled {
  background: #415559;
  border-color: #5a6e72;
}
)css";

inline constexpr std::string_view industrial_dark_floor_sheet =
    R"css(/* industrial, dark: the panel at night. Panels ГОСТ 356 #294948 with
   the study's ivory ink #ccc7ac (5.8:1). Keys the mint dimmed to #8fa08d
   with a lip #a3b3a1 (3.5:1 on the panel). Fields are near-black wells
   rimmed in light grey ГОСТ 505 #9db4ae (4.5:1 on the panel; a dark rim
   cannot reach 3:1 there). Links are the cream ГОСТ 270 #e7ca96 (6.2:1),
   visited ones the pale mint ГОСТ 319 (5.4:1). A selected row is the
   deep teal-blue ГОСТ 498 darkened to #134e59. */

* {
  color: #ccc7ac;
  muted-color: #c4bfa5;
  glyph-color: #ccc7ac;
  outline-color: #ccc7ac;
  default-outline: 1px #e7ca96;
}

:family(window), :family(panel) {
  background: #294948;
  border: 1px solid #1d3433;
  border-radius: 0;
}
:family(card), :family(notice) {
  background: #213b3a;
  border: 1px solid #9db4ae;
  border-radius: 2px;
}
:family(tool-tip) {
  background: #d9bf8f;
  border: 1px solid #e7ca96;
  border-radius: 2px;
  color: #000000;
  muted-color: #3b3220;
  glyph-color: #000000;
  outline-color: #000000;
}
:family(window):state(selected), :family(panel):state(selected), :family(card):state(selected),
:family(notice):state(selected) {
  background: #134e59;
  border-color: #9db4ae;
}
:family(tool-tip):state(selected) {
  background: #e7ca96;
  border-color: #f2dcae;
}

:family(button) {
  background: #8fa08d;
  border: 1px solid #a3b3a1;
  border-radius: 3px;
  color: #141814;
  muted-color: #141814;
  glyph-color: #141814;
  outline-color: #141814;
}
:family(button):hover {
  background: #9aab98;
}
:family(button):active {
  background: #7e907c;
}
:family(button):state(selected) {
  background: #788a76;
}
:family(button):state(pending) {
  border-color: #e7ca96;
}
:family(button):invalid {
  border-color: #f4a89c;
}

:family(accent-button) {
  background: #e9e4d6;
  border: 1px solid #f4f0e4;
  border-radius: 3px;
  color: #6e1a10;
  muted-color: #6e1a10;
  glyph-color: #6e1a10;
  outline-color: #6e1a10;
}
:family(accent-button):hover {
  background: #f2eee2;
}
:family(accent-button):active {
  background: #d8d2c2;
}
:family(accent-button):state(pending) {
  border-color: #e7ca96;
}
:family(accent-button):invalid {
  border-color: #f4a89c;
}

:family(command-button) {
  background: #29494800;
  border: 1px solid #29494800;
  border-radius: 2px;
}
:family(command-button):hover {
  background: #335151;
  border-color: #9db4ae;
}
:family(command-button):active {
  background: #1d3433;
  border-color: #9db4ae;
}
:family(command-button):state(selected) {
  background: #163030;
  border-color: #9db4ae;
}

:family(choice), :family(editor) {
  background: #142625;
  border: 1px solid #9db4ae;
  border-radius: 2px;
}
:family(choice):hover, :family(editor):hover {
  border-color: #b4c4b2;
}
:family(choice):active, :family(editor):active {
  border-color: #e7ca96;
}
:family(choice):state(pending), :family(editor):state(pending) {
  background: #2b2d1c;
  border-color: #e7ca96;
}
:family(choice):invalid, :family(editor):invalid {
  background: #3a1f1c;
  border-color: #f4a89c;
}

:family(progress) {
  background: #142625;
  border: 1px solid #9db4ae;
  border-radius: 2px;
}
:family(progress):state(selected) {
  background: #3f9459;
  border-color: #3f9459;
  color: #000000;
  muted-color: #0c1c10;
  glyph-color: #000000;
}

:family(menu-item), :family(selection) {
  background: #29494800;
  border: 1px solid #29494800;
  border-radius: 2px;
}
:family(selection) {
  border-radius: 0;
}
:family(menu-item):hover, :family(menu-item):active, :family(selection):hover, :family(selection):active {
  background: #335151;
  border-color: #9db4ae;
}
:family(menu-item):state(selected), :family(selection):state(selected) {
  background: #134e59;
  border-color: #9db4ae;
}

:family(link), :family(visited-link) {
  background: #29494800;
  border: 1px solid #29494800;
  border-radius: 0;
}
:family(link) {
  color: #e7ca96;
  glyph-color: #e7ca96;
}
:family(visited-link) {
  color: #b4c4b2;
  glyph-color: #b4c4b2;
}

:family(badge) {
  background: #e7ca96;
  border: 1px solid #e7ca96;
  border-radius: 2px;
  color: #141814;
  muted-color: #141814;
  glyph-color: #141814;
}

:disabled, :state(selected):disabled {
  color: #7d8f8c;
  muted-color: #7d8f8c;
  glyph-color: #7d8f8c;
}
:family(button):disabled, :family(button):state(selected):disabled {
  background: #3d5252;
  border-color: #4a6060;
}
:family(accent-button):disabled {
  background: #3d5252;
  border-color: #4a6060;
  outline-color: #ccc7ac;
}
:family(choice):disabled, :family(editor):disabled, :family(progress):disabled,
:family(progress):state(selected):disabled {
  background: #24393a;
  border-color: #3a5050;
}
:family(badge):disabled {
  background: #24393a;
  border-color: #3a5050;
}
)css";

inline constexpr std::string_view industrial_parts_sheet =
    R"css(/* industrial: parts (gap E8). */
/* The theme has a light and a dark variant: the dark media rules below
   apply in a dark window. */
:root {
  color-scheme: light dark;
}

/* Type: the control face throughout; keys' legends in Portsmouth Mono,
   spaced as the study's key legends; group captions spaced as its title. */
* {
  font-family: control;
  font-size: 12px;
}
button {
  font-family: Portsmouth Mono;
  letter-spacing: 1px;
}
group-box, scaled-group-box {
  letter-spacing: 1px;
}

/* Panels: blasted enamel over ГОСТ 397 at the study's seed 11. A glint
   on a panel this size is past the bake budget, so it is painted from the
   window's world finish tiles; neighbouring panels meet without a seam.
   Group boxes sit a unit proud of the panel. */
panel::part(face), group-box::part(face), scaled-group-box::part(face), tab-control::part(display),
task-dialog::part(face) {
  background: finish(blasted-enamel-glint, #4d676d, #a3a3a3, 11);
}
group-box::part(face), scaled-group-box::part(face) {
  seat: 1px;
}
/* Bands: the heavier coat over ГОСТ 832. */
menu-strip::part(face), tool-strip::part(face), status-strip::part(face), task-dialog::part(caption-band) {
  background: finish(blasted-enamel-heavy-glint, #656f74, #a3a3a3, 11);
  border: none;
}
tab-control::part(tab), page-strip::part(tab) {
  background: #3b5156;
  border: 1px solid #b4c4b2;
}
tab-control::part(tab):state(selected), page-strip::part(tab):state(selected) {
  background: finish(blasted-enamel-glint, #4d676d, #a3a3a3, 11);
}

/* Keys: pale mint ГОСТ 319 in orange peel over the grey-green ГОСТ 365,
   seated above the panel. A key lights as the study's OK lights, by
   state: while it is held, clear over a frosted back, green, pressed
   down. */
button::part(face) {
  background: finish(orange-peel, #b4c4b2, #80948a, 7);
  seat: 6%;
}
button:hover::part(face) {
  background: finish(orange-peel, #c2d0c0, #80948a, 7);
}
button:active::part(face) {
  background: radial-gradient(circle at 50% 55%, #f4fff2, #d9ecd6 70%);
  glow: #6fff89 5px;
  glow-placement: over;
  seat: 2%;
}
button:disabled::part(face) {
  background: finish(orange-peel, #7d8b7c, #6b7a6c, 7);
  glow: none;
  seat: 3%;
}
/* The default key is lit as the study's CANCEL, constantly: white
   plastic over red lamps, the glow placed over the face, inside its edge,
   so no light reaches the panel or a neighbour. Held, it goes down and
   stays lit. A disabled key is never the default: it is unlit. */
button:default::part(face) {
  background: radial-gradient(circle at 50% 55%, #fffaf2, #f1ece2 70%);
  glow: #ff6138 5px;
  glow-placement: over;
  seat: 6%;
}
button:default:active::part(face) {
  background: radial-gradient(circle at 50% 55%, #fff6ec, #e9e2d6 70%);
  glow: #ff6138 6px;
  glow-placement: over;
  seat: 2%;
}
button:default:disabled::part(face) {
  background: finish(orange-peel, #7d8b7c, #6b7a6c, 7);
  glow: none;
  seat: 3%;
}
button:default:disabled {
  default-outline: 0px #e7ca96;
}
/* The danger key: the signal red lit from a lamp inside it, its heart
   brighter than its rim (red is outside the GOST machine-tool palette;
   ГОСТ 12.4.026's signal red). Its legend is the cream ГОСТ 270. */
button::part(face):state(danger) {
  background: radial-gradient(circle at 50% 60%, #d4553f, #9c3128 80%);
  glow: #ff6a4a 4px;
  glow-placement: over;
  seat: 6%;
}
button::part(label):state(danger) {
  color: #e7ca96;
}

/* Small keys: scroll thumbs and arrows, spin arrows, slider and switch
   thumbs, in the keys' orange peel; tracks sunk in the panel. */
h-scroll-bar::part(thumb), v-scroll-bar::part(thumb), h-scroll-bar::part(increment-arrow),
h-scroll-bar::part(decrement-arrow), v-scroll-bar::part(increment-arrow), v-scroll-bar::part(decrement-arrow),
numeric-up-down::part(increment-arrow), numeric-up-down::part(decrement-arrow), track-bar::part(thumb),
toggle-switch::part(thumb) {
  background: finish(orange-peel, #b4c4b2, #80948a, 7);
  border: 1px solid #c8d5c6;
}
h-scroll-bar::part(track), v-scroll-bar::part(track), track-bar::part(track), toggle-switch::part(track) {
  background: #33464b;
  border: 1px solid #0a0f10;
  seat: -10%;
}
h-scroll-bar::part(increment-glyph), h-scroll-bar::part(decrement-glyph), v-scroll-bar::part(increment-glyph),
v-scroll-bar::part(decrement-glyph), numeric-up-down::part(increment-glyph),
numeric-up-down::part(decrement-glyph) {
  glyph-color: #1a1f1b;
}
progress-bar::part(track) {
  background: #1f3537;
  border: 1px solid #0a0f10;
  seat: -10%;
}
progress-bar::part(fill) {
  background: linear-gradient(to bottom, #7fd29a, #45a063 60%, #2f7a48);
}

/* Wells: hammertone over ГОСТ 397 with grey-silver ГОСТ 810 flake, sunk
   into the panel. */
check-box::part(well), radio-button::part(well) {
  background: finish(hammertone, #4d676d, #8d9695, 3);
  seat: -10%;
}

/* Indicator lamps: a hammered ring sunk into the panel (a lamp is never a
   key: no seat above the panel, no light of its own on the ring); the
   lens is dark glass, lit green for on and red for error, the only
   saturated light on the panel. */
indicator-lamp::part(bezel) {
  background: finish(hammertone, #4d676d, #8d9695, 3);
  border: 1px solid #0a0f10;
  seat: -10%;
}
indicator-lamp::part(lens) {
  background: radial-gradient(circle at 40% 35%, #7a8088, #2c3035 70%);
  border: 1px solid #24282c;
  box-shadow: inset 0 1px 1px #ffffff30;
}
indicator-lamp::part(lens):state(on) {
  background: radial-gradient(circle at 40% 35%, #eaffdc, #46c14a 45%, #1d7424);
  border: 1px solid #17591c;
  box-shadow: inset 0 0 3px #eaffdcb0;
}
indicator-lamp::part(lens):state(error) {
  background: radial-gradient(circle at 40% 35%, #ffe4da, #e5432e 45%, #8c1a0f);
  border: 1px solid #6b130a;
  box-shadow: inset 0 0 3px #ffe4dab0;
}
indicator-lamp::part(lens):state(pinpoint) {
  background: #3b5156;
  border: none;
  box-shadow: inset 0 0 1px #ffffff40;
}
indicator-lamp::part(lens):state(on):state(pinpoint) {
  background: radial-gradient(circle at 50% 50%, #eaffdc, #46c14a 60%);
  border: none;
  box-shadow: inset 0 0 1px #eaffdc80;
}
indicator-lamp::part(lens):state(error):state(pinpoint) {
  background: radial-gradient(circle at 50% 50%, #ffe4da, #e5432e 60%);
  border: none;
  box-shadow: inset 0 0 1px #ffe4da80;
}
/* A radio choice drawn with lamps (the theme's lamp choices): the control
   draws the jewel; where it cannot (forced high contrast, no bake held)
   the well is the lamp's hammered bezel and the mark its lens, dark until
   the option is chosen, then lit green. */
radio-button::part(well):state(lamp), radio-button:checked::part(well):state(lamp) {
  background: finish(hammertone, #4d676d, #8d9695, 3);
  border: 1px solid #0a0f10;
  seat: -10%;
}
radio-button::part(indicator):state(lamp) {
  background: radial-gradient(circle at 40% 35%, #7a8088, #2c3035 70%);
  border: 1px solid #24282c;
  box-shadow: inset 0 1px 1px #ffffff30;
}
radio-button:checked::part(indicator):state(lamp) {
  background: radial-gradient(circle at 40% 35%, #eaffdc, #46c14a 45%, #1d7424);
  border: 1px solid #17591c;
  box-shadow: inset 0 0 3px #eaffdcb0;
}

/* The window's outer band, where a program declares one, lights in the
   cream ГОСТ 270. */
window {
  band-lit-color: #e7ca96;
}

/* A content surface whose frame is not current (ContentSurface: stale,
   abandoned or failed, the interrupted state) keeps its last frame under a
   veil of black at three eighths, legible beneath it, with the status
   caption in white over it. High contrast covers the frame in its plate
   and writes the caption in its text colour instead. */
content-surface::part(veil):state(interrupted) {
  scrim-color: rgb(0 0 0 / 38%);
}
content-surface::part(caption):state(interrupted) {
  color: #ffffff;
}

/* Dark: the panel at night, the paints of the dark floor; a finish keeps
   its grain and seed. */
@media (prefers-color-scheme: dark) {
  panel::part(face), group-box::part(face), scaled-group-box::part(face), tab-control::part(display),
  task-dialog::part(face) {
    background: finish(blasted-enamel-glint, #294948, #a3a3a3, 11);
  }
  menu-strip::part(face), tool-strip::part(face), status-strip::part(face), task-dialog::part(caption-band) {
    background: finish(blasted-enamel-heavy-glint, #3f474b, #a3a3a3, 11);
  }
  tab-control::part(tab), page-strip::part(tab) {
    background: #1d3433;
    border-color: #9db4ae;
  }
  tab-control::part(tab):state(selected), page-strip::part(tab):state(selected) {
    background: finish(blasted-enamel-glint, #294948, #a3a3a3, 11);
  }
  button::part(face) {
    background: finish(orange-peel, #8fa08d, #5f716a, 7);
  }
  button:hover::part(face) {
    background: finish(orange-peel, #9aab98, #5f716a, 7);
  }
  button:disabled::part(face), button:default:disabled::part(face) {
    background: finish(orange-peel, #3d5252, #2f4242, 7);
  }
  h-scroll-bar::part(thumb), v-scroll-bar::part(thumb), h-scroll-bar::part(increment-arrow),
  h-scroll-bar::part(decrement-arrow), v-scroll-bar::part(increment-arrow), v-scroll-bar::part(decrement-arrow),
  numeric-up-down::part(increment-arrow), numeric-up-down::part(decrement-arrow), track-bar::part(thumb),
  toggle-switch::part(thumb) {
    background: finish(orange-peel, #8fa08d, #5f716a, 7);
    border-color: #a3b3a1;
  }
  h-scroll-bar::part(track), v-scroll-bar::part(track), track-bar::part(track), toggle-switch::part(track),
  progress-bar::part(track) {
    background: #142625;
    border-color: #9db4ae;
  }
  h-scroll-bar::part(increment-glyph), h-scroll-bar::part(decrement-glyph), v-scroll-bar::part(increment-glyph),
  v-scroll-bar::part(decrement-glyph), numeric-up-down::part(increment-glyph),
  numeric-up-down::part(decrement-glyph) {
    glyph-color: #141814;
  }
  check-box::part(well), radio-button::part(well), indicator-lamp::part(bezel),
  radio-button::part(well):state(lamp), radio-button:checked::part(well):state(lamp) {
    background: finish(hammertone, #294948, #6a7a78, 3);
  }
  indicator-lamp::part(lens):state(pinpoint) {
    background: #1d3433;
  }
}
)css";

} // namespace gui_forms::detail
