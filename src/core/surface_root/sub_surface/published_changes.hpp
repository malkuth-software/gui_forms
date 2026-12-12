#pragma once

// Buffer age for a sub-surface's publications (inventory pacing design note,
// "Publishing by buffer age"): the device pixels each recent publication
// changed, so a LiveSurface buffer handed back to the producer is brought up
// to date by copying only what it missed since it was last current
// (LiveSurfaceWriteLease::held_generation) instead of the whole frame.
// One sub-surface thread owns each history; nothing here synchronises.

#include "gui_forms/live_surface/types/live_surface_types.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace gui_forms::detail {

// A rectangle of device pixels, right and bottom exclusive.
struct PixelRectangle final {
    std::uint32_t left{};
    std::uint32_t top{};
    std::uint32_t right{};
    std::uint32_t bottom{};

    [[nodiscard]] bool empty() const noexcept { return right <= left || bottom <= top; }
    [[nodiscard]] bool operator==(const PixelRectangle& other) const noexcept {
        const bool same = left == other.left && top == other.top && right == other.right && bottom == other.bottom;
        return same;
    }
};

[[nodiscard]] inline PixelRectangle unite_pixels(const PixelRectangle first, const PixelRectangle second) noexcept {
    if (first.empty()) {
        return second;
    }
    if (second.empty()) {
        return first;
    }
    PixelRectangle result;
    result.left = std::min(first.left, second.left);
    result.top = std::min(first.top, second.top);
    result.right = std::max(first.right, second.right);
    result.bottom = std::max(first.bottom, second.bottom);
    return result;
}

// `area` clipped to a width by height surface.
[[nodiscard]] inline PixelRectangle clip_pixels(PixelRectangle area, const std::uint32_t width,
                                                const std::uint32_t height) noexcept {
    area.right = std::min(area.right, width);
    area.bottom = std::min(area.bottom, height);
    area.left = std::min(area.left, area.right);
    area.top = std::min(area.top, area.bottom);
    return area;
}

// The changes of the most recent publications, newest overwriting oldest in
// a ring of capacity maximum_live_surface_buffer_count: a LiveSurface hands
// back no buffer older than its buffer count, so every buffer it can return
// is within reach.
class PublishedChanges final {
public:
    static constexpr std::size_t capacity = maximum_live_surface_buffer_count;

    // Forgets every change: a new LiveSurface epoch, whose generations
    // count from one again.
    void clear() noexcept {
        changes_ = {};
        next_ = 0U;
    }

    // Publication `generation` changed `area`. Generations of one epoch
    // grow by one per publication.
    void record(const std::uint64_t generation, const PixelRectangle area) noexcept {
        changes_[next_] = Change{generation, area};
        next_ = (next_ + 1U) % capacity;
    }

    // Sets `united` to the union of the changes published after `held` up to
    // and including `latest` and returns true; returns false (with `united`
    // empty) when the buffer holds no frame (`held` 0), when `held` is newer
    // than `latest`, or when one of those changes is no longer kept: the
    // whole buffer must then be copied. `held` equal to `latest` is the
    // empty union: the buffer is current.
    [[nodiscard]] bool changes_since(const std::uint64_t held, const std::uint64_t latest,
                                     PixelRectangle& united) const noexcept {
        united = PixelRectangle{};
        if (held == 0U || latest < held) {
            return false;
        }
        if (latest - held > capacity) {
            return false;
        }
        PixelRectangle found_area{};
        std::uint64_t found = 0U;
        for (const Change& change : changes_) {
            const bool missed = change.generation > held && change.generation <= latest;
            if (!missed) {
                continue;
            }
            found_area = unite_pixels(found_area, change.area);
            ++found;
        }
        if (found != latest - held) {
            return false;
        }
        united = found_area;
        return true;
    }

private:
    struct Change final {
        std::uint64_t generation{};
        PixelRectangle area{};
    };

    std::array<Change, capacity> changes_{};
    std::size_t next_{};
};

} // namespace gui_forms::detail
