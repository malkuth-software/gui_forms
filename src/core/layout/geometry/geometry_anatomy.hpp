#pragma once
// The geometry kinds as theme subjects (layout study 9.5): each kind is a
// selector type the theme language knows without any control registering
// it, with one part, `face`. A rule on one styles a container's objects of
// that kind; `#name` and `.class` on it select the object's name and
// classes (lowered as the item's, `:item()`), and its ancestors are its
// container's ancestors.

#include "gui_forms/anatomy/types/anatomy_types.hpp"

#include <string_view>

namespace gui_forms::detail {

// The anatomy of the geometry kind `registered` names, or null.
[[nodiscard]] const ControlAnatomy* geometry_anatomy(std::string_view registered) noexcept;

} // namespace gui_forms::detail
