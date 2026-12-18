#pragma once

#include "prepared_brush.hpp"

namespace gui_forms::graphics::detail {

// Split once in pen space. A run crossing an original vertex keeps its
// join. Phase restarts at a move, never at a band or a damage rectangle.
struct DashScratch final {
    stxlib::Vector<Point> run{};
    stxlib::Vector<Point> head{};

    [[nodiscard]] bool emit(const GraphicsStroke& stroke, double tolerance, Polygons& outline, bool closed) noexcept {
        const FlattenedContour contour{run.count(), closed};
        const bool result =
            append_stroke_outline(std::span<const Point>(run.begin(), run.count()),
                                  std::span<const FlattenedContour>(&contour, 1U), stroke, tolerance, outline);
        run.clear();
        return result;
    }

    [[nodiscard]] bool split(std::span<const Point> points, std::span<const FlattenedContour> contours,
                             const GraphicsStroke& stroke, const PenPattern& pen, double tolerance,
                             Polygons& outline) noexcept {
        double period = 0.0;
        for (std::size_t i = 0U; i < pen.dash_count; ++i) {
            period += pen.dashes[i];
        }
        if (!std::isfinite(period) || period < minimum_dash_period) {
            return false;
        }
        double initial = std::fmod(pen.phase, period);
        if (initial < 0.0) {
            initial += period;
        }
        std::size_t begin = 0U;
        std::size_t budget = 262144U;
        for (const FlattenedContour& contour : contours) {
            run.clear();
            head.clear();
            std::size_t step = 0U;
            double left = pen.dashes[0] - initial;
            const std::size_t end = contour.end;
            for (std::size_t i = begin + 1U; i < end; ++i) {
                // index: begin + 1 <= i < end <= points.size(), the loop's bounds.
                const Point a = points[i - 1U];
                const Point b = points[i];
                const double dx = b.x - a.x;
                const double dy = b.y - a.y;
                const double length = stxlib::math::hypot(dx, dy);
                if (!std::isfinite(length)) {
                    return false;
                }
                double at = 0.0;
                while (at < length) {
                    if (budget == 0U) {
                        return false;
                    }
                    --budget;
                    while (left <= 0.0) {
                        step = step + 1U == pen.dash_count ? 0U : step + 1U;
                        left += pen.dashes[step];
                    }
                    const double next = std::min(length, at + left);
                    if (!(next > at)) {
                        return false;
                    }
                    if (step % 2U == 0U) {
                        if (run.empty()) {
                            const Point start{a.x + dx * (at / length), a.y + dy * (at / length)};
                            if (run.push_copy(start).failed()) {
                                return false;
                            }
                        }
                        const Point finish =
                            next == length ? b : Point{a.x + dx * (next / length), a.y + dy * (next / length)};
                        if (run.push_copy(finish).failed()) {
                            return false;
                        }
                    } else if (!run.empty()) {
                        if (contour.closed && head.empty() && run[0] == points[begin]) {
                            std::swap(head, run);
                        } else if (!emit(stroke, tolerance, outline, false)) {
                            return false;
                        }
                    }
                    left = next == length ? left - (length - at) : 0.0;
                    at = next;
                }
            }
            if (!head.empty()) {
                if (!run.empty() && run.last_element() == head[0]) {
                    if (run.append_copies(head.view().from(1U)).failed()) {
                        return false;
                    }
                } else {
                    if (!run.empty() && !emit(stroke, tolerance, outline, false)) {
                        return false;
                    }
                    std::swap(head, run);
                }
            }
            if (!run.empty()) {
                const bool joined = contour.closed && run[0] == run.last_element();
                if (!emit(stroke, tolerance, outline, joined)) {
                    return false;
                }
            }
            begin = end;
        }
        return true;
    }
};
} // namespace gui_forms::graphics::detail
