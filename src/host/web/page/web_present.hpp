#pragma once
// The present record the program's thread shares with the page half
// (owner decisions, 2026-11-15: WebGL2 present only; one surface composed
// by GUI.Forms' window manager). It lives in the shared wasm memory;
// web_host.js reads it by the offsets below, which the static_asserts in
// web_present.cpp fix.
//
// The handshake, one present at a time: the window manager composes the
// damage into the surface (WebSurfaceHost's buffer), the host fills the
// record (the surface's address, size, the moves made in place and the
// damaged device rectangles), stores 1 in `pending` and hands it over. The
// page half applies each move to its texture (two framebuffer blits through
// a scratch texture), uploads each damaged rectangle into it (BGRA bytes
// uploaded as RGBA and swizzled in the shader), stores 0 in `pending` and
// posts the presented record. Until then the manager writes no pixel of the
// surface (SurfacePresentResult::pending), so the uploads read stable pixels
// without a copy. The windows do not draw while a present is with the page;
// their damage waits for the next draw.
//
// Who uploads is the record's `variant`, chosen once at the start by the
// page's features (web_host.js):
// - presenter (the default): a thread of the program's own, the presenter,
//   owns the canvas as an OffscreenCanvas and its WebGL2 context. It never
//   blocks: it sits in the browser's event loop, and the program rings its
//   `doorbell` after each present. It uploads at once and releases the
//   surface, so the program waits about one upload, never a display frame.
//   It draws in an animation frame of its own worker, and the frame shows
//   when that callback returns.
// - presenter_page_paced: the same, where a worker has no animation frames:
//   the page's animation frame rings the doorbell and the presenter draws
//   then.
// - bitmap: the presenter draws into an OffscreenCanvas of its own and
//   posts each frame to the page as an ImageBitmap, which the page shows in
//   a bitmaprenderer canvas on its animation frame (the newest wins).
// - legacy: where there is no OffscreenCanvas, the page's main thread
//   uploads and draws on its animation frame.
//
// The display word: each animation frame of the pacing thread (the
// presenter's, or the page's) counts `display_count` up, stores its time in
// `display_time` and notifies the word, and posts a frame record while the
// program wants frames.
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

    // The presenter's words. Rung (counted up and notified) by the program
    // after each present and each change of `frames_wanted`, and by the
    // page's animation frame where it paces; the presenter waits on it
    // without blocking (Atomics.waitAsync) or is woken by a proxied call
    // (`wake_mode`).
    std::atomic<std::uint32_t> doorbell{0U};
    // Presents handed over, and presents the presenter uploaded.
    std::atomic<std::uint32_t> published{0U};
    std::atomic<std::uint32_t> consumed{0U};
    // 1 while the program wants a frame record on each display frame.
    std::atomic<std::uint32_t> frames_wanted{0U};
    // Display frames counted by the pacing thread (the display word).
    std::atomic<std::uint32_t> display_count{0U};
    // A WebPresentVariant: who uploads. The page writes it at attach; the
    // presenter narrows presenter to presenter_page_paced where its worker
    // has no animation frames, and the host writes legacy when no presenter
    // could be started.
    std::atomic<std::uint32_t> variant{0U};
    // A WebPresenterWake: how the presenter is woken; none until it runs.
    std::atomic<std::uint32_t> wake_mode{0U};
    // The presenter's pthread_t (a wasm32 address), 0 while there is none.
    std::atomic<std::uint32_t> presenter{0U};
    // When the last present was handed over, and when the last display frame
    // began: milliseconds of performance.timeOrigin + performance.now(), the
    // clock every thread of the page shares (emscripten_get_now).
    double published_at{};
    double display_time{};
    // The page's frame measurements (web_host.js, WebPresentStat): sums,
    // counts and maxima the presenting thread adds to and a test reads.
    std::array<double, 32> stats{};
};

// Who uploads and shows the surface (the record's `variant`).
enum class WebPresentVariant : std::uint32_t {
    none = 0U,
    presenter = 1U,
    presenter_page_paced = 2U,
    bitmap = 3U,
    legacy = 4U,
};

// How the presenter is woken (the record's `wake_mode`).
enum class WebPresenterWake : std::uint32_t {
    // It is not running yet; it reads the record when it starts.
    none = 0U,
    // It waits on `doorbell` with Atomics.waitAsync; a notify wakes it.
    notify = 1U,
    // A call proxied to its thread (emscripten_proxy_async) wakes it.
    proxied = 2U,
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
