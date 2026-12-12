#pragma once

#include "gui_forms/anatomy/types/anatomy_types.hpp"
#include "gui_forms/layout/types/layout_types.hpp"

namespace gui_forms {

// Shared by the controls and the static theme compiler vocabulary.
// The same ceiling as a layout query, and no state or motion updates.
inline constexpr StylePropertyDeclaration panel_gap_properties[]{
    {.name = "--row-gap", .kind = StylePropertyKind::length,
     .maximum = practical_unbounded_extent, .use = StylePropertyUse::arrangement},
    {.name = "--column-gap", .kind = StylePropertyKind::length,
     .maximum = practical_unbounded_extent, .use = StylePropertyUse::arrangement},
};

} // namespace gui_forms
