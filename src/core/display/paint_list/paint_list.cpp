#include "../../collections/array.hpp"
#include "paint_list.hpp"

#include "gui_forms/types/linear_light/linear_light.hpp"

#include "stx_skia/blit_kernels.hpp"
#include "stx_skia/gradient_kernels.hpp"

#include <algorithm>
#include <array>
#include <cmath>

// A picture's list and the item's map (paint_list.hpp, paint_item.hpp).

namespace gui_forms::detail {

Rect PaintMap::bounds_of(const Rect rect) const noexcept {
    const stx::Array<Point, 4> corners{apply(Point{rect.x, rect.y}), apply(Point{rect.right(), rect.y}),
                              apply(Point{rect.x, rect.bottom()}), apply(Point{rect.right(), rect.bottom()})};
    double left = corners.at<0>().x;
    double top = corners.at<0>().y;
    double right = corners.at<0>().x;
    double bottom = corners.at<0>().y;
    for (const Point& corner : corners.view()) {
        left = std::min(left, corner.x);
        top = std::min(top, corner.y);
        right = std::max(right, corner.x);
        bottom = std::max(bottom, corner.y);
    }
    const Rect mapped{left, top, right - left, bottom - top};
    return mapped;
}

void PaintList::clear() noexcept {
    items_.clear();
    sources_.clear();
    source_calls_.clear();
    splices_.clear();
    fills_.clear();
    pixels_.clear();
    coverage_.clear();
    shapes_.clear();
    gradients_.clear();
    shadows_.clear();
    glyphs_.clear();
    groups_.clear();
    clip_shapes_.clear();
    live_.clear();
    kind_counts_.fill(0U);
    dropped_ = 0U;
    dropped_calls_ = 0U;
    closed_ = true;
}

void sample_gradient_ramp(const std::span<const GradientStop> stops, GradientRamp& ramp) {
    namespace gradient = stx_skia::gradient;
    ramp.offsets.clear();
    ramp.samples.clear();
    if (!valid_gradient_stops(stops)) {
        return;
    }
    ramp.offsets.resize(stops.size());
    ramp.samples.resize(gradient::ramp_sample_count(stops.size()));
    for (std::size_t index = 0U; index < stops.size(); ++index) {
        ramp.offsets[index] = static_cast<float>(stops[index].offset);
    }
    // The weights are the same for every span: computed once.
    std::array<std::uint32_t, gradient::ramp_steps + 1U> weights{};
    for (std::uint32_t step = 0U; step <= gradient::ramp_steps; ++step) {
        weights[step] = linear_light_weight(static_cast<double>(step) / static_cast<double>(gradient::ramp_steps));
    }
    std::size_t sample = 0U;
    for (std::size_t span = 0U; span + 1U < stops.size(); ++span) {
        const Color from = stops[span].color;
        const Color to = stops[span + 1U].color;
        for (const std::uint32_t weight : weights) {
            const Color colour = interpolate_linear_light(from, to, weight);
            const stx_skia::blit::StraightColour straight{colour.red, colour.green, colour.blue, colour.alpha};
            ramp.samples[sample] = stx_skia::blit::premultiplied_word(straight);
            ++sample;
        }
    }
}

} // namespace gui_forms::detail
