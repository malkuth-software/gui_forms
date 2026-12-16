#pragma once

#include "gui_forms/control.hpp"
#include "gui_forms/layout/types/layout_types.hpp"
#include "gui_forms/controls/scaled_layout_values.hpp"
#include "gui_forms/layout/viewport_fit/viewport_fit.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stxlib/optional.hpp>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace gui_forms::scaled_layout_detail {

struct SlotForRemovedChild final {
    const std::unordered_set<std::uint64_t>* retained{};

    [[nodiscard]] bool operator()(
        const std::pair<const std::uint64_t, Rect>& entry) const {
        return !(*retained).contains(entry.first);
    }
};

// The design space a scaled container maps from: Control::design_size,
// or 1 x 1 while that is zero (the unit square, the containers' default
// before design_size moved to Control).
[[nodiscard]] inline Size effective_design_size(Size design_size) noexcept {
    const bool unset = design_size.width <= 0.0 || design_size.height <= 0.0;
    const Size space = unset ? Size{1.0, 1.0} : design_size;
    return space;
}

// The smaller axis ratio of the stretch from `design_size` to `arranged`:
// what a scaled container reports as its applied viewport scale (stage VA),
// in either aspect (a uniform aspect applies exactly that scale).
// None while design_size is zero or the arranged extent is empty.
[[nodiscard]] inline stxlib::Optional<double> stretch_scale(Size design_size, Rect arranged) noexcept {
    const bool unset = design_size.width <= 0.0 || design_size.height <= 0.0;
    const bool empty = arranged.width <= 0.0 || arranged.height <= 0.0;
    if (unset || empty) {
        return stxlib::Optional<double>::none();
    }
    const double ratio_x = arranged.width / design_size.width;
    const double ratio_y = arranged.height / design_size.height;
    const double ratio = ratio_x < ratio_y ? ratio_x : ratio_y;
    const stxlib::Optional<double> scale = stxlib::Optional<double>::of(ratio);
    return scale;
}

inline void validate_design_bounds(Rect bounds) {
    if (!std::isfinite(bounds.x) || !std::isfinite(bounds.y) ||
        !std::isfinite(bounds.width) || !std::isfinite(bounds.height) ||
        bounds.width < 0.0 || bounds.height < 0.0) {
        throw std::invalid_argument(
            "scaled layout bounds must be finite and nonnegative");
    }
}

template <typename Parent>
void reconcile_slots(Parent& parent,
                     std::unordered_map<std::uint64_t, Rect>& slots) {
    std::unordered_set<std::uint64_t> retained;
    retained.reserve(parent.children().size());
    for (const Control::Ptr& child : parent.children()) {
        retained.insert((*child).runtime_id().value);
    }
    std::erase_if(slots, SlotForRemovedChild{&retained});
}

// How design coordinates map into a scaled container of `final_bounds`'
// extent (its own coordinates, from its top left): a scale per axis and an
// offset. A stretch takes each axis' ratio; a uniform aspect (stage VA,
// decision 10) takes the visible-area guarantee's contain of the design
// space (place_viewport_content: one scale, the smaller ratio, unbounded
// below and up to maximum_viewport_scale), aligned by `alignment`.
struct DesignMap final {
    double scale_x{1.0};
    double scale_y{1.0};
    Point offset{};
};

[[nodiscard]] inline DesignMap design_map(Size design_space, Rect final_bounds, ScaledAspect aspect,
                                          ContentAlignment alignment) noexcept {
    DesignMap map{};
    if (aspect == ScaledAspect::uniform) {
        const ViewportFit fit{OverflowAnswer::contain, 0.0, maximum_viewport_scale, OverflowAnswer::scroll, alignment};
        const Rect extent{0.0, 0.0, final_bounds.width, final_bounds.height};
        const ViewportPlacement placed = place_viewport_content(design_space, extent, fit);
        map = DesignMap{placed.scale, placed.scale, Point{placed.destination.x, placed.destination.y}};
        return map;
    }
    map.scale_x = final_bounds.width / design_space.width;
    map.scale_y = final_bounds.height / design_space.height;
    return map;
}

[[nodiscard]] inline Rect child_bounds(const DesignMap& map, Rect bounds) noexcept {
    const Rect placed{map.offset.x + bounds.x * map.scale_x, map.offset.y + bounds.y * map.scale_y,
                      bounds.width * map.scale_x, bounds.height * map.scale_y};
    return placed;
}

// A scaled container's intrinsic answer: on a content axis (min- or
// max-content), its design space at the least scale that keeps each child
// its own answer for `constraint` within its design bounds, and on a
// max-content axis at least the design space itself (scale 1); a uniform
// aspect takes the larger scale on both axes. A definite or at-most axis
// keeps `measured`, as does a container a child's measure disposed.
// `design_space` is effective_design_size of the container's design_size.
template <typename Parent>
[[nodiscard]] Size design_content_extent(Parent& parent, const std::unordered_map<std::uint64_t, Rect>& slots,
                                         Size design_space, ScaledAspect aspect, const LayoutConstraint& constraint,
                                         Size measured) {
    double scale_x = 0.0;
    double scale_y = 0.0;
    // Held for the pass: a child's measure may change the tree.
    const Control::ChildView shown = parent.children();
    const std::vector<Control::Ptr> retained(shown.begin(), shown.end());
    for (const Control::Ptr& child : retained) {
        if (!(*child).visible.read()) {
            continue;
        }
        const std::unordered_map<std::uint64_t, Rect>::const_iterator slot = slots.find((*child).runtime_id().value);
        const Rect design = slot == slots.end() ? (*child).requested_bounds() : (*slot).second;
        const Size wanted = (*child).measure_for_layout(constraint);
        if (!parent.is_alive()) {
            return measured;
        }
        if (design.width > 0.0 && !unconstrained_extent(wanted.width)) {
            scale_x = std::max(scale_x, wanted.width / design.width);
        }
        if (design.height > 0.0 && !unconstrained_extent(wanted.height)) {
            scale_y = std::max(scale_y, wanted.height / design.height);
        }
    }
    if (constraint.width.kind == AvailableExtentKind::max_content) {
        scale_x = std::max(scale_x, 1.0);
    }
    if (constraint.height.kind == AvailableExtentKind::max_content) {
        scale_y = std::max(scale_y, 1.0);
    }
    if (aspect == ScaledAspect::uniform) {
        scale_x = std::max(scale_x, scale_y);
        scale_y = scale_x;
    }
    Size answer = measured;
    const bool content_x = constraint.width.kind == AvailableExtentKind::min_content ||
                           constraint.width.kind == AvailableExtentKind::max_content;
    const bool content_y = constraint.height.kind == AvailableExtentKind::min_content ||
                           constraint.height.kind == AvailableExtentKind::max_content;
    if (content_x) {
        answer.width = std::max(measured.width, design_space.width * scale_x);
    }
    if (content_y) {
        answer.height = std::max(measured.height, design_space.height * scale_y);
    }
    return answer;
}

} // namespace gui_forms::scaled_layout_detail
