#pragma once

// The kernels' scratch (frame_kernel.hpp, draw_frame_kernel_input): one per
// worker, reserved on demand and reused across frames. Its owner is the
// generator's worker (or a lab proof); it holds what the last draw wrote
// until the next.

#include "frame_image_painter.hpp"
#include "frame_kernel.hpp"

#include "stx_skia/generator_kernels.hpp"
#include "stx_skia/shadow_kernels.hpp"

#include "include/core/SkPath.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace gui_forms::render::frame {

struct FrameKernelScratch final {
    stx_skia::kernels::CoverageScratch coverage{};
    // A shape's coverage blended as it is made (stream_rrect, stream_path):
    // no coverage plane kept.
    stx_skia::blit::CoverageStream stream{};
    // Gradients: a radial box's antialiased coverage, and it times a
    // rounded outline's (the ramp comes with the item).
    std::vector<std::uint8_t> box{};
    std::vector<std::uint8_t> combined{};
    // Shadows: the blur's masks.
    stx_skia::shadow::ShadowScratch shadow{};
    // A trimmed stroke's kept sub-path (trim_paint_path).
    PaintPath trimmed{};
    // The image painter's tables and band (paint_frame_image).
    FrameImageScratch image{};
    // Skia's antialiased clip of a shaped clip's outline (0..256 per
    // device pixel over [clip_left, clip_left + clip_width) by [clip_top,
    // clip_top + clip_height)), kept for the next item under the same clip
    // (clip_identity, its map and the area it was built over).
    std::vector<std::uint16_t> clip_mask{};
    const void* clip_identity{};
    detail::PaintMap clip_map{};
    // The device outline the mask was built from: what the kept mask is
    // matched by (audit 2026-12-20 Q24-003). The payload's address alone
    // does not tell a clip re-recorded in place with another outline.
    SkPath clip_outline{};
    std::array<std::int64_t, 4> clip_area{};
    std::int64_t clip_left{};
    std::int64_t clip_top{};
    std::uint32_t clip_width{};
    std::uint32_t clip_height{};
    bool clip_empty{};
    // Read-only counts of the kept clip mask, for tests and diagnostics:
    // masks built, and items drawn through the one kept (skia_clip_mask).
    std::uint64_t clip_masks_built{};
    std::uint64_t clip_masks_reused{};
};

} // namespace gui_forms::render::frame
