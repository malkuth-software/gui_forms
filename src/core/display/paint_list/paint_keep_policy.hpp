#pragma once

// The keep policy (drawing plan, sub-plan 11): the one place that decides
// whether a drawing item (a shape, a gradient or a shadow) is generated once
// when its picture is written and yielded as a straight-through item
// (coverage or pixels), or stays a drawing kind that Generation regenerates
// at every draw.
//
// Keeping happens when the picture is written, never in the paint pass
// (RESOLVER's review finding 4: K-2 prepared kept products inside the paint
// pass, between a frame's start and its draw). A kept product travels with
// the item that names it; Generation is told nothing about keeping.
//
// The decision reads three things, as the plan names them:
// - the regeneration cost: effort units per draw, in the material bake
//   policy's units (material_bake_policy.hpp: dimensionless, fixed in code,
//   identical on every machine; no clock decides);
// - how often the item is drawn again: estimated from how many times the
//   same payload at the same scale and phase was written before (a picture
//   written again unchanged is a stable one, drawn again at every frame its
//   region repaints; one written for the first time may be animating);
// - the raster budget: the keeper's bytes left (paint_keeper.hpp, a share
//   of the window's part raster budget, engine_part_table.hpp).
//
// A blurred shadow is kept on its first write, whatever its size: its blur
// is a costly product, and costly things are kept (DRAWING_PLAN.md), so a
// frame only blends it (Generate's coverage kernel) and never blurs.
//
// Never kept: rectangles, simple rounded rectangles and lines (their
// coverage is cheaper to generate than a kept product is to blend), any
// item under a map that turns or skews, and anything past the budget.

#include "paint_list.hpp"

#include <cstddef>
#include <cstdint>

namespace gui_forms::detail {

// Effort weights for regenerating a drawing item, per device pixel of its
// box unless stated. The shadow, blur and gradient kind weights are the
// material bake policy's (material_effort_weights), which measured the same
// work in the material kernel; the per-stop and per-edge weights are
// estimates for the generic generators (stx_skia, drawing plan sub-plan 6),
// to be measured when they are built, as rim_relief's was.
struct PaintKeepWeights final {
    // Drawing a kept product: a premultiplied blend per pixel (a solid
    // layer's weight).
    std::uint32_t blit{};
    // A shape's coverage: the pixel loop and its store (the base weight).
    std::uint32_t coverage{};
    // A path's edges: per edge, per device row it spans (edge setup, the
    // active list and the crossings' sort); a stroke's edges count four
    // times (both sides, the joins and the caps).
    std::uint32_t path_edge_row{};
    std::uint32_t linear{};
    std::uint32_t radial{};
    std::uint32_t conic{};
    // Per device pixel, for each stop past the first two: the interval's
    // search and its interpolation in the generic ramp.
    std::uint32_t gradient_stop{};
    // An outer shadow's blur, and a rounded one's corner distances.
    std::uint32_t shadow_blur{};
    std::uint32_t shadow_corner{};
    // An inset shadow: its complement, blurred and cut by its outline.
    std::uint32_t inset_shadow{};
};

inline constexpr PaintKeepWeights paint_keep_weights{
    .blit = 25U,
    .coverage = 90U,
    .path_edge_row = 64U,
    .linear = 65U,
    .radial = 75U,
    .conic = 230U,
    .gradient_stop = 8U,
    .shadow_blur = 240U,
    .shadow_corner = 140U,
    .inset_shadow = 245U,
};

// Kept on its first write: an item whose regeneration costs at least this
// many times its blit (a wide rounded blur, an inset shadow).
inline constexpr std::uint64_t keep_at_once_ratio = 16U;
// Kept from its second write on: at least this many times its blit (a
// gradient with many stops, a complex path, a square blur).
inline constexpr std::uint64_t keep_when_stable_ratio = 8U;
// The largest product kept, in bytes (a 1024 x 1024 premultiplied raster).
inline constexpr std::size_t maximum_kept_product_bytes = 4U * 1024U * 1024U;

// What the policy is told about one item.
struct PaintKeepInputs final {
    PaintItemKind kind{PaintItemKind::shape};
    // A rectangle, a simple rounded rectangle or a line: never kept.
    bool simple_outline{};
    // A map that keeps rectangles rectangles (scale and translation): a
    // product is kept only under one.
    bool axis_aligned{true};
    // A shadow with a blur: kept at once (above).
    bool blurred{};
    // The device pixels of the item's box (its product's size).
    std::uint64_t device_pixels{};
    // Regeneration cost, in effort units, of one draw.
    std::uint64_t regeneration_units{};
    // How many times the same payload, at the same scale and phase, was
    // written before this write.
    std::uint32_t times_written{};
    // The product's bytes, and the keeper's bytes left under its budget.
    std::size_t product_bytes{};
    std::size_t budget_left{};
};

enum class PaintKeepDecision : std::uint8_t {
    // Stays a drawing kind.
    draw,
    // Generated now and yielded as coverage or pixels.
    keep,
};

// The one policy function.
[[nodiscard]] PaintKeepDecision decide_paint_keep(const PaintKeepInputs& inputs) noexcept;

// Regeneration cost of each keepable kind over `device_pixels` pixels and
// `device_rows` rows of its box, in effort units (saturating).
[[nodiscard]] std::uint64_t shape_regeneration_units(const ShapePayload& shape, std::uint64_t device_pixels,
                                                     std::uint64_t device_rows) noexcept;
[[nodiscard]] std::uint64_t gradient_regeneration_units(const GradientPayload& gradient, std::uint64_t device_pixels,
                                                        std::uint64_t device_rows) noexcept;
[[nodiscard]] std::uint64_t shadow_regeneration_units(const ShadowPayload& shadow,
                                                      std::uint64_t device_pixels) noexcept;

// Whether a shape is one the policy never keeps: a rectangle, a rounded
// rectangle or a line, filled or stroked without a dash or a trim.
[[nodiscard]] bool simple_shape(const ShapePayload& shape) noexcept;

} // namespace gui_forms::detail
