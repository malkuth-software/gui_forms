#pragma once

#include "gui_forms/allocation/counted_allocator/counted_allocator.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/types/geometry/geometry.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace gui_forms {

// The most rectangles a damage limit may be set to (DamageLimits). The
// storage that must not allocate is sized for it once, at compile time: the
// area sweep's edges and intervals (DamageRegion::area, STXC A5) and the
// window manager's device rectangles of one present.
inline constexpr std::size_t damage_rectangle_ceiling = 256U;

// How many rectangles damage keeps before it becomes their bounding box,
// for the process (ApplicationConfig::damage_limits sets them when the
// application is made; they return to these defaults when it goes).
struct GUI_FORMS_API DamageLimits final {
    // The rectangles a DamageRegion keeps: one more and the region becomes
    // its bounds. It also bounds the rectangles one damage-preserving paint
    // takes (Window::paint). Every host the same.
    std::size_t region_rectangles{64U};
    // The device rectangles one present of the window manager carries (the
    // browser, the framebuffer and Haiku): past them the rest are united
    // into their bounds.
    std::size_t present_rectangles{32U};
};

// The limits in force.
[[nodiscard]] GUI_FORMS_API DamageLimits damage_limits() noexcept;
// Sets the limits in force, each clamped to 1 through
// damage_rectangle_ceiling, and returns them as clamped. A region already
// holding more than a lowered limit collapses at its next add.
GUI_FORMS_API DamageLimits set_damage_limits(DamageLimits limits) noexcept;

class GUI_FORMS_API DamageRegion {
public:
    // The default of DamageLimits::region_rectangles, and the ceiling any
    // setting is clamped to.
    static constexpr std::size_t default_maximum_rectangles = 64U;
    static constexpr std::size_t rectangle_ceiling = damage_rectangle_ceiling;
    // The rectangles a region keeps before it becomes its bounds: the
    // process's DamageLimits::region_rectangles.
    [[nodiscard]] static std::size_t maximum_rectangles() noexcept;

    void add(Rect rect);
    void clear() noexcept;

    [[nodiscard]] bool empty() const noexcept { return rectangles_.empty(); }
    [[nodiscard]] std::span<const Rect> rectangles() const& noexcept {
        return std::span<const Rect>(rectangles_.data(), rectangles_.size());
    }
    std::span<const Rect> rectangles() const&& = delete;
    [[nodiscard]] std::size_t rectangle_count() const noexcept { return rectangles_.size(); }
    [[nodiscard]] std::uint64_t compaction_count() const noexcept { return compaction_count_; }
    [[nodiscard]] std::uint64_t collapse_count() const noexcept { return collapse_count_; }
    [[nodiscard]] Rect bounds() const noexcept;
    [[nodiscard]] double area() const noexcept;

private:
    // Counted under AllocationSubsystem::damage_lists.
    using RectangleList = std::vector<Rect, detail::CountedAllocator<Rect, AllocationSubsystem::damage_lists>>;

    RectangleList rectangles_;
    std::uint64_t compaction_count_{};
    std::uint64_t collapse_count_{};
};

// The damage `damage` becomes once a scroll copy moved the pixels inside
// `clip` by `offset` (window coordinates): a rectangle's share inside the
// clip moves with its pixels and is cut to the clip; its share outside the
// clip stays where it was. The pixels the copy exposed are not included.
[[nodiscard]] GUI_FORMS_API DamageRegion damage_after_scroll_copy(const DamageRegion& damage, Rect clip, Point offset);

} // namespace gui_forms
