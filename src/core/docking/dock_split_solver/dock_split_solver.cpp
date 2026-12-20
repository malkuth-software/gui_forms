#include "gui_forms/docking/dock_split_solver/dock_split_solver.hpp"

#include <algorithm>
#include <cmath>

namespace gui_forms {

DockSplitSizes solve_dock_split(double span, double ratio, double first_minimum,
                                double second_minimum) noexcept {
    const DockSplitSizes sizes = solve_dock_split_bounded(span, ratio, first_minimum, second_minimum, 0.0, 0.0);
    return sizes;
}

namespace {

// Whether `maximum` bounds anything: a positive finite size.
[[nodiscard]] bool bounds_size(double maximum) noexcept { return std::isfinite(maximum) && maximum > 0.0; }

} // namespace

DockSplitSizes solve_dock_split_bounded(double span, double ratio, double first_minimum, double second_minimum,
                                        double first_maximum, double second_maximum) noexcept {
    DockSplitSizes sizes{};
    if (!std::isfinite(span) || span <= 0.0) {
        sizes.minimums_met = span == 0.0 && first_minimum <= 0.0 && second_minimum <= 0.0;
        return sizes;
    }
    const bool ratio_valid = std::isfinite(ratio) && ratio > 0.0 && ratio < 1.0;
    const double share = ratio_valid ? ratio : 0.5;
    const double minimum_first = std::isfinite(first_minimum) ? std::max(first_minimum, 0.0) : 0.0;
    const double minimum_second = std::isfinite(second_minimum) ? std::max(second_minimum, 0.0) : 0.0;
    const double minimums = minimum_first + minimum_second;
    if (minimums <= span) {
        const double desired = span * share;
        const double largest_first = span - minimum_second;
        double lowest = minimum_first;
        double highest = largest_first;
        if (bounds_size(first_maximum)) {
            highest = std::min(highest, std::max(first_maximum, minimum_first));
        }
        if (bounds_size(second_maximum)) {
            lowest = std::max(lowest, std::min(span - second_maximum, largest_first));
        }
        if (lowest > highest) {
            lowest = minimum_first;
            highest = largest_first;
        }
        sizes.first = std::clamp(desired, lowest, highest);
        sizes.minimums_met = true;
    } else {
        // Too small for both: share the span in proportion to the minimums.
        sizes.first = span * (minimum_first / minimums);
        sizes.minimums_met = false;
    }
    sizes.second = span - sizes.first;
    return sizes;
}

} // namespace gui_forms
