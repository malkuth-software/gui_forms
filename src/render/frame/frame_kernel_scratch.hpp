#pragma once

// The kernels' scratch (frame_kernel.hpp, draw_frame_kernel_input): one per
// worker, reserved on demand and reused across frames. Its owner is the
// generator's worker (or a lab proof); it holds what the last draw wrote
// until the next.

#include "frame_kernel.hpp"

#include "stx_skia/generator_kernels.hpp"
#include "stx_skia/shadow_kernels.hpp"

#include <cstddef>
#include <vector>

namespace gui_forms::render::frame {

struct FrameKernelScratch final {
    stx_skia::kernels::CoverageScratch coverage{};
    // Gradients: a radial box's antialiased coverage, and it times a
    // rounded outline's (the ramp comes with the item).
    std::vector<std::uint8_t> box{};
    std::vector<std::uint8_t> combined{};
    // Shadows: the blur's masks.
    stx_skia::shadow::ShadowScratch shadow{};
    // A trimmed stroke's kept sub-path (trim_paint_path).
    PaintPath trimmed{};
};

} // namespace gui_forms::render::frame
