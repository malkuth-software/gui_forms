#include "gui_forms/diagnostics/hit_areas/hit_areas.hpp"

#include "gui_forms/control/control/control.hpp"

#include <vector>

namespace gui_forms {

void collect_hit_areas(const Control& root, std::vector<HitArea>& areas) {
    if (!root.visible.read()) {
        return;
    }
    // Each class reports its own parts (Control::append_hit_areas).
    root.append_hit_areas(areas);
    for (const Control::Ptr& child : root.children()) {
        collect_hit_areas(*child, areas);
    }
}

} // namespace gui_forms
