#pragma once

#include "../../core/engine/theme_recipes/theme_recipes.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "../../core/failure/fail_fast.hpp"

#include <algorithm>
#include <exception>
#include <string_view>

namespace gui_forms::control_detail {

// Layout reads only the size floor, independently of the colours used
// for paint. A forced palette must not shrink a touch target.
[[nodiscard]] inline Size part_minimum(const Control& control, ControlVisualRole family,
                                       std::string_view part) noexcept {
    try {
        ControlVisualContext context = part_visual_context(control, AnatomyStateSet{});
        const Size active = detail::minimum_part_size(control, family, part, context);
        if (!context.high_contrast) {
            return active;
        }
        context.high_contrast = false;
        context.host_high_contrast = nullptr;
        const Size ordinary = detail::minimum_part_size(control, family, part, context);
        const Size kept{std::max(active.width, ordinary.width), std::max(active.height, ordinary.height)};
        return kept;
    } catch (const std::exception& error) {
        detail::fail_fast("control.part_minimum", error.what());
    }
}

} // namespace gui_forms::control_detail
