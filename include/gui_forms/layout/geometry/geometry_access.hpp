#pragma once
// A geometry container's entry to its own record in Control (layout study
// 9.5): FlexPanel, GridPanel and BlockPanel register their member store
// once, at construction, and the inspection read finds it from any control.

#include "gui_forms/control.hpp"
#include "gui_forms/layout/geometry/geometry_store.hpp"

namespace gui_forms::detail {

class ControlGeometryAccess final {
public:
    // Registers `store`, a member of `container`, and its client offset.
    static void hold(Control& container, const GeometryStore& store, GeometryClientOffset offset) noexcept {
        container.held_geometry_ = &store;
        container.geometry_offset_ = offset;
    }
    // The container's store, or null for a control that holds no geometry.
    [[nodiscard]] static const GeometryStore* held(const Control& container) noexcept {
        return container.held_geometry_;
    }
    [[nodiscard]] static Point client_offset(const Control& container) noexcept {
        if (container.geometry_offset_ == nullptr) {
            return Point{};
        }
        return (*container.geometry_offset_)(container);
    }
};

} // namespace gui_forms::detail
