#pragma once

#include "gui_forms/export/application_export.hpp"
#include <chrono>
#include <string>
#include <string_view>

namespace gui_forms {

// Whether tooltip text shows: text that is empty or
// holds only white space (ASCII spaces, tabs and line breaks, no-break
// space U+00A0 and ideographic space U+3000) never shows, whoever asks:
// the pointer, keyboard focus, show_tool_tip or a request.
[[nodiscard]] GUI_FORMS_API bool tool_tip_text_shows(std::string_view text) noexcept;

// How a window's one tooltip presenter behaves. Every
// window has one presenter; it shows the plain tooltip text of controls
// (Control::tool_tip_text) and of authored parts (the semantic tool_tip of
// a strip item or a tab header). The ToolTip component sets these through
// the window it was made for.
//
// - initial_delay: how long the pointer rests over a thing, or keyboard
//   focus stays on it, before its tooltip shows.
// - reshow_delay: the rest that shows the next tooltip while the pointer
//   moves on from one that showed, within initial_delay of its closing.
// - auto_pop_delay: how long a pointer tooltip stays; zero, the default,
//   keeps it until the pointer leaves its thing and its bubble, a press, or
//   Escape (WCAG 1.4.13: dismissible, hoverable, persistent; Windows Forms'
//   default is 5 s). A keyboard tooltip never pops by itself: it stays
//   until focus moves or Escape.
// - maximum_width: the widest a tooltip's text may wrap to, in logical
//   units, from 80 to 2048. Below it every tooltip's width follows its text
//   (owner, 2026-11-22): text whose widest paragraph fits 24 ems of the
//   tooltip's font stays on one line per paragraph, and longer text wraps
//   to the measured width, no narrower than 16 ems, whose face comes
//   nearest a golden-ratio box (width about 1.618 times height), within
//   the work area. The default leaves the width to that rule.
// - show_on_hover and show_on_focus: whether a resting pointer, and
//   keyboard focus, show tooltips.
// - show_when_disabled: whether a disabled control's or item's tooltip
//   shows.
struct GUI_FORMS_API ToolTipSettings final {
    std::chrono::milliseconds initial_delay{500};
    std::chrono::milliseconds reshow_delay{100};
    std::chrono::milliseconds auto_pop_delay{0};
    double maximum_width{2048.0};
    bool show_on_hover{true};
    bool show_on_focus{true};
    bool show_when_disabled{false};
};

// A window's tooltip opened or closed. `target_stable_id` names the control
// whose tooltip it is, and `item_id` the authored part (a strip item's
// stable ID or a tab header's semantic ID), or is empty for the control
// itself. `text` is what it shows. `keyboard_initiated` is true when
// keyboard focus showed it.
struct GUI_FORMS_API ToolTipEvent final {
    std::string target_stable_id{};
    std::string item_id{};
    std::string text{};
    bool shown{};
    bool keyboard_initiated{};
};

} // namespace gui_forms
