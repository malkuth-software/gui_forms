#pragma once

// The helpers both halves of window_band.cpp use: the window's (src/core/window/band/window_band.cpp) and the
// surface root's (src/core/surface_root/band/surface_root_band.cpp). Split by tools/restructure/r1_move.py (R1), bodies unchanged.
//
// They keep the linkage they had in window_band.cpp's anonymous namespace: each of the two files has its own
// internal copy, as before the split, so the inliner sees what it saw then (build 1's code comparison: an inline
// detail:: function was emitted out of line under a new name). Include this header only from those two files.

#include "gui_forms/window.hpp"

#include "gui_forms/control/active_border/active_border.hpp"
#include "gui_forms/host/services/host_services.hpp"
#include "gui_forms/surface_material/material_fill_layer/material_fill_layer.hpp"
#include "gui_forms/surface_material/painting/surface_material_painting.hpp"
#include "gui_forms/surface_material/types/surface_material_types.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "../../display/recording_painter/recording_painter.hpp"
#include "../../failure/fail_fast.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <optional>
#include <stxlib/optional.hpp>
#include <span>
#include <stdexcept>

namespace gui_forms {
namespace {

bool any_edge(const Insets& widths) noexcept {
    const bool any = widths.left > 0.0 || widths.top > 0.0 || widths.right > 0.0 || widths.bottom > 0.0;
    return any;
}

// One strip's texture as a material: the texture's one fill layer, square
// and borderless.
SurfaceMaterial band_texture_material(const WindowBandTexture& texture) {
    SurfaceMaterial material{};
    material.fills.clear();
    if (texture.source == WindowBandTextureSource::finish) {
        material.fills.push_back(MaterialFillLayer::finish_fill(texture.finish, texture.opacity));
    } else {
        material.fills.push_back(MaterialFillLayer::procedural_pattern(texture.procedural, texture.opacity));
    }
    return material;
}

} // namespace
} // namespace gui_forms
