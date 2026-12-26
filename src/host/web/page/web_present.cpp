// The present record's layout (web_present.hpp).
#include "web_present.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace gui_forms::host::web_detail {

// web_host.js reads these by offset; a change here changes it there.
static_assert(std::is_standard_layout_v<WebPresentFrame>);
static_assert(std::atomic<std::uint32_t>::is_always_lock_free);
static_assert(sizeof(std::atomic<std::uint32_t>) == 4U);
static_assert(offsetof(WebPresentFrame, pending) == 0U);
static_assert(offsetof(WebPresentFrame, width) == 4U);
static_assert(offsetof(WebPresentFrame, height) == 8U);
static_assert(offsetof(WebPresentFrame, pixels) == 12U);
static_assert(offsetof(WebPresentFrame, row_bytes) == 16U);
static_assert(offsetof(WebPresentFrame, rect_count) == 20U);
static_assert(offsetof(WebPresentFrame, move_count) == 24U);
static_assert(offsetof(WebPresentFrame, rects) == 32U);
static_assert(offsetof(WebPresentFrame, moves) == 32U + 16U * WebPresentFrame::maximum_rects);
// The presenter's words follow the moves.
constexpr std::size_t presenter_words =
    32U + 16U * WebPresentFrame::maximum_rects + 24U * WebPresentFrame::maximum_moves;
static_assert(presenter_words % 8U == 0U);
static_assert(offsetof(WebPresentFrame, doorbell) == presenter_words);
static_assert(offsetof(WebPresentFrame, published) == presenter_words + 4U);
static_assert(offsetof(WebPresentFrame, consumed) == presenter_words + 8U);
static_assert(offsetof(WebPresentFrame, frames_wanted) == presenter_words + 12U);
static_assert(offsetof(WebPresentFrame, display_count) == presenter_words + 16U);
static_assert(offsetof(WebPresentFrame, variant) == presenter_words + 20U);
static_assert(offsetof(WebPresentFrame, wake_mode) == presenter_words + 24U);
static_assert(offsetof(WebPresentFrame, presenter) == presenter_words + 28U);
static_assert(offsetof(WebPresentFrame, published_at) == presenter_words + 32U);
static_assert(offsetof(WebPresentFrame, display_time) == presenter_words + 40U);
static_assert(offsetof(WebPresentFrame, stats) == presenter_words + 48U);
static_assert(offsetof(WebPresentFrame, released_at) == presenter_words + 48U + 8U * 32U);
static_assert(std::atomic<double>::is_always_lock_free && sizeof(std::atomic<double>) == 8U);
static_assert(offsetof(WebPresentFrame, input_at) == presenter_words + 56U + 8U * 32U);
static_assert(offsetof(WebPresentFrame, frames) == presenter_words + 64U + 8U * 32U);
static_assert(sizeof(WebPresentFrame) ==
              presenter_words + 64U + 8U * 32U + 8U * WebPresentFrame::frame_entries * WebPresentFrame::frame_fields);

std::size_t fill_web_present_rects(WebPresentFrame& frame,
                                   std::span<const surface_detail::SurfaceDeviceRect> damage) noexcept {
    const std::size_t count = std::min(damage.size(), WebPresentFrame::maximum_rects);
    for (std::size_t index = 0U; index < count; ++index) {
        const surface_detail::SurfaceDeviceRect& rect = damage[index];
        frame.rects[index * 4U] = rect.left;
        frame.rects[index * 4U + 1U] = rect.top;
        frame.rects[index * 4U + 2U] = rect.right;
        frame.rects[index * 4U + 3U] = rect.bottom;
    }
    // More rectangles than the record holds (the composed rectangles and
    // the areas a host scroll moved together) are never dropped: the last
    // slot holds the bounds of it and every one past it, so the page
    // uploads all that changed and no stale area stays on screen.
    if (damage.size() > count && count > 0U) {
        const std::size_t last = (count - 1U) * 4U;
        for (std::size_t index = count; index < damage.size(); ++index) {
            const surface_detail::SurfaceDeviceRect& rect = damage[index];
            frame.rects[last] = std::min(frame.rects[last], rect.left);
            frame.rects[last + 1U] = std::min(frame.rects[last + 1U], rect.top);
            frame.rects[last + 2U] = std::max(frame.rects[last + 2U], rect.right);
            frame.rects[last + 3U] = std::max(frame.rects[last + 3U], rect.bottom);
        }
    }
    frame.rect_count = static_cast<std::uint32_t>(count);
    return count;
}

std::size_t fill_web_present(WebPresentFrame& frame, std::span<const surface_detail::SurfaceDeviceRect> damage,
                             std::span<const surface_detail::SurfaceMove> moves,
                             std::vector<surface_detail::SurfaceDeviceRect>& scratch) {
    const std::size_t kept = std::min(moves.size(), WebPresentFrame::maximum_moves);
    for (std::size_t index = 0U; index < kept; ++index) {
        const surface_detail::SurfaceMove& move = moves[index];
        frame.moves[index * 6U] = move.source.left;
        frame.moves[index * 6U + 1U] = move.source.top;
        frame.moves[index * 6U + 2U] = move.source.right;
        frame.moves[index * 6U + 3U] = move.source.bottom;
        frame.moves[index * 6U + 4U] = move.dx;
        frame.moves[index * 6U + 5U] = move.dy;
    }
    frame.move_count = static_cast<std::uint32_t>(kept);
    if (moves.size() == kept) {
        return fill_web_present_rects(frame, damage);
    }
    // The moves past the record's: the surface holds what they moved, so
    // their destinations are uploaded. They follow every kept move, whose
    // sources the page reads before any upload, so the order holds.
    scratch.assign(damage.begin(), damage.end());
    for (std::size_t index = kept; index < moves.size(); ++index) {
        const surface_detail::SurfaceMove& move = moves[index];
        scratch.push_back(surface_detail::SurfaceDeviceRect{move.source.left + move.dx, move.source.top + move.dy,
                                                            move.source.right + move.dx,
                                                            move.source.bottom + move.dy});
    }
    const std::size_t count = fill_web_present_rects(frame, scratch);
    return count;
}

} // namespace gui_forms::host::web_detail
