#pragma once

// The kernels' scratch (frame_kernel.hpp, draw_frame_kernel_input): one per
// worker, reserved on demand and reused across frames. Its owner is the
// generator's worker (or a lab proof); it holds what the last draw wrote
// until the next.

#include "frame_kernel.hpp"

#include "stx_skia/generator_kernels.hpp"

namespace gui_forms::render::frame {

struct FrameKernelScratch final {
    stx_skia::kernels::CoverageScratch coverage{};
};

} // namespace gui_forms::render::frame
