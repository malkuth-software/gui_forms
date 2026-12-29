#pragma once

// What the presenter keeps per control between recordings (structure
// refactor stage C, 2.7), held sparsely by the control's segment beside its
// slot (Segment::presenter_object), written and read by the presenter (the
// surface root's presenting services) only.
// - The light-plane composites of the control's parts drawn from a bake
//   (PartPaint::light_planes), one per part name, each kept so that a
//   recording with nothing changed draws the kept raster again.
// - Whether the clear-face warning was written for the control (a control
//   whose theme declares it clear but which painted a full face).
// Made on first use (ensure_presenter_records), released with the slot
// when the control leaves its surface (Segment::release).
// Threads: the surface root's thread only.

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/engine/light_planes/light_planes.hpp"
#include "gui_forms/tracker/segment/segment.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::detail::tracker {

class PresenterRecords final : public LibraryAllocated {
public:
    PresenterRecords() = default;
    PresenterRecords(const PresenterRecords&) = delete;
    PresenterRecords& operator=(const PresenterRecords&) = delete;
    PresenterRecords(PresenterRecords&&) = delete;
    PresenterRecords& operator=(PresenterRecords&&) = delete;
    ~PresenterRecords() = default;

    // The composite kept for the part named `part` that is the `ordinal`-th
    // light-plane part of the control's recording (so that two parts of one
    // name, or two unkeyed ones, keep a composite each), made empty on its
    // first use (one allocation per part, then reused). The reference is
    // valid until the next call that makes one.
    [[nodiscard]] engine_light::LightPlaneRaster& raster_for(std::string_view part, std::uint32_t ordinal);
    // Whether the clear-face warning was written; marks it written.
    [[nodiscard]] bool take_clear_face_warning() noexcept;

private:
    struct PartRaster final {
        std::string part{};
        std::uint32_t ordinal{};
        engine_light::LightPlaneRaster raster{};
    };
    std::vector<PartRaster> rasters_{};
    bool clear_face_warned_{};
};

// The presenter records of `slot` in `segment`, or null when none was made
// (or the slot is not live).
[[nodiscard]] PresenterRecords* presenter_records_of(const Segment& segment, Slot slot) noexcept;
// The presenter records of the live `slot` in `segment`, made on first use.
// Throws std::bad_alloc when there is no room, and std::logic_error for a
// slot that is not live.
[[nodiscard]] PresenterRecords& ensure_presenter_records(Segment& segment, Slot slot);

} // namespace gui_forms::detail::tracker
