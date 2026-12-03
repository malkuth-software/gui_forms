#include "presenter_records.hpp"

#include <memory>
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
        if (kept.ordinal == ordinal && kept.part == part) return kept.raster;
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

PresenterRecords* presenter_records_of(const Record& record) noexcept {
    PresenterRecords* const held = static_cast<PresenterRecords*>(presenter_slot(record).get());
    return held;
}

PresenterRecords& ensure_presenter_records(const Record& record) {
    PresenterRecords* const held = presenter_records_of(record);
    if (held != nullptr) return *held;
    std::unique_ptr<PresenterRecords> made = std::make_unique<PresenterRecords>();
    PresenterRecords& result = *made;
    presenter_slot(record).adopt(made.release(), &destroy_presenter_records);
    return result;
}

void release_presenter_records(const Record& record) noexcept {
    presenter_slot(record).reset();
}

} // namespace gui_forms::detail::tracker
