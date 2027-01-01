#include "gui_forms/theme/familiar_themes/familiar_themes.hpp"
#include "../../allocation/process_scope/process_lock.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/theme/stock_anatomies/stock_anatomies.hpp"
#include "gui_forms/resources/image_registry/image_registry.hpp"
#include "gui_forms/theme/perception/perception.hpp"
#include "gui_forms/theme/perception/theme_depth.hpp"
#include "../contrast/theme_contrast.hpp"
#include "gui_forms/theme/theme_compiler/theme_compiler.hpp"

#include "../../engine/theme_compiler/built_in_theme.hpp"
#include "../../engine/theme_compiler/theme_compiler_seam.hpp"
#include "../theme_bake/theme_bake.hpp"
#include "../theme_compiler/content_parts_sheet.hpp"
#include "glossy_messenger_sheets.hpp"
#include "theme_packages.hpp"
#include "../built_in_themes/code_theme_registration.hpp"
#include "perceptual_sheets.hpp"
#include "windows_professional_floor.hpp"
#include "windows_professional_sheets.hpp"
#include "../../failure/fail_fast.hpp"

#include <exception>
#include <stxlib/optional.hpp>
#include <stxlib/threads.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace gui_forms {

namespace {

// -- the floor sheets -------------------------------------------------------------
//
// Each sheet styles every family in every surface state, as the default
// theme's floor sheet does (gui_forms_theme.cpp): :hover is hot, :active
// pressed, :state(pending), :invalid, :disabled, :state(deactivated) and
// :state(selected). The last rule of each gives disabled text its colour,
// selected or not. Each familiar sheet follows its visual reference where
// the engine can express it; its comment names the reference and the
// values changed to meet the contrast gate on enabled elements (disabled
// controls are exempt).

constexpr std::string_view classic_sheet = R"css(/* classic: the Windows 2000 look (stage T4, phase 7; owner, 2026-11-08:
   authentic, not inspired). The system colours of Windows 2000's
   standard scheme: the face #d4d0c8 (3D face), white highlight, #d4d0c8
   light, #808080 shadow, #404040 dark shadow, #0a246a selection, #ffffe1
   tooltips. The bevels are DrawFrameControl's and DrawEdge's: a push
   button is raised soft (outer white and #404040, inner #d4d0c8 and
   #808080), pressed it is a black frame round a #808080 line; a field, a
   check box and a radio button are sunken (outer #808080 and white, inner
   #404040 and #d4d0c8) round white, the radio's as a circle; a group box
   is etched (the panel's sunken outer edge, #808080 over white); a panel's
   own frame is Fixed3D's sunken edge; a card is a raised panel. Our
   keylines draw the inner ring. The boundary gate reads a bevel by its
   strongest line, its shadow side. One contrast fix: a toolbar button's
   thin edge has a #404040 shadow side (Windows' #808080 is 2.6:1 on the
   face; the gate is 3:1).
   Disabled text is #808080 (Windows embosses it in white; we do not):
   disabled controls are exempt from the gate. Fonts and the scroll bar's
   dithered track are in the parts sheet below. */

* {
  color: #000000;
  muted-color: #404040;
  glyph-color: #000000;
  outline-color: #000000;
  default-outline: 1px #000000;
}

:family(window) {
  background: #d4d0c8;
  border: 1px solid #808080;
  border-radius: 0;
}
:family(panel) {
  background: #d4d0c8;
  border: 1px solid #808080;
  border-color: #808080 #ffffff #ffffff #808080;
  border-radius: 0;
  keylines: #404040 #d4d0c8 #d4d0c8 #404040;
}
:family(card), :family(popup), :family(notice) {
  background: #d4d0c8;
  border: 1px solid #404040;
  border-color: #ffffff #404040 #404040 #ffffff;
  border-radius: 0;
  keylines: #d4d0c8 #808080 #808080 #d4d0c8;
}
:family(tool-tip) {
  background: #ffffe1;
  border: 1px solid #000000;
  border-radius: 0;
  color: #000000;
}
:family(window):state(selected), :family(panel):state(selected), :family(card):state(selected), :family(popup):state(selected),
:family(notice):state(selected), :family(tool-tip):state(selected) {
  background: #ffffff;
  border-color: #404040;
}

/* Push buttons: raised soft; pressed, a black frame round a shadow line;
   a checked toggle sunken on a lighter face. The default button gains the
   black ring (default-outline); its bevel is in the parts sheet. */
:family(button), :family(accent-button) {
  background: #d4d0c8;
  border: 1px solid #404040;
  border-color: #ffffff #404040 #404040 #ffffff;
  border-radius: 0;
  keylines: #d4d0c8 #808080 #808080 #d4d0c8;
}
:family(button):active, :family(accent-button):active {
  border-color: #000000;
  keylines: #808080 #808080 #808080 #808080;
}
:family(button):state(selected) {
  background: #e8e6e1;
  border-color: #404040 #ffffff #ffffff #404040;
  keylines: #808080 #d4d0c8 #d4d0c8 #808080;
}
:family(button):state(pending), :family(accent-button):state(pending) {
  border-color: #705800;
}
:family(button):invalid, :family(accent-button):invalid {
  border-color: #a00000;
}

/* Toolbar buttons: flat at rest, a thin raised edge while hot, a thin
   sunken one while pressed or checked. */
:family(command-button) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 0;
  keylines: none;
}
:family(command-button):hover {
  border-color: #ffffff #404040 #404040 #ffffff;
}
:family(command-button):active, :family(command-button):state(selected) {
  border-color: #404040 #ffffff #ffffff #404040;
}
:family(command-button):state(selected) {
  background: #e8e6e1;
}

/* Wells: white, sunken two rings deep; disabled on the face. A check box
   or radio button pressed shows the face in its well. */
:family(choice), :family(editor) {
  background: #ffffff;
  border: 1px solid #808080;
  border-color: #808080 #ffffff #ffffff #808080;
  border-radius: 0;
  keylines: #404040 #d4d0c8 #d4d0c8 #404040;
}
:family(choice):active {
  background: #d4d0c8;
}
:family(choice):state(pending), :family(editor):state(pending) {
  background: #fffbe0;
  border-color: #705800;
}
:family(choice):invalid, :family(editor):invalid {
  background: #fff0f0;
  border-color: #a00000;
}
:family(choice):disabled, :family(editor):disabled {
  background: #d4d0c8;
}

/* A progress bar: a thin sunken track on the face, its fill the
   selection blue. */
:family(progress) {
  background: #d4d0c8;
  border: 1px solid #808080;
  border-color: #808080 #ffffff #ffffff #808080;
  border-radius: 0;
}
:family(progress):state(selected) {
  background: #0a246a;
  border-color: #0a246a;
  color: #ffffff;
  muted-color: #d4d0c8;
  glyph-color: #ffffff;
}
:family(progress):state(selected):disabled {
  background: #808080;
  border-color: #808080;
}

/* Menu members and rows: clear at rest, the selection blue with white
   text while hot, pressed or selected; the focus ring turns white on it. */
:family(menu-item), :family(selection) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 0;
}
:family(menu-item):hover, :family(menu-item):active, :family(menu-item):state(selected), :family(selection):hover,
:family(selection):active, :family(selection):state(selected) {
  background: #0a246a;
  border-color: #0a246a;
  color: #ffffff;
  muted-color: #d4d0c8;
  glyph-color: #ffffff;
  outline-color: #ffffff;
}
:family(menu-item):state(selected):disabled, :family(selection):state(selected):disabled {
  background: #d4d0c8;
  border-color: #808080;
  outline-color: #000000;
}

:family(link), :family(visited-link) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 0;
}
:family(link) {
  color: #0000ff;
  glyph-color: #0000ff;
}
:family(visited-link) {
  color: #800080;
  glyph-color: #800080;
}

:family(badge) {
  background: #0a246a;
  border: 1px solid #0a246a;
  border-radius: 0;
  color: #ffffff;
  muted-color: #d4d0c8;
  glyph-color: #ffffff;
}
:family(badge):disabled {
  background: #d4d0c8;
  border-color: #808080;
}

:disabled, :state(selected):disabled {
  color: #808080;
  muted-color: #808080;
  glyph-color: #808080;
}
)css";

// classic's parts sheet (compiled rules, after the floor): every control
// draws the bundled content face at 11 px, standing in for Windows 2000's
// Tahoma at 8 pt (11 px at 96 dpi; we bundle no Tahoma), and a scroll
// bar's track is Windows' 50 % dither of white over the face: stripes at
// 45 degrees one diagonal pixel wide, which fall on alternate pixel
// centres as a checker at scale 1 (a gradient fill takes no tile size).
constexpr std::string_view classic_parts_sheet = R"css(/* classic: parts (Windows 2000). */
* {
  font-family: content;
  font-size: 11px;
}
/* Windows 2000 draws the default button's black ring outside the full
   bevel: two rings of keylines inside it (white and #404040, then
   #d4d0c8 and #808080); pressed, the ring encloses the shadow line as on
   any button. */
button:default::part(face) {
  border-color: #000000;
  keylines: #ffffff #404040 #404040 #ffffff, #d4d0c8 #808080 #808080 #d4d0c8;
}
button:default:active::part(face) {
  keylines: #808080 #808080 #808080 #808080;
}
/* A disabled button is never the default: no ring, the plain bevel. */
button:default:disabled::part(face) {
  border-color: #ffffff #404040 #404040 #ffffff;
  keylines: #d4d0c8 #808080 #808080 #d4d0c8;
}
button:default:disabled {
  default-outline: 0px #000000;
}
/* The scroll track: Windows' 50% dither of white and the face, a
   checkerboard of logical pixels. */
h-scroll-bar::part(track), v-scroll-bar::part(track) {
  background: pattern(checker, #d4d0c8, #ffffff);
  border: none;
}
/* Indicator lamps (follow-up 4): a sunken Windows 2000 well around a plain
   lens. The lens is dark glass off; on and error light only the lens, the
   only saturated colour here. */
indicator-lamp::part(bezel) {
  background: #d4d0c8;
  border: 1px solid #808080;
  border-color: #808080 #ffffff #ffffff #808080;
}
indicator-lamp::part(lens) {
  background: #404040;
  border: 1px solid #000000;
}
indicator-lamp::part(lens):state(on) {
  background: radial-gradient(circle at 40% 35%, #c0ffc0, #00c000 55%, #008000);
  border: 1px solid #004000;
}
indicator-lamp::part(lens):state(error) {
  background: radial-gradient(circle at 40% 35%, #ffc0c0, #e00000 55%, #800000);
  border: 1px solid #400000;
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
)css";

constexpr std::string_view modern_flat_sheet = R"css(/* modern-flat: a flat modern look (stage T4, phase 7; M076: boundaries,
   hover, focus and input stay unequivocal). Light grey stock #f3f3f3,
   near-white plates framed in #767676 (the lightest grey at 3:1 on the
   stock), the accent blue #0067c0, a solid two-unit focus ring. Toolbar
   buttons and menu members show a frame while hot, so that the hover
   boundary meets 3:1. */

* {
  color: #1b1b1b;
  muted-color: #5d5d5d;
  glyph-color: #1b1b1b;
  outline-color: #1b1b1b;
  default-outline: 1px #0067c0;
}

:family(window), :family(panel) {
  background: #f3f3f3;
  border: 1px solid #e0e0e0;
  border-radius: 0;
}
:family(card), :family(popup), :family(notice), :family(tool-tip) {
  background: #ffffff;
  border: 1px solid #767676;
  border-radius: 4px;
}
:family(tool-tip) {
  border-radius: 2px;
  color: #000000;
}
:family(window):state(selected), :family(panel):state(selected), :family(card):state(selected), :family(popup):state(selected),
:family(notice):state(selected), :family(tool-tip):state(selected) {
  background: #cce4f7;
  border-color: #005499;
}

:family(button) {
  background: #fdfdfd;
  border: 1px solid #767676;
  border-radius: 2px;
}
:family(button):hover {
  background: #e5f1fb;
  border-color: #0067c0;
}
:family(button):active, :family(button):state(selected) {
  background: #cce4f7;
  border-color: #005499;
}
:family(button):state(pending) {
  border-color: #8a6100;
}
:family(button):invalid {
  border-color: #c42b1c;
}
:family(button):disabled {
  background: #f5f5f5;
  border-color: #c6c6c6;
}

:family(accent-button) {
  background: #0067c0;
  border: 1px solid #005499;
  border-radius: 2px;
  color: #ffffff;
  muted-color: #f3f8fd;
  glyph-color: #ffffff;
  outline-color: #ffffff;
}
:family(accent-button):hover {
  background: #005fb3;
}
:family(accent-button):active {
  background: #005499;
  border-color: #003e73;
}
:family(accent-button):state(pending) {
  border-color: #8a6100;
}
:family(accent-button):invalid {
  border-color: #c42b1c;
}
:family(accent-button):disabled {
  background: #e0e0e0;
  border-color: #c6c6c6;
  outline-color: #1b1b1b;
}

:family(command-button) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 2px;
}
:family(command-button):hover {
  background: #e5e5e5;
  border-color: #767676;
}
:family(command-button):active {
  background: #d6d6d6;
  border-color: #767676;
}
:family(command-button):state(selected) {
  background: #cce4f7;
  border-color: #005499;
}

:family(choice), :family(editor), :family(progress) {
  background: #ffffff;
  border: 1px solid #767676;
  border-radius: 2px;
}
:family(choice):hover, :family(editor):hover, :family(progress):hover {
  border-color: #1b1b1b;
}
:family(choice):active, :family(editor):active, :family(progress):active {
  border-color: #0067c0;
}
:family(choice):state(pending), :family(editor):state(pending), :family(progress):state(pending) {
  background: #fff8e6;
  border-color: #8a6100;
}
:family(choice):invalid, :family(editor):invalid, :family(progress):invalid {
  background: #fdf0ef;
  border-color: #c42b1c;
}
:family(choice):disabled, :family(editor):disabled, :family(progress):disabled {
  background: #f5f5f5;
  border-color: #c6c6c6;
}
:family(progress):state(selected) {
  background: #0067c0;
  border-color: #0067c0;
  color: #ffffff;
  muted-color: #f3f8fd;
  glyph-color: #ffffff;
}
:family(progress):state(selected):disabled {
  background: #f5f5f5;
  border-color: #c6c6c6;
}

:family(menu-item), :family(selection) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 2px;
}
:family(selection) {
  border-radius: 0;
}
:family(menu-item):hover, :family(menu-item):active, :family(selection):hover, :family(selection):active {
  background: #e5f1fb;
  border-color: #0067c0;
}
:family(menu-item):state(selected), :family(selection):state(selected) {
  background: #cce4f7;
  border-color: #005499;
}

:family(link), :family(visited-link) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 0;
}
:family(link) {
  color: #0067c0;
  glyph-color: #0067c0;
}
:family(visited-link) {
  color: #6b2fa0;
  glyph-color: #6b2fa0;
}

:family(badge) {
  background: #0067c0;
  border: 1px solid #0067c0;
  border-radius: 0;
  color: #ffffff;
  muted-color: #f3f8fd;
  glyph-color: #ffffff;
}
:family(badge):disabled {
  background: #e0e0e0;
  border-color: #c6c6c6;
}

:disabled, :state(selected):disabled {
  color: #6e6e6e;
  muted-color: #6e6e6e;
  glyph-color: #6e6e6e;
}
)css";

constexpr std::string_view modern_flat_parts_sheet = R"css(/* modern-flat: parts. */
/* Indicator lamps (follow-up 4): a flat ring. The lens is dark glass off;
   on and error light only the lens, the only saturated colour here. */
indicator-lamp::part(bezel) {
  background: #e5e5e5;
  border: 1px solid #c4c4c4;
}
indicator-lamp::part(lens) {
  background: #3b3b3b;
  border: 1px solid #2b2b2b;
}
indicator-lamp::part(lens):state(on) {
  background: #13a10e;
  border: 1px solid #0e7a0b;
  box-shadow: inset 0 0 2px #c8f5c6;
}
indicator-lamp::part(lens):state(error) {
  background: #c42b1c;
  border: 1px solid #921f14;
  box-shadow: inset 0 0 2px #ffd7d2;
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
)css";

constexpr std::string_view xp_style_sheet = R"css(/* xp-style: a Luna-like look (stage T4, phase 7), following XP.css
   (https://botoxparty.github.io/XP.css/): the beige stock #ece9d8,
   white-to-beige plates (#ffffff, #ecebe5 at 86%, #d8d0c4) in navy
   #003c74 frames, the orange inner light while hot, the focus blue inner
   ring on the default button, the highlight #2267cb, white wells, the
   green progress fill on a white track framed in #686868. XP.css draws
   its inner lights as four offset inset shadows; our keylines draw them
   as one inner ring of four colours.
   Contrast fixes on enabled elements: the field frame is #4f6f99 (XP.css's
   #7f9db9 is 2.3:1 on the stock; the boundary gate is 3:1), and a card's
   and a notice's frame is #86867b (the fieldset's #d0d0bf is 1.3:1). A
   toolbar button's hover frame is the navy one.
   Disabled text keeps Luna's #aca899: disabled controls are exempt. */

* {
  color: #000000;
  muted-color: #4d4d4d;
  glyph-color: #000000;
  outline-color: #000000;
  default-outline: 1px #003c74;
}

:family(window), :family(panel) {
  background: #ece9d8;
  border: 1px solid #aca899;
  border-radius: 0;
}
:family(card), :family(popup) {
  background: #ffffff;
  border: 1px solid #86867b;
  border-radius: 4px;
}
:family(notice) {
  background: #ffffff;
  border: 1px solid #86867b;
  border-radius: 4px;
}
:family(tool-tip) {
  background: #ffffe1;
  border: 1px solid #000000;
  border-radius: 0;
  color: #000000;
}
:family(window):state(selected), :family(panel):state(selected), :family(card):state(selected), :family(popup):state(selected),
:family(notice):state(selected), :family(tool-tip):state(selected) {
  background: #dde7f7;
  border-color: #2267cb;
}

:family(button), :family(accent-button) {
  background: linear-gradient(to bottom, #ffffff, #ecebe5 86%, #d8d0c4);
  border: 1px solid #003c74;
  border-radius: 3px;
  keylines: none;
}
:family(accent-button) {
  keylines: #cee7ff #bcd4f6 #89ade4 #98b8ea;
}
:family(button):hover, :family(accent-button):hover {
  keylines: #fff0cf #fbc761 #e5a01a #fdd889;
}
:family(button):active, :family(accent-button):active, :family(button):state(selected) {
  background: linear-gradient(to bottom, #cdcac3, #e3e3db 8%, #e5e5de 94%, #f2f2f1);
  keylines: none;
}
:family(button):state(pending), :family(accent-button):state(pending) {
  border-color: #9c6d00;
}
:family(button):invalid, :family(accent-button):invalid {
  border-color: #b00000;
}
:family(button):disabled, :family(accent-button):disabled {
  background: #f4f3ee;
  border-color: #c9c7ba;
  keylines: none;
}

:family(command-button) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 3px;
}
:family(command-button):hover {
  background: linear-gradient(to bottom, #ffffff, #ecebe5 86%, #d8d0c4);
  border-color: #003c74;
}
:family(command-button):active {
  background: linear-gradient(to bottom, #cdcac3, #e3e3db 8%, #e5e5de 94%, #f2f2f1);
  border-color: #003c74;
}
:family(command-button):state(selected) {
  background: #e3e3db;
  border-color: #003c74;
}

:family(editor) {
  background: #ffffff;
  border: 1px solid #4f6f99;
  border-radius: 0;
}
/* Luna's check box and radio button: a #1c5180 frame round a fill from
   #dcdcd7 to white, the mark green; pressed, the fill darkens. Contrast
   fix: the mark is #107a10 (Luna's #21a121 is 2.5:1 on #dcdcd7, the glyph
   gate is 3:1) and the pressed fill starts at #c4c4bb (Luna's #b0b0a7 under
   the mark is 2.5:1). */
:family(choice) {
  background: linear-gradient(to bottom right, #dcdcd7, #ffffff);
  border: 1px solid #1c5180;
  border-radius: 0;
  glyph-color: #107a10;
}
:family(choice):active {
  background: linear-gradient(to bottom right, #c4c4bb, #e3e1d4);
}
:family(progress) {
  background: #ffffff;
  border: 1px solid #686868;
  border-radius: 4px;
}
:family(editor):hover, :family(progress):hover, :family(editor):active, :family(progress):active {
  border-color: #2267cb;
}
:family(choice):state(pending), :family(editor):state(pending), :family(progress):state(pending) {
  background: #fffbe5;
  border-color: #9c6d00;
}
:family(choice):invalid, :family(editor):invalid, :family(progress):invalid {
  background: #fff0f0;
  border-color: #b00000;
}
:family(choice):disabled, :family(editor):disabled, :family(progress):disabled {
  background: #ece9d8;
  border-color: #c9c7ba;
}
:family(progress):state(selected) {
  background: linear-gradient(to bottom, #acedad, #2ed330 42%, #ffffff);
  border-color: #686868;
  muted-color: #1a1a1a;
}
:family(progress):state(selected):disabled {
  background: #ece9d8;
  border-color: #c9c7ba;
}

:family(menu-item), :family(selection) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 0;
}
:family(menu-item):hover, :family(menu-item):active, :family(menu-item):state(selected), :family(selection):hover,
:family(selection):active, :family(selection):state(selected) {
  background: #316ac5;
  border-color: #316ac5;
  color: #ffffff;
  muted-color: #f0f4fb;
  glyph-color: #ffffff;
  outline-color: #ffffff;
}
:family(menu-item):state(selected):disabled, :family(selection):state(selected):disabled {
  background: #ece9d8;
  border-color: #c9c7ba;
  outline-color: #000000;
}

:family(link), :family(visited-link) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 0;
}
:family(link) {
  color: #0000ff;
  glyph-color: #0000ff;
}
:family(visited-link) {
  color: #800080;
  glyph-color: #800080;
}

:family(badge) {
  background: #316ac5;
  border: 1px solid #316ac5;
  border-radius: 0;
  color: #ffffff;
  muted-color: #f0f4fb;
  glyph-color: #ffffff;
}
:family(badge):disabled {
  background: #ece9d8;
  border-color: #c9c7ba;
}

:disabled, :state(selected):disabled {
  color: #aca899;
  muted-color: #aca899;
  glyph-color: #aca899;
}
)css";

constexpr std::string_view xp_style_parts_sheet = R"css(/* xp-style: parts (Luna). Luna's face is
   Tahoma 8 pt, which is not bundled: the bundled body face stands in.
   Scroll bar thumbs and arrows and the combo box's drop button are Luna's
   pale blue plates with slate arrows; the scroll track is pale stock. The
   up-down arrows take the same plates. A group box's caption is Luna's
   blue #0046d5; its frame keeps the panel's #aca899 (Luna's #d0d0bf is
   1.3:1 on the stock). */
* {
  font-family: content;
  font-size: 11px;
}
h-scroll-bar::part(track) {
  background: linear-gradient(to bottom, #f3f1ec, #fefefb);
  border: none;
}
v-scroll-bar::part(track) {
  background: linear-gradient(to right, #f3f1ec, #fefefb);
  border: none;
}
h-scroll-bar::part(thumb), h-scroll-bar::part(increment-arrow), h-scroll-bar::part(decrement-arrow),
combo-box::part(drop-down) {
  background: linear-gradient(to bottom, #d4e1fd, #b6cbf6);
  border: 1px solid #98b1ea;
  border-radius: 3px;
  keylines: none;
}
v-scroll-bar::part(thumb), v-scroll-bar::part(increment-arrow), v-scroll-bar::part(decrement-arrow) {
  background: linear-gradient(to right, #d4e1fd, #b6cbf6);
  border: 1px solid #98b1ea;
  border-radius: 3px;
  keylines: none;
}
h-scroll-bar::part(thumb):hover, h-scroll-bar::part(increment-arrow):hover, h-scroll-bar::part(decrement-arrow):hover,
v-scroll-bar::part(thumb):hover, v-scroll-bar::part(increment-arrow):hover, v-scroll-bar::part(decrement-arrow):hover,
combo-box::part(drop-down):hover {
  background: linear-gradient(to bottom, #e3edfe, #c4d6fb);
}
h-scroll-bar::part(thumb):active, h-scroll-bar::part(increment-arrow):active, h-scroll-bar::part(decrement-arrow):active,
v-scroll-bar::part(thumb):active, v-scroll-bar::part(increment-arrow):active, v-scroll-bar::part(decrement-arrow):active,
combo-box::part(drop-down):active {
  background: linear-gradient(to bottom, #a9bff0, #c2d4f8);
}
h-scroll-bar:disabled::part(thumb), h-scroll-bar:disabled::part(increment-arrow), h-scroll-bar:disabled::part(decrement-arrow),
v-scroll-bar:disabled::part(thumb), v-scroll-bar:disabled::part(increment-arrow), v-scroll-bar:disabled::part(decrement-arrow),
combo-box:disabled::part(drop-down) {
  background: #f4f3ee;
  border-color: #e3e1d4;
}
h-scroll-bar, v-scroll-bar, combo-box {
  glyph-color: #4d6185;
}
h-scroll-bar:disabled, v-scroll-bar:disabled, combo-box:disabled {
  glyph-color: #c9c7ba;
}
/* Luna's group box caption is blue. */
group-box::part(caption) {
  color: #0046d5;
}
group-box:disabled::part(caption) {
  color: #aca899;
}
/* Luna's up-down arrows: the scroll bar's blue plates and slate arrows. */
numeric-up-down::part(increment-arrow), numeric-up-down::part(decrement-arrow),
domain-up-down::part(up-arrow), domain-up-down::part(down-arrow) {
  background: linear-gradient(to bottom, #d4e1fd, #b6cbf6);
  border: 1px solid #98b1ea;
  border-radius: 2px;
  keylines: none;
}
numeric-up-down::part(increment-arrow):hover, numeric-up-down::part(decrement-arrow):hover,
domain-up-down::part(up-arrow):hover, domain-up-down::part(down-arrow):hover {
  background: linear-gradient(to bottom, #e3edfe, #c4d6fb);
}
numeric-up-down::part(increment-arrow):active, numeric-up-down::part(decrement-arrow):active,
domain-up-down::part(up-arrow):active, domain-up-down::part(down-arrow):active {
  background: linear-gradient(to bottom, #a9bff0, #c2d4f8);
}
numeric-up-down:disabled::part(increment-arrow), numeric-up-down:disabled::part(decrement-arrow),
domain-up-down:disabled::part(up-arrow), domain-up-down:disabled::part(down-arrow) {
  background: #f4f3ee;
  border-color: #e3e1d4;
}
numeric-up-down::part(increment-glyph), numeric-up-down::part(decrement-glyph),
domain-up-down::part(up-glyph), domain-up-down::part(down-glyph) {
  glyph-color: #4d6185;
}
numeric-up-down:disabled::part(increment-glyph), numeric-up-down:disabled::part(decrement-glyph),
domain-up-down:disabled::part(up-glyph), domain-up-down:disabled::part(down-glyph) {
  glyph-color: #c9c7ba;
}
/* Luna's default button: the blue inner light; hot, the orange one. */
button:default::part(face) {
  keylines: #cee7ff #bcd4f6 #89ade4 #98b8ea;
}
button:default:hover::part(face) {
  keylines: #fff0cf #fbc761 #e5a01a #fdd889;
}
button:default:active::part(face), button:default:disabled::part(face) {
  keylines: none;
}
button:default:disabled {
  default-outline: 0px #003c74;
}
/* Indicator lamps (follow-up 4): a Luna bezel. The lens is dark glass off;
   on and error light only the lens, the only saturated colour here. */
indicator-lamp::part(bezel) {
  background: linear-gradient(to bottom, #cfcbbd, #f4f3ee);
  border: 1px solid #a5a28f;
}
indicator-lamp::part(lens) {
  background: radial-gradient(circle at 40% 35%, #8a8a84, #3b3b38 70%);
  border: 1px solid #2a2a27;
}
indicator-lamp::part(lens):state(on) {
  background: radial-gradient(circle at 40% 35%, #e3ffd6, #3dbb3d 50%, #1d7a1d);
  border: 1px solid #1a5c1a;
  box-shadow: inset 0 0 2px #e3ffd6b0;
}
indicator-lamp::part(lens):state(error) {
  background: radial-gradient(circle at 40% 35%, #ffe0d6, #e0442b 50%, #8f1c0e);
  border: 1px solid #6a140a;
  box-shadow: inset 0 0 2px #ffe0d6b0;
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
)css";

constexpr std::string_view windows7_style_sheet = R"css(/* windows7-style: an Aero-like look (stage T4, phase 7), following 7.css
   (https://khang-nd.github.io/7.css/): the stock #f0f0f0, glossy plates
   split at 45% (#f2f2f2, #ebebeb, #cfcfcf) inside a #ffffffcc inner ring,
   sky-blue hover (#eaf6fd, #bee6fd, #a7d9f5) and press (#e5f4fc, #c4e5f6,
   #98d1ef, #68b3db), the default button framed in #5586a3 on the hover
   gloss, text #222222, white wells with 2-unit corners, the green progress
   fill #0bd82c on a #dddddd track, the menu items' pale gloss. Its window
   glass needs T5's glass material; until then windows are opaque stock.
   Contrast fixes on enabled elements (the boundary gate is 3:1 on the
   stock, text 4.5:1): the button frame is #898a8a (7.css's #8e8f8f is
   2.9:1), the pressed frame #6c8fa9 (#6d91ab, 2.9:1); the field frame is
   #898a8f at rest and #5590ba while hot (7.css's top edges #abadb3 and
   #5794bf are 2.0:1 and 2.9:1, its lighter side edges are not drawn: per
   edge colours need square corners); a card's frame is #858c8e (the
   fieldset's #cdd7db is 1.3:1); a hot menu item's frame is #6e8fa2
   (#aaddfa, 1.3:1); muted text on the press gloss is #3f3f3f; a selected
   row is #2878c9 (white on 7.css's #3399ff is 2.9:1). Disabled text keeps
   7.css's #838383: disabled controls are exempt. */

* {
  color: #222222;
  muted-color: #4c4c4c;
  glyph-color: #222222;
  outline-color: #000000;
  default-outline: 1px #5586a3;
}

:family(window), :family(panel) {
  background: #f0f0f0;
  border: 1px solid #a0a0a0;
  border-radius: 0;
}
:family(card), :family(popup) {
  background: #ffffff;
  border: 1px solid #858c8e;
  border-radius: 3px;
  keylines: #ffffff;
}
:family(notice) {
  background: #ffffff;
  border: 1px solid #858c8e;
  border-radius: 3px;
  keylines: #ffffff;
}
:family(tool-tip) {
  background: linear-gradient(to bottom, #ffffff, #e4e5f0);
  border: 1px solid #767676;
  border-radius: 3px;
  color: #000000;
}
:family(window):state(selected), :family(panel):state(selected), :family(card):state(selected), :family(popup):state(selected),
:family(notice):state(selected), :family(tool-tip):state(selected) {
  background: #cce8ff;
  border-color: #3c7fb1;
}

:family(button), :family(accent-button) {
  background: linear-gradient(to bottom, #f2f2f2 45%, #ebebeb 45%, #cfcfcf);
  border: 1px solid #898a8a;
  border-radius: 3px;
  keylines: #ffffffcc;
}
:family(accent-button) {
  background: linear-gradient(to bottom, #eaf6fd 45%, #bee6fd 45%, #a7d9f5);
  border-color: #5586a3;
}
:family(button):hover, :family(accent-button):hover {
  background: linear-gradient(to bottom, #eaf6fd 45%, #bee6fd 45%, #a7d9f5);
  border-color: #3c7fb1;
}
:family(button):active, :family(accent-button):active, :family(button):state(selected) {
  background: linear-gradient(to bottom, #e5f4fc, #c4e5f6 30%, #c4e5f6 50%, #98d1ef 50%, #68b3db);
  border-color: #6c8fa9;
  muted-color: #3f3f3f;
}
:family(button):state(pending), :family(accent-button):state(pending) {
  border-color: #8a6100;
}
:family(button):invalid, :family(accent-button):invalid {
  border-color: #c42b1c;
}
:family(button):disabled, :family(accent-button):disabled {
  background: #f4f4f4;
  border-color: #adb2b5;
  keylines: none;
}

:family(command-button) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 3px;
}
:family(command-button):hover {
  background: linear-gradient(to bottom, #eaf6fd 45%, #bee6fd 45%, #a7d9f5);
  border-color: #3c7fb1;
}
:family(command-button):active, :family(command-button):state(selected) {
  background: linear-gradient(to bottom, #e5f4fc, #c4e5f6 30%, #c4e5f6 50%, #98d1ef 50%, #68b3db);
  border-color: #6c8fa9;
  muted-color: #3f3f3f;
}

:family(choice), :family(editor) {
  background: #ffffff;
  border: 1px solid #898a8f;
  border-radius: 2px;
}
:family(progress) {
  background: #dddddd;
  border: 1px solid #8e8f8f;
  border-radius: 3px;
}
:family(choice):hover, :family(editor):hover, :family(progress):hover {
  border-color: #5590ba;
}
:family(choice):active, :family(editor):active, :family(progress):active {
  border-color: #3d7bad;
}
:family(choice):state(pending), :family(editor):state(pending), :family(progress):state(pending) {
  background: #fffbe5;
  border-color: #8a6100;
}
:family(choice):invalid, :family(editor):invalid, :family(progress):invalid {
  background: #fff0f0;
  border-color: #c42b1c;
}
:family(choice):disabled, :family(editor):disabled, :family(progress):disabled {
  background: #f0f0f0;
  border-color: #afafaf;
}
:family(progress):state(selected) {
  background: #0bd82c;
  border-color: #8e8f8f;
  muted-color: #1a1a1a;
}
:family(progress):state(selected):disabled {
  background: #f0f0f0;
  border-color: #afafaf;
}

:family(menu-item), :family(selection) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 3px;
}
:family(selection) {
  border-radius: 0;
}
:family(menu-item):hover, :family(menu-item):active, :family(menu-item):state(selected) {
  background: linear-gradient(to bottom, #ffffff99, #e6ecf5cc 90%, #ffffffcc);
  border-color: #6e8fa2;
}
:family(selection):hover, :family(selection):active {
  background: #cce8ff;
  border-color: #3c7fb1;
}
:family(selection):state(selected) {
  background: #2878c9;
  border-color: #2878c9;
  color: #ffffff;
  muted-color: #ffffff;
  glyph-color: #ffffff;
  outline-color: #ffffff;
}
:family(selection):state(selected):disabled {
  background: #f0f0f0;
  border-color: #afafaf;
  outline-color: #000000;
}

:family(link), :family(visited-link) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 0;
}
:family(link) {
  color: #0066cc;
  glyph-color: #0066cc;
}
:family(visited-link) {
  color: #800080;
  glyph-color: #800080;
}

:family(badge) {
  background: #2c628b;
  border: 1px solid #2c628b;
  border-radius: 0;
  color: #ffffff;
  muted-color: #d4e6f5;
  glyph-color: #ffffff;
}
:family(badge):disabled {
  background: #f4f4f4;
  border-color: #c5c5c5;
}

:disabled, :state(selected):disabled {
  color: #838383;
  muted-color: #838383;
  glyph-color: #838383;
}
)css";

constexpr std::string_view windows7_style_parts_sheet = R"css(/* windows7-style: parts (Aero). Aero's face
   is Segoe UI 9 pt, which is not bundled: the bundled body face stands in
   at 12 px. The scroll track is Aero's pale grey; the thumb is the grey
   gloss in a #979797 frame; the arrow buttons are clear until hot, when
   they take the thumb's gloss. The up-down arrows are small gloss
   buttons. */
* {
  font-family: content;
  font-size: 12px;
}
h-scroll-bar::part(track) {
  background: linear-gradient(to bottom, #e3e3e3, #f0f0f0 20%, #f0f0f0 80%, #e3e3e3);
  border: none;
}
v-scroll-bar::part(track) {
  background: linear-gradient(to right, #e3e3e3, #f0f0f0 20%, #f0f0f0 80%, #e3e3e3);
  border: none;
}
h-scroll-bar::part(thumb), h-scroll-bar::part(increment-arrow):hover, h-scroll-bar::part(decrement-arrow):hover {
  background: linear-gradient(to bottom, #f5f5f5, #e9e9e9 45%, #d9d9d9 46%, #cfcfcf);
  border: 1px solid #979797;
  border-radius: 2px;
  keylines: #f8f8f8 #f8f8f8 #f8f8f8 #f8f8f8;
}
v-scroll-bar::part(thumb), v-scroll-bar::part(increment-arrow):hover, v-scroll-bar::part(decrement-arrow):hover {
  background: linear-gradient(to right, #f5f5f5, #e9e9e9 45%, #d9d9d9 46%, #cfcfcf);
  border: 1px solid #979797;
  border-radius: 2px;
  keylines: #f8f8f8 #f8f8f8 #f8f8f8 #f8f8f8;
}
h-scroll-bar::part(increment-arrow), h-scroll-bar::part(decrement-arrow),
v-scroll-bar::part(increment-arrow), v-scroll-bar::part(decrement-arrow) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 2px;
  keylines: none;
}
h-scroll-bar::part(thumb):hover, v-scroll-bar::part(thumb):hover {
  background: linear-gradient(to bottom, #eaf6fd, #d9f0fc 45%, #bee6fd 46%, #a7d9f5);
  border-color: #3c7fb1;
}
v-scroll-bar::part(thumb):hover {
  background: linear-gradient(to right, #eaf6fd, #d9f0fc 45%, #bee6fd 46%, #a7d9f5);
}
h-scroll-bar:disabled::part(thumb), v-scroll-bar:disabled::part(thumb) {
  background: #f0f0f0;
  border-color: #d9d9d9;
  keylines: none;
}
h-scroll-bar, v-scroll-bar {
  glyph-color: #4d4d4d;
}
/* A disabled button is never the default: no ring. */
button:default:disabled {
  default-outline: 0px #5586a3;
}
/* Aero's up-down arrows: small grey gloss buttons, blue while hot. */
numeric-up-down::part(increment-arrow), numeric-up-down::part(decrement-arrow),
domain-up-down::part(up-arrow), domain-up-down::part(down-arrow) {
  background: linear-gradient(to bottom, #f5f5f5, #e9e9e9 45%, #d9d9d9 46%, #cfcfcf);
  border: 1px solid #979797;
  border-radius: 2px;
  keylines: none;
}
numeric-up-down::part(increment-arrow):hover, numeric-up-down::part(decrement-arrow):hover,
domain-up-down::part(up-arrow):hover, domain-up-down::part(down-arrow):hover {
  background: linear-gradient(to bottom, #eaf6fd, #d9f0fc 45%, #bee6fd 46%, #a7d9f5);
  border-color: #3c7fb1;
}
numeric-up-down::part(increment-arrow):active, numeric-up-down::part(decrement-arrow):active,
domain-up-down::part(up-arrow):active, domain-up-down::part(down-arrow):active {
  background: linear-gradient(to bottom, #e5f4fc, #c4e5f6 50%, #98d1ef 50%, #68b3db);
  border-color: #6c8fa9;
}
numeric-up-down:disabled::part(increment-arrow), numeric-up-down:disabled::part(decrement-arrow),
domain-up-down:disabled::part(up-arrow), domain-up-down:disabled::part(down-arrow) {
  background: #f4f4f4;
  border-color: #d9d9d9;
}
numeric-up-down::part(increment-glyph), numeric-up-down::part(decrement-glyph),
domain-up-down::part(up-glyph), domain-up-down::part(down-glyph) {
  glyph-color: #4d4d4d;
}
/* Indicator lamps (follow-up 4): an Aero glass bezel. The lens is dark
   glass off; on and error light only the lens, the only saturated colour
   here. */
indicator-lamp::part(bezel) {
  background: linear-gradient(to bottom, #b9c4d0, #f2f5f8);
  border: 1px solid #8e9aa7;
}
indicator-lamp::part(lens) {
  background: radial-gradient(circle at 40% 30%, #7e8790, #2b3036 70%);
  border: 1px solid #22262b;
  box-shadow: inset 0 1px 1px #ffffff40;
}
indicator-lamp::part(lens):state(on) {
  background: radial-gradient(circle at 40% 30%, #f0ffe8, #4ccf3c 45%, #1e7f19);
  border: 1px solid #186414;
  box-shadow: inset 0 0 3px #f0ffe8c0;
}
indicator-lamp::part(lens):state(error) {
  background: radial-gradient(circle at 40% 30%, #fff0ea, #ef4a32 45%, #941b0f);
  border: 1px solid #70140b;
  box-shadow: inset 0 0 3px #fff0eac0;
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
)css";

constexpr std::string_view macos_style_parts_sheet = R"css(/* macos-style: parts (AppKit). The system face
   is SF Pro 13 pt, which is not bundled: the bundled body face stands in.
   As AppKit: the default push button is the accent with white text; a
   checked check box or radio button is an accent well with a white mark;
   the combo box's drop button is the accent with a white chevron; push
   buttons and wells are white in light mode; scroll bars are a pale track
   with a grey capsule thumb and no arrows (the theme's structure hides
   them; the frames keep the theme's #949494 contrast fix). */
* {
  font-family: content;
  font-size: 13px;
}
button:default::part(face), combo-box::part(drop-down),
check-box:checked::part(well), check-box:indeterminate::part(well), radio-button:checked::part(well) {
  background: #0069f9;
  border-color: #0069f9;
}
button:default:active::part(face), combo-box::part(drop-down):active {
  background: #005bd9;
  border-color: #005bd9;
}
button:default, combo-box, check-box:checked, check-box:indeterminate, radio-button:checked {
  glyph-color: #ffffff;
}
button:default {
  color: #ffffff;
}
combo-box:disabled::part(drop-down), check-box:checked:disabled::part(well),
check-box:indeterminate:disabled::part(well), radio-button:checked:disabled::part(well) {
  background: #0069f966;
  border-color: #0069f900;
}
combo-box:disabled, check-box:checked:disabled, check-box:indeterminate:disabled, radio-button:checked:disabled {
  glyph-color: #ffffffb0;
}
/* A disabled default push button loses the accent, as in AppKit. A
   disabled accent button keeps the floor sheet's disabled accent plate,
   default or not. A disabled button is never the default: no ring. */
button:family(button):default:disabled::part(face) {
  background: #0000000a;
  border-color: #0000001f;
}
button:family(accent-button):default:disabled::part(face) {
  background: #0069f966;
  border-color: #0069f900;
}
button:family(button):default:disabled {
  color: #00000040;
}
button:default:disabled {
  default-outline: 1px #0000001f;
}
h-scroll-bar::part(track), v-scroll-bar::part(track) {
  background: #fafafa;
  border: none;
}
h-scroll-bar::part(thumb), v-scroll-bar::part(thumb) {
  background: #c1c1c1;
  border: 1px solid #949494;
  border-radius: 8px;
}
h-scroll-bar:disabled::part(thumb), v-scroll-bar:disabled::part(thumb) {
  background: #e6e6e6;
  border-color: #0000001f;
}
/* Push buttons are white in light mode. Only the push-button family:
   an accent button (:family(accent-button)) keeps its accent face under
   its white text, and a toolbar button (:family(command-button)) its clear
   capsule. Scoped, the rules outrank button:default above, so the default
   push button is left out by :not(:default) and keeps the accent. */
@media (prefers-color-scheme: light) {
  button:family(button):not(:default)::part(face), check-box::part(well), radio-button::part(well) {
    background: #ffffff;
  }
  button:family(button):not(:default):active::part(face) {
    background: #e5e5e5;
  }
  button:family(button):disabled::part(face), button:family(button):default:disabled::part(face),
  check-box:disabled::part(well), radio-button:disabled::part(well) {
    background: #ffffff80;
  }
}
@media (prefers-color-scheme: dark) {
  button:default::part(face), combo-box::part(drop-down),
  check-box:checked::part(well), check-box:indeterminate::part(well), radio-button:checked::part(well) {
    background: #0a6cf0;
    border-color: #0a6cf0;
  }
  button:default:active::part(face) {
    background: #0a64e0;
    border-color: #0a64e0;
  }
  button:family(button):default:disabled::part(face) {
    background: #ffffff0a;
    border-color: #ffffff1f;
  }
  button:family(accent-button):default:disabled::part(face) {
    background: #0a6cf066;
    border-color: #0a6cf000;
  }
  button:family(button):default:disabled {
    color: #ffffff40;
  }
  button:default:disabled {
    default-outline: 1px #ffffff1f;
  }
  h-scroll-bar:disabled::part(thumb), v-scroll-bar:disabled::part(thumb) {
    background: #3a3a3c;
    border-color: #ffffff1f;
  }
  h-scroll-bar::part(track), v-scroll-bar::part(track) {
    background: #2a2a2c;
  }
  h-scroll-bar::part(thumb), v-scroll-bar::part(thumb) {
    background: #6b6b6b;
    border-color: #676767;
  }
}
/* Indicator lamps (follow-up 4): a quiet AppKit bezel. The lens is dark
   glass off; on and error light only the lens, the only saturated colour
   here. */
indicator-lamp::part(bezel) {
  background: #e5e5e5;
  border: 1px solid #c8c8c8;
}
indicator-lamp::part(lens) {
  background: radial-gradient(circle at 40% 35%, #8e8e93, #48484a 70%);
  border: 1px solid #3a3a3c;
}
indicator-lamp::part(lens):state(on) {
  background: radial-gradient(circle at 40% 35%, #c9f7d1, #28c840 55%, #1a9a2f);
  border: 1px solid #168a2a;
}
indicator-lamp::part(lens):state(error) {
  background: radial-gradient(circle at 40% 35%, #ffd4d1, #ff5f57 55%, #c9302a);
  border: 1px solid #b72a24;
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
)css";

constexpr std::string_view macos_style_sheet = R"css(/* macos-style, light: a macOS-like look (stage T4, phase 7), following
   Puppertino 2.0 (https://puppertino.com/, puppertino.css): the elevated
   background #ffffff, translucent grey plates (#00000014, hot #0000001c,
   pressed #00000029) with 6-unit corners, text #000000d9, white fields
   with 6-unit corners and a soft shadow, the accent push button, the list
   selection #0165e2, the menu selection #0069f9 with white text, a
   6-unit progress track #00000016 with the accent fill #0088ff, boxes of
   #00000004 with 12-unit corners, help tags of #ececece0 with Puppertino's
   two shadows. Puppertino draws no frames: macOS separates its controls by
   fill and shadow.
   Contrast fixes on enabled elements (the boundary gate is 3:1, text
   4.5:1): plates, fields, cards and help tags gain a #949494 frame, and a
   hot toolbar button or row the same (every Puppertino edge is below 1.5:1
   on white); muted text is #00000090 (#00000080 is 3.7:1 on a pressed
   plate); the accent push button, badge and links are #0069f9 (white on
   the accent #0088ff is 3.5:1; Puppertino's menu selection blue passes)
   and the accent button presses to #005bd9; the focus ring is the opaque
   #0069f9 (Puppertino's #0088ff80 halo is under 3:1 on a plate), white on
   the accent; a pressed check box is #00000029 (muted text on
   Puppertino's #00000030 is 4.4:1). Disabled text keeps Puppertino's tertiary #00000040:
   disabled controls are exempt. */

* {
  color: #000000d9;
  muted-color: #00000090;
  glyph-color: #000000d9;
  outline-color: #0069f9;
  default-outline: 1px #0069f9;
}

:family(window), :family(panel) {
  background: #ffffff;
  border: 1px solid #0000001f;
  border-radius: 0;
}
:family(card), :family(popup) {
  background: #00000004;
  border: 1px solid #949494;
  border-radius: 12px;
}
:family(notice) {
  background: #00000004;
  border: 1px solid #949494;
  border-radius: 12px;
}
:family(tool-tip) {
  background: #ececece0;
  border: 1px solid #949494;
  border-radius: 6px;
  box-shadow: 0 2px 8px #00000033, 0 0 2px #00000066;
  color: #000000;
  glyph-color: #1a1a1a;
}
:family(window):state(selected), :family(panel):state(selected), :family(card):state(selected), :family(popup):state(selected),
:family(notice):state(selected), :family(tool-tip):state(selected) {
  background: #00000024;
  border-color: #949494;
}

:family(button) {
  background: #00000014;
  border: 1px solid #949494;
  border-radius: 6px;
}
:family(button):hover {
  background: #0000001c;
}
:family(button):active, :family(button):state(selected) {
  background: #00000029;
}
:family(button):state(pending), :family(choice):state(pending) {
  border-color: #8a6100;
}
:family(button):invalid, :family(choice):invalid {
  border-color: #d6513c;
}
:family(button):disabled {
  background: #0000000a;
  border-color: #0000001f;
}

/* Check and radio boxes: Puppertino's #0000001a box with 5-unit corners;
   checked, the mark takes the accent (the box's fill would lie under the
   label too). */
:family(choice) {
  background: #0000001a;
  border: 1px solid #949494;
  border-radius: 5px;
}
:family(choice):active {
  background: #00000029;
}
:family(choice):state(selected) {
  glyph-color: #0069f9;
}
:family(choice):disabled {
  background: #0000000d;
  border-color: #0000001f;
}

:family(accent-button) {
  background: #0069f9;
  border: 1px solid #0069f9;
  border-radius: 6px;
  color: #ffffff;
  muted-color: #ffffff;
  glyph-color: #ffffff;
  outline-color: #ffffff;
}
:family(accent-button):active {
  background: #005bd9;
  border-color: #005bd9;
}
:family(accent-button):state(pending) {
  border-color: #8a6100;
}
:family(accent-button):invalid {
  border-color: #d6513c;
}
:family(accent-button):disabled {
  background: #0069f966;
  border-color: #0069f900;
  color: #ffffff80;
  muted-color: #ffffff80;
  glyph-color: #ffffff80;
  outline-color: #0069f9;
}

/* Toolbar buttons: Puppertino's capsules, clear at rest, #0000001a hot. */
:family(command-button) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 14px;
}
:family(command-button):hover {
  background: #0000001a;
  border-color: #949494;
}
:family(command-button):active, :family(command-button):state(selected) {
  background: #00000029;
  border-color: #949494;
}

:family(editor) {
  background: #ffffff;
  border: 1px solid #949494;
  border-radius: 6px;
  box-shadow: 0 0.5px 2.5px #0000004d;
}
:family(editor):active {
  border-color: #007aff;
}
:family(editor):state(pending) {
  border-color: #8a6100;
}
:family(editor):invalid {
  border-color: #d6513c;
}
:family(editor):disabled {
  background: #ffffff80;
  border-color: #0000000a;
  box-shadow: none;
}

:family(progress) {
  background: #00000016;
  border: 1px solid #ffffff00;
  border-radius: 3px;
}
:family(progress):state(selected) {
  background: #0088ff;
  color: #000000;
  muted-color: #000000;
  glyph-color: #000000;
}
:family(progress):disabled, :family(progress):state(selected):disabled {
  background: #0000000d;
}

:family(menu-item), :family(selection) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 6px;
}
:family(menu-item):hover, :family(menu-item):active, :family(menu-item):state(selected) {
  background: #0069f9;
  border-color: #0069f9;
  color: #ffffff;
  muted-color: #ffffff;
  glyph-color: #ffffff;
  outline-color: #ffffff;
}
:family(selection):hover, :family(selection):active {
  background: #0000000d;
  border-color: #949494;
}
:family(selection):state(selected) {
  background: #0165e2;
  border-color: #0165e2;
  color: #ffffff;
  muted-color: #ffffff;
  glyph-color: #ffffff;
  outline-color: #ffffff;
}
:family(menu-item):state(selected):disabled, :family(selection):state(selected):disabled {
  background: #00000024;
  border-color: #ffffff00;
  outline-color: #0069f9;
}

:family(link), :family(visited-link) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 0;
  color: #0069f9;
  glyph-color: #0069f9;
}

:family(badge) {
  background: #0069f9;
  border: 1px solid #0069f9;
  border-radius: 6px;
  color: #ffffff;
  muted-color: #ffffff;
  glyph-color: #ffffff;
}
:family(badge):disabled {
  background: #0000000a;
  border-color: #ffffff00;
}

:disabled, :state(selected):disabled {
  color: #00000040;
  muted-color: #00000040;
  glyph-color: #00000040;
}
)css";

constexpr std::string_view macos_style_dark_sheet = R"css(/* macos-style, dark: Puppertino 2.0's dark appearance (.p-dark-mode):
   the elevated background #1c1c1e, translucent white plates (#ffffff12,
   hot #ffffff1c, pressed #ffffff29), text #ffffffd9, fields #1e1e1e, the
   list selection #0a6cf0, the menu selection #0069f9, a #ffffff16
   progress track with the accent fill #0091ff, help tags of #00000080
   with a #ffffff26 inner rim. The light sheet's shapes stand.
   Contrast fixes on enabled elements: plates, fields, cards, help tags,
   hot toolbar buttons and rows gain a #676767 frame (Puppertino's edges
   are below 1.5:1 on #1c1c1e); muted text is #ffffff8f (#ffffff8c is
   4.4:1 on a pressed plate); the accent push button and badge are
   #0a6cf0 (white on the accent #0091ff is 3.2:1; Puppertino's dark list
   selection passes), pressing to #0a64e0 (#0a5fd6's edge is 2.9:1 on
   #1c1c1e); a pressed check box is
   #ffffff29 (the accent mark on #ffffff30 is 2.9:1). Disabled text keeps
   Puppertino's #ffffff40: disabled controls are exempt. */

* {
  color: #ffffffd9;
  muted-color: #ffffff8f;
  glyph-color: #ffffffd9;
  outline-color: #0091ff;
  default-outline: 1px #0091ff;
}

:family(window), :family(panel) {
  background: #1c1c1e;
  border: 1px solid #ffffff1a;
  border-radius: 0;
}
:family(card), :family(popup) {
  background: #ffffff04;
  border: 1px solid #676767;
  border-radius: 12px;
}
:family(notice) {
  background: #ffffff04;
  border: 1px solid #676767;
  border-radius: 12px;
}
:family(tool-tip) {
  background: #00000080;
  border: 1px solid #676767;
  border-radius: 6px;
  keylines: #ffffff26;
  color: #f5f5f5;
  glyph-color: #f5f5f5;
}
:family(window):state(selected), :family(panel):state(selected), :family(card):state(selected), :family(popup):state(selected),
:family(notice):state(selected), :family(tool-tip):state(selected) {
  background: #ffffff24;
  border-color: #676767;
}

:family(button) {
  background: #ffffff12;
  border: 1px solid #676767;
  border-radius: 6px;
}
:family(button):hover {
  background: #ffffff1c;
}
:family(button):active, :family(button):state(selected) {
  background: #ffffff29;
}
:family(button):state(pending), :family(choice):state(pending) {
  border-color: #e0a000;
}
:family(button):invalid, :family(choice):invalid {
  border-color: #ff4245;
}
:family(button):disabled {
  background: #ffffff0a;
  border-color: #ffffff1a;
}

:family(choice) {
  background: #ffffff1a;
  border: 1px solid #676767;
  border-radius: 5px;
}
:family(choice):active {
  background: #ffffff29;
}
:family(choice):state(selected) {
  glyph-color: #0091ff;
}
:family(choice):disabled {
  background: #ffffff0a;
  border-color: #ffffff1a;
}

:family(accent-button) {
  background: #0a6cf0;
  border: 1px solid #0a6cf0;
  border-radius: 6px;
  color: #ffffff;
  muted-color: #ffffff;
  glyph-color: #ffffff;
  outline-color: #ffffff;
}
:family(accent-button):active {
  background: #0a64e0;
  border-color: #0a64e0;
}
:family(accent-button):state(pending) {
  border-color: #e0a000;
}
:family(accent-button):invalid {
  border-color: #ff4245;
}
:family(accent-button):disabled {
  background: #0a6cf066;
  border-color: #0a6cf000;
  color: #ffffff80;
  muted-color: #ffffff80;
  glyph-color: #ffffff80;
  outline-color: #0091ff;
}

:family(command-button) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 14px;
}
:family(command-button):hover {
  background: #ffffff17;
  border-color: #676767;
}
:family(command-button):active, :family(command-button):state(selected) {
  background: #ffffff29;
  border-color: #676767;
}

:family(editor) {
  background: #1e1e1e;
  border: 1px solid #676767;
  border-radius: 6px;
  box-shadow: 0 0.5px 2.5px #0000004d;
}
:family(editor):active {
  border-color: #0091ff;
}
:family(editor):state(pending) {
  border-color: #e0a000;
}
:family(editor):invalid {
  border-color: #ff4245;
}
:family(editor):disabled {
  background: #1e1e1e80;
  border-color: #ffffff0a;
  box-shadow: none;
}

:family(progress) {
  background: #ffffff16;
  border: 1px solid #ffffff00;
  border-radius: 3px;
}
:family(progress):state(selected) {
  background: #0091ff;
  color: #000000;
  muted-color: #000000;
  glyph-color: #000000;
}
:family(progress):disabled, :family(progress):state(selected):disabled {
  background: #ffffff0e;
}

:family(menu-item), :family(selection) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 6px;
}
:family(menu-item):hover, :family(menu-item):active, :family(menu-item):state(selected) {
  background: #0069f9;
  border-color: #0069f9;
  color: #ffffff;
  muted-color: #ffffff;
  glyph-color: #ffffff;
  outline-color: #ffffff;
}
:family(selection):hover, :family(selection):active {
  background: #ffffff0d;
  border-color: #676767;
}
:family(selection):state(selected) {
  background: #0a6cf0;
  border-color: #0a6cf0;
  color: #ffffff;
  muted-color: #ffffff;
  glyph-color: #ffffff;
  outline-color: #ffffff;
}
:family(menu-item):state(selected):disabled, :family(selection):state(selected):disabled {
  background: #ffffff24;
  border-color: #ffffff00;
  outline-color: #0091ff;
}

:family(link), :family(visited-link) {
  background: #ffffff00;
  border: 1px solid #ffffff00;
  border-radius: 0;
  color: #0091ff;
  glyph-color: #0091ff;
}

:family(badge) {
  background: #0a6cf0;
  border: 1px solid #0a6cf0;
  border-radius: 6px;
  color: #ffffff;
  muted-color: #ffffff;
  glyph-color: #ffffff;
}
:family(badge):disabled {
  background: #ffffff0a;
  border-color: #ffffff00;
}

:disabled, :state(selected):disabled {
  color: #ffffff40;
  muted-color: #ffffff40;
  glyph-color: #ffffff40;
}
)css";

// What a theme's sheet cannot say: its focus ring (dotted or solid, its
// width) and whether pressed content moves; and the compatibility colours
// controls outside the role model read.
struct FamiliarStructure final {
    bool dotted_focus{};
    double focus_width{1.0};
    Point pressed_content_offset{};
    Color face{};
    Color face_light{};
    Color paper{};
    Color border{};
    Color dark_border{};
    Color text{};
    Color disabled_text{};
    Color accent{};
    Color accent_light{};
    Color link{};
    Color visited_link{};
    // Whether scroll bars draw arrow buttons (ThemeGeometryTokens).
    bool scroll_arrows{true};
};

// One theme's description: its id, its floor sheet, its dark floor sheet
// (empty for a light-only theme) and its structure.
struct FamiliarDescription final {
    std::string_view id{};
    std::string_view sheet{};
    std::string_view file{};
    std::string_view dark_sheet{};
    std::string_view dark_file{};
    // Compiled rules over the evaluated floor (parts and fonts the floor's
    // recipes cannot carry); empty for none.
    std::string_view parts_sheet{};
    std::string_view parts_file{};
    FamiliarStructure structure{};
};

constexpr std::array<FamiliarDescription, familiar_theme_count> descriptions{{
    {.id = "classic",
     .sheet = classic_sheet,
     .file = "classic/floor.css",
     .parts_sheet = classic_parts_sheet,
     .parts_file = "classic/parts.css",
     .structure = {.dotted_focus = true,
                   .focus_width = 1.0,
                   .pressed_content_offset = Point{1.0, 1.0},
                   .face = Color::rgba(212, 208, 200),
                   .face_light = Color::rgba(255, 255, 255),
                   .paper = Color::rgba(255, 255, 255),
                   .border = Color::rgba(128, 128, 128),
                   .dark_border = Color::rgba(64, 64, 64),
                   .text = Color::rgba(0, 0, 0),
                   .disabled_text = Color::rgba(128, 128, 128),
                   .accent = Color::rgba(10, 36, 106),
                   .accent_light = Color::rgba(212, 208, 200),
                   .link = Color::rgba(0, 0, 255),
                   .visited_link = Color::rgba(128, 0, 128)}},
    {.id = "modern-flat",
     .sheet = modern_flat_sheet,
     .file = "modern-flat/floor.css",
     .parts_sheet = modern_flat_parts_sheet,
     .parts_file = "modern-flat/parts.css",
     .structure = {.dotted_focus = false,
                   .focus_width = 2.0,
                   .pressed_content_offset = Point{},
                   .face = Color::rgba(243, 243, 243),
                   .face_light = Color::rgba(253, 253, 253),
                   .paper = Color::rgba(255, 255, 255),
                   .border = Color::rgba(118, 118, 118),
                   .dark_border = Color::rgba(27, 27, 27),
                   .text = Color::rgba(27, 27, 27),
                   .disabled_text = Color::rgba(110, 110, 110),
                   .accent = Color::rgba(0, 103, 192),
                   .accent_light = Color::rgba(204, 228, 247),
                   .link = Color::rgba(0, 103, 192),
                   .visited_link = Color::rgba(107, 47, 160)}},
    {.id = "xp-style",
     .sheet = xp_style_sheet,
     .file = "xp-style/floor.css",
     .parts_sheet = xp_style_parts_sheet,
     .parts_file = "xp-style/parts.css",
     .structure = {.dotted_focus = true,
                   .focus_width = 1.0,
                   .pressed_content_offset = Point{1.0, 1.0},
                   .face = Color::rgba(236, 233, 216),
                   .face_light = Color::rgba(244, 243, 238),
                   .paper = Color::rgba(255, 255, 255),
                   .border = Color::rgba(79, 111, 153),
                   .dark_border = Color::rgba(0, 60, 116),
                   .text = Color::rgba(0, 0, 0),
                   .disabled_text = Color::rgba(172, 168, 153),
                   .accent = Color::rgba(34, 103, 203),
                   .accent_light = Color::rgba(221, 231, 247),
                   .link = Color::rgba(0, 0, 255),
                   .visited_link = Color::rgba(128, 0, 128)}},
    {.id = "windows7-style",
     .sheet = windows7_style_sheet,
     .file = "windows7-style/floor.css",
     .parts_sheet = windows7_style_parts_sheet,
     .parts_file = "windows7-style/parts.css",
     .structure = {.dotted_focus = true,
                   .focus_width = 1.0,
                   .pressed_content_offset = Point{},
                   .face = Color::rgba(240, 240, 240),
                   .face_light = Color::rgba(246, 246, 246),
                   .paper = Color::rgba(255, 255, 255),
                   .border = Color::rgba(137, 138, 143),
                   .dark_border = Color::rgba(137, 138, 138),
                   .text = Color::rgba(34, 34, 34),
                   .disabled_text = Color::rgba(131, 131, 131),
                   .accent = Color::rgba(44, 98, 139),
                   .accent_light = Color::rgba(204, 232, 255),
                   .link = Color::rgba(0, 102, 204),
                   .visited_link = Color::rgba(128, 0, 128)}},
    {.id = "macos-style",
     .sheet = macos_style_sheet,
     .file = "macos-style/floor.css",
     .dark_sheet = macos_style_dark_sheet,
     .dark_file = "macos-style/floor-dark.css",
     .parts_sheet = macos_style_parts_sheet,
     .parts_file = "macos-style/parts.css",
     .structure = {.dotted_focus = false,
                   .focus_width = 2.0,
                   .pressed_content_offset = Point{},
                   .face = Color::rgba(235, 235, 235),
                   .face_light = Color::rgba(255, 255, 255),
                   .paper = Color::rgba(255, 255, 255),
                   .border = Color::rgba(148, 148, 148),
                   .dark_border = Color::rgba(148, 148, 148),
                   .text = Color::rgba(38, 38, 38),
                   .disabled_text = Color::rgba(191, 191, 191),
                   .accent = Color::rgba(0, 105, 249),
                   .accent_light = Color::rgba(214, 214, 214),
                   .link = Color::rgba(0, 105, 249),
                   .visited_link = Color::rgba(0, 105, 249),
                   .scroll_arrows = false}},
    // windows-professional (owner, 2026-11-10): its sheets and their notes
    // are in windows_professional_sheets.hpp. A solid one-unit focus
    // rectangle (Windows 10) and Windows 2000's pressed content offset.
    {.id = "windows-professional",
     .sheet = detail::windows_professional_floor_sheet,
     .file = "windows-professional/floor.css",
     .dark_sheet = detail::windows_professional_dark_floor_sheet,
     .dark_file = "windows-professional/floor-dark.css",
     .parts_sheet = detail::windows_professional_parts_sheet,
     .parts_file = "windows-professional/parts.css",
     .structure = {.dotted_focus = false,
                   .focus_width = 1.0,
                   .pressed_content_offset = Point{1.0, 1.0},
                   .face = Color::rgba(238, 242, 248),
                   .face_light = Color::rgba(251, 252, 254),
                   .paper = Color::rgba(255, 255, 255),
                   .border = Color::rgba(138, 153, 174),
                   .dark_border = Color::rgba(110, 127, 152),
                   .text = Color::rgba(27, 37, 51),
                   .disabled_text = Color::rgba(106, 122, 144),
                   .accent = Color::rgba(46, 107, 181),
                   .accent_light = Color::rgba(219, 234, 250),
                   .link = Color::rgba(31, 79, 143),
                   .visited_link = Color::rgba(106, 61, 153)}},
    // glossy-messenger (owner, 2026-11-28): its sheets and their notes are
    // in glossy_messenger_sheets.hpp. A solid one-unit focus rectangle and
    // no pressed offset, as the reference's flat buttons.
    {.id = "glossy-messenger",
     .sheet = detail::glossy_messenger_floor_sheet,
     .file = "glossy-messenger/floor.css",
     .parts_sheet = detail::glossy_messenger_parts_sheet,
     .parts_file = "glossy-messenger/parts.css",
     .structure = {.dotted_focus = false,
                   .focus_width = 1.0,
                   .pressed_content_offset = Point{},
                   .face = Color::rgba(249, 249, 242),
                   .face_light = Color::rgba(255, 255, 255),
                   .paper = Color::rgba(255, 255, 255),
                   .border = Color::rgba(138, 138, 136),
                   .dark_border = Color::rgba(102, 65, 191),
                   .text = Color::rgba(0, 0, 0),
                   .disabled_text = Color::rgba(153, 153, 152),
                   .accent = Color::rgba(102, 65, 191),
                   .accent_light = Color::rgba(226, 216, 241),
                   .link = Color::rgba(28, 79, 184),
                   .visited_link = Color::rgba(102, 65, 191)}},
    // lodestone (owner, 2026-11-28): its sheets are written from its seed
    // when it is built (build_perceptual_theme), so its entry holds only
    // its id; familiar_theme_build and the sheet accessors read its build.
    {.id = "lodestone"},
    // candy (owner, 2026-11-29): written from its flavour when built
    // (build_candy_theme), as lodestone is.
    {.id = "candy"},
    {.id = "gui-theme"},
}};

// A theme's evaluated floor: its definition with the floor sheet's
// records and, when it has a dark sheet that compiles, the dark sheet's as
// its authored dark records; and what evaluating them found.
struct FamiliarFloor final {
    std::unique_ptr<ThemeDefinition> definition{};
    std::vector<ThemeCompileDiagnostic> diagnostics{};
    std::uint64_t operations{};
    // The wall time the floor's sheets took to compile.
    std::chrono::nanoseconds compile_time{};
};

// The description's structure as a floor's @structure would declare it.
SheetStructure sheet_structure(const FamiliarStructure& structure) {
    SheetStructure result{};
    result.dotted_focus = structure.dotted_focus;
    result.focus_width = structure.focus_width;
    result.pressed_content_offset = structure.pressed_content_offset;
    result.scroll_arrows = structure.scroll_arrows;
    result.face = structure.face;
    result.face_light = structure.face_light;
    result.paper = structure.paper;
    result.border = structure.border;
    result.dark_border = structure.dark_border;
    result.text = structure.text;
    result.disabled_text = structure.disabled_text;
    result.accent = structure.accent;
    result.accent_light = structure.accent_light;
    result.link = structure.link;
    result.visited_link = structure.visited_link;
    return result;
}

// The familiar floor through the one floor path a theme package with a floor
// takes too (detail::evaluate_floor_theme), with the description's structure.
FamiliarFloor evaluate_familiar_floor(const FamiliarDescription& description) {
    FamiliarFloor result{};
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    const SheetStructure structure = sheet_structure(description.structure);
    detail::FloorTheme floor = detail::evaluate_floor_theme(description.id, description.file, description.sheet,
                                                            description.dark_file, description.dark_sheet, &structure);
    result.definition = std::move(floor.definition);
    result.diagnostics = std::move(floor.diagnostics);
    result.operations = floor.operations;
    result.compile_time =
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start);
    return result;
}

// A theme's build from its evaluated floor, which it reads and does not
// keep. `start` is when the floor's evaluation began.
FamiliarThemeBuild build_from_floor(const FamiliarDescription& description, const FamiliarFloor& floor,
                                    std::chrono::steady_clock::time_point start) {
    FamiliarThemeBuild result{};
    result.diagnostics = floor.diagnostics;
    result.compile_operations = floor.operations;
    const ThemeDefinition* const definition = floor.definition.get();
    result.theme = Theme::create(*definition);
    // The parts sheet (empty for none), then the content parts' rules
    // (W-7), as one sheet. A refused sheet leaves the theme its floor alone.
    std::string sheet(description.parts_sheet);
    sheet.append(detail::content_parts_sheet);
    const std::chrono::steady_clock::time_point parts_start = std::chrono::steady_clock::now();
    detail::BuiltInThemeCompilation compiled =
        detail::compile_built_in_theme(*definition, description.parts_file, sheet, stock_control_anatomies());
    result.compile_time = floor.compile_time + std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                   std::chrono::steady_clock::now() - parts_start);
    result.diagnostics.insert(result.diagnostics.end(), compiled.diagnostics.begin(), compiled.diagnostics.end());
    result.compile_operations += compiled.operations;
    if (compiled.theme != nullptr) {
        result.theme = std::move(compiled.theme);
    }
    const std::chrono::steady_clock::time_point end = std::chrono::steady_clock::now();
    result.build_time = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start);
    return result;
}

FamiliarThemeBuild build_familiar_theme(const FamiliarDescription& description) {
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    const FamiliarFloor floor = evaluate_familiar_floor(description);
    FamiliarThemeBuild result = build_from_floor(description, floor, start);
    return result;
}

// Windows-professional's floor, evaluated once on the first call's thread
// and never changed: both its theme build and
// windows_professional_floor_definition read it (audit P18), so it is
// evaluated once, not twice. The time of its evaluation is kept for the
// build's build_time.
struct ProfessionalFloor final {
    std::chrono::steady_clock::time_point start{};
    FamiliarFloor floor{};
};

ProfessionalFloor evaluate_professional_floor() {
    ProfessionalFloor result{};
    result.start = std::chrono::steady_clock::now();
    result.floor = evaluate_familiar_floor(descriptions[static_cast<std::size_t>(FamiliarTheme::windows_professional)]);
    return result;
}

const ProfessionalFloor& professional_floor() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static const detail::ProcessStatic<const ProfessionalFloor> evaluated{&evaluate_professional_floor};
    return evaluated.get();
}

// The statics of the builds below: each built in place on first use, never
// destroyed (rule 1; process_static.hpp).
using HeldFamiliarBuild = detail::ProcessStatic<const FamiliarThemeBuild>;
using HeldPerceptualBuild = detail::ProcessStatic<const PerceptualThemeBuild>;
static_assert(std::is_trivially_destructible_v<HeldFamiliarBuild>);
static_assert(std::is_trivially_destructible_v<HeldPerceptualBuild>);

// Each theme's build, made on its first use. Function-local statics make
// each initialization thread-safe; a build is never changed afterwards.
const FamiliarThemeBuild& classic_build() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static const HeldFamiliarBuild build{build_familiar_theme, descriptions[0]};
    return build.get();
}
const FamiliarThemeBuild& modern_flat_build() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static const HeldFamiliarBuild build{build_familiar_theme, descriptions[1]};
    return build.get();
}
const FamiliarThemeBuild& xp_style_build() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static const HeldFamiliarBuild build{build_familiar_theme, descriptions[2]};
    return build.get();
}
const FamiliarThemeBuild& windows7_style_build() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static const HeldFamiliarBuild build{build_familiar_theme, descriptions[3]};
    return build.get();
}
const FamiliarThemeBuild& macos_style_build() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static const HeldFamiliarBuild build{build_familiar_theme, descriptions[4]};
    return build.get();
}
const FamiliarThemeBuild& glossy_messenger_build() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static const HeldFamiliarBuild build{build_familiar_theme,
                                         descriptions[static_cast<std::size_t>(FamiliarTheme::glossy_messenger)]};
    return build.get();
}
const FamiliarThemeBuild& windows_professional_build() {
    const ProfessionalFloor& evaluated = professional_floor();
    // Never destroyed (rule 1: process termination releases none of our state).
    static const HeldFamiliarBuild build{build_from_floor, descriptions[5], evaluated.floor, evaluated.start};
    return build.get();
}

// The structure a seeded theme's recipes are evaluated over, from its
// light palette.
FamiliarStructure perceptual_structure(const PerceptualPalette& palette) noexcept {
    const std::size_t surface = static_cast<std::size_t>(DepthLayer::surface);
    const std::size_t raised = static_cast<std::size_t>(DepthLayer::raised);
    const std::size_t rest = static_cast<std::size_t>(DepthState::rest);
    const std::size_t selected = static_cast<std::size_t>(DepthState::selected);
    const std::size_t disabled = static_cast<std::size_t>(DepthState::disabled);
    FamiliarStructure result{};
    result.dotted_focus = false;
    result.focus_width = 2.0;
    result.pressed_content_offset = Point{};
    result.face = palette.plates[surface][rest].ground;
    result.face_light = palette.plates[raised][rest].ground;
    result.paper = palette.plates[raised][rest].ground;
    result.border = palette.boundary;
    result.dark_border = palette.focus;
    result.text = palette.plates[surface][rest].ink;
    result.disabled_text = palette.plates[surface][disabled].ink;
    result.accent = palette.accent;
    result.accent_light = palette.plates[surface][selected].ground;
    result.link = palette.link;
    result.visited_link = palette.link;
    return result;
}

// lodestone at its default seed, built on first use and never changed.
const PerceptualThemeBuild& lodestone_build() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static const HeldPerceptualBuild build{build_perceptual_theme, PerceptualSeed{}};
    return build.get();
}

// candy at its default flavour, built on first use and never changed.
const PerceptualThemeBuild& candy_build() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static const HeldPerceptualBuild build{build_candy_theme, CandySeed{}};
    return build.get();
}

// A package owns its palette. Read the same floors as the controls
// and the depth report, so the seed inspector never substitutes the
// colours a different theme would have derived from the input.
Color package_face(const ControlVisualRecipe& recipe, Color ground) noexcept {
    Color face = ground;
    static_cast<void>(detail::material_face_colour(recipe.material, ground, face));
    return face;
}

Color package_edge(const ControlVisualRecipe& recipe, Color fallback) noexcept {
    if (recipe.material.border.present()) {
        return (*recipe.material.border.value()).color;
    }
    return fallback;
}

PerceptualPalette package_palette(const Theme& theme, Color hint, bool dark) {
    constexpr std::array<ControlVisualRole, depth_layer_count> families{
        ControlVisualRole::window, ControlVisualRole::panel, ControlVisualRole::card, ControlVisualRole::menu_item};
    constexpr std::array<ControlVisualContext, depth_state_count> states{{
        {}, {.surface = ControlSurfaceState::hot}, {.surface = ControlSurfaceState::pressed},
        {.selected = true}, {.surface = ControlSurfaceState::disabled}}};
    PerceptualPalette palette{};
    palette.seed_accent = hint;
    palette.dark = dark;
    const std::size_t back = static_cast<std::size_t>(DepthLayer::back);
    const std::size_t surface = static_cast<std::size_t>(DepthLayer::surface);
    const std::size_t rest = static_cast<std::size_t>(DepthState::rest);
    // White paper backs the window. Every other layer above the
    // surface reads the resting surface, including a clear menu item.
    Color ground = Color::rgba(255, 255, 255);
    for (std::size_t layer = 0U; layer < families.size(); ++layer) {
        for (std::size_t index = 0U; index < states.size(); ++index) {
            ControlVisualContext context = states[index];
            context.dark = dark;
            const ControlVisualRecipe& recipe = theme.resolve(families[layer], context);
            DepthPlate& plate = palette.plates[layer][index];
            plate.ground = package_face(recipe, ground);
            plate.ink = recipe.text;
            plate.muted_ink = recipe.muted_text;
        }
        if (layer == back || layer == surface) {
            ground = palette.plates[layer][rest].ground;
        }
    }
    const ControlVisualContext normal{.dark = dark};
    const ControlVisualContext hot{.surface = ControlSurfaceState::hot, .dark = dark};
    const ControlVisualContext down{.surface = ControlSurfaceState::pressed, .dark = dark};
    const ControlVisualContext checked{.selected = true, .dark = dark};
    const ControlVisualRecipe& button = theme.resolve(ControlVisualRole::button, normal);
    const ControlVisualRecipe& action = theme.resolve(ControlVisualRole::accent_button, normal);
    const ControlVisualRecipe& hover = theme.resolve(ControlVisualRole::accent_button, hot);
    const ControlVisualRecipe& pressed = theme.resolve(ControlVisualRole::accent_button, down);
    const ControlVisualRecipe& tool = theme.resolve(ControlVisualRole::command_button, checked);
    palette.boundary = package_edge(button, button.muted_text);
    palette.divider = button.muted_text;
    palette.focus = button.focus_ring;
    palette.link = theme.resolve(ControlVisualRole::link, normal).text;
    palette.accent = package_face(action, ground);
    palette.accent_hover = package_face(hover, ground);
    palette.accent_pressed = package_face(pressed, ground);
    palette.on_accent = action.text;
    palette.accent_edge = package_edge(action, palette.accent);
    palette.accent_hover_edge = package_edge(hover, palette.accent_hover);
    palette.accent_pressed_edge = package_edge(pressed, palette.accent_pressed);
    palette.gold = package_face(tool, ground);
    palette.on_gold = tool.text;
    palette.gold_edge = package_edge(tool, palette.gold);
    return palette;
}

// A built-in theme package compiled with `accent` as the host's accent hint
// (runtime themes, owner 2026-11-29): its sheets derive their colours from it
// (`env(system-accent, ...)`), so the build is the package's own, exactly as a
// program loading the package from disk compiles it. `seeding` is set on the
// theme, so the host's accent changes recompile it. A package refused (never,
// for a shipped one: tests/theme_runtime_package_tests) leaves
// windows-professional's floor in its place, so a theme always exists.
// `reading` says whether the build also reads the theme back for the seed
// inspector (its palettes, depth reading and report), work a program that
// only shows the theme never uses (familiar_theme, default_theme and the
// host-accent rebuild take the theme alone).
enum class PackageReading : std::uint8_t { theme_only, inspected };

PerceptualThemeBuild build_from_package(std::string_view id, Color accent, ThemeAccentSeeding seeding,
                                        PackageReading reading) {
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    PerceptualThemeBuild result{};
    // A theme compiled at build time (gui_forms_theme_bakes FIXED_THEME) is
    // read from its bake: no package text and no compiler. The bake was
    // made at its declared accent, which a fixed theme keeps.
    const ThemeCompileResult compiled = detail::compile_built_in_package(id, accent, seeding, result);
    const std::span<const ThemeCompileDiagnostic> found = compiled.diagnostics();
    result.build.diagnostics.assign(found.begin(), found.end());
    if (result.build.theme == nullptr) {
        result.build.theme = compiled.theme();
    }
    if (result.build.theme == nullptr) {
        ThemeDefinition fallback = windows_professional_theme_definition();
        fallback.id = std::string(id);
        result.build.theme = Theme::create(fallback);
    }
    if (reading == PackageReading::theme_only) {
        const std::chrono::steady_clock::time_point end = std::chrono::steady_clock::now();
        result.build.build_time = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start);
        return result;
    }
    result.report = std::string(id) + "   ·   input " + colour_hex(accent);
    if (!compiled.succeeded()) {
        result.report.append("   ·   package refused, using windows-professional");
    }
    const bool charted = seeding.derivation == ThemeAccentDerivation::gui_theme;
    if (charted) {
        const Theme& theme = *result.build.theme;
        result.light = package_palette(theme, accent, false);
        result.dark = package_palette(theme, accent, true);
        const stxlib::Optional<ThemeRoleColours> family = theme.application_role("accent-family", MediaFacts{});
        if (family.present()) {
            result.report.append("   ·   chart " + colour_hex((*family.value()).foreground));
        }
        ThemeDepthReading depth_reading{};
        read_theme_depth(theme, depth_reading);
        result.report.push_back('\n');
        result.report.append(theme_depth_report(depth_reading));
    } else {
        PerceptualSeed perceptual{};
        perceptual.accent = accent;
        perceptual.follows_host = false;
        result.light = derive_perceptual_palette(perceptual, false);
        result.dark = derive_perceptual_palette(perceptual, true);
    }
    const std::chrono::steady_clock::time_point end = std::chrono::steady_clock::now();
    result.build.build_time = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start);
    return result;
}

// GUI.Theme's seeding from `seed`, as build_gui_theme and the theme-only
// build share it.
ThemeAccentSeeding gui_theme_seeding(const GuiThemeSeed& seed) noexcept {
    ThemeAccentSeeding seeding{};
    seeding.derivation = ThemeAccentDerivation::gui_theme;
    const bool color = seed.mode == GuiThemeMode::color;
    seeding.mode = color ? GuiThemeMode::color : GuiThemeMode::depth;
    seeding.follows_host = color && seed.follows_host;
    return seeding;
}

Color gui_theme_input(const GuiThemeSeed& seed) noexcept {
    const bool color = seed.mode == GuiThemeMode::color;
    const Color input = color ? seed.accent : GuiThemeSeed{}.accent;
    return input;
}

PerceptualThemeBuild build_gui_theme_alone(const GuiThemeSeed& seed) {
    PerceptualThemeBuild built =
        build_from_package("gui-theme", gui_theme_input(seed), gui_theme_seeding(seed), PackageReading::theme_only);
    return built;
}

// The default GUI.Theme, theme alone: every program's first theme use
// (default_theme) builds it, and none reads its inspector parts; its
// floor sheets are kept (familiar_theme_floor_sheet).
const PerceptualThemeBuild& gui_theme_build() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static const HeldPerceptualBuild build{build_gui_theme_alone, GuiThemeSeed{}};
    return build.get();
}

} // namespace

// The built-in package `id` read and compiled for `accent` and `seeding`
// (theme_compiler_seam.hpp): its sheets kept on `result`, its time and work
// counted there. The program's baked theme of the key, where it carries
// one, is read instead, and `result`'s theme set from it.
ThemeCompileResult detail::compile_built_in_package(const std::string_view id, const Color accent,
                                                    const ThemeAccentSeeding seeding, PerceptualThemeBuild& result) {
    const std::string key = built_in_theme_bake_key(id, seeding.mode);
    const BakedTheme* const baked = program_baked_theme(key);
    if (baked != nullptr) {
        const std::chrono::steady_clock::time_point read_start = std::chrono::steady_clock::now();
        ThemeDefinition definition{};
        theme_language::KeptPalette palette{};
        const std::span<const std::byte> bytes = std::as_bytes((*baked).bytes);
        if (read_theme_bake(bytes, definition, palette)) {
            result.build.theme = theme_from_bake(definition, palette);
            result.build.compile_time = std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - read_start);
            return ThemeCompileResult::compiled(result.build.theme, {});
        }
        // A bake this engine cannot read (written for another version) is
        // a build fault: the theme is compiled as if none were baked.
        report_unreadable_theme_bake(key);
    }
    const ThemeCompilerEntries* const entries = program_theme_bakes().compiler;
    if (entries == nullptr) {
        std::vector<ThemeCompileDiagnostic> diagnostics{};
        ThemeCompileDiagnostic made{};
        made.code = "E990";
        made.name = "theme_compiler_left_out";
        made.detail = std::string(program_theme_bakes().declaration) + " declares FIXED_THEME and bakes no " + key;
        diagnostics.push_back(std::move(made));
        return ThemeCompileResult::refused(std::move(diagnostics));
    }
    return (*(*entries).compile_built_in_package)(id, accent, seeding, result);
}

ThemeCompileResult detail::compiler_entry::compile_built_in_package(const std::string_view id, const Color accent,
                                                                    const ThemeAccentSeeding seeding,
                                                                    PerceptualThemeBuild& result) {
    const ThemePackage package = detail::built_in_theme_package(id);
    for (const ThemePackageFile& file : package.files) {
        if (file.path == "floor.css") {
            result.floor_sheet = file.bytes;
        }
        if (file.path == "floor-dark.css") {
            result.dark_floor_sheet = file.bytes;
        }
        if (file.path == "parts.css") {
            result.parts_sheet = file.bytes;
        }
    }
    ThemeCompileOptions options{};
    options.controls = stock_control_anatomies();
    options.system_colours.accent = stxlib::Optional<Color>::of(accent);
    options.accent_seeding = seeding;
    // A registry of this compile's own, as compile_theme_packages makes:
    // the shipped packages name only bundled images, which no registry
    // holds, so nothing is loaded into it; an image a package did load is
    // held by the theme through a lease that sees the registry expire.
    // Not a process static: a registry is not safe to share between
    // threads, and two threads may build packages at once.
    ImageRegistry images{};
    std::uint64_t operations = 0U;
    // The Color variant is the package's (its manifest's `variants`), layered
    // by the compile; the parts sheet kept with the build shows it too.
    if (seeding.mode == GuiThemeMode::color) {
        result.parts_sheet.append(detail::built_in_theme_variant(id, "color"));
    }
    const std::chrono::steady_clock::time_point compile_start = std::chrono::steady_clock::now();
    ThemeCompileResult compiled = detail::compiler_entry::compile_theme_package_counted(package, images, options,
                                                                                         operations);
    result.build.compile_time =
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - compile_start);
    result.build.compile_operations = operations;
    return compiled;
}

PerceptualSeed host_accent_seed(const SystemColourHints& hints) noexcept {
    PerceptualSeed result{};
    const Color* const accent = hints.accent.value();
    if (accent != nullptr) {
        result.accent = *accent;
    }
    return result;
}

PerceptualThemeBuild build_gui_theme(const GuiThemeSeed& seed) {
    PerceptualThemeBuild built =
        build_from_package("gui-theme", gui_theme_input(seed), gui_theme_seeding(seed), PackageReading::inspected);
    return built;
}

std::shared_ptr<const Theme> detail::gui_theme_alone(const GuiThemeSeed& seed) {
    const std::shared_ptr<const Theme> theme = build_gui_theme_alone(seed).build.theme;
    return theme;
}

CandySeed host_accent_candy(const SystemColourHints& hints, double tint_strength) noexcept {
    CandySeed result{};
    const Color* const accent = hints.accent.value();
    if (accent != nullptr) {
        result.accent = *accent;
    }
    result.tint_strength = tint_strength;
    return result;
}

PerceptualThemeBuild build_candy_theme(const CandySeed& seed) {
    ThemeAccentSeeding seeding{};
    seeding.derivation = ThemeAccentDerivation::candy;
    seeding.tint_strength = seed.tint_strength;
    seeding.follows_host = seed.follows_host;
    return build_from_package("candy", seed.accent, seeding, PackageReading::inspected);
}

PerceptualThemeBuild build_perceptual_theme(const PerceptualSeed& seed) {
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    PerceptualThemeBuild result{};
    result.light = derive_perceptual_palette(seed, false);
    result.dark = derive_perceptual_palette(seed, true);
    check_perceptual_relations(result.light, result.relations);
    check_perceptual_relations(result.dark, result.relations);
    result.floor_sheet = detail::perceptual_floor_sheet(result.light);
    result.dark_floor_sheet = detail::perceptual_floor_sheet(result.dark);
    result.parts_sheet = detail::perceptual_parts_sheet(result.light, result.dark);
    result.report = perceptual_depth_report(result.light, result.dark, result.relations);
    FamiliarDescription description{};
    description.id = "lodestone";
    description.sheet = result.floor_sheet;
    description.file = "lodestone/floor.css";
    description.dark_sheet = result.dark_floor_sheet;
    description.dark_file = "lodestone/floor-dark.css";
    description.parts_sheet = result.parts_sheet;
    description.parts_file = "lodestone/parts.css";
    description.structure = perceptual_structure(result.light);
    FamiliarFloor floor = evaluate_familiar_floor(description);
    ThemeAccentSeeding& seeding = (*floor.definition).accent_seeding;
    seeding.derivation = ThemeAccentDerivation::lodestone;
    seeding.follows_host = seed.follows_host;
    result.build = build_from_floor(description, floor, start);
    return result;
}

std::string_view familiar_theme_id(FamiliarTheme theme) noexcept {
    const std::size_t index = static_cast<std::size_t>(theme);
    if (index >= familiar_theme_count) {
        return {};
    }
    return descriptions[index].id;
}

stxlib::Optional<FamiliarTheme> familiar_theme_named(std::string_view id) noexcept {
    for (std::size_t index = 0U; index < familiar_theme_count; ++index) {
        if (descriptions[index].id == id) {
            return stxlib::Optional<FamiliarTheme>::of(static_cast<FamiliarTheme>(index));
        }
    }
    return stxlib::Optional<FamiliarTheme>::none();
}

std::string_view familiar_theme_floor_sheet(FamiliarTheme theme) noexcept {
    // The built themes are made on first use; failing to allocate them is
    // exhaustion, reported and stopped (STXC A5).
    try {
        const std::size_t index = static_cast<std::size_t>(theme);
        if (index >= familiar_theme_count) {
            return {};
        }
        if (theme == FamiliarTheme::lodestone) {
            return lodestone_build().floor_sheet;
        }
        if (theme == FamiliarTheme::candy) {
            return candy_build().floor_sheet;
        }
        if (theme == FamiliarTheme::gui_theme) {
            return gui_theme_build().floor_sheet;
        }
        return descriptions[index].sheet;
    } catch (const std::exception& error) {
        detail::fail_fast("familiar_themes.floor_sheet", error.what());
    }
}

std::string_view familiar_theme_dark_floor_sheet(FamiliarTheme theme) noexcept {
    // As familiar_theme_floor_sheet.
    try {
        const std::size_t index = static_cast<std::size_t>(theme);
        if (index >= familiar_theme_count) {
            return {};
        }
        if (theme == FamiliarTheme::lodestone) {
            return lodestone_build().dark_floor_sheet;
        }
        if (theme == FamiliarTheme::candy) {
            return candy_build().dark_floor_sheet;
        }
        if (theme == FamiliarTheme::gui_theme) {
            return gui_theme_build().dark_floor_sheet;
        }
        return descriptions[index].dark_sheet;
    } catch (const std::exception& error) {
        detail::fail_fast("familiar_themes.floor_sheet", error.what());
    }
}

const FamiliarThemeBuild& familiar_theme_build(FamiliarTheme theme) {
    switch (theme) {
    case FamiliarTheme::modern_flat: return modern_flat_build();
    case FamiliarTheme::xp_style: return xp_style_build();
    case FamiliarTheme::windows7_style: return windows7_style_build();
    case FamiliarTheme::macos_style: return macos_style_build();
    case FamiliarTheme::windows_professional: return windows_professional_build();
    case FamiliarTheme::glossy_messenger: return glossy_messenger_build();
    case FamiliarTheme::lodestone: return lodestone_build().build;
    case FamiliarTheme::candy: return candy_build().build;
    case FamiliarTheme::gui_theme: return gui_theme_build().build;
    case FamiliarTheme::classic:
    case FamiliarTheme::count:
    // A value outside the themes (a caller's error, the header) is the
    // classic theme: the one fallback.
    default: break;
    }
    return classic_build();
}

std::shared_ptr<const Theme> familiar_theme(FamiliarTheme theme) {
    const std::shared_ptr<const Theme> result = familiar_theme_build(theme).theme;
    return result;
}

namespace detail {

const ThemeDefinition& windows_professional_floor_definition() {
    // Evaluated once, on the first call's thread (C++ makes the
    // initialization thread-safe), and never changed afterwards. Its
    // diagnostics are the theme build's (familiar_theme_build), which the
    // familiar themes tests require to be empty.
    const ProfessionalFloor& evaluated = professional_floor();
    return *evaluated.floor.definition;
}

} // namespace detail

namespace detail {

// Every C++ theme's registration, one file each in
// src/core/theme/built_in_themes (code_theme_registration.hpp).
#include "code_themes.inc"

} // namespace detail

namespace {

// The registry's rows, sorted; the C++ themes' builds; and the builds of its
// packages, made one at a time on first use.
struct BuiltInRegistry final {
    // Built in place (ProcessStatic), since its lock neither copies nor
    // moves.
    BuiltInRegistry();

    // One allocation keeps addresses stable across enumeration and
    // explicit compatibility lookup. The current rows are its prefix.
    std::size_t current_count{};
    std::vector<BuiltInTheme> themes{};
    // Parallel to `themes`: a C++ theme's build; null for a package.
    std::vector<detail::CodeThemeBuild> code_builds{};
    // Parallel to `themes`; set only for a package with no FamiliarTheme.
    mutable stxlib::Mutex mutex{};
    mutable std::vector<std::optional<PerceptualThemeBuild>> builds{};
};

// A package's place where its manifest gives no order: after every theme
// that has one.
constexpr std::uint32_t unordered = 0xffffffffU;

// The registry's order: by order, then by id.
bool listed_before(const std::pair<BuiltInTheme, detail::CodeThemeBuild>& left,
                   const std::pair<BuiltInTheme, detail::CodeThemeBuild>& right) noexcept {
    const bool before = left.first.order != right.first.order ? left.first.order < right.first.order
                                                              : left.first.id < right.first.id;
    return before;
}

// A row the chooser lists: any theme its registration or manifest does
// not mark deprecated. Deprecated rows stay for explicit lookup.
bool is_current(const std::pair<BuiltInTheme, detail::CodeThemeBuild>& row) noexcept {
    return !row.first.deprecated;
}

BuiltInRegistry::BuiltInRegistry() {
    // Each C++ theme from its own registration, then each package from its
    // manifest; an id registered twice stands twice, which the registry's
    // test refuses (tests/familiar_themes_tests).
    std::vector<std::pair<BuiltInTheme, detail::CodeThemeBuild>> rows{};
    for (const detail::CodeThemeRegistration* const registration : detail::code_theme_registrations) {
        BuiltInTheme theme{};
        theme.id = (*registration).id;
        theme.title = (*registration).title.empty() ? (*registration).id : (*registration).title;
        theme.order = (*registration).order;
        theme.familiar = familiar_theme_named((*registration).id);
        theme.deprecated = (*registration).deprecated;
        rows.emplace_back(theme, (*registration).build);
    }
    for (const detail::EmbeddedThemePackage& package : detail::built_in_theme_packages()) {
        BuiltInTheme theme{};
        theme.id = package.id;
        theme.title = package.title;
        theme.order = package.ordered ? package.order : unordered;
        theme.familiar = familiar_theme_named(package.id);
        theme.packaged = true;
        theme.deprecated = package.deprecated;
        rows.emplace_back(theme, nullptr);
    }
    std::stable_sort(rows.begin(), rows.end(), listed_before);
    using Row = std::pair<BuiltInTheme, detail::CodeThemeBuild>;
    const std::vector<Row>::iterator first_legacy = std::stable_partition(rows.begin(), rows.end(), is_current);
    current_count = static_cast<std::size_t>(first_legacy - rows.begin());
    for (const std::pair<BuiltInTheme, detail::CodeThemeBuild>& row : rows) {
        themes.push_back(row.first);
        code_builds.push_back(row.second);
    }
    builds.resize(themes.size());
}

using HeldBuiltInRegistry = detail::ProcessStatic<const BuiltInRegistry>;
static_assert(std::is_trivially_destructible_v<HeldBuiltInRegistry>);

const BuiltInRegistry& built_in_registry() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static const HeldBuiltInRegistry registry{};
    return registry.get();
}

} // namespace

std::span<const BuiltInTheme> built_in_themes() {
    const BuiltInRegistry& registry = built_in_registry();
    const std::span<const BuiltInTheme> current(registry.themes.data(), registry.current_count);
    return current;
}

const BuiltInTheme* built_in_theme_named(std::string_view id) {
    if (id == "gui-prototype") {
        id = "gui-forms";
    }
    const BuiltInRegistry& registry = built_in_registry();
    for (const BuiltInTheme& theme : registry.themes) {
        if (theme.id == id) {
            return &theme;
        }
    }
    return nullptr;
}

const FamiliarThemeBuild& built_in_theme_build(const BuiltInTheme& theme) {
    const BuiltInRegistry& registry = built_in_registry();
    std::size_t slot = registry.themes.size();
    for (std::size_t index = 0U; index < registry.themes.size(); ++index) {
        if (registry.themes[index].id == theme.id && registry.themes[index].packaged == theme.packaged) {
            slot = index;
        }
    }
    if (slot == registry.themes.size()) {
        // A row not from the registry: the one fallback, as
        // familiar_theme_build's.
        return familiar_theme_build(FamiliarTheme::classic);
    }
    // A C++ theme builds itself (its registration).
    if (registry.code_builds[slot] != nullptr) {
        return registry.code_builds[slot]();
    }
    // A package that is also a FamiliarTheme (candy, gui-theme) builds
    // through its seeded builder.
    if (theme.familiar.present()) {
        return familiar_theme_build(*theme.familiar.value());
    }
    // Any other package is compiled from its files at the accent its
    // manifest gives (the default seed's where it gives none), taking no
    // accent from the host.
    const detail::EmbeddedThemePackage* package = nullptr;
    for (const detail::EmbeddedThemePackage& candidate : detail::built_in_theme_packages()) {
        if (candidate.id == theme.id) {
            package = &candidate;
        }
    }
    Color accent = PerceptualSeed{}.accent;
    if (package != nullptr && (*package).has_accent) {
        const std::uint32_t rgb = (*package).accent;
        const std::uint8_t red = static_cast<std::uint8_t>((rgb >> 16U) & 0xffU);
        const std::uint8_t green = static_cast<std::uint8_t>((rgb >> 8U) & 0xffU);
        const std::uint8_t blue = static_cast<std::uint8_t>(rgb & 0xffU);
        accent = Color::rgba(red, green, blue);
    }
    const gui_forms::detail::ProcessLock lock(registry.mutex);
    std::optional<PerceptualThemeBuild>& build = registry.builds[slot];
    if (!build) {
        build.emplace(build_from_package(theme.id, accent, ThemeAccentSeeding{}, PackageReading::theme_only));
    }
    return (*build).build;
}

std::shared_ptr<const Theme> built_in_theme(std::string_view id) {
    const BuiltInTheme* const theme = built_in_theme_named(id);
    if (theme == nullptr) {
        return nullptr;
    }
    return built_in_theme_build(*theme).theme;
}

} // namespace gui_forms
