#include "presenter_records.hpp"

#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace gui_forms::detail::tracker {
namespace {

void destroy_presenter_records(void* object) noexcept {
    delete static_cast<PresenterRecords*>(object);
}

} // namespace

engine_light::LightPlaneRaster& PresenterRecords::raster_for(const std::string_view part, const std::uint32_t ordinal) {
    for (PartRaster& kept : rasters_) {
        if (kept.ordinal == ordinal && kept.part == part) {
            return kept.raster;
        }
    }
    PartRaster made{};
    made.part = std::string(part);
    made.ordinal = ordinal;
    rasters_.push_back(std::move(made));
    return rasters_.back().raster;
}

bool PresenterRecords::take_clear_face_warning() noexcept {
    const bool warned = clear_face_warned_;
    clear_face_warned_ = true;
    return warned;
}

PresenterRecords* presenter_records_of(const Segment& segment, const Slot slot) noexcept {
    PresenterRecords* const held = static_cast<PresenterRecords*>(segment.presenter_object(slot));
    return held;
}

PresenterRecords& ensure_presenter_records(Segment& segment, const Slot slot) {
    PresenterRecords* const held = presenter_records_of(segment, slot);
    if (held != nullptr) {
        return *held;
    }
    if (segment.record_at(slot) == nullptr) {
        throw std::logic_error("GUI.Forms presenter records of a slot that is not live");
    }
    Segment::SlotObject made(new PresenterRecords(), &destroy_presenter_records);
    PresenterRecords& result = *static_cast<PresenterRecords*>(made.get());
    segment.adopt_presenter_object(slot, std::move(made));
    return result;
}

} // namespace gui_forms::detail::tracker
