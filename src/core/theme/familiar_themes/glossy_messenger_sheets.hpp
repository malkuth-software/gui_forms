#pragma once

#include <string_view>

namespace gui_forms::detail {

// The `glossy-messenger` theme's sheets (owner, 2026-11-28): the lavender
// instant-messenger look of the late 2000s, matched exactly, as xp-style
// matches XP.css. The owner's words: "i still want it to look exact, not
// original"; "i want the purple from here, could be 10.0". No product name,
// logo, icon or bitmap: everything is drawn in the theme language.
//
// Every value is sampled from the owner's reference, a conversation window
// at 1:1 (its measurements are kept with the study, outside the
// repository). Structure the reference does not show (an enabled push
// button, the selected tab, the hot row) comes from the same era's contact
// list, whose colours are the reference's family. Each rule says where its
// values come from.
//
// The look, by part:
// - the window: warm off-white stock #f9f9f2, white panes framed in
//   #a2a2a2, the toolbar's foot a three-step bevel (#f5f5ed, #eeede5,
//   #dfdfd9);
// - the menu bar: the caption's glass lower half, a vertical gradient from
//   #6a45c1 to #d5b0fd darkened toward both ends over 22 units (#6641bf at
//   80 % at the edge), its labels pale #dcdcdd;
// - lilac for everything hot, selected or open: #e2d8f1 rows, the selected
//   tab's #e8d8fd to #d4bcf8 gloss;
// - the accent: the caption's purple, a gloss split at its middle;
// - scroll bars: white tracks, thumbs and arrows graded across from white
//   to #dbdbe8 in #9495a2 frames, slate #3b3a3b arrows.
//
// Contrast fixes on enabled elements (the boundary gate is 3:1 against the
// stock, text 4.5:1): the frame of a push button, a field, a choice, a card
// and a notice is #8a8a88 (the reference's pane frame #a2a2a2 is 2.4:1,
// its button frame #b6b6b4 1.9:1); a hot or selected row is framed in
// #8466cc (its #caa5e8 is 1.8:1); the accent button's gloss starts at
// #7d5fcb (the caption's #b4a0e0 under white text is 2.3:1), and hot at
// #7a5bc9 (the #8466cc hover top under white text is 4.4:1); muted text is
// #4f4f4f (the reference's #5b5b5b is 4.0:1 on the selected #d4bcf8 gloss)
// and #faf8fd on the accent (#f2edfb is 4.2:1 on #7d5fcb); a focused accent
// button's ring is white (black is 2.6:1 on its pressed #5a37b0). Panels and
// strips, which the gate does not hold, keep #a2a2a2. Disabled controls
// keep the reference's disabled Send button: face #efefe8, frame #ccccc9,
// text #999998 (WCAG exempts inactive components).
//
// Not gated, and kept exact (owner's ruling pending): the menu bar's labels,
// #dcdcdd on the glass band, measure 2.0:1 to 4.0:1 down the gradient.
//
// Light only: the reference has no dark appearance, so a dark window shows
// the light records, as xp-style does.

inline constexpr std::string_view glossy_messenger_floor_sheet =
    R"css(/* glossy-messenger: floor (see glossy_messenger_sheets.hpp). */

* {
  color: #000000;
  muted-color: #4f4f4f;
  glyph-color: #3b3a3b;
  outline-color: #000000;
  default-outline: 1px #6641bf;
}

/* The stock and its panes. */
:family(window), :family(panel) {
  background: #f9f9f2;
  border: 1px solid #a2a2a2;
  border-radius: 0;
}
:family(card), :family(popup), :family(notice) {
  background: #ffffff;
  border: 1px solid #8a8a88;
  border-radius: 0;
}
:family(tool-tip) {
  background: #ffffff;
  border: 1px solid #6641bf;
  border-radius: 2px;
  color: #000000;
}
:family(window):state(selected), :family(panel):state(selected), :family(card):state(selected), :family(popup):state(selected),
:family(notice):state(selected), :family(tool-tip):state(selected) {
  background: #e2d8f1;
  border-color: #6641bf;
}

/* Push buttons: the contact list's buttons, a white face settling into
   #e4e5e0 at the foot; hot, the lilac wash; pressed, the selected tab's
   gloss in the purple frame. */
:family(button) {
  background: linear-gradient(to bottom, #ffffff, #f9f9f7 50%, #eff0eb 85%, #e4e5e0);
  border: 1px solid #8a8a88;
  border-radius: 3px;
  keylines: #ffffff #ffffff00 #ffffff00 #ffffff;
}
:family(button):hover, :family(command-button):hover {
  background: linear-gradient(to bottom, #ffffff, #f4eefd 50%, #ede4fb);
  border: 1px solid #8466cc;
  border-radius: 3px;
}
:family(button):active, :family(button):state(selected), :family(command-button):active,
:family(command-button):state(selected) {
  background: linear-gradient(to bottom, #e8d8fd, #d4bcf8);
  border: 1px solid #6641bf;
  border-radius: 3px;
  keylines: none;
}

/* The accent: the caption's purple as a gloss split at its middle, the
   top half #7d5fcb to #7857c7, the lower #6641bf to #7351c6. */
:family(accent-button) {
  background: linear-gradient(to bottom, #7d5fcb, #7857c7 49%, #6641bf 50%, #7351c6);
  border: 1px solid #4f2fa3;
  border-radius: 3px;
  keylines: #ffffff40 #ffffff00 #ffffff00 #ffffff40;
  color: #ffffff;
  muted-color: #faf8fd;
  glyph-color: #ffffff;
  outline-color: #ffffff;
}
:family(accent-button):hover {
  background: linear-gradient(to bottom, #7a5bc9, #7d5fcb 49%, #6a45c1 50%, #7857c7);
  border-color: #4f2fa3;
}
:family(accent-button):active {
  background: linear-gradient(to bottom, #5a37b0, #6641bf 50%, #6a45c1);
  border-color: #3f2289;
  keylines: none;
}

:family(button):state(pending), :family(accent-button):state(pending) {
  border-color: #8a6100;
}
:family(button):invalid, :family(accent-button):invalid {
  border-color: #b00000;
}
/* The reference's disabled Send button: #efefe8 with a darker band,
   #e8e9e1, from 62 % to 88 % of its height (its split gloss). */
:family(button):disabled, :family(accent-button):disabled {
  background: linear-gradient(to bottom, #efefe8 62%, #e8e9e1 62%, #e8e9e1 88%, #efefe8 88%);
  border: 1px solid #ccccc9;
  keylines: none;
  color: #999998;
}

/* Toolbar buttons: clear until hot. */
:family(command-button) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 3px;
}

/* Fields and choices: white wells in the pane frame; hot and open, the
   purple frame. */
:family(editor) {
  background: #ffffff;
  border: 1px solid #8a8a88;
  border-radius: 0;
}
:family(choice) {
  background: linear-gradient(to bottom right, #ececf2, #ffffff);
  border: 1px solid #8a8a88;
  border-radius: 0;
  glyph-color: #6641bf;
}
:family(choice):active {
  background: linear-gradient(to bottom right, #e2d8f1, #f4eefd);
}
:family(progress) {
  background: #ffffff;
  border: 1px solid #8a8a88;
  border-radius: 2px;
}
:family(editor):hover, :family(progress):hover, :family(editor):active, :family(progress):active,
:family(choice):hover {
  border-color: #6641bf;
}
:family(choice):state(pending), :family(editor):state(pending), :family(progress):state(pending) {
  background: #fffbe5;
  border-color: #8a6100;
}
:family(choice):invalid, :family(editor):invalid, :family(progress):invalid {
  background: #fff0f0;
  border-color: #b00000;
}
:family(choice):disabled, :family(editor):disabled, :family(progress):disabled {
  background: #f9f9f2;
  border-color: #ccccc9;
}
/* A progress fill: the selected tab's lilac gloss. */
:family(progress):state(selected) {
  background: linear-gradient(to bottom, #e8d8fd, #d4bcf8 50%, #c8acf4);
  border-color: #8a8a88;
  muted-color: #1a1a1a;
}
:family(progress):state(selected):disabled {
  background: #f9f9f2;
  border-color: #ccccc9;
}

/* Rows and menu items: lilac while hot, open or selected, the text
   staying black. */
:family(menu-item), :family(selection) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 0;
}
:family(menu-item):hover, :family(menu-item):active, :family(menu-item):state(selected), :family(selection):hover,
:family(selection):active, :family(selection):state(selected) {
  background: #e2d8f1;
  border-color: #8466cc;
  color: #000000;
  muted-color: #4d4d4d;
  glyph-color: #3b3a3b;
  outline-color: #000000;
}
:family(menu-item):state(selected):disabled, :family(selection):state(selected):disabled {
  background: #f9f9f2;
  border-color: #ccccc9;
}

:family(link), :family(visited-link) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 0;
}
:family(link) {
  color: #1c4fb8;
  glyph-color: #1c4fb8;
}
:family(visited-link) {
  color: #6641bf;
  glyph-color: #6641bf;
}

:family(badge) {
  background: #6641bf;
  border: 1px solid #6641bf;
  border-radius: 7px;
  color: #ffffff;
  muted-color: #f2edfb;
  glyph-color: #ffffff;
}
:family(badge):disabled {
  background: #f9f9f2;
  border-color: #ccccc9;
}

:disabled, :state(selected):disabled {
  color: #999998;
  muted-color: #999998;
  glyph-color: #999998;
}
)css";

inline constexpr std::string_view glossy_messenger_parts_sheet =
    R"css(/* glossy-messenger: parts. The reference's face is Tahoma 8 pt,
   which is not bundled: the bundled body face stands in at the same size. */
* {
  font-family: content;
  font-size: 11px;
}

/* The menu bar: the caption's glass lower half (rows 21 to 43 of the
   reference), #6a45c1 at the top to #d5b0fd at the foot, darkened toward
   both ends by #6641bf at 80 % fading out over 22 units. Its labels are
   the reference's pale #dcdcdd; a hot or open label sits on a pale glass
   plate. */
menu-strip::part(face) {
  background: linear-gradient(to right, #6641bfcc, #6641bf00 22px),
              linear-gradient(to left, #6641bfcc, #6641bf00 22px),
              linear-gradient(to bottom, #6a45c1, #d5b0fd);
  border: none;
  border-radius: 0;
  box-shadow: inset 0 1px 0 #6641bf;
}
/* The labels are the strip's own text (its drop-downs are their own
   control and keep black on white). */
menu-strip {
  color: #dcdcdd;
  glyph-color: #dcdcdd;
}
/* The strip's foot line takes the band's last colour, so the glass runs
   down to the stock as in the reference (no grey rule). */
menu-strip::role(divider) {
  border: 1px solid #d5b0fd;
}
menu-strip::part(menu-item):hover, menu-strip::part(menu-item):open, menu-strip::part(menu-item):state(selected) {
  background: linear-gradient(to bottom, #ffffff40, #ffffff20);
  border: 1px solid #ffffff60;
  border-radius: 2px;
}
/* A drop-down's icon gutter: the stock, edged in its bevel line. */
menu-strip::part(gutter) {
  background: #f9f9f2;
  box-shadow: inset -1px 0 0 #dfdfd9;
}

/* The toolbar band: flat stock settling into the three-step bevel at its
   foot (rows 124 to 126), then the pane frame. */
tool-strip::part(face), quick-access-toolbar::part(face), binding-navigator::part(face) {
  background: #f9f9f2;
  border: none;
  border-radius: 0;
  box-shadow: inset 0 -1px 0 #a2a2a2, inset 0 -2px 0 #dfdfd9, inset 0 -3px 0 #eeede5, inset 0 -4px 0 #f5f5ed;
}
tool-strip-panel::part(face) {
  background: #f9f9f2;
  border: none;
}
/* The status strip: the window's bottom frame, a bevel under the stock. */
status-strip::part(face) {
  background: #f9f9f2;
  border: none;
  border-radius: 0;
  box-shadow: inset 0 1px 0 #e8e9e1, inset 0 2px 0 #f2f3ec;
}

/* Tabs: the contact list's Contacts and Updates. At rest, a near-white
   plate in a grey frame; the selected tab, the lilac gloss in a violet
   frame. */
tab-control::part(tab), page-strip::part(tab) {
  background: linear-gradient(to bottom, #fffefa, #f6f5f3);
  border: 1px solid #a1a09e;
  border-radius: 3px;
}
tab-control::part(tab):hover, page-strip::part(tab):hover {
  background: linear-gradient(to bottom, #fbf8ff, #ede4fb);
  border-color: #a193b7;
}
tab-control::part(tab):state(selected), page-strip::part(tab):state(selected) {
  background: linear-gradient(to bottom, #e8d8fd, #d4bcf8);
  border-color: #9376b9;
}

/* Scroll bars (the reference's, x 357 to 372): a white track edged in
   #9495a2; the thumb and arrows graded across from white to #dbdbe8 in
   #9495a2 frames with rounded ends; slate arrows. Hot and pressed take the
   lilac. */
h-scroll-bar::part(track) {
  background: #ffffff;
  border: 1px solid #9495a2;
}
v-scroll-bar::part(track) {
  background: #ffffff;
  border: 1px solid #9495a2;
}
h-scroll-bar::part(thumb), h-scroll-bar::part(increment-arrow), h-scroll-bar::part(decrement-arrow) {
  background: linear-gradient(to bottom, #ffffff, #f4f4f8 25%, #ecedf3 45%, #e3e3ea 70%, #dbdbe8);
  border: 1px solid #9495a2;
  border-radius: 3px;
  keylines: none;
}
v-scroll-bar::part(thumb), v-scroll-bar::part(increment-arrow), v-scroll-bar::part(decrement-arrow) {
  background: linear-gradient(to right, #ffffff, #f4f4f8 25%, #ecedf3 45%, #e3e3ea 70%, #dbdbe8);
  border: 1px solid #9495a2;
  border-radius: 3px;
  keylines: none;
}
h-scroll-bar::part(thumb):hover, h-scroll-bar::part(increment-arrow):hover, h-scroll-bar::part(decrement-arrow):hover {
  background: linear-gradient(to bottom, #ffffff, #f4eefd 45%, #e2d8f1);
  border-color: #8466cc;
}
v-scroll-bar::part(thumb):hover, v-scroll-bar::part(increment-arrow):hover, v-scroll-bar::part(decrement-arrow):hover {
  background: linear-gradient(to right, #ffffff, #f4eefd 45%, #e2d8f1);
  border-color: #8466cc;
}
h-scroll-bar::part(thumb):active, h-scroll-bar::part(increment-arrow):active, h-scroll-bar::part(decrement-arrow):active,
v-scroll-bar::part(thumb):active, v-scroll-bar::part(increment-arrow):active, v-scroll-bar::part(decrement-arrow):active {
  background: #d4bcf8;
  border-color: #6641bf;
}
h-scroll-bar:disabled::part(thumb), h-scroll-bar:disabled::part(increment-arrow), h-scroll-bar:disabled::part(decrement-arrow),
v-scroll-bar:disabled::part(thumb), v-scroll-bar:disabled::part(increment-arrow), v-scroll-bar:disabled::part(decrement-arrow) {
  background: #f7f7f7;
  border-color: #dbdbe8;
}
h-scroll-bar, v-scroll-bar, combo-box {
  glyph-color: #3b3a3b;
}
h-scroll-bar:disabled, v-scroll-bar:disabled, combo-box:disabled {
  glyph-color: #b5b5b8;
}

/* Drop and spin buttons: the scroll bar's plates. */
combo-box::part(drop-down), numeric-up-down::part(increment-arrow), numeric-up-down::part(decrement-arrow),
domain-up-down::part(up-arrow), domain-up-down::part(down-arrow) {
  background: linear-gradient(to bottom, #ffffff, #ecedf3 45%, #dbdbe8);
  border: 1px solid #9495a2;
  border-radius: 2px;
  keylines: none;
}
combo-box::part(drop-down):hover, numeric-up-down::part(increment-arrow):hover,
numeric-up-down::part(decrement-arrow):hover, domain-up-down::part(up-arrow):hover,
domain-up-down::part(down-arrow):hover {
  background: linear-gradient(to bottom, #ffffff, #f4eefd 45%, #e2d8f1);
  border-color: #8466cc;
}
combo-box::part(drop-down):active, numeric-up-down::part(increment-arrow):active,
numeric-up-down::part(decrement-arrow):active, domain-up-down::part(up-arrow):active,
domain-up-down::part(down-arrow):active {
  background: #d4bcf8;
  border-color: #6641bf;
}
combo-box:disabled::part(drop-down), numeric-up-down:disabled::part(increment-arrow),
numeric-up-down:disabled::part(decrement-arrow), domain-up-down:disabled::part(up-arrow),
domain-up-down:disabled::part(down-arrow) {
  background: #f7f7f7;
  border-color: #dbdbe8;
}
numeric-up-down::part(increment-glyph), numeric-up-down::part(decrement-glyph),
domain-up-down::part(up-glyph), domain-up-down::part(down-glyph) {
  glyph-color: #3b3a3b;
}
track-bar::part(thumb) {
  background: linear-gradient(to right, #ffffff, #ecedf3 45%, #dbdbe8);
  border: 1px solid #9495a2;
  border-radius: 3px;
}

/* Lists: group headers in the contact list's violet; column headers the
   stock's bevel. */
list-view::part(group-band), property-list::part(group-header) {
  background: #ffffff00;
  border: none;
  color: #6641bf;
}
list-view::part(column-header), tree-list-view::part(column-header), data-grid-view::part(column-header),
object-view::part(column-header) {
  background: linear-gradient(to bottom, #ffffff, #f5f5ed 60%, #eeede5);
  box-shadow: inset -1px 0 0 #dfdfd9, inset 0 -1px 0 #a2a2a2;
}
splitter::part(face), split-container::part(seam) {
  background: #f9f9f2;
}
group-box::part(caption) {
  color: #6641bf;
}
group-box:disabled::part(caption) {
  color: #999998;
}
/* The window's outer band, where a program declares one, lights in the
   frame's purple. */
window {
  band-lit-color: #6641bf;
}
)css";

} // namespace gui_forms::detail
