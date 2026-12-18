#pragma once

// The graphics engine's paint kernels: a node's paint resolved for device
// pixels (premultiplied colour, a 256-entry gradient table built when the
// paint changes, the device-to-gradient map built when the pose changes),
// and the coverage sink that composites it source-over into BGRA8
// premultiplied pixels. Gradient stops mix in linear light (or sRGB) as the
// material kernel's do; compositing is on the sRGB bytes, as every GUI.Forms
// surface composites. Private to the engine.

#include "../coverage/coverage_raster.hpp"

#include "gui_forms/graphics/graphics_types/graphics_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace gui_forms::graphics::detail {

// B, G, R, A premultiplied.
using PremultipliedPixel = std::array<std::uint8_t, 4>;

[[nodiscard]] PremultipliedPixel premultiply(Color color) noexcept;

// Whether the scene can draw `paint`: finite geometry, a usable gradient.
[[nodiscard]] bool paint_drawable(const GraphicsPaint& paint) noexcept;

struct DevicePaint final {
    GraphicsPaintKind kind{GraphicsPaintKind::solid};
    PremultipliedPixel solid{};
    std::array<PremultipliedPixel, 256> table{};
    GradientSpreadMode spread{GradientSpreadMode::pad};
    // Gradient parameter of a device point: linear t = u; radial
    // t = sqrt(u^2 + v^2), with u = ux x + uy y + u0, v = vx x + vy y + v0.
    double ux{};
    double uy{};
    double u0{};
    double vx{};
    double vy{};
    double v0{};
    // The table holds only opaque entries (solid alpha 255 likewise).
    bool opaque{};
};

// The table of `paint`'s stops (when a gradient) and its solid colour.
void build_paint_table(const GraphicsPaint& paint, DevicePaint& device) noexcept;
// The device map of `paint` under `local_to_device`; false when the map is
// not invertible (nothing is drawn then).
[[nodiscard]] bool build_paint_map(const GraphicsPaint& paint, const GraphicsTransform& local_to_device,
                                   DevicePaint& device) noexcept;

// Composites rows of coverage of one paint into a target.
class PaintSink final : public CoverageSink {
public:
    PaintSink(const DevicePaint& paint, const GraphicsTarget& target) noexcept : paint_(paint), target_(target) {}
    // An axis-aligned rectangle with opaque paint and integral edges.
    // Its full interior needs neither winding cells nor a blend.
    void opaque_box(PixelBox box) const noexcept;
    void row(std::int32_t y, std::int32_t x, std::span<const float> coverage) noexcept override;

    [[nodiscard]] PremultipliedPixel colour_at(double x, double y) const noexcept;

private:
    const DevicePaint& paint_;
    const GraphicsTarget& target_;
};

// Fills `box` (inside the target) with an opaque `colour`.
void fill_opaque(const GraphicsTarget& target, PixelBox box, Color colour) noexcept;

} // namespace gui_forms::graphics::detail
