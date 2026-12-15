#pragma once

// Inner focus cues (gui-study item 26): the keyed focus parts that show
// which row, cell, tab, item, day or command inside a control has focus.
// The window draws the one outer ring, so a control's `focus` part stands
// down (paint_part's window_draws_focus_ring check); an inner cue still
// draws, and takes its look from its own part record: a rule naming the
// part (`::part(row-focus)`) sets its outline fields (`outline-color`,
// `outline-style`, `outline-width`, `outline-offset` and the `outline`
// shorthand), which a rule naming any other part may not.
//
// An inner cue is named for what it rings: a registered (snake case) name
// ending `_focus`, such as `row_focus`, `cell_focus`, `tab_focus` or
// `item_focus`. The control's own outer ring is the part named `focus`.
// Both theme compilers (the rule compiler, CompiledThemeRules::compile, and
// the theme language's) admit the fields by this one test.

#include <string_view>

namespace gui_forms::detail {

[[nodiscard]] constexpr bool inner_focus_cue_part(std::string_view registered_name) noexcept {
    constexpr std::string_view suffix = "_focus";
    const bool longer = registered_name.size() > suffix.size();
    const bool cue = longer && registered_name.substr(registered_name.size() - suffix.size()) == suffix;
    return cue;
}

} // namespace gui_forms::detail
