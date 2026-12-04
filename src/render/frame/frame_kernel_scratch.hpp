#pragma once

// The kernels' scratch (frame_kernel.hpp, draw_frame_kernel_input): one per
// worker, reserved on demand and reused across frames. Its owner is the
// generator's worker (or a lab proof); it holds what the last draw wrote
// until the next.

#include "frame_kernel.hpp"

#include "gui_forms/types/paint_types/paint_types.hpp"
#include "stx_skia/generator_kernels.hpp"
#include "stx_skia/gradient_kernels.hpp"
#include "stx_skia/shadow_kernels.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace gui_forms::render::frame {

struct FrameKernelScratch final {
    stx_skia::kernels::CoverageScratch coverage{};
    // Gradients: a radial box's antialiased coverage, it times a rounded
    // outline's, and the ramp of the stops.
    std::vector<std::uint8_t> box{};
    std::vector<std::uint8_t> combined{};
    std::array<float, maximum_gradient_stops> offsets{};
    std::array<std::uint32_t, stx_skia::gradient::ramp_sample_count(maximum_gradient_stops)> samples{};
    // Shadows: the blur's masks.
    stx_skia::shadow::ShadowScratch shadow{};
};

} // namespace gui_forms::render::frame
