#pragma once

#include "gui_forms/binding/value/binding_value.hpp"

#include <memory>

namespace gui_forms::scroll_snap_detail {

// The `scroll_snap` enumeration: none, proximity and mandatory, numbered as
// ScrollSnap. ScrollableControl's, ListView's, TreeListView's and
// DataGridView's tables name it, and the shared
// PropertyValueTraits<ScrollSnap> (gui_forms/controls/shared_property_enums.hpp)
// read it. Defined beside ScrollableControl's table. Static storage; any
// thread may read it.
[[nodiscard]] std::shared_ptr<const PropertyEnumDescriptor> scroll_snap_enum();

} // namespace gui_forms::scroll_snap_detail
