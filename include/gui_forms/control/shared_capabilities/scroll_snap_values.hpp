#pragma once

#include <cstdint>

namespace gui_forms {

// Where a precise scroll (a trackpad's or a smooth mouse's pixels, a touch
// pan and its fling) comes to rest, as CSS's scroll-snap-type: none leaves
// it where it stopped; mandatory settles it on a snap point; proximity does
// so only when it stopped close to one. A list's snap points are its row
// boundaries; a ScrollableControl without rows has none, so it never snaps.
// The window decides at the scroll's rest (the momentum's end, or the
// wheel's ended with no momentum after it) and glides there on its clock;
// a notched wheel always lands on a row and needs no snap. The
// `scroll_snap` property of ScrollableControl (so ListBox and TreeView),
// ListView, TreeListView and DataGridView.
enum class ScrollSnap : std::uint8_t {
    none,
    proximity,
    mandatory,
};

} // namespace gui_forms
