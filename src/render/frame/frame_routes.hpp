#pragma once

// Generate's routes (drawing plan, sub-plan 10; the kernel lab, part a):
// for each kind of paint item Generate can tell apart, whether the CPU
// raster draws it with its stx_skia kernel or by Painter::draw_frame's
// default (the old painter route: the item's recorded call, or
// generate_paint_item from its payload).
//
// The table below is the one place a route is chosen. Retiring a kind's
// old painter route is one edit here (painter to kernel) once the lab has
// proved the kernel equivalent on the corpus, and then deleting what only
// that route used. A kind with no kernel written stays on the painter
// (frame_kernel_written; the static_assert below holds the table to it).
//
// Owner: none; constants read by Generate (frame_generate.cpp), the corpus
// capture (frame_corpus.hpp) and the lab's proofs (gui_forms_tests/lab).

#include <array>
#include <cstddef>
#include <cstdint>

namespace gui_forms::render::frame {

// The kinds Generate tells apart: a paint item kind, split where a
// different kernel (or none) draws it.
enum class FrameRouteKind : std::uint8_t {
    // fill: a colour that replaces its box (store), or one drawn over it.
    fill_store,
    fill_blend,
    // pixels: a part raster at one raster pixel per device pixel on whole
    // pixels; any other raster (stretched, a material, an image).
    pixels_in_place,
    pixels_other,
    // coverage: a mask the item carries; kept text or a kept shadow, whose
    // coverage only the painter's renderer cache holds.
    coverage_mask,
    coverage_kept,
    // shape: filled or stroked rectangles, rounded rectangles, lines and
    // paths.
    rect_fill,
    rounded_rect_fill,
    rect_stroke,
    rounded_rect_stroke,
    line,
    path_fill,
    path_stroke,
    // The drawing kinds with no generator that computes the painter's
    // function: a gradient (the painter expands its stops to linear light
    // in Skia's shader; stx_skia's ramps interpolate the stops as given),
    // a shadow (the painter blurs through Skia's mask filter; stx_skia's
    // blur_coverage is SVG's three boxes) and glyphs (rasterised by the
    // painter's text engine).
    gradient,
    shadow,
    glyphs,
    count,
};

inline constexpr std::size_t frame_route_kind_count = static_cast<std::size_t>(FrameRouteKind::count);

enum class FrameRoute : std::uint8_t {
    kernel,
    painter,
};

// Whether Generate has a kernel for the kind (draw_frame_kernel_input
// draws it).
inline constexpr std::array<bool, frame_route_kind_count> frame_kernel_written{
    true,  // fill_store
    true,  // fill_blend
    true,  // pixels_in_place
    false, // pixels_other
    true,  // coverage_mask
    false, // coverage_kept
    true,  // rect_fill
    true,  // rounded_rect_fill
    true,  // rect_stroke
    true,  // rounded_rect_stroke
    true,  // line
    true,  // path_fill
    true,  // path_stroke
    false, // gradient
    false, // shadow
    false, // glyphs
};

// The routes. Every kind a kernel draws is sent to it (item 4 of the
// 2026-12-04 queue: the generators in place of the painter routes); the
// lab's proofs say per kind how close each is to the old route.
inline constexpr std::array<FrameRoute, frame_route_kind_count> frame_routes{
    FrameRoute::kernel,  // fill_store
    FrameRoute::kernel,  // fill_blend
    FrameRoute::kernel,  // pixels_in_place
    FrameRoute::painter, // pixels_other
    FrameRoute::kernel,  // coverage_mask
    FrameRoute::painter, // coverage_kept
    FrameRoute::kernel,  // rect_fill
    FrameRoute::kernel,  // rounded_rect_fill
    FrameRoute::kernel,  // rect_stroke
    FrameRoute::kernel,  // rounded_rect_stroke
    FrameRoute::kernel,  // line
    FrameRoute::kernel,  // path_fill
    FrameRoute::kernel,  // path_stroke
    FrameRoute::painter, // gradient
    FrameRoute::painter, // shadow
    FrameRoute::painter, // glyphs
};

[[nodiscard]] constexpr bool frame_routes_written() noexcept {
    for (std::size_t index = 0U; index < frame_route_kind_count; ++index) {
        if (frame_routes[index] == FrameRoute::kernel && !frame_kernel_written[index]) return false;
    }
    return true;
}
static_assert(frame_routes_written(), "a kind is routed to a kernel Generate does not have");

[[nodiscard]] constexpr FrameRoute frame_route(const FrameRouteKind kind) noexcept {
    const std::size_t index = static_cast<std::size_t>(kind);
    if (index >= frame_route_kind_count) return FrameRoute::painter;
    return frame_routes[index];
}

// The kind's name as the corpus and the lab print it.
[[nodiscard]] constexpr const char* frame_route_kind_name(const FrameRouteKind kind) noexcept {
    switch (kind) {
    case FrameRouteKind::fill_store: return "fill_store";
    case FrameRouteKind::fill_blend: return "fill_blend";
    case FrameRouteKind::pixels_in_place: return "pixels_in_place";
    case FrameRouteKind::pixels_other: return "pixels_other";
    case FrameRouteKind::coverage_mask: return "coverage_mask";
    case FrameRouteKind::coverage_kept: return "coverage_kept";
    case FrameRouteKind::rect_fill: return "rect_fill";
    case FrameRouteKind::rounded_rect_fill: return "rounded_rect_fill";
    case FrameRouteKind::rect_stroke: return "rect_stroke";
    case FrameRouteKind::rounded_rect_stroke: return "rounded_rect_stroke";
    case FrameRouteKind::line: return "line";
    case FrameRouteKind::path_fill: return "path_fill";
    case FrameRouteKind::path_stroke: return "path_stroke";
    case FrameRouteKind::gradient: return "gradient";
    case FrameRouteKind::shadow: return "shadow";
    case FrameRouteKind::glyphs: return "glyphs";
    default: return "unknown";
    }
}

} // namespace gui_forms::render::frame
