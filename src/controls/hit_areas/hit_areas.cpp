#include "gui_forms/diagnostics/hit_areas/hit_areas.hpp"

#include "gui_forms/control/control/control.hpp"
#include "gui_forms/controls/date_time_picker.hpp"
#include "gui_forms/controls/dock_site.hpp"
#include "gui_forms/controls/list_view.hpp"
#include "gui_forms/controls/property_list.hpp"
#include "gui_forms/controls/split_container.hpp"
#include "gui_forms/controls/tree_list_view.hpp"
#include "gui_forms/controls/tree_view.hpp"

#include <vector>

namespace gui_forms {
namespace {

// The parts of one control, by its class: each class reports its own
// (append_hit_areas), with the function its hit test uses.
void append_control_areas(const Control& control, std::vector<HitArea>& areas) {
    if (const SplitContainer* const split = dynamic_cast<const SplitContainer*>(&control)) {
        (*split).append_hit_areas(areas);
    } else if (const DockSite* const dock = dynamic_cast<const DockSite*>(&control)) {
        (*dock).append_hit_areas(areas);
    } else if (const ListView* const list = dynamic_cast<const ListView*>(&control)) {
        (*list).append_hit_areas(areas);
    } else if (const TreeListView* const tree_list = dynamic_cast<const TreeListView*>(&control)) {
        (*tree_list).append_hit_areas(areas);
    } else if (const TreeView* const tree = dynamic_cast<const TreeView*>(&control)) {
        (*tree).append_hit_areas(areas);
    } else if (const PropertyList* const properties = dynamic_cast<const PropertyList*>(&control)) {
        (*properties).append_hit_areas(areas);
    } else if (const DateTimePicker* const picker = dynamic_cast<const DateTimePicker*>(&control)) {
        (*picker).append_hit_areas(areas);
    }
}

} // namespace

void collect_hit_areas(const Control& root, std::vector<HitArea>& areas) {
    if (!root.visible.read()) {
        return;
    }
    append_control_areas(root, areas);
    for (const Control::Ptr& child : root.children()) {
        collect_hit_areas(*child, areas);
    }
}

} // namespace gui_forms
