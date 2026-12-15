#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/types/geometry/geometry.hpp"

#include <cstdint>
#include <string_view>
#include <vector>

// GUI.Forms hit areas: the parts of the stock controls that take presses
// outside what they draw, each with the box it is drawn in and the box a
// press lands on it in, for a diagnostic view (the Gallery's Hit areas
// page outlines both). Each control computes the hit box with the function
// its own hit test uses, so what is reported is what a press meets. With
// the window's hit slop off (SurfaceRoot::set_hit_slop) the two boxes are
// the same, or the hit box lies inside the drawn one.
namespace gui_forms {

class Control;

// One part. `part` names it by its anatomy part: "seam" (SplitContainer,
// and MasterDetailView through its SplitContainer; DockSite),
// "column_divider" (ListView, TreeListView), "expander" (TreeView),
// "group_expander" and "row_expander" (PropertyList), "check"
// (DateTimePicker). Boxes in window logical units.
struct GUI_FORMS_API HitArea final {
    std::uint64_t runtime_id{};
    std::string_view part{};
    Rect drawn{};
    Rect hit{};
};

// Appends the hit areas of `root` and of every shown control inside it, in
// tree order. A control hidden, or a part it does not show (a collapsed
// panel's seam, a row scrolled away), reports none.
// recursion-bound: maximum_control_tree_depth (64 levels); about 64 bytes of
// stack per level.
GUI_FORMS_API void collect_hit_areas(const Control& root, std::vector<HitArea>& areas);

} // namespace gui_forms
