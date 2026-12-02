#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include "gui_forms/live_surface/types/live_surface_types.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace gui_forms {

namespace detail {
struct LiveSurfaceState;
struct LiveSurfaceBuffer;
}

class LiveSurface;

// Exclusive producer lease. Destruction without publish abandons the candidate
// frame. Acquiring fails instead of blocking (WOULD_BLOCK) when no buffer is
// free: under inventory pacing while every other buffer holds a frame the
// presenter has not finished with, and under any pacing while readers lease
// them. A producer waits for the presenter's report
// (LiveSurface::connect_presented_wake) or drops that frame.
class GUI_FORMS_API LiveSurfaceWriteLease final {
public:
    LiveSurfaceWriteLease() = default;
    ~LiveSurfaceWriteLease();
    LiveSurfaceWriteLease(LiveSurfaceWriteLease&& other) noexcept;
    LiveSurfaceWriteLease& operator=(LiveSurfaceWriteLease&& other) noexcept;
    LiveSurfaceWriteLease(const LiveSurfaceWriteLease&) = delete;
    LiveSurfaceWriteLease& operator=(const LiveSurfaceWriteLease&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept {
        return state_ != nullptr && buffer_ != nullptr;
    }
    [[nodiscard]] std::uint32_t width() const noexcept;
    [[nodiscard]] std::uint32_t height() const noexcept;
    [[nodiscard]] std::uint64_t row_bytes() const noexcept;
    // Borrowed from the candidate buffer until publish or abandon; the
    // sanitizer tree reports a later use.
    [[nodiscard]] BorrowedMutableSpan<std::byte> pixels() noexcept;
    // Damage promises that every pixel outside it equals the previous
    // publication; a presenter may copy only the damage. Acquire with
    // preserve_published_contents or repair the buffer completely. Empty or
    // out-of-bounds damage means the whole surface. The content tag is the
    // producer's own label for what the frame shows (a sub-surface's content
    // epoch, stage S2); the surface keeps it with the frame and never reads it.
    [[nodiscard]] std::uint64_t publish(Rect damage = {}, std::uint64_t content_tag = 0U);
    // Buffer age: the generation of the frame the candidate buffer holds (0
    // when it holds none of this configuration) and the newest generation
    // published when the lease was taken. Pixels outside the damage
    // published after held_generation(), up to latest_generation(), already
    // equal the newest frame, so a producer that keeps what each
    // publication changed copies only that instead of the whole frame.
    // With preserve_published_contents, held_generation() equals
    // latest_generation().
    [[nodiscard]] std::uint64_t held_generation() const noexcept { return held_generation_; }
    [[nodiscard]] std::uint64_t latest_generation() const noexcept { return latest_generation_; }
    void abandon() noexcept;

private:
    friend class LiveSurface;
    LiveSurfaceWriteLease(std::shared_ptr<detail::LiveSurfaceState> state,
                          std::shared_ptr<detail::LiveSurfaceBuffer> buffer,
                          std::size_t slot, std::uint64_t epoch, std::uint64_t held_generation,
                          std::uint64_t latest_generation) noexcept;

    std::shared_ptr<detail::LiveSurfaceState> state_;
    std::shared_ptr<detail::LiveSurfaceBuffer> buffer_;
    std::size_t slot_{};
    std::uint64_t epoch_{};
    std::uint64_t held_generation_{};
    std::uint64_t latest_generation_{};
};

} // namespace gui_forms
