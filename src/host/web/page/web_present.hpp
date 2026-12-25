#pragma once
// The present record the program's thread hands to the page's main thread
// (owner decisions, 2026-11-15: WebGL2 present only; one surface composed
// by GUI.Forms' window manager). It lives in the shared wasm memory;
// web_host.js reads it by the offsets below, which the static_asserts in
// web_present.cpp fix.
//
// The handshake, one present at a time: the window manager composes the
// damage into the surface (WebSurfaceHost's buffer), the host fills the
// record (the surface's address, size, the moves made in place and the
// damaged device rectangles), stores 1 in `pending` and asks for an
// animation frame. The main thread, in requestAnimationFrame, applies each
// move to its texture (two framebuffer blits through a scratch texture),
// uploads each damaged rectangle into it (BGRA bytes uploaded as RGBA and
// swizzled in the shader), draws it, stores 0 in `pending` and posts the
// presented record with when it drew. Until then the manager writes no
// pixel of the surface (SurfacePresentResult::pending), so the main thread
// reads stable pixels without a copy. The windows do not draw while a
// present is with the page; their damage waits for the next draw.
//
// Plain C++ with no Emscripten; the layout is checked on every platform.

#include "../../surface/compose/surface_compose.hpp"
#include "gui_forms/types/damage_region/damage_region.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace gui_forms::host::web_detail {

struct WebPresentFrame final {
    // Rectangles one present uploads at most: room for the ceiling of the
    // window manager's present limit (DamageLimits::present_rectangles), which
    // unites more into their bounds (surface_device_rects) before they come
    // here.
    static constexpr std::size_t maximum_rects = damage_rectangle_ceiling;
    // Moves one present applies at most; a move past them is uploaded as
    // its destination rectangle instead (the surface already holds it).
    static constexpr std::size_t maximum_moves = 8U;

    // 1 from the program's handing over until the main thread presented.
    std::atomic<std::uint32_t> pending{0U};
    // The surface (the canvas's backing store) in device pixels.
    std::uint32_t width{};
    std::uint32_t height{};
    // Its pixels: premultiplied BGRA8, `row_bytes` apart (a wasm32 address).
    std::uint32_t pixels{};
    std::uint32_t row_bytes{};
    // The live length of `rects`.
    std::uint32_t rect_count{};
    // The live length of `moves`.
    std::uint32_t move_count{};
    std::uint32_t reserved1{};
    // Each damaged rectangle as left, top, right, bottom in device pixels.
    std::array<std::int32_t, maximum_rects * 4U> rects{};
    // Each move, applied before the rectangles in order, as the source's
    // left, top, right, bottom and the offset dx, dy, in device pixels.
    std::array<std::int32_t, maximum_moves * 6U> moves{};
};

// Fills `frame`'s rectangles from `damage`: at most maximum_rects, the last
// of them holding the bounds of every rectangle past the limit, so nothing
// damaged is left out. Returns the count written.
std::size_t fill_web_present_rects(WebPresentFrame& frame, std::span<const surface_detail::SurfaceDeviceRect> damage) noexcept;

// Fills `frame`'s moves and rectangles: at most maximum_moves moves, each
// later one's destination joining `damage` as a rectangle, then the
// rectangles as fill_web_present_rects does. `scratch` holds the joined
// rectangles (reused). Returns the rectangle count written.
std::size_t fill_web_present(WebPresentFrame& frame, std::span<const surface_detail::SurfaceDeviceRect> damage,
                             std::span<const surface_detail::SurfaceMove> moves,
                             std::vector<surface_detail::SurfaceDeviceRect>& scratch);

} // namespace gui_forms::host::web_detail
