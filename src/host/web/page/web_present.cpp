// The present record's layout (web_present.hpp).
#include "web_present.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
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
static_assert(sizeof(WebPresentFrame::FrameEntry) == 8U * WebPresentFrame::frame_fields);
static_assert(sizeof(WebPresentFrame) ==
              presenter_words + 64U + 8U * 32U + 8U * WebPresentFrame::frame_entries * WebPresentFrame::frame_fields);

std::size_t fill_web_present_rects(WebPresentFrame& frame,
                                   std::span<const surface_detail::SurfaceDeviceRect> damage) noexcept {
    const std::size_t count = std::min(damage.size(), WebPresentFrame::maximum_rects);
    // Four fields a rectangle, written in order through the record's cursor.
    std::array<std::int32_t, WebPresentFrame::maximum_rects * 4U>::iterator field = frame.rects.begin();
    for (const surface_detail::SurfaceDeviceRect& rect : damage.first(count)) {
        *field++ = rect.left;
        *field++ = rect.top;
        *field++ = rect.right;
        *field++ = rect.bottom;
    }
    // More rectangles than the record holds (the composed rectangles and
    // the areas a host scroll moved together) are never dropped: the last
    // slot holds the bounds of it and every one past it, so the page
    // uploads all that changed and no stale area stays on screen.
    if (damage.size() > count && count > 0U) {
        const std::span<std::int32_t> last = std::span<std::int32_t>(frame.rects).subspan((count - 1U) * 4U, 4U);
        std::int32_t& left = last[0];
        std::int32_t& top = last[1];
        std::int32_t& right = last[2];
        std::int32_t& bottom = last[3];
        for (const surface_detail::SurfaceDeviceRect& rect : damage.subspan(count)) {
            left = std::min(left, rect.left);
            top = std::min(top, rect.top);
            right = std::max(right, rect.right);
            bottom = std::max(bottom, rect.bottom);
        }
    }
    frame.rect_count = static_cast<std::uint32_t>(count);
    return count;
}

std::size_t fill_web_present(WebPresentFrame& frame, std::span<const surface_detail::SurfaceDeviceRect> damage,
                             std::span<const surface_detail::SurfaceMove> moves,
                             std::vector<surface_detail::SurfaceDeviceRect>& scratch) {
    const std::size_t kept = std::min(moves.size(), WebPresentFrame::maximum_moves);
    // Six fields a move, written in order through the record's cursor.
    std::array<std::int32_t, WebPresentFrame::maximum_moves * 6U>::iterator field = frame.moves.begin();
    for (const surface_detail::SurfaceMove& move : moves.first(kept)) {
        *field++ = move.source.left;
        *field++ = move.source.top;
        *field++ = move.source.right;
        *field++ = move.source.bottom;
        *field++ = move.dx;
        *field++ = move.dy;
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
