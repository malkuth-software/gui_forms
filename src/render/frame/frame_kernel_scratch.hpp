#pragma once

// The kernels' scratch (frame_kernel.hpp, draw_frame_kernel_input): one per
// worker, reserved on demand and reused across frames. Its owner is the
// generator's worker (or a lab proof); it holds what the last draw wrote
// until the next.

#include "frame_kernel.hpp"

#include "stx_skia/generator_kernels.hpp"
#include "stx_skia/shadow_kernels.hpp"

#include <cstddef>
#include <cstdint>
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
    // A raster resampled inside a transform group (draw_resampled): each
    // device column's and row's two source pixels and the second's weight,
    // and the resampled pixels (premultiplied BGRA8, packed rows).
    struct Tap final {
        std::uint32_t first{};
        std::uint32_t second{};
        float weight{};
    };
    std::vector<Tap> columns{};
    std::vector<Tap> rows{};
    std::vector<std::uint8_t> resampled{};
    // Skia's antialiased clip of a shaped clip's outline (0..256 per
    // device pixel over [clip_left, clip_left + clip_width) by [clip_top,
    // clip_top + clip_height)), kept for the next item under the same clip
    // (clip_identity, its map and the area it was built over).
    std::vector<std::uint16_t> clip_mask{};
    const void* clip_identity{};
    detail::PaintMap clip_map{};
    std::int64_t clip_area[4]{};
    std::int64_t clip_left{};
    std::int64_t clip_top{};
    std::uint32_t clip_width{};
    std::uint32_t clip_height{};
    bool clip_empty{};
};

} // namespace gui_forms::render::frame
