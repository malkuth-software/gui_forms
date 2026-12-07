#pragma once

// Internal: the theme engine's small checks, shared with the style
// resolver's part plan (src/core/resolver/part_plan.cpp), which reads
// them as the engine's painting does.

#include "gui_forms/engine/primitive_registry/primitive_registry.hpp"
#include "gui_forms/types/engine_types/engine_types.hpp"
#include "gui_forms/types/geometry/geometry.hpp"

namespace gui_forms {
class Theme;
} // namespace gui_forms

namespace gui_forms::detail {

// Whether `theme` derives its dark variant (T4 phase 5): its rules are then
// written in light terms and darkened by rule in a dark window.
[[nodiscard]] bool derives_dark(const Theme& theme) noexcept;

// Whether any of `descriptor`'s parameters is animated.
[[nodiscard]] bool animated(const PrimitiveDescriptor& descriptor) noexcept;

// The device extent of a raster covering a part of `logical` size grown by
// `outsets` (a primitive's), at `scale`: zero sides when it does not fit.
[[nodiscard]] DeviceExtent raster_extent(Size logical, Insets outsets, double scale) noexcept;

} // namespace gui_forms::detail
