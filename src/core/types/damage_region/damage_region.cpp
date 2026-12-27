#include "gui_forms/types.hpp"

#include "../../failure/fail_fast.hpp"
#include <stxlib/inline_vector.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <span>
#include <utility>
#include <vector>

namespace gui_forms {

namespace {

static_assert(DamageLimits{}.region_rectangles == DamageRegion::default_maximum_rectangles);

// The limits in force, read on every add and every present: relaxed atomics,
// set once by the application's create and reset when it goes.
std::atomic<std::size_t>& region_limit() noexcept {
    // Never destroyed (rule 1: process termination releases none of our state).
    static std::atomic<std::size_t> limit{DamageLimits{}.region_rectangles};
    return limit;
}

std::atomic<std::size_t>& present_limit() noexcept {
    // Never destroyed (rule 1: process termination releases none of our state).
    static std::atomic<std::size_t> limit{DamageLimits{}.present_rectangles};
    return limit;
}

std::size_t clamped_limit(const std::size_t value) noexcept {
    const std::size_t result = std::clamp<std::size_t>(value, 1U, damage_rectangle_ceiling);
    return result;
}

} // namespace

DamageLimits damage_limits() noexcept {
    DamageLimits result{};
    result.region_rectangles = region_limit().load(std::memory_order_relaxed);
    result.present_rectangles = present_limit().load(std::memory_order_relaxed);
    return result;
}

DamageLimits set_damage_limits(const DamageLimits limits) noexcept {
    DamageLimits result{};
    result.region_rectangles = clamped_limit(limits.region_rectangles);
    result.present_rectangles = clamped_limit(limits.present_rectangles);
    region_limit().store(result.region_rectangles, std::memory_order_relaxed);
    present_limit().store(result.present_rectangles, std::memory_order_relaxed);
    return result;
}

std::size_t DamageRegion::maximum_rectangles() noexcept {
    const std::size_t result = region_limit().load(std::memory_order_relaxed);
    return result;
}

void DamageRegion::add(Rect rect) {
    if (rect.empty()) {
        return;
    }

    bool merged = true;
    while (merged) {
        merged = false;
        for (RectangleList::iterator iterator = rectangles_.begin();
             iterator != rectangles_.end(); ++iterator) {
            const Rect united = Rect::united(*iterator, rect);
            const double exact_union_area = (*iterator).area() + rect.area() -
                                            Rect::intersection(*iterator, rect).area();
            const double tolerance = std::max(1.0, exact_union_area) * 1.0e-12;
            if (std::abs(united.area() - exact_union_area) <= tolerance) {
                rect = united;
                rectangles_.erase(iterator);
                ++compaction_count_;
                merged = true;
                break;
            }
        }
    }
    rectangles_.push_back(rect);

    if (rectangles_.size() > maximum_rectangles()) {
        const Rect collapsed = bounds();
        rectangles_.assign(1, collapsed);
        ++collapse_count_;
    }
}

void DamageRegion::clear() noexcept {
    rectangles_.clear();
}

Rect DamageRegion::bounds() const noexcept {
    Rect result{};
    for (const Rect rect : rectangles_) {
        result = Rect::united(result, rect);
    }
    return result;
}

// A region holds at most maximum_rectangles() rectangles (add collapses
// past it), which is never above rectangle_ceiling, so the sweep's edges and
// intervals fit in fixed arrays sized for the ceiling and the area allocates
// nothing (STXC A5, class (a)), whatever the limit is set to.
double DamageRegion::area() const noexcept {
    if (rectangles_.empty()) {
        return 0.0;
    }
    if (rectangles_.size() > rectangle_ceiling) {
        detail::fail_fast("damage_region.area", "damage region holds more rectangles than its maximum");
    }

    std::array<double, rectangle_ceiling * 2U> edge_storage{};
    std::size_t edge_count = 0U;
    for (const Rect rect : rectangles_) {
        if (!rect.empty()) {
            edge_storage[edge_count] = rect.x;
            edge_storage[edge_count + 1U] = rect.x + rect.width;
            edge_count += 2U;
        }
    }
    const std::span<double> all_edges(edge_storage.data(), edge_count);
    std::sort(all_edges.begin(), all_edges.end());
    const std::span<double> edges(all_edges.data(),
                                  static_cast<std::size_t>(std::unique(all_edges.begin(), all_edges.end()) -
                                                           all_edges.begin()));

    double result = 0.0;
    stxlib::InlineVector<std::pair<double, double>, rectangle_ceiling> interval_storage{};
    for (std::size_t index = 1; index < edges.size(); ++index) {
        const double x0 = edges[index - 1U];
        const double x1 = edges[index];
        if (x1 <= x0) {
            continue;
        }
        interval_storage.clear();
        for (const Rect rect : rectangles_) {
            if (!rect.empty() && rect.x < x1 && rect.x + rect.width > x0) {
                static_cast<void>(interval_storage.push(std::pair<double, double>{rect.y, rect.y + rect.height}));
            }
        }
        const std::span<std::pair<double, double>> intervals(interval_storage.begin(), interval_storage.count());
        std::sort(intervals.begin(), intervals.end());
        double covered = 0.0;
        if (!intervals.empty()) {
            double start = intervals.front().first;
            double end = intervals.front().second;
            for (std::size_t interval = 1; interval < intervals.size(); ++interval) {
                if (intervals[interval].first <= end) {
                    end = std::max(end, intervals[interval].second);
                } else {
                    covered += end - start;
                    start = intervals[interval].first;
                    end = intervals[interval].second;
                }
            }
            covered += end - start;
        }
        result += (x1 - x0) * covered;
    }
    return result;
}

DamageRegion damage_after_scroll_copy(const DamageRegion& damage, Rect clip, Point offset) {
    DamageRegion result;
    for (const Rect rect : damage.rectangles()) {
        const Rect inside = Rect::intersection(rect, clip);
        if (inside.empty()) {
            result.add(rect);
            continue;
        }
        // The share outside the clip: the full-width bands above and below
        // it, then the parts left and right of it within its rows.
        const double right = rect.x + rect.width;
        const double bottom = rect.y + rect.height;
        const double inside_right = inside.x + inside.width;
        const double inside_bottom = inside.y + inside.height;
        result.add(Rect{rect.x, rect.y, rect.width, inside.y - rect.y});
        result.add(Rect{rect.x, inside_bottom, rect.width, bottom - inside_bottom});
        result.add(Rect{rect.x, inside.y, inside.x - rect.x, inside.height});
        result.add(Rect{inside_right, inside.y, right - inside_right, inside.height});
        const Rect moved{inside.x + offset.x, inside.y + offset.y, inside.width, inside.height};
        result.add(Rect::intersection(moved, clip));
    }
    return result;
}

} // namespace gui_forms
